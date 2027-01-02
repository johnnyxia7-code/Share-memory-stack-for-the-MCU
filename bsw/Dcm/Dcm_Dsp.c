/**
 * @file    Dcm_Dsp.c
 * @brief   Diagnostic Communication Manager - DSP: the built-in UDS services.
 *
 * Every handler follows the convention of Dcm_ServiceHandlerFncType: it is
 * called with DCM_INITIAL, again with DCM_PENDING while it returns
 * DCM_E_PENDING, and finally with one of the DCM_xxx_RESPONSE_SENT / _FAILED
 * values.  Actions that must not happen before the tester has the positive
 * response (session change, reset, communication control) are executed on
 * DCM_POS_RESPONSE_SENT.  Only one request is processed at a time, so the
 * handlers share one resume context.
 */
#include <string.h>

#include "Dcm.h"
#include "Dcm_Int.h"
#include "Dcm_Cfg.h"
#include "Dem.h"
#include "BswM_Dcm.h"
#include "Det.h"

#define DSP_ROW_NONE                0xFFu

/* UDS sub-functions */
#define DSP_ROUTINE_START           0x01u
#define DSP_ROUTINE_STOP            0x02u
#define DSP_ROUTINE_REQUEST_RESULTS 0x03u
#define DSP_DTC_SETTING_ON          0x01u
#define DSP_DTC_SETTING_OFF         0x02u
#define DSP_RDTC_NUMBER_BY_MASK     0x01u
#define DSP_RDTC_BY_MASK            0x02u
#define DSP_RDTC_SNAPSHOT_BY_DTC    0x04u
#define DSP_RDTC_EXTDATA_BY_DTC     0x06u
#define DSP_RDTC_SUPPORTED          0x0Au
#define DSP_RESET_ENABLE_RAPID_SHUTDOWN 0x04u

/** Resume information of the request in progress. */
typedef struct {
    uint8            Stage;         /* service specific step                          */
    uint8            Step;          /* 0x22: step within the current DID              */
    Dcm_OpStatusType CbOp;          /* OpStatus for the next application callout      */
    boolean          AnySupported;  /* 0x22: at least one DID was answered            */
    boolean          Empty;         /* 0x19: status mask matches nothing              */
    boolean          RecordLock;    /* 0x19: Dem record update is disabled            */
    uint16           CurLen;        /* length of the element being processed          */
    uint32           ReqPos;
    uint32           ResPos;
} Dsp_ContextType;

static Dsp_ContextType Dsp_Ctx;

static uint8   Dsp_PendingSessionRow;
static uint8   Dsp_PendingResetType;
static uint8   Dsp_PendingComMode;
static uint8   Dsp_PendingComSubnet;
static uint8   Dsp_SeedRow;                 /* security row with an outstanding seed */
static uint8   Dsp_AttemptCounter[DCM_MAX_NUMBER_OF_SECURITY_LEVELS];
static uint16  Dsp_DelayTimer[DCM_MAX_NUMBER_OF_SECURITY_LEVELS];
static boolean Dsp_DtcSettingDisabled;
static boolean Dsp_ComCtrlActive;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static Std_ReturnType Dsp_Reject(Dcm_NegativeResponseCodeType* ErrorCode, Dcm_NegativeResponseCodeType nrc)
{
    *ErrorCode = nrc;
    return E_NOT_OK;
}

/** TRUE for the calls that only report the outcome of the response. */
static boolean Dsp_IsConfirmation(Dcm_ExtendedOpStatusType OpStatus)
{
    return (boolean)(OpStatus >= DCM_POS_RESPONSE_SENT);
}

/** Prepares the OpStatus of an application callout for this handler call. */
static void Dsp_UpdateCallbackOp(Dcm_ExtendedOpStatusType OpStatus)
{
    if (OpStatus == DCM_INITIAL) {
        Dsp_Ctx.CbOp = DCM_INITIAL;
    } else if (OpStatus == DCM_FORCE_RCRRP_OK) {
        Dsp_Ctx.CbOp = DCM_FORCE_RCRRP_OK;
    } else {
        /* DCM_PENDING: keep what the previous call left behind */
    }
}

/**
 * Evaluates the return value of an asynchronous application callout.
 * @return E_OK to continue, otherwise the value the handler has to return.
 */
static Std_ReturnType Dsp_CallbackResult(Std_ReturnType result, Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;

    if (result == E_OK) {
        retVal = E_OK;
    } else if ((result == DCM_E_PENDING) || (result == DCM_E_FORCE_RCRRP)) {
        Dsp_Ctx.CbOp = DCM_PENDING;
        retVal = result;
    } else {
        if (*ErrorCode == DCM_POS_RESP) {
            *ErrorCode = DCM_E_CONDITIONSNOTCORRECT;
        }
        retVal = E_NOT_OK;
    }

    return retVal;
}

static uint16 Dsp_GetU16(const uint8* data)
{
    return (uint16)(((uint16)data[0] << 8) | data[1]);
}

static uint32 Dsp_GetU24(const uint8* data)
{
    return ((uint32)data[0] << 16) | ((uint32)data[1] << 8) | data[2];
}

static void Dsp_PutU16(uint8* data, uint16 value)
{
    data[0] = (uint8)(value >> 8);
    data[1] = (uint8)(value & 0xFFu);
}

static void Dsp_PutU24(uint8* data, uint32 value)
{
    data[0] = (uint8)((value >> 16) & 0xFFu);
    data[1] = (uint8)((value >> 8) & 0xFFu);
    data[2] = (uint8)(value & 0xFFu);
}

