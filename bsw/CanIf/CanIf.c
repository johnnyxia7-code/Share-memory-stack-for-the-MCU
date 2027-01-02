/**
 * @file    CanIf.c
 * @brief   CAN Interface (SWS_CANInterface).
 */
#include <string.h>

#include "CanIf.h"
#include "CanIf_Cbk.h"
#include "CanIf_Cfg.h"
#include "Can.h"
#include "Det.h"
#include "SchM_CanIf.h"

#if (CANIF_DEV_ERROR_DETECT == STD_ON)
#define CANIF_DET_REPORT(api, err)    ((void)Det_ReportError(CANIF_MODULE_ID, 0u, (api), (err)))
#else
#define CANIF_DET_REPORT(api, err)
#endif
#define CANIF_RUNTIME_ERROR(api, err) ((void)Det_ReportRuntimeError(CANIF_MODULE_ID, 0u, (api), (err)))

#define CANIF_INVALID_CONTROLLER      0xFFu

typedef struct {
    Can_ControllerStateType Mode;           /* last mode indicated by the driver    */
    CanIf_PduModeType       PduMode;
    CanIf_NotifStatusType   TxConfirmed;    /* a frame was confirmed since the start */
} CanIf_ControllerRuntimeType;

typedef struct {
    Can_IdType DynamicCanId;
    uint8      Outstanding;                 /* frames handed to the driver, not yet confirmed */
} CanIf_TxPduRuntimeType;

#if (CANIF_MAX_TX_BUFFERS > 0u)
typedef struct {
    boolean Used;
    boolean HasData;                        /* FALSE: transmit request, data via TriggerTransmit */
    uint8   Length;
    uint8   Data[CANIF_TX_BUFFER_DATA_LENGTH];
} CanIf_TxBufferType;

static CanIf_TxBufferType CanIf_TxBuffers[CANIF_MAX_TX_BUFFERS];
#endif

static const CanIf_ConfigType*     CanIf_ConfigPtr;                 /* NULL_PTR = uninitialised */
static CanIf_ControllerRuntimeType CanIf_Controllers[CANIF_MAX_CONTROLLERS];
static CanIf_TxPduRuntimeType      CanIf_TxPdus[CANIF_MAX_TX_PDUS];

/* ------------------------------------------------------------------------- */
/* Local helpers                                                              */
/* ------------------------------------------------------------------------- */

static boolean CanIf_CanIdIsValid(Can_IdType CanId)
{
    boolean retVal;

    if ((CanId & CAN_ID_EXTENDED_FLAG) != 0u) {
        retVal = TRUE;                        /* all 29 identifier bits are usable */
    } else {
        retVal = (boolean)((CanId & CAN_ID_EXTENDED_MASK) <= CAN_ID_STANDARD_MASK);
    }

    return retVal;
}

/* Translates a controller id of the CAN driver into the CanIf controller id. */
static uint8 CanIf_ControllerOfDriver(uint8 CanControllerId)
{
    uint8 retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < CanIf_ConfigPtr->ControllerCount); i++) {
        if (CanIf_ConfigPtr->Controllers[i].CanControllerId == CanControllerId) {
            retVal = i;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = CANIF_INVALID_CONTROLLER;
    }

    return retVal;
}

static Can_IdType CanIf_TxCanId(PduIdType TxPduId)
{
    return (CanIf_ConfigPtr->TxPdus[TxPduId].DynamicId != FALSE) ? CanIf_TxPdus[TxPduId].DynamicCanId
                                                                 : CanIf_ConfigPtr->TxPdus[TxPduId].CanId;
}

#if (CANIF_MAX_TX_BUFFERS > 0u)
/* Arbitration order of an identifier: a smaller key wins the bus. */
static uint32 CanIf_PriorityKey(Can_IdType CanId)
{
    uint32 retVal;

    if ((CanId & CAN_ID_EXTENDED_FLAG) != 0u) {
        const uint32 id = CanId & CAN_ID_EXTENDED_MASK;

        retVal = ((id >> 18) << 19) | 0x40000u | (id & 0x3FFFFu);
    } else {
        retVal = (CanId & CAN_ID_STANDARD_MASK) << 19;
    }

    return retVal;
}

