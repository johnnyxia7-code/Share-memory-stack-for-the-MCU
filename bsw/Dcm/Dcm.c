/**
 * @file    Dcm.c
 * @brief   Diagnostic Communication Manager - DSL (session layer) and DSD
 *          (service dispatcher).
 *
 * Request life cycle
 *
 *   IDLE --StartOfReception--> RX --TpRxIndication--> RECEIVED
 *        --Dcm_MainFunction: DSD checks, handler--> PROCESSING (handler pending)
 *        --> RESPONSE_READY --PduR_DcmTransmit--> TX --TpTxConfirmation--> TX_DONE
 *        --Dcm_MainFunction: confirmations, post actions--> IDLE
 *
 * The transport protocol callbacks only move data and state; everything that
 * calls application code runs in Dcm_MainFunction().
 */
#include <string.h>

#include "Dcm.h"
#include "Dcm_Int.h"
#include "Dcm_Cfg.h"
#include "SchM_Dcm.h"
#include "PduR_Dcm.h"
#include "ComM_Dcm.h"
#include "Det.h"

/* A security mask has one bit for "locked" and one bit per security level. */
#if (DCM_MAX_NUMBER_OF_SECURITY_LEVELS > 31u)
#error "DCM_MAX_NUMBER_OF_SECURITY_LEVELS must not exceed 31"
#endif

#if (DCM_DEV_ERROR_DETECT == STD_ON)
#define DCM_DET(api, err)   (void)Det_ReportError(DCM_MODULE_ID, 0u, (api), (err))
#else
#define DCM_DET(api, err)   do { } while (0)
#endif

#define DCM_CONN_NONE               0xFFu
#define DCM_SID_TESTER_PRESENT      0x3Eu
#define DCM_SUPPRESS_POS_RSP_BIT    0x80u
#define DCM_NEGATIVE_RESPONSE_SID   0x7Fu
#define DCM_RCRRP_LENGTH            3u
#define DCM_KEEP_ALIVE_LENGTH       2u

typedef enum {
    DCM_MSG_IDLE = 0,
    DCM_MSG_RX,                 /* request reception in progress           */
    DCM_MSG_RECEIVED,           /* complete request waits for the DSD      */
    DCM_MSG_PROCESSING,         /* service handler is pending              */
    DCM_MSG_RESPONSE_READY,     /* final response waits for transmission   */
    DCM_MSG_TX,                 /* final response is being transmitted     */
    DCM_MSG_TX_DONE             /* transmission finished or not required   */
} Dcm_MsgStateType;

typedef enum {
    DCM_COM_NO_COM = 0,
    DCM_COM_SILENT,
    DCM_COM_FULL
} Dcm_ComModeType;

typedef struct {
    Dcm_MsgStateType          State;
    uint8                     ConnIdx;
    boolean                   Functional;
    PduIdType                 RxPduId;
    PduLengthType             RxLength;
    PduLengthType             RxPos;
    PduLengthType             TxLength;
    PduLengthType             TxPos;
    uint8                     Sid;
    const Dcm_ServiceCfgType* Service;
    Dcm_MsgContextType        Context;
    Dcm_ExtendedOpStatusType  NextOpStatus;
    boolean                   HandlerCalled;      /* the handler has seen DCM_INITIAL          */
    boolean                   Dispatched;         /* the request reached the DSD               */
    boolean                   Negative;           /* the final response is negative            */
    boolean                   TxOk;
    boolean                   WaitForceRcrrp;     /* handler waits for the 0x78 confirmation   */
    boolean                   RcrrpSent;
    boolean                   RcrrpTxActive;
    uint8                     RcrrpCount;
    uint16                    P2Timer;
    PduLengthType             RcrrpPos;
    uint8                     RcrrpBuffer[DCM_RCRRP_LENGTH];
} Dcm_MsgType_Int;

typedef struct {
    boolean       Active;
    PduIdType     RxPduId;
    PduLengthType Pos;
    uint8         Data[DCM_KEEP_ALIVE_LENGTH];
} Dcm_KeepAliveType;

/* ------------------------------------------------------------------------- */
/* Data                                                                       */
/* ------------------------------------------------------------------------- */
const Dcm_ConfigType* Dcm_Int_Config;

static boolean           Dcm_Initialized = FALSE;
static uint8             Dcm_RxBuffer[DCM_RX_BUFFER_SIZE];
static uint8             Dcm_TxBuffer[DCM_TX_BUFFER_SIZE];
static Dcm_MsgType_Int   Dcm_Msg;
static Dcm_KeepAliveType Dcm_KeepAlive;