/* ------------------------------------------------------------------------- */
/* Module internal interface                                                  */
/* ------------------------------------------------------------------------- */
void Dcm_Dsp_Init(void)
{
    uint8 i;

    (void)memset(&Dsp_Ctx, 0, sizeof(Dsp_Ctx));
    Dsp_PendingSessionRow  = 0u;
    Dsp_PendingResetType   = 0u;
    Dsp_PendingComMode     = DCM_ENABLE_RX_TX_NORM_NM;
    Dsp_PendingComSubnet   = 0u;
    Dsp_SeedRow            = DSP_ROW_NONE;
    Dsp_DtcSettingDisabled = FALSE;
    Dsp_ComCtrlActive      = FALSE;
    for (i = 0u; i < DCM_MAX_NUMBER_OF_SECURITY_LEVELS; i++) {
        Dsp_AttemptCounter[i] = 0u;
        Dsp_DelayTimer[i]     = (i < Dcm_Int_Config->NumSecurityLevels)
                                ? Dcm_Int_Config->SecurityLevels[i].DelayTimeOnBootTicks : 0u;
    }
}

void Dcm_Dsp_MainFunction(void)
{
    uint8 i;

    for (i = 0u; i < Dcm_Int_Config->NumSecurityLevels; i++) {
        if (Dsp_DelayTimer[i] > 0u) {
            Dsp_DelayTimer[i]--;
        }
    }
}

static void Dsp_ApplyCommunicationMode(NetworkHandleType channel, Dcm_CommunicationModeType mode)
{
    BswM_Dcm_CommunicationMode_CurrentState(channel, mode);
    if (Dcm_Int_Config->CommunicationControlFnc != NULL_PTR) {
        Dcm_Int_Config->CommunicationControlFnc(channel, mode);
    }
}