/* Caller holds the exclusive area. */
static void CanIf_ClearTxBuffers(uint8 ControllerId)
{
    PduIdType pdu;

    for (pdu = 0u; pdu < CanIf_ConfigPtr->TxPduCount; pdu++) {
        const CanIf_TxPduConfigType* cfg = &CanIf_ConfigPtr->TxPdus[pdu];

        if ((cfg->ControllerId == ControllerId) && (cfg->TxBufferIndex != CANIF_NO_TX_BUFFER)) {
            CanIf_TxBuffers[cfg->TxBufferIndex].Used = FALSE;
        }
    }
}

/* Hands the most urgent buffered L-PDU of the HTH to the driver (if any). */
static void CanIf_FlushTxBuffer(Can_HwHandleType Hth)
{
    Can_PduType        canPdu;
    PduIdType          pdu;
    PduIdType          best    = 0u;
    uint32             bestKey = 0xFFFFFFFFu;
    boolean            found   = FALSE;

    SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
    for (pdu = 0u; pdu < CanIf_ConfigPtr->TxPduCount; pdu++) {
        const CanIf_TxPduConfigType* cfg = &CanIf_ConfigPtr->TxPdus[pdu];

        if ((cfg->Hth == Hth) && (cfg->TxBufferIndex != CANIF_NO_TX_BUFFER) &&
            (CanIf_TxBuffers[cfg->TxBufferIndex].Used != FALSE)) {
            const uint32 key = CanIf_PriorityKey(CanIf_TxCanId(pdu));

            if ((found == FALSE) || (key < bestKey)) {
                found   = TRUE;
                best    = pdu;
                bestKey = key;
            }
        }
    }
    if (found == FALSE) {
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
    } else {
        CanIf_TxBufferType local;
        Std_ReturnType result;

        /* Take the entry out of the buffer; it is put back if the HTH is still busy. */
        local = CanIf_TxBuffers[CanIf_ConfigPtr->TxPdus[best].TxBufferIndex];
        CanIf_TxBuffers[CanIf_ConfigPtr->TxPdus[best].TxBufferIndex].Used = FALSE;
        if (CanIf_TxPdus[best].Outstanding < 0xFFu) {
            CanIf_TxPdus[best].Outstanding++;
        }
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

        canPdu.swPduHandle = best;
        canPdu.length      = local.Length;
        canPdu.id          = CanIf_TxCanId(best);
        canPdu.sdu         = (local.HasData != FALSE) ? local.Data : NULL_PTR;
        result = Can_Write(Hth, &canPdu);

        if (result != E_OK) {
            CanIf_TxBufferType* slot = &CanIf_TxBuffers[CanIf_ConfigPtr->TxPdus[best].TxBufferIndex];

            SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
            if (CanIf_TxPdus[best].Outstanding > 0u) {
                CanIf_TxPdus[best].Outstanding--;
            }
            /* Still busy: keep the request unless a newer one was stored meanwhile
             * or the channel went offline (buffers cleared).                     */
            if ((result == CAN_BUSY) && (slot->Used == FALSE) &&
                (CanIf_Controllers[CanIf_ConfigPtr->TxPdus[best].ControllerId].PduMode == CANIF_ONLINE)) {
                *slot = local;
            }
            SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        }
    }
}
#endif /* CANIF_MAX_TX_BUFFERS > 0u */

/* The channel no longer transmits: drop buffered requests.  Caller holds the exclusive area. */
static void CanIf_StopTxPath(uint8 ControllerId)
{
#if (CANIF_MAX_TX_BUFFERS > 0u)
    CanIf_ClearTxBuffers(ControllerId);
#else
    (void)ControllerId;
#endif
}

/* The controller left CAN_CS_STARTED: frames in the mailboxes are lost, tell their owners. */
static void CanIf_FailOutstandingTx(uint8 ControllerId)
{
    PduIdType pdu;

    for (pdu = 0u; pdu < CanIf_ConfigPtr->TxPduCount; pdu++) {
        const CanIf_TxPduConfigType* cfg = &CanIf_ConfigPtr->TxPdus[pdu];
        boolean notify = FALSE;

        if (cfg->ControllerId != ControllerId) {
            continue;
        }
        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (CanIf_TxPdus[pdu].Outstanding > 0u) {
            CanIf_TxPdus[pdu].Outstanding = 0u;
            notify = TRUE;
        }
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if ((notify != FALSE) && (cfg->TxConfirmation != NULL_PTR)) {
            cfg->TxConfirmation(cfg->UpperPduId, E_NOT_OK);
        }
    }
}