static uint8             Dcm_SessionRow;
static uint8             Dcm_SessionConn;           /* connection that owns the non-default session */
static Dcm_SecLevelType  Dcm_SecurityLevel;
static uint16            Dcm_S3Timer;               /* 0 = stopped */
static boolean           Dcm_ActiveDiagnosticAllowed;
static Dcm_ComModeType   Dcm_ComMode[DCM_MAX_NUMBER_OF_CONNECTIONS];
static boolean           Dcm_DiagActive[DCM_MAX_NUMBER_OF_CONNECTIONS];

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static boolean Dcm_FindRxPdu(PduIdType id, uint8* connIdx, boolean* functional)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Dcm_Int_Config->NumConnections); i++) {
        if (Dcm_Int_Config->Connections[i].RxPduIdPhysical == id) {
            *connIdx    = i;
            *functional = FALSE;
            retVal = TRUE;
            retDone = TRUE;
        } else if ((Dcm_Int_Config->Connections[i].RxPduIdFunctional == id) && (id != PDU_ID_INVALID)) {
            *connIdx    = i;
            *functional = TRUE;
            retVal = TRUE;
            retDone = TRUE;
        } else {
            /* nothing to do */
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

static boolean Dcm_IsActiveTxPdu(PduIdType id)
{
    return (boolean)((Dcm_Msg.State != DCM_MSG_IDLE) &&
                     (Dcm_Int_Config->Connections[Dcm_Msg.ConnIdx].TxConfirmationPduId == id));
}

/** Tells the ComM whether diagnostics need the channel of the connection. */
static void Dcm_SetDiagActive(uint8 connIdx, boolean active)
{
    NetworkHandleType channel = Dcm_Int_Config->Connections[connIdx].ComMChannel;

    if (active) {
        if ((!Dcm_DiagActive[connIdx]) && Dcm_ActiveDiagnosticAllowed) {
            Dcm_DiagActive[connIdx] = TRUE;
            ComM_DCM_ActiveDiagnostic(channel);
        }
    } else if (Dcm_DiagActive[connIdx]) {
        Dcm_DiagActive[connIdx] = FALSE;
        ComM_DCM_InactiveDiagnostic(channel);
    } else {
        /* already inactive */
    }
}

static void Dcm_StartS3(void)
{
    if (Dcm_SessionRow != 0u) {
        Dcm_S3Timer = (Dcm_Int_Config->S3ServerTicks > 0u) ? Dcm_Int_Config->S3ServerTicks : 1u;
    }
}

/** Ends the processing of the current request without any further callout. */
static void Dcm_CloseRequest(void)
{
    uint8 connIdx = Dcm_Msg.ConnIdx;

    SchM_Enter_Dcm_DCM_EXCLUSIVE_AREA_0();
    Dcm_Msg.State         = DCM_MSG_IDLE;
    Dcm_Msg.RcrrpTxActive = FALSE;
    SchM_Exit_Dcm_DCM_EXCLUSIVE_AREA_0();

    Dcm_StartS3();
    if ((Dcm_SessionRow == 0u) || (Dcm_SessionConn != connIdx)) {
        Dcm_SetDiagActive(connIdx, FALSE);
    }
}

static uint16 Dcm_P2StarTicks(void)
{
    uint16 ticks = Dcm_Int_Config->Sessions[Dcm_SessionRow].P2StarServerMaxTicks;

    return (ticks > 0u) ? ticks : 1u;
}

/* ------------------------------------------------------------------------- */
/* Interface for the service processing                                       */
/* ------------------------------------------------------------------------- */
uint8 Dcm_Int_GetSessionRow(void)
{
    return Dcm_SessionRow;
}

Dcm_SecLevelType Dcm_Int_GetSecurityLevel(void)
{
    return Dcm_SecurityLevel;
}

boolean Dcm_Int_SessionAllowed(uint32 SessionMask)
{
    return (boolean)((SessionMask & DCM_SESSION_BIT(Dcm_SessionRow)) != 0u);
}

boolean Dcm_Int_SecurityAllowed(uint32 SecurityMask)
{
    boolean retVal;
    boolean retDone = FALSE;

    if (Dcm_SecurityLevel == DCM_SEC_LEV_LOCKED) {
        retVal = (boolean)((SecurityMask & DCM_SECURITY_BIT_LOCKED) != 0u);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < Dcm_Int_Config->NumSecurityLevels); i++) {
            if (Dcm_Int_Config->SecurityLevels[i].Level == Dcm_SecurityLevel) {
                retVal = (boolean)((SecurityMask & DCM_SECURITY_BIT(i)) != 0u);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = FALSE;
        }
    }

    return retVal;
}

NetworkHandleType Dcm_Int_GetRequestChannel(void)
{
    return Dcm_Int_Config->Connections[Dcm_Msg.ConnIdx].ComMChannel;
}

void Dcm_Int_SetSecurityLevel(Dcm_SecLevelType Level)
{
    Dcm_SecLevelType oldLevel = Dcm_SecurityLevel;

    Dcm_SecurityLevel = Level;
    if ((oldLevel != Level) && (Dcm_Int_Config->SecurityLevelChangeFnc != NULL_PTR)) {
        Dcm_Int_Config->SecurityLevelChangeFnc(oldLevel, Level);
    }
}

void Dcm_Int_SetSession(uint8 Row)
{
    uint8 oldRow = Dcm_SessionRow;

    /* Security is locked on every transition except default -> default. */
    if ((oldRow != 0u) || (Row != 0u)) {
        Dcm_Int_SetSecurityLevel(DCM_SEC_LEV_LOCKED);
    }
    Dcm_SessionRow = Row;
    Dcm_Dsp_OnSessionChange((boolean)(Row == 0u));

    if (Row == 0u) {
        Dcm_S3Timer = 0u;
        if (Dcm_SessionConn != DCM_CONN_NONE) {
            if (!((Dcm_Msg.State != DCM_MSG_IDLE) && (Dcm_Msg.ConnIdx == Dcm_SessionConn))) {
                Dcm_SetDiagActive(Dcm_SessionConn, FALSE);
            }
            Dcm_SessionConn = DCM_CONN_NONE;
        }
    } else {
        if (Dcm_Msg.State != DCM_MSG_IDLE) {
            Dcm_SessionConn = Dcm_Msg.ConnIdx;
        }
        if (Dcm_SessionConn != DCM_CONN_NONE) {
            Dcm_SetDiagActive(Dcm_SessionConn, TRUE);
        }
    }
    if (Dcm_Int_Config->SessionChangeFnc != NULL_PTR) {
        Dcm_Int_Config->SessionChangeFnc(Dcm_Int_Config->Sessions[oldRow].Level,
                                         Dcm_Int_Config->Sessions[Row].Level);
    }
}

/* ------------------------------------------------------------------------- */
/* Response handling                                                          */
/* ------------------------------------------------------------------------- */
/** Requests transmission of NRC 0x78 from its own buffer. */
static boolean Dcm_SendRcrrp(void)
{
    boolean retVal;
    const Dcm_ConnectionCfgType* conn = &Dcm_Int_Config->Connections[Dcm_Msg.ConnIdx];
    PduInfoType info;

    if ((Dcm_ComMode[Dcm_Msg.ConnIdx] != DCM_COM_FULL) || Dcm_Msg.RcrrpTxActive) {
        retVal = FALSE;
    } else {
        Dcm_Msg.RcrrpBuffer[0] = DCM_NEGATIVE_RESPONSE_SID;
        Dcm_Msg.RcrrpBuffer[1] = Dcm_Msg.Sid;
        Dcm_Msg.RcrrpBuffer[2] = DCM_E_REQUESTCORRECTLYRECEIVEDRESPONSEPENDING;
        Dcm_Msg.RcrrpPos       = 0u;
        Dcm_Msg.RcrrpTxActive  = TRUE;
        Dcm_Msg.RcrrpSent      = TRUE;
        /* Once "response pending" was sent the final response is always sent. */
        Dcm_Msg.Context.msgAddInfo.suppressPosResponse = 0u;

        info.SduDataPtr  = Dcm_Msg.RcrrpBuffer;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = DCM_RCRRP_LENGTH;
        if (PduR_DcmTransmit(conn->TxPduId, &info) != E_OK) {
            Dcm_Msg.RcrrpTxActive = FALSE;
            retVal = FALSE;
        } else {
            retVal = TRUE;
        }
    }

    return retVal;
}

static boolean Dcm_NrcSuppressedOnFunctional(Dcm_NegativeResponseCodeType nrc)
{
    return (boolean)((nrc == DCM_E_SERVICENOTSUPPORTED) || (nrc == DCM_E_SUBFUNCTIONNOTSUPPORTED) ||
                     (nrc == DCM_E_REQUESTOUTOFRANGE) || (nrc == DCM_E_SUBFUNCTIONNOTSUPPORTEDINACTIVESESSION) ||
                     (nrc == DCM_E_SERVICENOTSUPPORTEDINACTIVESESSION));
}

static void Dcm_SetNegativeResponse(Dcm_NegativeResponseCodeType nrc)
{
    Dcm_Msg.Negative = TRUE;
    if (Dcm_Msg.Functional && Dcm_NrcSuppressedOnFunctional(nrc) && (!Dcm_Msg.RcrrpSent)) {
        Dcm_Msg.TxOk  = TRUE;
        Dcm_Msg.State = DCM_MSG_TX_DONE;
    } else {
        Dcm_TxBuffer[0]  = DCM_NEGATIVE_RESPONSE_SID;
        Dcm_TxBuffer[1]  = Dcm_Msg.Sid;
        Dcm_TxBuffer[2]  = nrc;
        Dcm_Msg.TxLength = 3u;
        Dcm_Msg.State    = DCM_MSG_RESPONSE_READY;
    }
}

static void Dcm_SetPositiveResponse(void)
{
    if (Dcm_Msg.Context.resDataLen > Dcm_Msg.Context.resMaxDataLen) {
        (void)Det_ReportRuntimeError(DCM_MODULE_ID, 0u, DCM_SID_MAINFUNCTION, DCM_E_INTERFACE_BUFFER_OVERFLOW);
        Dcm_SetNegativeResponse(DCM_E_RESPONSETOOLONG);
    } else {
        Dcm_Msg.Negative = FALSE;
        if ((Dcm_Msg.Context.msgAddInfo.suppressPosResponse != 0u) && (!Dcm_Msg.RcrrpSent)) {
            Dcm_Msg.TxOk  = TRUE;
            Dcm_Msg.State = DCM_MSG_TX_DONE;
        } else {
            Dcm_TxBuffer[0]  = (uint8)(Dcm_Msg.Sid + 0x40u);
            Dcm_Msg.TxLength = (PduLengthType)(1u + Dcm_Msg.Context.resDataLen);
            Dcm_Msg.State    = DCM_MSG_RESPONSE_READY;
        }
    }
}

static void Dcm_TryTransmit(void)
{
    const Dcm_ConnectionCfgType* conn = &Dcm_Int_Config->Connections[Dcm_Msg.ConnIdx];
    PduInfoType info;

    /* Wait for a running 0x78 and for full communication (bounded by P2). */
    if (Dcm_Msg.RcrrpTxActive || (Dcm_ComMode[Dcm_Msg.ConnIdx] != DCM_COM_FULL)) {
        /* nothing to do */
    } else {
        Dcm_Msg.TxPos = 0u;
        Dcm_Msg.TxOk  = FALSE;
        Dcm_Msg.State = DCM_MSG_TX;

        info.SduDataPtr  = Dcm_TxBuffer;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = Dcm_Msg.TxLength;
        if (PduR_DcmTransmit(conn->TxPduId, &info) != E_OK) {
            Dcm_Msg.TxOk  = FALSE;
            Dcm_Msg.State = DCM_MSG_TX_DONE;
        }
    }
}

/** Confirmations and post-response actions, then back to idle. */
static void Dcm_FinishRequest(void)
{
    const Dcm_ConnectionCfgType* conn = &Dcm_Int_Config->Connections[Dcm_Msg.ConnIdx];
    Dcm_ExtendedOpStatusType     opStatus;
    Dcm_ConfirmationStatusType   confirmation;
    Dcm_NegativeResponseCodeType unused = DCM_POS_RESP;

    if (Dcm_Msg.Negative) {
        opStatus     = (Dcm_ExtendedOpStatusType)(Dcm_Msg.TxOk ? DCM_NEG_RESPONSE_SENT : DCM_NEG_RESPONSE_FAILED);
        confirmation = (Dcm_ConfirmationStatusType)(Dcm_Msg.TxOk ? DCM_RES_NEG_OK : DCM_RES_NEG_NOT_OK);
    } else {
        opStatus     = (Dcm_ExtendedOpStatusType)(Dcm_Msg.TxOk ? DCM_POS_RESPONSE_SENT : DCM_POS_RESPONSE_FAILED);
        confirmation = (Dcm_ConfirmationStatusType)(Dcm_Msg.TxOk ? DCM_RES_POS_OK : DCM_RES_POS_NOT_OK);
    }
    if ((Dcm_Msg.Service != NULL_PTR) && Dcm_Msg.HandlerCalled) {
        (void)Dcm_Msg.Service->Handler(opStatus, &Dcm_Msg.Context, &unused);
    }
    if (Dcm_Msg.Dispatched && (Dcm_Int_Config->ConfirmationFnc != NULL_PTR)) {
        (void)Dcm_Int_Config->ConfirmationFnc(Dcm_Msg.Sid, (uint8)Dcm_Msg.Context.msgAddInfo.reqType,
                                              Dcm_Msg.ConnIdx, confirmation, DCM_UDS_ON_CAN,
                                              conn->TesterSourceAddress);
    }
    Dcm_CloseRequest();
}

/* ------------------------------------------------------------------------- */
/* DSD                                                                        */
/* ------------------------------------------------------------------------- */
static void Dcm_CallHandler(Dcm_ExtendedOpStatusType opStatus)
{
    Dcm_NegativeResponseCodeType nrc = DCM_POS_RESP;
    Std_ReturnType result;

    Dcm_Msg.HandlerCalled = TRUE;
    Dcm_Msg.State         = DCM_MSG_PROCESSING;
    result = Dcm_Msg.Service->Handler(opStatus, &Dcm_Msg.Context, &nrc);

    switch (result) {
    case E_OK:
        Dcm_SetPositiveResponse();
        break;
    case DCM_E_PENDING:
        Dcm_Msg.NextOpStatus = DCM_PENDING;
        break;
    case DCM_E_FORCE_RCRRP:
        /* The handler continues after the confirmation of NRC 0x78. */
        Dcm_Msg.NextOpStatus = DCM_FORCE_RCRRP_OK;
        if (Dcm_SendRcrrp()) {
            Dcm_Msg.WaitForceRcrrp = TRUE;
        } else {
            (void)Det_ReportRuntimeError(DCM_MODULE_ID, 0u, DCM_SID_MAINFUNCTION, DCM_E_INTERFACE_RETURN_VALUE);
        }
        if (Dcm_Msg.RcrrpCount < 0xFFu) {
            Dcm_Msg.RcrrpCount++;
        }
        Dcm_Msg.P2Timer = Dcm_P2StarTicks();
        break;
    default:
        Dcm_SetNegativeResponse((nrc != DCM_POS_RESP) ? nrc : DCM_E_CONDITIONSNOTCORRECT);
        break;
    }
}

static const Dcm_ServiceCfgType* Dcm_FindService(uint8 sid)
{
    const Dcm_ServiceCfgType* retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Dcm_Int_Config->NumServices); i++) {
        if (Dcm_Int_Config->Services[i].Sid == sid) {
            retVal = &Dcm_Int_Config->Services[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

/** Verifies a completely received request and hands it to its service handler. */
static void Dcm_Dispatch(void)
{
    boolean retDone = FALSE;
    const Dcm_ConfigType*        cfg  = Dcm_Int_Config;
    const Dcm_ConnectionCfgType* conn = &cfg->Connections[Dcm_Msg.ConnIdx];
    const Dcm_ServiceCfgType*    service;
    Dcm_MsgContextType*          context = &Dcm_Msg.Context;
    uint8 sid = Dcm_RxBuffer[0];

    Dcm_Msg.Sid            = sid;
    Dcm_Msg.Service        = NULL_PTR;
    Dcm_Msg.HandlerCalled  = FALSE;
    Dcm_Msg.Dispatched     = FALSE;
    Dcm_Msg.Negative       = FALSE;
    Dcm_Msg.TxOk           = FALSE;
    Dcm_Msg.WaitForceRcrrp = FALSE;
    Dcm_Msg.RcrrpSent      = FALSE;
    Dcm_Msg.RcrrpCount     = 0u;
    Dcm_Msg.NextOpStatus   = DCM_PENDING;

    context->reqData       = &Dcm_RxBuffer[1];
    context->reqDataLen    = (Dcm_MsgLenType)Dcm_Msg.RxLength - 1u;
    context->resData       = &Dcm_TxBuffer[1];
    context->resDataLen    = 0u;
    context->resMaxDataLen = (Dcm_MsgLenType)DCM_TX_BUFFER_SIZE - 1u;
    context->idContext     = sid;
    context->dcmRxPduId    = Dcm_Msg.RxPduId;
    context->msgAddInfo.reqType             = Dcm_Msg.Functional ? DCM_REQTYPE_FUNCTIONAL : DCM_REQTYPE_PHYSICAL;
    context->msgAddInfo.suppressPosResponse = 0u;

    /* Manufacturer notification */
    if (cfg->IndicationFnc != NULL_PTR) {
        Dcm_NegativeResponseCodeType nrc = DCM_POS_RESP;
        Std_ReturnType result = cfg->IndicationFnc(sid, context->reqData, context->reqDataLen,
                                                   (uint8)context->msgAddInfo.reqType, Dcm_Msg.ConnIdx, &nrc,
                                                   DCM_UDS_ON_CAN, conn->TesterSourceAddress);

        if (result == DCM_E_REQUEST_NOT_ACCEPTED) {
            Dcm_CloseRequest();
            retDone = TRUE;
        } else if (result != E_OK) {
            Dcm_Msg.Dispatched = TRUE;
            Dcm_SetNegativeResponse((nrc != DCM_POS_RESP) ? nrc : DCM_E_CONDITIONSNOTCORRECT);
            retDone = TRUE;
        } else {
            /* nothing to do */
        }
    }
    if (retDone == FALSE) {
        /* Response SIDs are not answered unless configured otherwise. */
        if ((!cfg->RespondAllRequest) && (((sid >= 0x40u) && (sid <= 0x7Fu)) || (sid >= 0xC0u))) {
            Dcm_CloseRequest();
        } else {
            Dcm_Msg.Dispatched = TRUE;

            service = Dcm_FindService(sid);
            if ((service == NULL_PTR) || (service->Handler == NULL_PTR) ||
                ((service->Addressing & (Dcm_Msg.Functional ? DCM_ADDR_FUNCTIONAL : DCM_ADDR_PHYSICAL)) == 0u)) {
                Dcm_SetNegativeResponse(DCM_E_SERVICENOTSUPPORTED);
            } else if (!Dcm_Int_SessionAllowed(service->SessionMask)) {
                Dcm_SetNegativeResponse(DCM_E_SERVICENOTSUPPORTEDINACTIVESESSION);
            } else if (!Dcm_Int_SecurityAllowed(service->SecurityMask)) {
                Dcm_SetNegativeResponse(DCM_E_SECURITYACCESSDENIED);
            } else {
                if (service->SubfuncAvail) {
                    if (context->reqDataLen < 1u) {
                        Dcm_SetNegativeResponse(DCM_E_INCORRECTMESSAGELENGTHORINVALIDFORMAT);
                        retDone = TRUE;
                    } else {
                        uint8 subFunction;

                        subFunction = (uint8)(context->reqData[0] & (uint8)~DCM_SUPPRESS_POS_RSP_BIT);
                        context->msgAddInfo.suppressPosResponse =
                            ((context->reqData[0] & DCM_SUPPRESS_POS_RSP_BIT) != 0u) ? 1u : 0u;
                        context->reqData[0] = subFunction;

                        if (service->SubServices != NULL_PTR) {
                            const Dcm_SubServiceCfgType* sub = NULL_PTR;
                            uint8 i;

                            for (i = 0u; i < service->NumSubServices; i++) {
                                if (service->SubServices[i].SubFunction == subFunction) {
                                    sub = &service->SubServices[i];
                                    break;
                                }
                            }
                            if (sub == NULL_PTR) {
                                Dcm_SetNegativeResponse(DCM_E_SUBFUNCTIONNOTSUPPORTED);
                                retDone = TRUE;
                            } else if (!Dcm_Int_SessionAllowed(sub->SessionMask)) {
                                Dcm_SetNegativeResponse(DCM_E_SUBFUNCTIONNOTSUPPORTEDINACTIVESESSION);
                                retDone = TRUE;
                            } else if (!Dcm_Int_SecurityAllowed(sub->SecurityMask)) {
                                Dcm_SetNegativeResponse(DCM_E_SECURITYACCESSDENIED);
                                retDone = TRUE;
                            } else {
                                /* nothing to do */
                            }
                        }
                    }
                }
                if (retDone == FALSE) {
                    Dcm_Msg.Service = service;
                    Dcm_CallHandler(DCM_INITIAL);
                }
            }
        }
    }
}

/** P2Server / P2*Server expired while no final response has been started. */
static void Dcm_P2Timeout(void)
{
    if (Dcm_Msg.State == DCM_MSG_RESPONSE_READY) {
        /* The response could not be started in time (no full communication,
         * or the transport never confirmed NRC 0x78): give up.              */
        Dcm_Msg.RcrrpTxActive = FALSE;
        Dcm_Msg.TxOk          = FALSE;
        Dcm_Msg.State         = DCM_MSG_TX_DONE;
    } else if ((Dcm_Int_Config->MaxNumRespPend != DCM_MAX_RESP_PEND_UNLIMITED) &&
        (Dcm_Msg.RcrrpCount >= Dcm_Int_Config->MaxNumRespPend)) {
        Dcm_NegativeResponseCodeType unused = DCM_POS_RESP;

        /* The application does not come to an end: cancel and reject. */
        (void)Dcm_Msg.Service->Handler(DCM_CANCEL, &Dcm_Msg.Context, &unused);
        (void)Det_ReportRuntimeError(DCM_MODULE_ID, 0u, DCM_SID_MAINFUNCTION, DCM_E_INTERFACE_TIMEOUT);
        Dcm_Msg.WaitForceRcrrp = FALSE;
        Dcm_SetNegativeResponse(DCM_E_GENERALREJECT);
        Dcm_Msg.P2Timer = Dcm_P2StarTicks();
    } else {
        if (Dcm_Msg.RcrrpTxActive) {
            /* The transport never confirmed the previous NRC 0x78: do not wait for it any longer. */
            Dcm_Msg.RcrrpTxActive  = FALSE;
            Dcm_Msg.WaitForceRcrrp = FALSE;
        }
        (void)Dcm_SendRcrrp();
        if (Dcm_Msg.RcrrpCount < 0xFFu) {
            Dcm_Msg.RcrrpCount++;
        }
        Dcm_Msg.P2Timer = Dcm_P2StarTicks();
    }
}

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */
void Dcm_Init(const Dcm_ConfigType* ConfigPtr)
{
    uint8 i;

    Dcm_Initialized = FALSE;
    if (ConfigPtr == NULL_PTR) {
        DCM_DET(DCM_SID_INIT, DCM_E_PARAM_POINTER);
    } else if ((ConfigPtr->NumConnections == 0u) || (ConfigPtr->NumConnections > DCM_MAX_NUMBER_OF_CONNECTIONS) ||
        (ConfigPtr->Connections == NULL_PTR) ||
        (ConfigPtr->NumSessions == 0u) || (ConfigPtr->NumSessions > 32u) || (ConfigPtr->Sessions == NULL_PTR) ||
        (ConfigPtr->Sessions[0].Level != DCM_DEFAULT_SESSION) ||
        (ConfigPtr->NumSecurityLevels > DCM_MAX_NUMBER_OF_SECURITY_LEVELS) ||
        ((ConfigPtr->NumSecurityLevels > 0u) && (ConfigPtr->SecurityLevels == NULL_PTR)) ||
        ((ConfigPtr->NumServices > 0u) && (ConfigPtr->Services == NULL_PTR)) ||
        ((ConfigPtr->NumDids > 0u) && (ConfigPtr->Dids == NULL_PTR)) ||
        ((ConfigPtr->NumRoutines > 0u) && (ConfigPtr->Routines == NULL_PTR))) {
        DCM_DET(DCM_SID_INIT, DCM_E_INIT_FAILED);
    } else {
        Dcm_Int_Config = ConfigPtr;

        (void)memset(&Dcm_Msg, 0, sizeof(Dcm_Msg));
        Dcm_Msg.State         = DCM_MSG_IDLE;
        Dcm_KeepAlive.Active  = FALSE;
        Dcm_SessionRow        = 0u;
        Dcm_SessionConn       = DCM_CONN_NONE;
        Dcm_SecurityLevel     = DCM_SEC_LEV_LOCKED;
        Dcm_S3Timer           = 0u;
        Dcm_ActiveDiagnosticAllowed = TRUE;
        for (i = 0u; i < DCM_MAX_NUMBER_OF_CONNECTIONS; i++) {
            Dcm_ComMode[i]    = DCM_COM_NO_COM;
            Dcm_DiagActive[i] = FALSE;
        }
        Dcm_Dsp_Init();
        Dcm_Initialized = TRUE;
    }
}

void Dcm_MainFunction(void)
{
    if (!Dcm_Initialized) {
        /* nothing to do */
    } else {
        Dcm_Dsp_MainFunction();

        if (Dcm_Msg.State == DCM_MSG_RECEIVED) {
            Dcm_Dispatch();
        } else if ((Dcm_Msg.State == DCM_MSG_PROCESSING) && (!Dcm_Msg.WaitForceRcrrp)) {
            Dcm_CallHandler(Dcm_Msg.NextOpStatus);
        } else {
            /* nothing to process */
        }

        if (Dcm_Msg.State == DCM_MSG_RESPONSE_READY) {
            Dcm_TryTransmit();
        }

        /* Response time supervision */
        if ((Dcm_Msg.State == DCM_MSG_PROCESSING) || (Dcm_Msg.State == DCM_MSG_RESPONSE_READY)) {
            if (Dcm_Msg.P2Timer > 0u) {
                Dcm_Msg.P2Timer--;
            }
            if (Dcm_Msg.P2Timer == 0u) {
                Dcm_P2Timeout();
            }
        }

        if (Dcm_Msg.State == DCM_MSG_TX_DONE) {
            Dcm_FinishRequest();
        }

        /* Session timeout: only counts while no request is in progress. */
        if ((Dcm_Msg.State == DCM_MSG_IDLE) && (Dcm_S3Timer > 0u)) {
            Dcm_S3Timer--;
            if (Dcm_S3Timer == 0u) {
                Dcm_Int_SetSession(0u);
            }
        }
    }
}

void Dcm_GetVersionInfo(Std_VersionInfoType* versionInfo)
{
    if (versionInfo == NULL_PTR) {
        DCM_DET(DCM_SID_GETVERSIONINFO, DCM_E_PARAM_POINTER);
    } else {
        versionInfo->vendorID         = DCM_VENDOR_ID;
        versionInfo->moduleID         = DCM_MODULE_ID;
        versionInfo->sw_major_version = DCM_SW_MAJOR_VERSION;
        versionInfo->sw_minor_version = DCM_SW_MINOR_VERSION;
        versionInfo->sw_patch_version = DCM_SW_PATCH_VERSION;
    }
}

Std_ReturnType Dcm_GetSecurityLevel(Dcm_SecLevelType* SecLevel)
{
    Std_ReturnType retVal;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_GETSECURITYLEVEL, DCM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (SecLevel == NULL_PTR) {
        DCM_DET(DCM_SID_GETSECURITYLEVEL, DCM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *SecLevel = Dcm_SecurityLevel;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dcm_GetSesCtrlType(Dcm_SesCtrlType* SesCtrlType)
{
    Std_ReturnType retVal;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_GETSESCTRLTYPE, DCM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (SesCtrlType == NULL_PTR) {
        DCM_DET(DCM_SID_GETSESCTRLTYPE, DCM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *SesCtrlType = Dcm_Int_Config->Sessions[Dcm_SessionRow].Level;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dcm_GetActiveProtocol(Dcm_ProtocolType* ActiveProtocolType, uint16* ConnectionId,
                                     uint16* TesterSourceAddress)
{
    Std_ReturnType retVal;
    uint8 connIdx = DCM_CONN_NONE;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_GETACTIVEPROTOCOL, DCM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ActiveProtocolType == NULL_PTR) {
        DCM_DET(DCM_SID_GETACTIVEPROTOCOL, DCM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        if (Dcm_Msg.State != DCM_MSG_IDLE) {
            connIdx = Dcm_Msg.ConnIdx;
        } else if (Dcm_SessionConn != DCM_CONN_NONE) {
            connIdx = Dcm_SessionConn;
        } else {
            /* no protocol active */
        }
        if (connIdx == DCM_CONN_NONE) {
            *ActiveProtocolType = DCM_NO_ACTIVE_PROTOCOL;
            retVal = E_OK;
        } else {
            *ActiveProtocolType = DCM_UDS_ON_CAN;
            if (ConnectionId != NULL_PTR) {
                *ConnectionId = connIdx;
            }
            if (TesterSourceAddress != NULL_PTR) {
                *TesterSourceAddress = Dcm_Int_Config->Connections[connIdx].TesterSourceAddress;
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dcm_ResetToDefaultSession(void)
{
    Std_ReturnType retVal;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_RESETTODEFAULTSESSION, DCM_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        Dcm_Int_SetSession(0u);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dcm_SetActiveDiagnostic(boolean active)
{
    Std_ReturnType retVal;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_SETACTIVEDIAGNOSTIC, DCM_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        Dcm_ActiveDiagnosticAllowed = active;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dcm_DemTriggerOnDTCStatus(uint32 DTC, uint8 DTCStatusOld, uint8 DTCStatusNew)
{
    /* Hook for ResponseOnEvent (onDTCStatusChange), which is not implemented. */
    (void)DTC;
    (void)DTCStatusOld;
    (void)DTCStatusNew;
    return E_OK;
}

/* ------------------------------------------------------------------------- */
/* PduR callbacks                                                             */
/* ------------------------------------------------------------------------- */
BufReq_ReturnType Dcm_StartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                       PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    BufReq_ReturnType result  = BUFREQ_E_NOT_OK;
    boolean           claimed = FALSE;
    boolean           functional = FALSE;
    uint8             connIdx = 0u;

    (void)info;     /* the first bytes are delivered again through Dcm_CopyRxData() */
    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_STARTOFRECEPTION, DCM_E_UNINIT);
        retVal = BUFREQ_E_NOT_OK;
    } else if (bufferSizePtr == NULL_PTR) {
        DCM_DET(DCM_SID_STARTOFRECEPTION, DCM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else if (!Dcm_FindRxPdu(id, &connIdx, &functional)) {
        DCM_DET(DCM_SID_STARTOFRECEPTION, DCM_E_PARAM);
        retVal = BUFREQ_E_NOT_OK;
    } else if ((TpSduLength == 0u) || (Dcm_ComMode[connIdx] == DCM_COM_NO_COM)) {
        retVal = BUFREQ_E_NOT_OK;
    } else {
        SchM_Enter_Dcm_DCM_EXCLUSIVE_AREA_0();
        if (Dcm_Msg.State == DCM_MSG_IDLE) {
            if (TpSduLength > DCM_RX_BUFFER_SIZE) {
                result = BUFREQ_E_OVFL;
            } else {
                Dcm_Msg.State      = DCM_MSG_RX;
                Dcm_Msg.ConnIdx    = connIdx;
                Dcm_Msg.Functional = functional;
                Dcm_Msg.RxPduId    = id;
                Dcm_Msg.RxLength   = TpSduLength;
                Dcm_Msg.RxPos      = 0u;
                *bufferSizePtr     = DCM_RX_BUFFER_SIZE;
                claimed = TRUE;
                result  = BUFREQ_OK;
            }
        } else if (functional && (TpSduLength == DCM_KEEP_ALIVE_LENGTH) && (!Dcm_KeepAlive.Active) &&
                   (!((Dcm_Msg.State == DCM_MSG_RX) && (Dcm_Msg.RxPduId == id)))) {
            /* Concurrent TesterPresent: received in parallel to the running request. */
            Dcm_KeepAlive.Active  = TRUE;
            Dcm_KeepAlive.RxPduId = id;
            Dcm_KeepAlive.Pos     = 0u;
            *bufferSizePtr        = DCM_KEEP_ALIVE_LENGTH;
            result = BUFREQ_OK;
        } else {
            /* busy: the request is rejected */
        }
        SchM_Exit_Dcm_DCM_EXCLUSIVE_AREA_0();

        if (claimed) {
            Dcm_S3Timer = 0u;
            Dcm_SetDiagActive(connIdx, TRUE);
        }
        retVal = result;
    }

    return retVal;
}

BufReq_ReturnType Dcm_CopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    boolean retDone = FALSE;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_COPYRXDATA, DCM_E_UNINIT);
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (bufferSizePtr == NULL_PTR)) {
        DCM_DET(DCM_SID_COPYRXDATA, DCM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else if ((Dcm_Msg.State == DCM_MSG_RX) && (Dcm_Msg.RxPduId == id)) {
        PduLengthType remaining = (PduLengthType)(Dcm_Msg.RxLength - Dcm_Msg.RxPos);

        if (info->SduLength > remaining) {
            retVal = BUFREQ_E_NOT_OK;
        } else {
            if (info->SduLength > 0u) {
                if (info->SduDataPtr == NULL_PTR) {
                    DCM_DET(DCM_SID_COPYRXDATA, DCM_E_PARAM_POINTER);
                    retVal = BUFREQ_E_NOT_OK;
                    retDone = TRUE;
                } else {
                    (void)memcpy(&Dcm_RxBuffer[Dcm_Msg.RxPos], info->SduDataPtr, info->SduLength);
                    Dcm_Msg.RxPos = (PduLengthType)(Dcm_Msg.RxPos + info->SduLength);
                }
            }
            if (retDone == FALSE) {
                *bufferSizePtr = (PduLengthType)(DCM_RX_BUFFER_SIZE - Dcm_Msg.RxPos);
                retVal = BUFREQ_OK;
            }
        }
    } else if (Dcm_KeepAlive.Active && (Dcm_KeepAlive.RxPduId == id)) {
        PduLengthType remaining = (PduLengthType)(DCM_KEEP_ALIVE_LENGTH - Dcm_KeepAlive.Pos);

        if ((info->SduLength > remaining) || ((info->SduLength > 0u) && (info->SduDataPtr == NULL_PTR))) {
            retVal = BUFREQ_E_NOT_OK;
        } else {
            if (info->SduLength > 0u) {
                (void)memcpy(&Dcm_KeepAlive.Data[Dcm_KeepAlive.Pos], info->SduDataPtr, info->SduLength);
                Dcm_KeepAlive.Pos = (PduLengthType)(Dcm_KeepAlive.Pos + info->SduLength);
            }
            *bufferSizePtr = (PduLengthType)(DCM_KEEP_ALIVE_LENGTH - Dcm_KeepAlive.Pos);
            retVal = BUFREQ_OK;
        }
    } else {
        retVal = BUFREQ_E_NOT_OK;
    }

    return retVal;
}

void Dcm_TpRxIndication(PduIdType id, Std_ReturnType result)
{
    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_TPRXINDICATION, DCM_E_UNINIT);
    } else if ((Dcm_Msg.State == DCM_MSG_RX) && (Dcm_Msg.RxPduId == id)) {
        if ((result != E_OK) || (Dcm_Msg.RxPos != Dcm_Msg.RxLength)) {
            /* Reception failed: nothing to process. */
            Dcm_CloseRequest();
        } else if ((Dcm_Msg.RxLength == DCM_KEEP_ALIVE_LENGTH) && (Dcm_RxBuffer[0] == DCM_SID_TESTER_PRESENT) &&
            (Dcm_RxBuffer[1] == DCM_SUPPRESS_POS_RSP_BIT)) {
            /* TesterPresent without response only keeps the session alive
             * and is not forwarded to the DSD.                              */
            Dcm_CloseRequest();
        } else {
            Dcm_Msg.P2Timer = Dcm_Int_Config->Sessions[Dcm_SessionRow].P2ServerMaxTicks;
            if (Dcm_Msg.P2Timer == 0u) {
                Dcm_Msg.P2Timer = 1u;
            }
            Dcm_Msg.RcrrpTxActive = FALSE;
            Dcm_Msg.State         = DCM_MSG_RECEIVED;
        }
    } else if (Dcm_KeepAlive.Active && (Dcm_KeepAlive.RxPduId == id)) {
        /* The running request already keeps the session alive. */
        Dcm_KeepAlive.Active = FALSE;
    } else {
        /* nothing to do */
    }
}

BufReq_ReturnType Dcm_CopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                 PduLengthType* availableDataPtr)
{
    BufReq_ReturnType retVal;
    boolean retDone = FALSE;
    const uint8*   source;
    PduLengthType  length;
    PduLengthType* position;

    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_COPYTXDATA, DCM_E_UNINIT);
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (availableDataPtr == NULL_PTR)) {
        DCM_DET(DCM_SID_COPYTXDATA, DCM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else if (!Dcm_IsActiveTxPdu(id)) {
        retVal = BUFREQ_E_NOT_OK;
    } else {
        if (Dcm_Msg.RcrrpTxActive) {
            source   = Dcm_Msg.RcrrpBuffer;
            length   = DCM_RCRRP_LENGTH;
            position = &Dcm_Msg.RcrrpPos;
        } else if (Dcm_Msg.State == DCM_MSG_TX) {
            source   = Dcm_TxBuffer;
            length   = Dcm_Msg.TxLength;
            position = &Dcm_Msg.TxPos;
        } else {
            retVal = BUFREQ_E_NOT_OK;
            retDone = TRUE;
        }
        if (retDone == FALSE) {
            if ((retry != NULL_PTR) && (retry->TpDataState == TP_DATARETRY)) {
                if (retry->TxTpDataCnt > *position) {
                    retVal = BUFREQ_E_NOT_OK;
                    retDone = TRUE;
                } else {
                    *position = (PduLengthType)(*position - retry->TxTpDataCnt);
                }
            }
            if (retDone == FALSE) {
                if (info->SduLength > (PduLengthType)(length - *position)) {
                    retVal = BUFREQ_E_NOT_OK;
                } else {
                    if (info->SduLength > 0u) {
                        if (info->SduDataPtr == NULL_PTR) {
                            DCM_DET(DCM_SID_COPYTXDATA, DCM_E_PARAM_POINTER);
                            retVal = BUFREQ_E_NOT_OK;
                            retDone = TRUE;
                        } else {
                            (void)memcpy(info->SduDataPtr, &source[*position], info->SduLength);
                            *position = (PduLengthType)(*position + info->SduLength);
                        }
                    }
                    if (retDone == FALSE) {
                        *availableDataPtr = (PduLengthType)(length - *position);
                        retVal = BUFREQ_OK;
                    }
                }
            }
        }
    }

    return retVal;
}

void Dcm_TpTxConfirmation(PduIdType id, Std_ReturnType result)
{
    if (!Dcm_Initialized) {
        DCM_DET(DCM_SID_TPTXCONFIRMATION, DCM_E_UNINIT);
    } else if (!Dcm_IsActiveTxPdu(id)) {
        /* nothing to do */
    } else {
        SchM_Enter_Dcm_DCM_EXCLUSIVE_AREA_0();
        if (Dcm_Msg.RcrrpTxActive) {
            /* NRC 0x78 is out: a handler waiting for it may continue. */
            Dcm_Msg.RcrrpTxActive  = FALSE;
            Dcm_Msg.WaitForceRcrrp = FALSE;
        } else if (Dcm_Msg.State == DCM_MSG_TX) {
            Dcm_Msg.TxOk  = (boolean)(result == E_OK);
            Dcm_Msg.State = DCM_MSG_TX_DONE;
        } else {
            /* unexpected confirmation */
        }
        SchM_Exit_Dcm_DCM_EXCLUSIVE_AREA_0();
    }
}

void Dcm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    /* Only used for periodic transmission, which is not implemented. */
    (void)TxPduId;
    (void)result;
}

/* ------------------------------------------------------------------------- */
/* ComM callbacks                                                             */
/* ------------------------------------------------------------------------- */
static void Dcm_SetComMode(uint8 NetworkId, Dcm_ComModeType mode, uint8 sid)
{
    if (!Dcm_Initialized) {
        DCM_DET(sid, DCM_E_UNINIT);
    } else {
        uint8 i;

        (void)sid;
        for (i = 0u; i < Dcm_Int_Config->NumConnections; i++) {
            if (Dcm_Int_Config->Connections[i].ComMChannel == NetworkId) {
                Dcm_ComMode[i] = mode;
            }
        }
    }
}

void Dcm_ComM_NoComModeEntered(uint8 NetworkId)
{
    Dcm_SetComMode(NetworkId, DCM_COM_NO_COM, DCM_SID_COMM_NOCOMMODEENTERED);
}

void Dcm_ComM_SilentComModeEntered(uint8 NetworkId)
{
    Dcm_SetComMode(NetworkId, DCM_COM_SILENT, DCM_SID_COMM_SILENTCOMMODEENTERED);
}

void Dcm_ComM_FullComModeEntered(uint8 NetworkId)
{
    Dcm_SetComMode(NetworkId, DCM_COM_FULL, DCM_SID_COMM_FULLCOMMODEENTERED);
}