void Dcm_Dsp_OnSessionChange(boolean ToDefaultSession)
{
    const Dcm_ConfigType* cfg = Dcm_Int_Config;

    Dsp_SeedRow = DSP_ROW_NONE;
    if (!ToDefaultSession) {
        /* nothing to do */
    } else {
        /* The default session restores normal operation. */
        if (Dsp_DtcSettingDisabled) {
            Dsp_DtcSettingDisabled = FALSE;
            (void)Dem_EnableDTCSetting(cfg->DemClientId);
            if (cfg->ControlDtcSettingFnc != NULL_PTR) {
                cfg->ControlDtcSettingFnc(TRUE);
            }
        }
        if (Dsp_ComCtrlActive) {
            uint8 i;

            Dsp_ComCtrlActive = FALSE;
            if (cfg->NumComCtrlAllChannels > 0u) {
                for (i = 0u; i < cfg->NumComCtrlAllChannels; i++) {
                    Dsp_ApplyCommunicationMode(cfg->ComCtrlAllChannels[i], DCM_ENABLE_RX_TX_NORM_NM);
                }
            } else {
                for (i = 0u; i < cfg->NumConnections; i++) {
                    Dsp_ApplyCommunicationMode(cfg->Connections[i].ComMChannel, DCM_ENABLE_RX_TX_NORM_NM);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* 0x10 DiagnosticSessionControl                                              */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_DiagnosticSessionControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                                Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    const Dcm_ConfigType* cfg = Dcm_Int_Config;
    uint8 row;

    if (OpStatus == DCM_POS_RESPONSE_SENT) {
        /* The tester has the response: now switch the session. */
        Dcm_Int_SetSession(Dsp_PendingSessionRow);
        retVal = E_OK;
    } else if (OpStatus != DCM_INITIAL) {
        retVal = E_OK;
    } else {
        for (row = 0u; row < cfg->NumSessions; row++) {
            if (cfg->Sessions[row].Level == pMsgContext->reqData[0]) {
                break;
            }
        }
        if (row >= cfg->NumSessions) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
        } else if (pMsgContext->reqDataLen != 1u) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
        } else {
            Dsp_PendingSessionRow   = row;
            pMsgContext->resData[0] = cfg->Sessions[row].Level;
            Dsp_PutU16(&pMsgContext->resData[1], cfg->Sessions[row].P2ServerMaxMs);
            Dsp_PutU16(&pMsgContext->resData[3], cfg->Sessions[row].P2StarServerMax10Ms);
            pMsgContext->resDataLen = 5u;
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x11 ECUReset                                                              */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_EcuReset(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dcm_ConfigType* cfg = Dcm_Int_Config;
    uint8   resetType;
    boolean supported = FALSE;
    uint8   i;

    if (OpStatus == DCM_POS_RESPONSE_SENT) {
        if (cfg->EcuResetExecuteFnc != NULL_PTR) {
            cfg->EcuResetExecuteFnc(Dsp_PendingResetType);
        }
        retVal = E_OK;
    } else if ((OpStatus != DCM_INITIAL) && (OpStatus != DCM_PENDING)) {
        retVal = E_OK;
    } else {
        resetType = pMsgContext->reqData[0];
        for (i = 0u; i < cfg->NumEcuResetTypes; i++) {
            if (cfg->EcuResetTypes[i] == resetType) {
                supported = TRUE;
            }
        }
        if (!supported) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
        } else if (pMsgContext->reqDataLen != 1u) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
        } else {
            if (cfg->EcuResetRequestFnc != NULL_PTR) {
                Std_ReturnType result = cfg->EcuResetRequestFnc(resetType, ErrorCode);

                if (result == DCM_E_PENDING) {
                    retVal = DCM_E_PENDING;
                    retDone = TRUE;
                } else if (result != E_OK) {
                    if (*ErrorCode == DCM_POS_RESP) {
                        *ErrorCode = DCM_E_CONDITIONSNOTCORRECT;
                    }
                    retVal = E_NOT_OK;
                    retDone = TRUE;
                } else {
                    /* nothing to do */
                }
            }
            if (retDone == FALSE) {
                Dsp_PendingResetType    = resetType;
                pMsgContext->resData[0] = resetType;
                pMsgContext->resDataLen = 1u;
                if (resetType == DSP_RESET_ENABLE_RAPID_SHUTDOWN) {
                    pMsgContext->resData[1] = 0xFFu;        /* powerDownTime: not available */
                    pMsgContext->resDataLen = 2u;
                }
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x14 ClearDiagnosticInformation                                            */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_ClearDiagnosticInformation(Dcm_ExtendedOpStatusType OpStatus,
                                                  Dcm_MsgContextType* pMsgContext,
                                                  Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8          client = Dcm_Int_Config->DemClientId;

    if (Dsp_IsConfirmation(OpStatus) || (OpStatus == DCM_CANCEL)) {
        retVal = E_OK;
    } else {
        if (OpStatus == DCM_INITIAL) {
            if (pMsgContext->reqDataLen != 3u) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                retDone = TRUE;
            } else {
                Dsp_Ctx.Stage = 0u;
                (void)Dem_SelectDTC(client, Dsp_GetU24(pMsgContext->reqData), DEM_DTC_FORMAT_UDS,
                                    DEM_DTC_ORIGIN_PRIMARY_MEMORY);
            }
        }
        if (retDone == FALSE) {
            Std_ReturnType result;

            if (Dsp_Ctx.Stage == 0u) {
                result = Dem_GetDTCSelectionResultForClearDTC(client);
                if (result == DEM_PENDING) {
                    retVal = DCM_E_PENDING;
                    retDone = TRUE;
                } else if ((result == DEM_WRONG_DTC) || (result == DEM_WRONG_DTCORIGIN)) {
                    retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
                    retDone = TRUE;
                } else if (result != E_OK) {
                    retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                    retDone = TRUE;
                } else {
                    Dsp_Ctx.Stage = 1u;
                }
            }
            if (retDone == FALSE) {
                result = Dem_ClearDTC(client);
                switch (result) {
                case E_OK:
                    pMsgContext->resDataLen = 0u;
                    retVal = E_OK;
                    break;
                case DEM_PENDING:
                    retVal = DCM_E_PENDING;
                    break;
                case DEM_WRONG_DTC:
                case DEM_WRONG_DTCORIGIN:
                    retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
                    break;
                case DEM_CLEAR_MEMORY_ERROR:
                    retVal = Dsp_Reject(ErrorCode, DCM_E_GENERALPROGRAMMINGFAILURE);
                    break;
                case DEM_CLEAR_BUSY:
                case DEM_CLEAR_FAILED:
                default:
                    retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                    break;
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x19 ReadDTCInformation                                                    */
/* ------------------------------------------------------------------------- */
/** Sub-functions 0x01, 0x02 and 0x0A: DTCs selected by a status mask. */
static Std_ReturnType Dsp_ReadDtcByStatusMask(Dcm_MsgContextType* pMsgContext,
                                              Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8          client      = Dcm_Int_Config->DemClientId;
    uint8          subFunction = pMsgContext->reqData[0];

    if (pMsgContext->reqDataLen != ((subFunction == DSP_RDTC_SUPPORTED) ? 1u : 2u)) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        Std_ReturnType result;

        if (Dsp_Ctx.Stage == 0u) {
            Dem_UdsStatusByteType available = 0u;

            if (Dem_GetDTCStatusAvailabilityMask(client, &available, DEM_DTC_ORIGIN_PRIMARY_MEMORY) != E_OK) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                retDone = TRUE;
            } else {
                uint8 mask = 0u;

                if (subFunction != DSP_RDTC_SUPPORTED) {
                    mask = (uint8)(pMsgContext->reqData[1] & available);
                }
                /* A mask without supported bits matches no DTC (mask 0 would mean "all" for the Dem). */
                Dsp_Ctx.Empty = (boolean)((subFunction != DSP_RDTC_SUPPORTED) && (mask == 0u));
                if (!Dsp_Ctx.Empty) {
                    result = Dem_SetDTCFilter(client, mask, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY, FALSE,
                                              DEM_SEVERITY_NO_SEVERITY, FALSE);
                    if (result != E_OK) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
                        retDone = TRUE;
                    }
                }
                if (retDone == FALSE) {
                    pMsgContext->resData[0] = subFunction;
                    pMsgContext->resData[1] = available;
                    Dsp_Ctx.ResPos = 2u;
                    Dsp_Ctx.Stage  = 1u;
                }
            }
        }
        if (retDone == FALSE) {
            if (subFunction == DSP_RDTC_NUMBER_BY_MASK) {
                uint16 count = 0u;

                if (!Dsp_Ctx.Empty) {
                    result = Dem_GetNumberOfFilteredDTC(client, &count);
                    if (result == DEM_PENDING) {
                        retVal = DCM_E_PENDING;
                        retDone = TRUE;
                    } else if (result != E_OK) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                        retDone = TRUE;
                    } else {
                        /* nothing to do */
                    }
                }
                if (retDone == FALSE) {
                    pMsgContext->resData[2] = Dem_GetTranslationType(client);
                    Dsp_PutU16(&pMsgContext->resData[3], count);
                    pMsgContext->resDataLen = 5u;
                    retVal = E_OK;
                }
            } else {
                while ((retDone == FALSE) && (!Dsp_Ctx.Empty)) {
                    uint32 dtc    = 0u;
                    uint8  status = 0u;

                    result = Dem_GetNextFilteredDTC(client, &dtc, &status);
                    if (result == DEM_NO_SUCH_ELEMENT) {
                        break;
                    }
                    if (result == DEM_PENDING) {
                        retVal = DCM_E_PENDING;       /* continue with the next DTC later */
                        retDone = TRUE;
                    } else if (result != E_OK) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                        retDone = TRUE;
                    } else if ((Dsp_Ctx.ResPos + 4u) > pMsgContext->resMaxDataLen) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_RESPONSETOOLONG);
                        retDone = TRUE;
                    } else {
                        Dsp_PutU24(&pMsgContext->resData[Dsp_Ctx.ResPos], dtc);
                        pMsgContext->resData[Dsp_Ctx.ResPos + 3u] = status;
                        Dsp_Ctx.ResPos += 4u;
                    }
                }
                if (retDone == FALSE) {
                    pMsgContext->resDataLen = Dsp_Ctx.ResPos;
                    retVal = E_OK;
                }
            }
        }
    }

    return retVal;
}

/** Leaves the record read-out: releases the Dem lock and reports @p nrc. */
static Std_ReturnType Dsp_RecordsFail(Dcm_NegativeResponseCodeType* ErrorCode, Dcm_NegativeResponseCodeType nrc)
{
    if (Dsp_Ctx.RecordLock) {
        Dsp_Ctx.RecordLock = FALSE;
        (void)Dem_EnableDTCRecordUpdate(Dcm_Int_Config->DemClientId);
    }
    return Dsp_Reject(ErrorCode, nrc);
}

static Dcm_NegativeResponseCodeType Dsp_DemSelectionNrc(Std_ReturnType result)
{
    Dcm_NegativeResponseCodeType retVal;

    if ((result == DEM_WRONG_DTC) || (result == DEM_WRONG_DTCORIGIN) || (result == DEM_NO_SUCH_ELEMENT)) {
        retVal = DCM_E_REQUESTOUTOFRANGE;
    } else {
        retVal = DCM_E_CONDITIONSNOTCORRECT;
    }

    return retVal;
}

/** Sub-functions 0x04 and 0x06: freeze frames / extended data of one DTC. */
static Std_ReturnType Dsp_ReadDtcRecords(Dcm_MsgContextType* pMsgContext, Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8          client      = Dcm_Int_Config->DemClientId;
    uint8          subFunction = pMsgContext->reqData[0];
    boolean        snapshot    = (boolean)(subFunction == DSP_RDTC_SNAPSHOT_BY_DTC);

    if (pMsgContext->reqDataLen != 5u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        uint8 recordNumber;

        recordNumber = pMsgContext->reqData[4];
        if ((!snapshot) && ((recordNumber == 0x00u) || ((recordNumber >= 0xF0u) && (recordNumber <= 0xFDu)))) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
        } else {
            Std_ReturnType result;

            if (Dsp_Ctx.Stage == 0u) {
                uint32 dtc    = Dsp_GetU24(&pMsgContext->reqData[1]);
                uint32 size   = 0u;
                uint8  status = 0u;

                if (!Dsp_Ctx.RecordLock) {
                    (void)Dem_SelectDTC(client, dtc, DEM_DTC_FORMAT_UDS, DEM_DTC_ORIGIN_PRIMARY_MEMORY);
                    result = Dem_DisableDTCRecordUpdate(client);
                    if (result == DEM_PENDING) {
                        retVal = DCM_E_PENDING;
                        retDone = TRUE;
                    } else if (result != E_OK) {
                        retVal = Dsp_Reject(ErrorCode, Dsp_DemSelectionNrc(result));
                        retDone = TRUE;
                    } else {
                        Dsp_Ctx.RecordLock = TRUE;
                    }
                }
                if (retDone == FALSE) {
                    result = Dem_GetStatusOfDTC(client, &status);
                    if (result == DEM_PENDING) {
                        retVal = DCM_E_PENDING;
                        retDone = TRUE;
                    } else if (result != E_OK) {
                        retVal = Dsp_RecordsFail(ErrorCode, Dsp_DemSelectionNrc(result));
                        retDone = TRUE;
                    } else {
                        result = snapshot ? Dem_SelectFreezeFrameData(client, recordNumber)
                                          : Dem_SelectExtendedDataRecord(client, recordNumber);
                        if (result == E_OK) {
                            result = snapshot ? Dem_GetSizeOfFreezeFrameSelection(client, &size)
                                              : Dem_GetSizeOfExtendedDataRecordSelection(client, &size);
                        }
                        if (result == DEM_PENDING) {
                            retVal = DCM_E_PENDING;
                            retDone = TRUE;
                        } else if (result != E_OK) {
                            retVal = Dsp_RecordsFail(ErrorCode, Dsp_DemSelectionNrc(result));
                            retDone = TRUE;
                        } else if ((size + 5u) > pMsgContext->resMaxDataLen) {
                            retVal = Dsp_RecordsFail(ErrorCode, DCM_E_RESPONSETOOLONG);
                            retDone = TRUE;
                        } else {
                            pMsgContext->resData[0] = subFunction;
                            Dsp_PutU24(&pMsgContext->resData[1], dtc);
                            pMsgContext->resData[4] = status;
                            Dsp_Ctx.ResPos = 5u;
                            Dsp_Ctx.Stage  = 1u;
                        }
                    }
                }
            }
            if (retDone == FALSE) {
                while (retDone == FALSE) {
                    uint32 room    = pMsgContext->resMaxDataLen - Dsp_Ctx.ResPos;
                    uint16 bufSize = (room > 0xFFFFu) ? 0xFFFFu : (uint16)room;

                    result = snapshot ? Dem_GetNextFreezeFrameData(client, &pMsgContext->resData[Dsp_Ctx.ResPos], &bufSize)
                                      : Dem_GetNextExtendedDataRecord(client, &pMsgContext->resData[Dsp_Ctx.ResPos], &bufSize);
                    if (result == DEM_NO_SUCH_ELEMENT) {
                        break;
                    }
                    if (result == DEM_PENDING) {
                        retVal = DCM_E_PENDING;
                        retDone = TRUE;
                    } else if (result == DEM_BUFFER_TOO_SMALL) {
                        retVal = Dsp_RecordsFail(ErrorCode, DCM_E_RESPONSETOOLONG);
                        retDone = TRUE;
                    } else if (result != E_OK) {
                        retVal = Dsp_RecordsFail(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                        retDone = TRUE;
                    } else {
                        Dsp_Ctx.ResPos += bufSize;
                    }
                }
                if (retDone == FALSE) {
                    Dsp_Ctx.RecordLock = FALSE;
                    (void)Dem_EnableDTCRecordUpdate(client);
                    pMsgContext->resDataLen = Dsp_Ctx.ResPos;
                    retVal = E_OK;
                }
            }
        }
    }

    return retVal;
}

Std_ReturnType Dcm_Dsp_ReadDTCInformation(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                          Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;

    if (Dsp_IsConfirmation(OpStatus)) {
        retVal = E_OK;
    } else if (OpStatus == DCM_CANCEL) {
        if (Dsp_Ctx.RecordLock) {
            Dsp_Ctx.RecordLock = FALSE;
            (void)Dem_EnableDTCRecordUpdate(Dcm_Int_Config->DemClientId);
        }
        retVal = E_OK;
    } else {
        if (OpStatus == DCM_INITIAL) {
            Dsp_Ctx.Stage      = 0u;
            Dsp_Ctx.ResPos     = 0u;
            Dsp_Ctx.Empty      = FALSE;
            Dsp_Ctx.RecordLock = FALSE;
        }
        switch (pMsgContext->reqData[0]) {
        case DSP_RDTC_NUMBER_BY_MASK:
        case DSP_RDTC_BY_MASK:
        case DSP_RDTC_SUPPORTED:
            retVal = Dsp_ReadDtcByStatusMask(pMsgContext, ErrorCode);
            break;
        case DSP_RDTC_SNAPSHOT_BY_DTC:
        case DSP_RDTC_EXTDATA_BY_DTC:
            retVal = Dsp_ReadDtcRecords(pMsgContext, ErrorCode);
            break;
        default:
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
            break;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x22 ReadDataByIdentifier / 0x2E WriteDataByIdentifier                     */
/* ------------------------------------------------------------------------- */
static const Dcm_DidCfgType* Dsp_FindDid(uint16 did)
{
    const Dcm_DidCfgType* retVal;
    boolean retDone = FALSE;
    uint16 i;

    for (i = 0u; (retDone == FALSE) && (i < Dcm_Int_Config->NumDids); i++) {
        if (Dcm_Int_Config->Dids[i].Did == did) {
            retVal = &Dcm_Int_Config->Dids[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

Std_ReturnType Dcm_Dsp_ReadDataByIdentifier(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                            Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dcm_ConfigType* cfg = Dcm_Int_Config;

    if (Dsp_IsConfirmation(OpStatus)) {
        retVal = E_OK;
    } else {
        if (OpStatus == DCM_INITIAL) {
            if ((pMsgContext->reqDataLen < 2u) || ((pMsgContext->reqDataLen & 1u) != 0u) ||
                ((cfg->MaxDidToRead != 0u) && ((pMsgContext->reqDataLen / 2u) > cfg->MaxDidToRead))) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                retDone = TRUE;
            } else {
                Dsp_Ctx.ReqPos       = 0u;
                Dsp_Ctx.ResPos       = 0u;
                Dsp_Ctx.Step         = 0u;
                Dsp_Ctx.AnySupported = FALSE;
            }
        }
        if (retDone == FALSE) {
            Std_ReturnType result;

            Dsp_UpdateCallbackOp(OpStatus);

            while ((retDone == FALSE) && (Dsp_Ctx.ReqPos < pMsgContext->reqDataLen)) {
                uint16                id  = Dsp_GetU16(&pMsgContext->reqData[Dsp_Ctx.ReqPos]);
                const Dcm_DidCfgType* did = Dsp_FindDid(id);

                /* DIDs that are unknown or not readable in this session are skipped
                 * as long as at least one DID of the request can be answered.      */
                if ((did == NULL_PTR) || (did->ReadFnc == NULL_PTR) || (!Dcm_Int_SessionAllowed(did->ReadSessionMask))) {
                    Dsp_Ctx.ReqPos += 2u;
                    continue;
                }
                if (OpStatus == DCM_CANCEL) {
                    if (Dsp_Ctx.Step == 3u) {
                        (void)did->ReadFnc(DCM_CANCEL, &pMsgContext->resData[Dsp_Ctx.ResPos + 2u], ErrorCode);
                    }
                    retVal = E_OK;
                    retDone = TRUE;
                } else {
                    if (Dsp_Ctx.Step == 0u) {
                        if (!Dcm_Int_SecurityAllowed(did->ReadSecurityMask)) {
                            retVal = Dsp_Reject(ErrorCode, DCM_E_SECURITYACCESSDENIED);
                            retDone = TRUE;
                        } else {
                            Dsp_Ctx.Step = 1u;
                            Dsp_Ctx.CbOp = DCM_INITIAL;
                        }
                    }
                    if (retDone == FALSE) {
                        if (Dsp_Ctx.Step == 1u) {
                            if (did->ConditionCheckReadFnc != NULL_PTR) {
                                result = Dsp_CallbackResult(did->ConditionCheckReadFnc(Dsp_Ctx.CbOp, ErrorCode), ErrorCode);
                                if (result != E_OK) {
                                    retVal = result;
                                    retDone = TRUE;
                                }
                            }
                            if (retDone == FALSE) {
                                Dsp_Ctx.Step = 2u;
                                Dsp_Ctx.CbOp = DCM_INITIAL;
                            }
                        }
                        if (retDone == FALSE) {
                            if (Dsp_Ctx.Step == 2u) {
                                uint16 length = did->DataLength;

                                if (did->ReadDataLengthFnc != NULL_PTR) {
                                    result = Dsp_CallbackResult(did->ReadDataLengthFnc(Dsp_Ctx.CbOp, &length), ErrorCode);
                                    if (result != E_OK) {
                                        retVal = result;
                                        retDone = TRUE;
                                    } else if (length > did->DataLength) {
                                        (void)Det_ReportRuntimeError(DCM_MODULE_ID, 0u, DCM_SID_MAINFUNCTION,
                                                                     DCM_E_INTERFACE_BUFFER_OVERFLOW);
                                        retVal = Dsp_Reject(ErrorCode, DCM_E_GENERALREJECT);
                                        retDone = TRUE;
                                    } else {
                                        /* nothing to do */
                                    }
                                }
                                if (retDone == FALSE) {
                                    if ((Dsp_Ctx.ResPos + 2u + length) > pMsgContext->resMaxDataLen) {
                                        retVal = Dsp_Reject(ErrorCode, DCM_E_RESPONSETOOLONG);
                                        retDone = TRUE;
                                    } else {
                                        Dsp_Ctx.CurLen = length;
                                        Dsp_Ctx.Step   = 3u;
                                        Dsp_Ctx.CbOp   = DCM_INITIAL;
                                    }
                                }
                            }
                            if (retDone == FALSE) {
                                result = Dsp_CallbackResult(did->ReadFnc(Dsp_Ctx.CbOp, &pMsgContext->resData[Dsp_Ctx.ResPos + 2u],
                                                                         ErrorCode), ErrorCode);
                                if (result != E_OK) {
                                    retVal = result;
                                    retDone = TRUE;
                                } else {
                                    Dsp_PutU16(&pMsgContext->resData[Dsp_Ctx.ResPos], id);
                                    Dsp_Ctx.ResPos      += (uint32)2u + Dsp_Ctx.CurLen;
                                    Dsp_Ctx.ReqPos      += 2u;
                                    Dsp_Ctx.Step         = 0u;
                                    Dsp_Ctx.AnySupported = TRUE;
                                }
                            }
                        }
                    }
                }
            }
            if (retDone == FALSE) {
                if (OpStatus == DCM_CANCEL) {
                    retVal = E_OK;
                } else if (!Dsp_Ctx.AnySupported) {
                    retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
                } else {
                    pMsgContext->resDataLen = Dsp_Ctx.ResPos;
                    retVal = E_OK;
                }
            }
        }
    }

    return retVal;
}

Std_ReturnType Dcm_Dsp_WriteDataByIdentifier(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                             Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dcm_DidCfgType* did;
    uint16         id;
    uint16         length;
    Std_ReturnType result;

    if (Dsp_IsConfirmation(OpStatus)) {
        retVal = E_OK;
    } else if (pMsgContext->reqDataLen < 3u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        id     = Dsp_GetU16(pMsgContext->reqData);
        length = (uint16)(pMsgContext->reqDataLen - 2u);
        did    = Dsp_FindDid(id);

        if (OpStatus == DCM_INITIAL) {
            if ((did == NULL_PTR) || (did->WriteFnc == NULL_PTR) || (!Dcm_Int_SessionAllowed(did->WriteSessionMask))) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
                retDone = TRUE;
            } else if ((length > did->DataLength) || ((did->ReadDataLengthFnc == NULL_PTR) && (length != did->DataLength))) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                retDone = TRUE;
            } else if (!Dcm_Int_SecurityAllowed(did->WriteSecurityMask)) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_SECURITYACCESSDENIED);
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            if ((did == NULL_PTR) || (did->WriteFnc == NULL_PTR)) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
            } else {
                Dsp_UpdateCallbackOp(OpStatus);
                if (OpStatus == DCM_CANCEL) {
                    (void)did->WriteFnc(&pMsgContext->reqData[2], length, DCM_CANCEL, ErrorCode);
                    retVal = E_OK;
                } else {
                    result = Dsp_CallbackResult(did->WriteFnc(&pMsgContext->reqData[2], length, Dsp_Ctx.CbOp, ErrorCode),
                                                ErrorCode);
                    if (result != E_OK) {
                        retVal = result;
                    } else {
                        Dsp_PutU16(pMsgContext->resData, id);
                        pMsgContext->resDataLen = 2u;
                        retVal = E_OK;
                    }
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x27 SecurityAccess                                                        */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_SecurityAccess(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                      Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dcm_ConfigType*      cfg = Dcm_Int_Config;
    const Dcm_SecurityCfgType* security;
    uint8          subFunction = pMsgContext->reqData[0];
    uint8          level       = (uint8)((subFunction + 1u) / 2u);
    boolean        seedRequest = (boolean)((subFunction & 1u) != 0u);

    if (Dsp_IsConfirmation(OpStatus)) {
        retVal = E_OK;
    } else {
        uint8 row;

        for (row = 0u; row < cfg->NumSecurityLevels; row++) {
            if (cfg->SecurityLevels[row].Level == level) {
                break;
            }
        }
        if ((subFunction == 0u) || (row >= cfg->NumSecurityLevels)) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
        } else {
            security = &cfg->SecurityLevels[row];
            Dsp_UpdateCallbackOp(OpStatus);

            if (OpStatus == DCM_CANCEL) {
                if (seedRequest && (security->GetSeedFnc != NULL_PTR)) {
                    (void)security->GetSeedFnc(NULL_PTR, DCM_CANCEL, &pMsgContext->resData[1], ErrorCode);
                } else if ((!seedRequest) && (security->CompareKeyFnc != NULL_PTR)) {
                    (void)security->CompareKeyFnc(&pMsgContext->reqData[1], DCM_CANCEL, ErrorCode);
                } else {
                    /* nothing to cancel */
                }
                Dsp_SeedRow = DSP_ROW_NONE;
                retVal = E_OK;
            } else {
                if (OpStatus == DCM_INITIAL) {
                    if (!Dcm_Int_SessionAllowed(security->SessionMask)) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTEDINACTIVESESSION);
                        retDone = TRUE;
                    } else {
                        if (seedRequest) {
                            if (pMsgContext->reqDataLen != ((Dcm_MsgLenType)1u + security->AdrSize)) {
                                retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                                retDone = TRUE;
                            } else if (Dsp_DelayTimer[row] > 0u) {
                                retVal = Dsp_Reject(ErrorCode, DCM_E_REQUIREDTIMEDELAYNOTEXPIRED);
                                retDone = TRUE;
                            } else {
                                /* nothing to do */
                            }
                        } else if (Dsp_SeedRow != row) {
                            retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTSEQUENCEERROR);
                            retDone = TRUE;
                        } else if (pMsgContext->reqDataLen != ((Dcm_MsgLenType)1u + security->KeySize)) {
                            Dsp_SeedRow = DSP_ROW_NONE;
                            retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                            retDone = TRUE;
                        } else {
                            /* nothing to do */
                        }
                        if (retDone == FALSE) {
                            if (((Dcm_MsgLenType)1u + security->SeedSize) > pMsgContext->resMaxDataLen) {
                                retVal = Dsp_Reject(ErrorCode, DCM_E_RESPONSETOOLONG);
                                retDone = TRUE;
                            }
                        }
                    }
                }
                if (retDone == FALSE) {
                    Std_ReturnType result;

                    if (seedRequest) {
                        if (Dcm_Int_GetSecurityLevel() == security->Level) {
                            /* Already unlocked: the seed is all zero and no key is expected. */
                            (void)memset(&pMsgContext->resData[1], 0, security->SeedSize);
                            Dsp_SeedRow = DSP_ROW_NONE;
                        } else if (security->GetSeedFnc == NULL_PTR) {
                            retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                            retDone = TRUE;
                        } else {
                            result = Dsp_CallbackResult(
                                security->GetSeedFnc((security->AdrSize > 0u) ? &pMsgContext->reqData[1] : NULL_PTR,
                                                     Dsp_Ctx.CbOp, &pMsgContext->resData[1], ErrorCode), ErrorCode);
                            if (result != E_OK) {
                                retVal = result;
                                retDone = TRUE;
                            } else {
                                Dsp_SeedRow = row;
                            }
                        }
                        if (retDone == FALSE) {
                            pMsgContext->resData[0] = subFunction;
                            pMsgContext->resDataLen = (Dcm_MsgLenType)1u + security->SeedSize;
                            retVal = E_OK;
                        }
                    } else {
                        /* sendKey */
                        if (security->CompareKeyFnc == NULL_PTR) {
                            Dsp_SeedRow = DSP_ROW_NONE;
                            retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
                        } else {
                            result = security->CompareKeyFnc(&pMsgContext->reqData[1], Dsp_Ctx.CbOp, ErrorCode);
                            if ((result == DCM_E_PENDING) || (result == DCM_E_FORCE_RCRRP)) {
                                Dsp_Ctx.CbOp = DCM_PENDING;
                                retVal = result;
                            } else {
                                Dsp_SeedRow = DSP_ROW_NONE;         /* every key needs a fresh seed */
                                if (result == E_OK) {
                                    Dsp_AttemptCounter[row] = 0u;
                                    Dcm_Int_SetSecurityLevel(security->Level);
                                    pMsgContext->resData[0] = subFunction;
                                    pMsgContext->resDataLen = 1u;
                                    retVal = E_OK;
                                } else if (result == DCM_E_COMPARE_KEY_FAILED) {
                                    if (Dsp_AttemptCounter[row] < 0xFFu) {
                                        Dsp_AttemptCounter[row]++;
                                    }
                                    if ((security->NumAttDelay > 0u) && (Dsp_AttemptCounter[row] >= security->NumAttDelay)) {
                                        Dsp_AttemptCounter[row] = 0u;
                                        Dsp_DelayTimer[row]     = security->DelayTimeTicks;
                                        retVal = Dsp_Reject(ErrorCode, DCM_E_EXCEEDNUMBEROFATTEMPTS);
                                    } else {
                                        retVal = Dsp_Reject(ErrorCode, DCM_E_INVALIDKEY);
                                    }
                                } else {
                                    if (*ErrorCode == DCM_POS_RESP) {
                                        *ErrorCode = DCM_E_CONDITIONSNOTCORRECT;
                                    }
                                    retVal = E_NOT_OK;
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x28 CommunicationControl                                                  */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_CommunicationControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                            Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    const Dcm_ConfigType* cfg = Dcm_Int_Config;
    uint8 controlType;
    uint8 communicationType;
    uint8 subnet;

    if (OpStatus == DCM_POS_RESPONSE_SENT) {
        /* Applied after the response, otherwise the response itself could be blocked. */
        if ((Dsp_PendingComSubnet == 0x0u) && (cfg->NumComCtrlAllChannels > 0u)) {
            uint8 i;

            for (i = 0u; i < cfg->NumComCtrlAllChannels; i++) {
                Dsp_ApplyCommunicationMode(cfg->ComCtrlAllChannels[i], Dsp_PendingComMode);
            }
        } else {
            Dsp_ApplyCommunicationMode(Dcm_Int_GetRequestChannel(), Dsp_PendingComMode);
        }
        Dsp_ComCtrlActive = TRUE;
        retVal = E_OK;
    } else if (OpStatus != DCM_INITIAL) {
        retVal = E_OK;
    } else {
        controlType = pMsgContext->reqData[0];
        if (controlType > 0x03u) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
        } else if (pMsgContext->reqDataLen != 2u) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
        } else {
            communicationType = (uint8)(pMsgContext->reqData[1] & 0x03u);
            subnet            = (uint8)(pMsgContext->reqData[1] >> 4);
            /* Bits 2..3 are reserved; subnet 0 = all networks, 0xF = the receiving one. */
            if ((communicationType == 0u) || ((pMsgContext->reqData[1] & 0x0Cu) != 0u) ||
                ((subnet != 0x0u) && (subnet != 0xFu))) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
            } else {
                /* The Dcm_CommunicationModeType values are ordered by type (normal, NM,
                 * both) and within a type by control type.                              */
                Dsp_PendingComMode      = (uint8)(controlType + (4u * (communicationType - 1u)));
                Dsp_PendingComSubnet    = subnet;
                pMsgContext->resData[0] = controlType;
                pMsgContext->resDataLen = 1u;
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x31 RoutineControl                                                        */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_RoutineControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                      Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dcm_ConfigType*     cfg     = Dcm_Int_Config;
    const Dcm_RoutineCfgType* routine = NULL_PTR;
    Dcm_RoutineFncType        function;
    uint8          subFunction;
    uint16         routineId;
    uint16         length;
    uint16         i;
    Std_ReturnType result;

    if (Dsp_IsConfirmation(OpStatus)) {
        retVal = E_OK;
    } else if (pMsgContext->reqDataLen < 3u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        subFunction = pMsgContext->reqData[0];
        routineId   = Dsp_GetU16(&pMsgContext->reqData[1]);
        if ((subFunction < DSP_ROUTINE_START) || (subFunction > DSP_ROUTINE_REQUEST_RESULTS)) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
        } else {
            for (i = 0u; i < cfg->NumRoutines; i++) {
                if (cfg->Routines[i].RoutineId == routineId) {
                    routine = &cfg->Routines[i];
                    break;
                }
            }
            if ((routine == NULL_PTR) || (!Dcm_Int_SessionAllowed(routine->SessionMask))) {
                retVal = Dsp_Reject(ErrorCode, DCM_E_REQUESTOUTOFRANGE);
            } else {
                if (subFunction == DSP_ROUTINE_START) {
                    function = routine->StartFnc;
                } else if (subFunction == DSP_ROUTINE_STOP) {
                    function = routine->StopFnc;
                } else {
                    function = routine->RequestResultsFnc;
                }

                if (OpStatus == DCM_INITIAL) {
                    Dcm_MsgLenType optionLength = pMsgContext->reqDataLen - 3u;

                    if (!Dcm_Int_SecurityAllowed(routine->SecurityMask)) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_SECURITYACCESSDENIED);
                        retDone = TRUE;
                    } else if (function == NULL_PTR) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
                        retDone = TRUE;
                    } else if ((optionLength + 3u) > pMsgContext->resMaxDataLen) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                        retDone = TRUE;
                    } else {
                        /* The option record is handed over in the response buffer, where the
                         * routine replaces it by its status record.                         */
                        (void)memcpy(&pMsgContext->resData[3], &pMsgContext->reqData[3], optionLength);
                        Dsp_Ctx.CurLen = (uint16)optionLength;
                    }
                }
                if (retDone == FALSE) {
                    if (function == NULL_PTR) {
                        retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
                    } else {
                        Dsp_UpdateCallbackOp(OpStatus);
                        length = Dsp_Ctx.CurLen;
                        if (OpStatus == DCM_CANCEL) {
                            (void)function(DCM_CANCEL, &pMsgContext->resData[3], &length, ErrorCode);
                            retVal = E_OK;
                        } else {
                            result = Dsp_CallbackResult(function(Dsp_Ctx.CbOp, &pMsgContext->resData[3], &length, ErrorCode), ErrorCode);
                            if (result != E_OK) {
                                retVal = result;
                            } else if (((Dcm_MsgLenType)length + 3u) > pMsgContext->resMaxDataLen) {
                                (void)Det_ReportRuntimeError(DCM_MODULE_ID, 0u, DCM_SID_MAINFUNCTION, DCM_E_INTERFACE_BUFFER_OVERFLOW);
                                retVal = Dsp_Reject(ErrorCode, DCM_E_GENERALREJECT);
                            } else {
                                pMsgContext->resData[0] = subFunction;
                                Dsp_PutU16(&pMsgContext->resData[1], routineId);
                                pMsgContext->resDataLen = (Dcm_MsgLenType)3u + length;
                                retVal = E_OK;
                            }
                        }
                    }
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x3E TesterPresent                                                         */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_TesterPresent(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                     Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;

    if (OpStatus != DCM_INITIAL) {
        retVal = E_OK;
    } else if (pMsgContext->reqData[0] != 0x00u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
    } else if (pMsgContext->reqDataLen != 1u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        pMsgContext->resData[0] = 0x00u;
        pMsgContext->resDataLen = 1u;
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* 0x85 ControlDTCSetting                                                     */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_ControlDTCSetting(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                         Dcm_NegativeResponseCodeType* ErrorCode)
{
    Std_ReturnType retVal;
    const Dcm_ConfigType* cfg = Dcm_Int_Config;
    uint8          subFunction = pMsgContext->reqData[0];
    Std_ReturnType result;

    if (Dsp_IsConfirmation(OpStatus) || (OpStatus == DCM_CANCEL)) {
        retVal = E_OK;
    } else if ((subFunction != DSP_DTC_SETTING_ON) && (subFunction != DSP_DTC_SETTING_OFF)) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_SUBFUNCTIONNOTSUPPORTED);
    } else if (pMsgContext->reqDataLen != 1u) {
        retVal = Dsp_Reject(ErrorCode, DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
    } else {
        result = (subFunction == DSP_DTC_SETTING_ON) ? Dem_EnableDTCSetting(cfg->DemClientId)
                                                     : Dem_DisableDTCSetting(cfg->DemClientId);
        if (result == DEM_PENDING) {
            retVal = DCM_E_PENDING;
        } else if (result != E_OK) {
            retVal = Dsp_Reject(ErrorCode, DCM_E_CONDITIONSNOTCORRECT);
        } else {
            Dsp_DtcSettingDisabled = (boolean)(subFunction == DSP_DTC_SETTING_OFF);
            if (cfg->ControlDtcSettingFnc != NULL_PTR) {
                cfg->ControlDtcSettingFnc((boolean)(subFunction == DSP_DTC_SETTING_ON));
            }
            pMsgContext->resData[0] = subFunction;
            pMsgContext->resDataLen = 1u;
            retVal = E_OK;
        }
    }

    return retVal;
}