/* TRUE if the transmit buffer assigned to a PDU exists and is large enough. */
static boolean CanIf_TxBufferFits(const CanIf_TxPduConfigType* cfg)
{
    boolean fits;

#if (CANIF_MAX_TX_BUFFERS > 0u)
    fits = (boolean)((cfg->TxBufferIndex < CANIF_MAX_TX_BUFFERS) && (cfg->DataLength <= CANIF_TX_BUFFER_DATA_LENGTH));
#else
    (void)cfg;
    fits = FALSE;
#endif
    return fits;
}

static boolean CanIf_ConfigIsValid(const CanIf_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->Controllers == NULL_PTR) ||
        (ConfigPtr->ControllerCount == 0u) || (ConfigPtr->ControllerCount > CANIF_MAX_CONTROLLERS) ||
        (ConfigPtr->TxPduCount > CANIF_MAX_TX_PDUS) ||
        ((ConfigPtr->TxPduCount > 0u) && (ConfigPtr->TxPdus == NULL_PTR)) ||
        ((ConfigPtr->RxPduCount > 0u) && (ConfigPtr->RxPdus == NULL_PTR))) {
        retVal = FALSE;
    } else {
        PduIdType pdu;

        for (pdu = 0u; (retDone == FALSE) && (pdu < ConfigPtr->TxPduCount); pdu++) {
            const CanIf_TxPduConfigType* cfg = &ConfigPtr->TxPdus[pdu];

            if ((cfg->ControllerId >= ConfigPtr->ControllerCount) ||
                (cfg->DataLength > CAN_MAX_FD_DATA_LENGTH) ||
                ((cfg->DataLength > CAN_MAX_CLASSIC_DATA_LENGTH) && ((cfg->CanId & CAN_ID_FD_FLAG) == 0u) &&
                 (cfg->DynamicId == FALSE))) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((cfg->TxBufferIndex != CANIF_NO_TX_BUFFER) && (CanIf_TxBufferFits(cfg) == FALSE)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            for (pdu = 0u; (retDone == FALSE) && (pdu < ConfigPtr->RxPduCount); pdu++) {
                if (ConfigPtr->RxPdus[pdu].RxIndication == NULL_PTR) {
                    retVal = FALSE;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                retVal = TRUE;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Services                                                                   */
/* ------------------------------------------------------------------------- */

void CanIf_Init(const CanIf_ConfigType* ConfigPtr)
{
    PduIdType pdu;
    uint8 i;

    if (CanIf_ConfigIsValid(ConfigPtr) == FALSE) {
        CanIf_ConfigPtr = NULL_PTR;
        CANIF_DET_REPORT(CANIF_SID_INIT, CANIF_E_INIT_FAILED);
    } else {
        for (i = 0u; i < ConfigPtr->ControllerCount; i++) {
            CanIf_Controllers[i].Mode        = CAN_CS_STOPPED;
            CanIf_Controllers[i].PduMode     = CANIF_OFFLINE;
            CanIf_Controllers[i].TxConfirmed = CANIF_NO_NOTIFICATION;
        }
        for (pdu = 0u; pdu < ConfigPtr->TxPduCount; pdu++) {
            CanIf_TxPdus[pdu].DynamicCanId = ConfigPtr->TxPdus[pdu].CanId;
            CanIf_TxPdus[pdu].Outstanding  = 0u;
        }
#if (CANIF_MAX_TX_BUFFERS > 0u)
        (void)memset(CanIf_TxBuffers, 0, sizeof(CanIf_TxBuffers));
#endif
        CanIf_ConfigPtr = ConfigPtr;
    }
}

void CanIf_DeInit(void)
{
    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_DEINIT, CANIF_E_UNINIT);
    } else {
        CanIf_ConfigPtr = NULL_PTR;
    }
}

void CanIf_GetVersionInfo(Std_VersionInfoType* VersionInfo)
{
    if (VersionInfo == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_VERSION_INFO, CANIF_E_PARAM_POINTER);
    } else {
        VersionInfo->vendorID         = CANIF_VENDOR_ID;
        VersionInfo->moduleID         = CANIF_MODULE_ID;
        VersionInfo->sw_major_version = CANIF_SW_MAJOR_VERSION;
        VersionInfo->sw_minor_version = CANIF_SW_MINOR_VERSION;
        VersionInfo->sw_patch_version = CANIF_SW_PATCH_VERSION;
    }
}

Std_ReturnType CanIf_SetControllerMode(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    Std_ReturnType retVal;
    Std_ReturnType result;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_SET_CONTROLLER_MODE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_SET_CONTROLLER_MODE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else if ((ControllerMode != CAN_CS_STARTED) && (ControllerMode != CAN_CS_STOPPED) &&
        (ControllerMode != CAN_CS_SLEEP)) {
        CANIF_DET_REPORT(CANIF_SID_SET_CONTROLLER_MODE, CANIF_E_PARAM_CTRLMODE);
        retVal = E_NOT_OK;
    } else {
        result = Can_SetControllerMode(CanIf_ConfigPtr->Controllers[ControllerId].CanControllerId, ControllerMode);
        if ((result == E_OK) && (ControllerMode != CAN_CS_STARTED)) {
            /* An accepted stop / sleep request takes the PDU channel off the bus as well. */
            SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
            CanIf_Controllers[ControllerId].PduMode =
                (ControllerMode == CAN_CS_SLEEP) ? CANIF_OFFLINE : CANIF_TX_OFFLINE;
            CanIf_StopTxPath(ControllerId);
            SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        }
        retVal = result;
    }

    return retVal;
}

Std_ReturnType CanIf_GetControllerMode(uint8 ControllerId, Can_ControllerStateType* ControllerModePtr)
{
    Std_ReturnType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_MODE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_MODE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else if (ControllerModePtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_MODE, CANIF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        retVal = Can_GetControllerMode(CanIf_ConfigPtr->Controllers[ControllerId].CanControllerId, ControllerModePtr);
    }

    return retVal;
}

Std_ReturnType CanIf_GetControllerErrorState(uint8 ControllerId, Can_ErrorStateType* ErrorStatePtr)
{
    Std_ReturnType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_ERROR_STATE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_ERROR_STATE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else if (ErrorStatePtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_CONTROLLER_ERROR_STATE, CANIF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        retVal = Can_GetControllerErrorState(CanIf_ConfigPtr->Controllers[ControllerId].CanControllerId, ErrorStatePtr);
    }

    return retVal;
}

Std_ReturnType CanIf_SetBaudrate(uint8 ControllerId, uint16 BaudRateConfigID)
{
    Std_ReturnType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_SET_BAUDRATE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_SET_BAUDRATE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else {
        retVal = Can_SetBaudrate(CanIf_ConfigPtr->Controllers[ControllerId].CanControllerId, BaudRateConfigID);
    }

    return retVal;
}

Std_ReturnType CanIf_SetPduMode(uint8 ControllerId, CanIf_PduModeType PduModeRequest)
{
    Std_ReturnType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_SET_PDU_MODE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_SET_PDU_MODE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else if ((PduModeRequest != CANIF_OFFLINE) && (PduModeRequest != CANIF_TX_OFFLINE) &&
        (PduModeRequest != CANIF_TX_OFFLINE_ACTIVE) && (PduModeRequest != CANIF_ONLINE)) {
        CANIF_DET_REPORT(CANIF_SID_SET_PDU_MODE, CANIF_E_PARAM_PDU_MODE);
        retVal = E_NOT_OK;
    } else if (CanIf_Controllers[ControllerId].Mode != CAN_CS_STARTED) {
        retVal = E_NOT_OK;                    /* PDU modes can only be changed on a started controller */
    } else {
        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        CanIf_Controllers[ControllerId].PduMode = PduModeRequest;
        if (PduModeRequest != CANIF_ONLINE) {
            CanIf_StopTxPath(ControllerId);
        }
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanIf_GetPduMode(uint8 ControllerId, CanIf_PduModeType* PduModePtr)
{
    Std_ReturnType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_PDU_MODE, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_GET_PDU_MODE, CANIF_E_PARAM_CONTROLLERID);
        retVal = E_NOT_OK;
    } else if (PduModePtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_PDU_MODE, CANIF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *PduModePtr = CanIf_Controllers[ControllerId].PduMode;
        retVal = E_OK;
    }

    return retVal;
}

CanIf_NotifStatusType CanIf_GetTxConfirmationState(uint8 ControllerId)
{
    CanIf_NotifStatusType retVal;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_GET_TX_CONFIRMATION_STATE, CANIF_E_UNINIT);
        retVal = CANIF_NO_NOTIFICATION;
    } else if (ControllerId >= CanIf_ConfigPtr->ControllerCount) {
        CANIF_DET_REPORT(CANIF_SID_GET_TX_CONFIRMATION_STATE, CANIF_E_PARAM_CONTROLLERID);
        retVal = CANIF_NO_NOTIFICATION;
    } else {
        retVal = CanIf_Controllers[ControllerId].TxConfirmed;
    }

    return retVal;
}

void CanIf_SetDynamicTxId(PduIdType CanIfTxSduId, Can_IdType CanId)
{
    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_SET_DYNAMIC_TX_ID, CANIF_E_UNINIT);
    } else if ((CanIfTxSduId >= CanIf_ConfigPtr->TxPduCount) ||
        (CanIf_ConfigPtr->TxPdus[CanIfTxSduId].DynamicId == FALSE)) {
        CANIF_DET_REPORT(CANIF_SID_SET_DYNAMIC_TX_ID, CANIF_E_INVALID_TXPDUID);
    } else if (CanIf_CanIdIsValid(CanId) == FALSE) {
        CANIF_DET_REPORT(CANIF_SID_SET_DYNAMIC_TX_ID, CANIF_E_PARAM_CANID);
    } else {
        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        CanIf_TxPdus[CanIfTxSduId].DynamicCanId = CanId;
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
    }
}

/* Replaces an instance of the PDU that still waits in its transmit buffer for the
 * hardware object: the newer data keeps the place in the queue.  TRUE if there was one. */
static boolean CanIf_ReplaceBuffered(const CanIf_TxPduConfigType* cfg, const PduInfoType* PduInfoPtr,
                                     PduLengthType length)
{
    boolean overwrite = FALSE;

#if (CANIF_MAX_TX_BUFFERS > 0u)
    if (cfg->TxBufferIndex != CANIF_NO_TX_BUFFER) {
        CanIf_TxBufferType* slot = &CanIf_TxBuffers[cfg->TxBufferIndex];

        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (slot->Used != FALSE) {
            slot->Length  = (uint8)length;
            slot->HasData = (boolean)(PduInfoPtr->SduDataPtr != NULL_PTR);
            if ((slot->HasData != FALSE) && (length > 0u)) {
                (void)memcpy(slot->Data, PduInfoPtr->SduDataPtr, length);
            }
            overwrite = TRUE;
        }
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (overwrite != FALSE) {
            CanIf_FlushTxBuffer(cfg->Hth);
        }
    }
#else
    (void)cfg;
    (void)PduInfoPtr;
    (void)length;
#endif
    return overwrite;
}

/* Keeps the PDU in its transmit buffer while the hardware object is busy; TRUE if it was stored. */
static boolean CanIf_StoreBuffered(const CanIf_TxPduConfigType* cfg, const PduInfoType* PduInfoPtr,
                                   PduLengthType length)
{
    boolean stored = FALSE;

#if (CANIF_MAX_TX_BUFFERS > 0u)
    if (cfg->TxBufferIndex != CANIF_NO_TX_BUFFER) {
        CanIf_TxBufferType* slot = &CanIf_TxBuffers[cfg->TxBufferIndex];

        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (CanIf_Controllers[cfg->ControllerId].PduMode == CANIF_ONLINE) {
            slot->Length  = (uint8)length;
            slot->HasData = (boolean)(PduInfoPtr->SduDataPtr != NULL_PTR);
            if ((slot->HasData != FALSE) && (length > 0u)) {
                (void)memcpy(slot->Data, PduInfoPtr->SduDataPtr, length);
            }
            slot->Used = TRUE;
            stored     = TRUE;
        }
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (stored != FALSE) {
            /* The HTH may have become free between Can_Write() and the store. */
            CanIf_FlushTxBuffer(cfg->Hth);
        }
    }
#else
    (void)cfg;
    (void)PduInfoPtr;
    (void)length;
#endif
    return stored;
}

Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const CanIf_TxPduConfigType* cfg;
    CanIf_PduModeType            pduMode;
    Can_PduType                  canPdu;
    Std_ReturnType               result;
    PduLengthType                length;
    boolean                      stored = FALSE;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_TRANSMIT, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (TxPduId >= CanIf_ConfigPtr->TxPduCount) {
        CANIF_DET_REPORT(CANIF_SID_TRANSMIT, CANIF_E_INVALID_TXPDUID);
        retVal = E_NOT_OK;
    } else if (PduInfoPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_TRANSMIT, CANIF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        cfg = &CanIf_ConfigPtr->TxPdus[TxPduId];
        if ((PduInfoPtr->SduDataPtr == NULL_PTR) && (cfg->TriggerTransmit == NULL_PTR) &&
            (PduInfoPtr->SduLength > 0u)) {
            CANIF_DET_REPORT(CANIF_SID_TRANSMIT, CANIF_E_PARAM_POINTER);
            retVal = E_NOT_OK;
        } else if (CanIf_Controllers[cfg->ControllerId].Mode != CAN_CS_STARTED) {
            retVal = E_NOT_OK;
        } else {
            pduMode = CanIf_Controllers[cfg->ControllerId].PduMode;
            if (pduMode == CANIF_OFFLINE) {
                CANIF_RUNTIME_ERROR(CANIF_SID_TRANSMIT, CANIF_E_STOPPED);
                retVal = E_NOT_OK;
            } else if (pduMode == CANIF_TX_OFFLINE) {
                retVal = E_NOT_OK;
            } else {
                canPdu.id = CanIf_TxCanId(TxPduId);
                length    = PduInfoPtr->SduLength;
                if (length > (((canPdu.id & CAN_ID_FD_FLAG) != 0u) ? CAN_MAX_FD_DATA_LENGTH : CAN_MAX_CLASSIC_DATA_LENGTH)) {
                    CANIF_RUNTIME_ERROR(CANIF_SID_TRANSMIT, CANIF_E_DATA_LENGTH_MISMATCH);
                }
                if (length > cfg->DataLength) {
                    if (cfg->Truncation == FALSE) {
                        CANIF_RUNTIME_ERROR(CANIF_SID_TRANSMIT, CANIF_E_TXPDU_LENGTH_EXCEEDED);
                        retVal = E_NOT_OK;
                        retDone = TRUE;
                    } else {
                        length = cfg->DataLength;
                    }
                }
                if (retDone == FALSE) {
                    if (pduMode == CANIF_TX_OFFLINE_ACTIVE) {
                        /* Simulated transmission: nothing reaches the bus, the user is confirmed at once. */
                        if (cfg->TxConfirmation != NULL_PTR) {
                            cfg->TxConfirmation(cfg->UpperPduId, E_OK);
                        }
                        retVal = E_OK;
                    } else if (CanIf_ReplaceBuffered(cfg, PduInfoPtr, length) == TRUE) {
                        retVal = E_OK;
                    } else {
                        canPdu.swPduHandle = TxPduId;
                        canPdu.length      = (uint8)length;
                        canPdu.sdu         = PduInfoPtr->SduDataPtr;

                        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
                        if (CanIf_TxPdus[TxPduId].Outstanding < 0xFFu) {
                            CanIf_TxPdus[TxPduId].Outstanding++;
                        }
                        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

                        result = Can_Write(cfg->Hth, &canPdu);
                        if (result == E_OK) {
                            retVal = E_OK;
                        } else {
                            SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
                            if (CanIf_TxPdus[TxPduId].Outstanding > 0u) {
                                CanIf_TxPdus[TxPduId].Outstanding--;
                            }
                            SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

                            if (result == CAN_BUSY) {
                                stored = CanIf_StoreBuffered(cfg, PduInfoPtr, length);
                            }
                            if (stored == TRUE) {
                                retVal = E_OK;
                            } else {
                                retVal = E_NOT_OK;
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
/* Callbacks from the CAN driver                                              */
/* ------------------------------------------------------------------------- */

void CanIf_TxConfirmation(PduIdType CanTxPduId)
{
    const CanIf_TxPduConfigType* cfg;
    CanIf_ControllerRuntimeType* controller;
    CanIf_PduModeType            pduMode;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_TX_CONFIRMATION, CANIF_E_UNINIT);
    } else if (CanTxPduId >= CanIf_ConfigPtr->TxPduCount) {
        CANIF_DET_REPORT(CANIF_SID_TX_CONFIRMATION, CANIF_E_PARAM_LPDU);
    } else {
        cfg        = &CanIf_ConfigPtr->TxPdus[CanTxPduId];
        controller = &CanIf_Controllers[cfg->ControllerId];

        SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
        if (CanIf_TxPdus[CanTxPduId].Outstanding > 0u) {
            CanIf_TxPdus[CanTxPduId].Outstanding--;
        }
        if (controller->Mode == CAN_CS_STARTED) {
            controller->TxConfirmed = CANIF_TX_RX_NOTIFICATION;
        }
        pduMode = controller->PduMode;
        SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

#if (CANIF_MAX_TX_BUFFERS > 0u)
        /* The HTH is free again: buffered requests go out before new ones of the user. */
        CanIf_FlushTxBuffer(cfg->Hth);
#endif

        if (((pduMode == CANIF_ONLINE) || (pduMode == CANIF_TX_OFFLINE_ACTIVE)) &&
            (cfg->TxConfirmation != NULL_PTR)) {
            cfg->TxConfirmation(cfg->UpperPduId, E_OK);
        }
    }
}

void CanIf_RxIndication(const Can_HwType* Mailbox, const PduInfoType* PduInfoPtr)
{
    const CanIf_RxPduConfigType* cfg = NULL_PTR;
    Can_IdType  id;
    boolean     extended;
    PduIdType   pdu;
    PduInfoType info;
    uint8       metaData[4];
    uint8       controllerId;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_RX_INDICATION, CANIF_E_UNINIT);
    } else if ((Mailbox == NULL_PTR) || (PduInfoPtr == NULL_PTR) ||
        ((PduInfoPtr->SduDataPtr == NULL_PTR) && (PduInfoPtr->SduLength > 0u))) {
        CANIF_DET_REPORT(CANIF_SID_RX_INDICATION, CANIF_E_PARAM_POINTER);
    } else if (CanIf_CanIdIsValid(Mailbox->CanId) == FALSE) {
        CANIF_DET_REPORT(CANIF_SID_RX_INDICATION, CANIF_E_PARAM_CANID);
    } else {
        controllerId = CanIf_ControllerOfDriver(Mailbox->ControllerId);
        if (controllerId == CANIF_INVALID_CONTROLLER) {
            CANIF_DET_REPORT(CANIF_SID_RX_INDICATION, CANIF_E_PARAM_CONTROLLERID);
        } else if ((CanIf_Controllers[controllerId].Mode != CAN_CS_STARTED) ||
            (CanIf_Controllers[controllerId].PduMode == CANIF_OFFLINE)) {
            /* receive path is switched off */
        } else {
            id       = Mailbox->CanId & CAN_ID_EXTENDED_MASK;
            extended = (boolean)((Mailbox->CanId & CAN_ID_EXTENDED_FLAG) != 0u);
            for (pdu = 0u; (pdu < CanIf_ConfigPtr->RxPduCount) && (cfg == NULL_PTR); pdu++) {
                const CanIf_RxPduConfigType* candidate = &CanIf_ConfigPtr->RxPdus[pdu];
                const Can_IdType             code      = candidate->CanId & CAN_ID_EXTENDED_MASK;

                if ((candidate->Hrh != Mailbox->Hoh) ||
                    (extended != (boolean)((candidate->CanId & CAN_ID_EXTENDED_FLAG) != 0u))) {
                    /* other hardware object or identifier type: try the next entry */
                } else if (candidate->FilterType == CANIF_RX_FILTER_RANGE) {
                    if ((id >= code) && (id <= (candidate->CanIdUpper & CAN_ID_EXTENDED_MASK))) {
                        cfg = candidate;
                    }
                } else if ((id & candidate->CanIdMask) == (code & candidate->CanIdMask)) {
                    cfg = candidate;
                } else {
                    /* no match: try the next entry */
                }
            }
            if (cfg == NULL_PTR) {
                /* not for this ECU */
            } else if ((cfg->DataLengthCheck != FALSE) && (PduInfoPtr->SduLength < cfg->DataLength)) {
                CANIF_RUNTIME_ERROR(CANIF_SID_RX_INDICATION, CANIF_E_INVALID_DATA_LENGTH);
            } else {
                info.SduDataPtr  = PduInfoPtr->SduDataPtr;
                info.SduLength   = PduInfoPtr->SduLength;
                info.MetaDataPtr = NULL_PTR;
                if (cfg->MetaData != FALSE) {
                    metaData[0] = (uint8)(Mailbox->CanId);
                    metaData[1] = (uint8)(Mailbox->CanId >> 8);
                    metaData[2] = (uint8)(Mailbox->CanId >> 16);
                    metaData[3] = (uint8)(Mailbox->CanId >> 24);
                    info.MetaDataPtr = metaData;
                }
                cfg->RxIndication(cfg->UpperPduId, &info);
            }
        }
    }
}

void CanIf_ControllerBusOff(uint8 ControllerId)
{
    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_CONTROLLER_BUS_OFF, CANIF_E_UNINIT);
    } else {
        uint8 controllerId;

        controllerId = CanIf_ControllerOfDriver(ControllerId);
        if (controllerId == CANIF_INVALID_CONTROLLER) {
            CANIF_DET_REPORT(CANIF_SID_CONTROLLER_BUS_OFF, CANIF_E_PARAM_CONTROLLERID);
        } else {
            SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
            CanIf_Controllers[controllerId].Mode        = CAN_CS_STOPPED;
            CanIf_Controllers[controllerId].PduMode     = CANIF_TX_OFFLINE;
            CanIf_Controllers[controllerId].TxConfirmed = CANIF_NO_NOTIFICATION;
            CanIf_StopTxPath(controllerId);
            SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

            CanIf_FailOutstandingTx(controllerId);
            if (CanIf_ConfigPtr->ControllerBusOff != NULL_PTR) {
                CanIf_ConfigPtr->ControllerBusOff(controllerId);
            }
        }
    }
}

void CanIf_ControllerModeIndication(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_CONTROLLER_MODE_INDICATION, CANIF_E_UNINIT);
    } else {
        uint8 controllerId;

        controllerId = CanIf_ControllerOfDriver(ControllerId);
        if (controllerId == CANIF_INVALID_CONTROLLER) {
            CANIF_DET_REPORT(CANIF_SID_CONTROLLER_MODE_INDICATION, CANIF_E_PARAM_CONTROLLERID);
        } else {
            SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0();
            CanIf_Controllers[controllerId].Mode = ControllerMode;
            if (ControllerMode == CAN_CS_STARTED) {
                CanIf_Controllers[controllerId].TxConfirmed = CANIF_NO_NOTIFICATION;
            } else {
                CanIf_StopTxPath(controllerId);
            }
            SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0();

            if (ControllerMode != CAN_CS_STARTED) {
                CanIf_FailOutstandingTx(controllerId);
            }
            if (CanIf_ConfigPtr->ControllerModeIndication != NULL_PTR) {
                CanIf_ConfigPtr->ControllerModeIndication(controllerId, ControllerMode);
            }
        }
    }
}

Std_ReturnType CanIf_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    const CanIf_TxPduConfigType* cfg;

    if (CanIf_ConfigPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_TRIGGER_TRANSMIT, CANIF_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (TxPduId >= CanIf_ConfigPtr->TxPduCount) {
        CANIF_DET_REPORT(CANIF_SID_TRIGGER_TRANSMIT, CANIF_E_INVALID_TXPDUID);
        retVal = E_NOT_OK;
    } else if (PduInfoPtr == NULL_PTR) {
        CANIF_DET_REPORT(CANIF_SID_TRIGGER_TRANSMIT, CANIF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        cfg = &CanIf_ConfigPtr->TxPdus[TxPduId];
        if (cfg->TriggerTransmit == NULL_PTR) {
            retVal = E_NOT_OK;
        } else {
            retVal = cfg->TriggerTransmit(cfg->UpperPduId, PduInfoPtr);
        }
    }

    return retVal;
}
