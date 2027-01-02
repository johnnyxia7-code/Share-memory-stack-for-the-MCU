/**
 * @file    Can.c
 * @brief   CAN Driver (SWS_CANDriver) - hardware independent part.
 */
#include <string.h>

#include "Can.h"
#include "Can_Cfg.h"
#include "Can_Hw.h"
#include "CanIf_Cbk.h"
#include "SchM_Can.h"

#if (CAN_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define CAN_DET_REPORT(api, err)      ((void)Det_ReportError(CAN_MODULE_ID, 0u, (api), (err)))
#else
#define CAN_DET_REPORT(api, err)
#endif

/* Upper bound of frames taken from one controller per Can_MainFunction_Read /
 * Can_Isr_Rx call, so that a babbling node cannot lock up the caller.        */
#ifndef CAN_MAX_RX_FRAMES_PER_CALL
#define CAN_MAX_RX_FRAMES_PER_CALL    32u
#endif

#define CAN_INVALID_CONTROLLER        0xFFu

typedef struct {
    Can_ControllerStateType State;              /* mode the controller has reached      */
    Can_ControllerStateType Requested;          /* target of a transition in progress   */
    boolean                 TransitionPending;
    uint8                   InterruptDisableCount;
    uint8                   BaudrateIndex;
    uint8                   IrqMask;            /* event classes serviced by interrupt  */
} Can_ControllerRuntimeType;

typedef struct {
    boolean   Busy;                             /* frame handed to the port, not confirmed */
    PduIdType SwPduHandle;
} Can_TxObjectRuntimeType;

static const Can_ConfigType*     Can_ConfigPtr;                     /* NULL_PTR = CAN_UNINIT */
static Can_ControllerRuntimeType Can_Controllers[CAN_MAX_CONTROLLERS];
static Can_TxObjectRuntimeType   Can_TxObjects[CAN_MAX_HARDWARE_OBJECTS];

/* ------------------------------------------------------------------------- */
/* Local helpers                                                              */
/* ------------------------------------------------------------------------- */

/* Smallest valid CAN FD payload length that holds @p length bytes. */
static uint8 Can_FdRoundUp(uint8 length)
{
    uint8 retVal;
    boolean retDone = FALSE;
    static const uint8 steps[] = { 12u, 16u, 20u, 24u, 32u, 48u, 64u };

    if (length <= CAN_MAX_CLASSIC_DATA_LENGTH) {
        retVal = length;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < (uint8)sizeof(steps)); i++) {
            if (length <= steps[i]) {
                retVal = steps[i];
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = CAN_MAX_FD_DATA_LENGTH;
        }
    }

    return retVal;
}

static uint8 Can_ControllerOfChannel(uint8 HwChannel)
{
    uint8 retVal;
    boolean retDone = FALSE;

    if (Can_ConfigPtr != NULL_PTR) {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < Can_ConfigPtr->ControllerCount); i++) {
            if (Can_ConfigPtr->Controllers[i].HwChannel == HwChannel) {
                retVal = i;
                retDone = TRUE;
            }
        }
    }
    if (retDone == FALSE) {
        retVal = CAN_INVALID_CONTROLLER;
    }

    return retVal;
}

/* Number of hardware objects, never beyond the size of the run-time tables. */
static Can_HwHandleType Can_ObjectCount(void)
{
    return (Can_ConfigPtr->HardwareObjectCount < CAN_MAX_HARDWARE_OBJECTS)
               ? Can_ConfigPtr->HardwareObjectCount : (Can_HwHandleType)CAN_MAX_HARDWARE_OBJECTS;
}

/* Drops the bookkeeping of all frames that wait for a confirmation. */
static void Can_CancelPendingTx(uint8 Controller)
{
    const Can_HwHandleType count = Can_ObjectCount();
    Can_HwHandleType hoh;

    for (hoh = 0u; hoh < count; hoh++) {
        const Can_HardwareObjectConfigType* object = &Can_ConfigPtr->HardwareObjects[hoh];

        if ((object->ObjectType == CAN_OBJECT_TYPE_TRANSMIT) && (object->ControllerId == Controller)) {
            Can_TxObjects[hoh].Busy = FALSE;
        }
    }
}

static void Can_ProcessTx(uint8 Controller)
{
    const uint8            channel = Can_ConfigPtr->Controllers[Controller].HwChannel;
    const Can_HwHandleType count   = Can_ObjectCount();
    Can_HwHandleType hoh;

    for (hoh = 0u; hoh < count; hoh++) {
        const Can_HardwareObjectConfigType* object = &Can_ConfigPtr->HardwareObjects[hoh];
        boolean   confirm = FALSE;
        PduIdType handle  = 0u;

        if ((object->ObjectType != CAN_OBJECT_TYPE_TRANSMIT) || (object->ControllerId != Controller)) {
            continue;
        }
        if (Can_TxObjects[hoh].Busy == FALSE) {
            continue;
        }
        if (Can_Hw_PollTxDone(channel, object->HwMailbox) == FALSE) {
            continue;
        }
        SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
        if (Can_TxObjects[hoh].Busy != FALSE) {
            Can_TxObjects[hoh].Busy = FALSE;
            handle  = Can_TxObjects[hoh].SwPduHandle;
            confirm = TRUE;
        }
        SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
        if (confirm != FALSE) {
            CanIf_TxConfirmation(handle);
        }
    }
}

static void Can_ProcessRx(uint8 Controller)
{
    const uint8            channel = Can_ConfigPtr->Controllers[Controller].HwChannel;
    const Can_HwHandleType count   = Can_ObjectCount();
    Can_HwFrameType frame;
    uint8           budget = CAN_MAX_RX_FRAMES_PER_CALL;

    while ((budget > 0u) && (Can_Hw_PollRx(channel, &frame) != FALSE)) {
        Can_HwHandleType hoh;

        budget--;
        if (Can_Controllers[Controller].State != CAN_CS_STARTED) {
            continue;                       /* not participating: discard */
        }
        for (hoh = 0u; hoh < count; hoh++) {
            const Can_HardwareObjectConfigType* object = &Can_ConfigPtr->HardwareObjects[hoh];
            const Can_IdType relevant = frame.id & (CAN_ID_EXTENDED_FLAG | CAN_ID_EXTENDED_MASK);

            if ((object->ObjectType == CAN_OBJECT_TYPE_RECEIVE) && (object->ControllerId == Controller) &&
                ((relevant & object->FilterMask) == (object->FilterCode & object->FilterMask))) {
                Can_HwType  mailbox;
                PduInfoType info;

                mailbox.CanId        = frame.id;
                mailbox.Hoh          = hoh;
                mailbox.ControllerId = Controller;
                info.SduDataPtr      = frame.data;
                info.MetaDataPtr     = NULL_PTR;
                info.SduLength       = frame.length;
                CanIf_RxIndication(&mailbox, &info);
                break;                      /* first matching hardware object wins */
            }
        }
    }
}

static void Can_ProcessBusOff(uint8 Controller)
{
    const uint8 channel = Can_ConfigPtr->Controllers[Controller].HwChannel;

    if (Can_Hw_PollBusOff(channel) == FALSE) {
        /* nothing to do */
    } else {
        SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
        Can_Controllers[Controller].State             = CAN_CS_STOPPED;
        Can_Controllers[Controller].Requested         = CAN_CS_STOPPED;
        Can_Controllers[Controller].TransitionPending = FALSE;
        Can_CancelPendingTx(Controller);
        SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
        /* Make sure the controller stays off the bus until it is restarted. */
        (void)Can_Hw_RequestMode(channel, CAN_CS_STOPPED);
        CanIf_ControllerBusOff(Controller);
    }
}

static boolean Can_ConfigIsValid(const Can_ConfigType* Config)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((Config == NULL_PTR) || (Config->Controllers == NULL_PTR) || (Config->ControllerCount == 0u) ||
        (Config->ControllerCount > CAN_MAX_CONTROLLERS) ||
        (Config->HardwareObjectCount > CAN_MAX_HARDWARE_OBJECTS) ||
        ((Config->HardwareObjectCount > 0u) && (Config->HardwareObjects == NULL_PTR))) {
        retVal = FALSE;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < Config->ControllerCount); i++) {
            const Can_ControllerConfigType* controller = &Config->Controllers[i];

            if ((controller->BaudrateConfigs == NULL_PTR) || (controller->BaudrateConfigCount == 0u) ||
                (controller->DefaultBaudrateIndex >= controller->BaudrateConfigCount)) {
                retVal = FALSE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            Can_HwHandleType hoh;

            for (hoh = 0u; (retDone == FALSE) && (hoh < Config->HardwareObjectCount); hoh++) {
                if (Config->HardwareObjects[hoh].ControllerId >= Config->ControllerCount) {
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

void Can_Init(const Can_ConfigType* Config)
{
    boolean retDone = FALSE;
    Can_HwHandleType hoh;
    uint8 i;

    if (Can_ConfigPtr != NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_INIT, CAN_E_TRANSITION);
    } else if (Can_ConfigIsValid(Config) == FALSE) {
        CAN_DET_REPORT(CAN_SID_INIT, CAN_E_INIT_FAILED);
    } else {
        for (i = 0u; (retDone == FALSE) && (i < Config->ControllerCount); i++) {
            const Can_ControllerConfigType* controller = &Config->Controllers[i];
            Can_ControllerRuntimeType*      runtime    = &Can_Controllers[i];

            if (Can_Hw_Init(controller->HwChannel,
                            &controller->BaudrateConfigs[controller->DefaultBaudrateIndex]) != E_OK) {
                CAN_DET_REPORT(CAN_SID_INIT, CAN_E_INIT_FAILED);
                retDone = TRUE;
            } else {
                runtime->State                 = CAN_CS_STOPPED;
                runtime->Requested             = CAN_CS_STOPPED;
                runtime->TransitionPending     = FALSE;
                runtime->InterruptDisableCount = 0u;
                runtime->BaudrateIndex         = controller->DefaultBaudrateIndex;
                runtime->IrqMask               = 0u;
                if (controller->RxProcessing == CAN_PROCESSING_INTERRUPT) {
                    runtime->IrqMask |= CAN_HW_EVENT_RX;
                }
                if (controller->TxProcessing == CAN_PROCESSING_INTERRUPT) {
                    runtime->IrqMask |= CAN_HW_EVENT_TX;
                }
                if (controller->BusOffProcessing == CAN_PROCESSING_INTERRUPT) {
                    runtime->IrqMask |= CAN_HW_EVENT_BUSOFF;
                }
            }
        }
        if (retDone == FALSE) {
            for (hoh = 0u; hoh < Config->HardwareObjectCount; hoh++) {
                const Can_HardwareObjectConfigType* object = &Config->HardwareObjects[hoh];

                Can_TxObjects[hoh].Busy        = FALSE;
                Can_TxObjects[hoh].SwPduHandle = 0u;
                if (object->ObjectType == CAN_OBJECT_TYPE_RECEIVE) {
                    Can_Hw_SetRxFilter(Config->Controllers[object->ControllerId].HwChannel, object->HwMailbox,
                                       object->FilterCode, object->FilterMask);
                }
            }
            Can_ConfigPtr = Config;
            for (i = 0u; i < Config->ControllerCount; i++) {
                if (Can_Controllers[i].IrqMask != 0u) {
                    Can_Hw_EnableInterrupts(Config->Controllers[i].HwChannel, Can_Controllers[i].IrqMask);
                }
            }
        }
    }
}

void Can_DeInit(void)
{
    boolean retDone = FALSE;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_DEINIT, CAN_E_UNINIT);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < Can_ConfigPtr->ControllerCount); i++) {
            if (Can_Controllers[i].State == CAN_CS_STARTED) {
                CAN_DET_REPORT(CAN_SID_DEINIT, CAN_E_TRANSITION);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; i < Can_ConfigPtr->ControllerCount; i++) {
                Can_Hw_DisableInterrupts(Can_ConfigPtr->Controllers[i].HwChannel);
                Can_Hw_DeInit(Can_ConfigPtr->Controllers[i].HwChannel);
                Can_Controllers[i].State = CAN_CS_UNINIT;
            }
            Can_ConfigPtr = NULL_PTR;
        }
    }
}

void Can_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_GET_VERSION_INFO, CAN_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = CAN_VENDOR_ID;
        versioninfo->moduleID         = CAN_MODULE_ID;
        versioninfo->sw_major_version = CAN_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = CAN_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = CAN_SW_PATCH_VERSION;
    }
}

Std_ReturnType Can_SetBaudrate(uint8 Controller, uint16 BaudRateConfigID)
{
    Std_ReturnType retVal;
    const Can_ControllerConfigType* controller;
    uint8 i;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_SET_BAUDRATE, CAN_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Controller >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_SET_BAUDRATE, CAN_E_PARAM_CONTROLLER);
        retVal = E_NOT_OK;
    } else {
        controller = &Can_ConfigPtr->Controllers[Controller];
        for (i = 0u; i < controller->BaudrateConfigCount; i++) {
            if (controller->BaudrateConfigs[i].BaudRateConfigId == BaudRateConfigID) {
                break;
            }
        }
        if (i >= controller->BaudrateConfigCount) {
            CAN_DET_REPORT(CAN_SID_SET_BAUDRATE, CAN_E_PARAM_BAUDRATE);
            retVal = E_NOT_OK;
        } else if (Can_Controllers[Controller].State != CAN_CS_STOPPED) {
            retVal = E_NOT_OK;                    /* bit timing can only change while stopped */
        } else if (Can_Hw_SetBaudrate(controller->HwChannel, &controller->BaudrateConfigs[i]) != E_OK) {
            retVal = E_NOT_OK;
        } else {
            Can_Controllers[Controller].BaudrateIndex = i;
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Can_SetControllerMode(uint8 Controller, Can_ControllerStateType Transition)
{
    Std_ReturnType retVal;
    Can_ControllerRuntimeType* runtime;
    uint8   channel;
    boolean valid;
    boolean notify = FALSE;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_SET_CONTROLLER_MODE, CAN_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Controller >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_SET_CONTROLLER_MODE, CAN_E_PARAM_CONTROLLER);
        retVal = E_NOT_OK;
    } else {
        runtime = &Can_Controllers[Controller];
        channel = Can_ConfigPtr->Controllers[Controller].HwChannel;

        switch (Transition) {
            case CAN_CS_STARTED:
                valid = (boolean)(runtime->State == CAN_CS_STOPPED);
                break;
            case CAN_CS_STOPPED:
                valid = (boolean)((runtime->State == CAN_CS_STARTED) || (runtime->State == CAN_CS_STOPPED) ||
                                  (runtime->State == CAN_CS_SLEEP));
                break;
            case CAN_CS_SLEEP:
                valid = (boolean)((runtime->State == CAN_CS_STOPPED) || (runtime->State == CAN_CS_SLEEP));
                break;
            default:
                valid = FALSE;
                break;
        }
        if (valid == FALSE) {
            CAN_DET_REPORT(CAN_SID_SET_CONTROLLER_MODE, CAN_E_TRANSITION);
            retVal = E_NOT_OK;
        } else {
            if (Transition != CAN_CS_STARTED) {
                /* Leaving the bus: frames still in the mailboxes are cancelled without confirmation. */
                SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
                Can_CancelPendingTx(Controller);
                SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
            }
            if (Can_Hw_RequestMode(channel, Transition) != E_OK) {
                retVal = E_NOT_OK;
            } else {
                SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
                runtime->Requested = Transition;
                if (Can_Hw_GetMode(channel) == Transition) {
                    runtime->State             = Transition;
                    runtime->TransitionPending = FALSE;
                    notify                     = TRUE;
                } else {
                    runtime->TransitionPending = TRUE;      /* completed by Can_MainFunction_Mode() */
                }
                SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();

                if (notify != FALSE) {
                    CanIf_ControllerModeIndication(Controller, Transition);
                }
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

void Can_DisableControllerInterrupts(uint8 Controller)
{
    boolean mask = FALSE;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_DISABLE_CONTROLLER_INTERRUPTS, CAN_E_UNINIT);
    } else if (Controller >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_DISABLE_CONTROLLER_INTERRUPTS, CAN_E_PARAM_CONTROLLER);
    } else {
        SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
        if (Can_Controllers[Controller].InterruptDisableCount < 0xFFu) {
            Can_Controllers[Controller].InterruptDisableCount++;
        }
        if (Can_Controllers[Controller].InterruptDisableCount == 1u) {
            mask = TRUE;
        }
        SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
        if (mask != FALSE) {
            Can_Hw_DisableInterrupts(Can_ConfigPtr->Controllers[Controller].HwChannel);
        }
    }
}

void Can_EnableControllerInterrupts(uint8 Controller)
{
    boolean unmask = FALSE;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_ENABLE_CONTROLLER_INTERRUPTS, CAN_E_UNINIT);
    } else if (Controller >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_ENABLE_CONTROLLER_INTERRUPTS, CAN_E_PARAM_CONTROLLER);
    } else {
        SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
        if (Can_Controllers[Controller].InterruptDisableCount > 0u) {
            Can_Controllers[Controller].InterruptDisableCount--;
            if (Can_Controllers[Controller].InterruptDisableCount == 0u) {
                unmask = TRUE;
            }
        }
        SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
        if ((unmask != FALSE) && (Can_Controllers[Controller].IrqMask != 0u)) {
            Can_Hw_EnableInterrupts(Can_ConfigPtr->Controllers[Controller].HwChannel,
                                    Can_Controllers[Controller].IrqMask);
        }
    }
}

Std_ReturnType Can_GetControllerErrorState(uint8 ControllerId, Can_ErrorStateType* ErrorStatePtr)
{
    Std_ReturnType retVal;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_ERROR_STATE, CAN_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ControllerId >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_ERROR_STATE, CAN_E_PARAM_CONTROLLER);
        retVal = E_NOT_OK;
    } else if (ErrorStatePtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_ERROR_STATE, CAN_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *ErrorStatePtr = Can_Hw_GetErrorState(Can_ConfigPtr->Controllers[ControllerId].HwChannel);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Can_GetControllerMode(uint8 Controller, Can_ControllerStateType* ControllerModePtr)
{
    Std_ReturnType retVal;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_MODE, CAN_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Controller >= Can_ConfigPtr->ControllerCount) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_MODE, CAN_E_PARAM_CONTROLLER);
        retVal = E_NOT_OK;
    } else if (ControllerModePtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_GET_CONTROLLER_MODE, CAN_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *ControllerModePtr = Can_Controllers[Controller].State;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Can_Write(Can_HwHandleType Hth, const Can_PduType* PduInfo)
{
    Std_ReturnType retVal;
    const Can_HardwareObjectConfigType* object;
    Can_HwFrameType frame;
    Std_ReturnType  result;
    boolean         busy;
    uint8           channel;

    if (Can_ConfigPtr == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_WRITE, CAN_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((Hth >= Can_ConfigPtr->HardwareObjectCount) ||
        (Can_ConfigPtr->HardwareObjects[Hth].ObjectType != CAN_OBJECT_TYPE_TRANSMIT)) {
        CAN_DET_REPORT(CAN_SID_WRITE, CAN_E_PARAM_HANDLE);
        retVal = E_NOT_OK;
    } else if (PduInfo == NULL_PTR) {
        CAN_DET_REPORT(CAN_SID_WRITE, CAN_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        object = &Can_ConfigPtr->HardwareObjects[Hth];
        if ((PduInfo->length > CAN_MAX_FD_DATA_LENGTH) ||
            ((PduInfo->length > CAN_MAX_CLASSIC_DATA_LENGTH) && ((PduInfo->id & CAN_ID_FD_FLAG) == 0u))) {
            CAN_DET_REPORT(CAN_SID_WRITE, CAN_E_PARAM_DATA_LENGTH);
            retVal = E_NOT_OK;
        } else if ((PduInfo->sdu == NULL_PTR) && (object->TriggerTransmitEnable == FALSE)) {
            CAN_DET_REPORT(CAN_SID_WRITE, CAN_E_PARAM_POINTER);
            retVal = E_NOT_OK;
        } else if (Can_Controllers[object->ControllerId].State != CAN_CS_STARTED) {
            retVal = E_NOT_OK;
        } else {
            /* Claim the mailbox before the port is touched: the confirmation may
             * arrive (interrupt) before Can_Hw_Transmit() has returned.              */
            SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
            busy = Can_TxObjects[Hth].Busy;
            if (busy == FALSE) {
                Can_TxObjects[Hth].Busy        = TRUE;
                Can_TxObjects[Hth].SwPduHandle = PduInfo->swPduHandle;
            }
            SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
            if (busy != FALSE) {
                retVal = CAN_BUSY;
            } else {
                frame.id     = PduInfo->id;
                frame.length = PduInfo->length;
                if (PduInfo->sdu != NULL_PTR) {
                    if (PduInfo->length > 0u) {
                        (void)memcpy(frame.data, PduInfo->sdu, PduInfo->length);
                    }
                    result = E_OK;
                } else {
                    PduInfoType info;

                    info.SduDataPtr  = frame.data;
                    info.MetaDataPtr = NULL_PTR;
                    info.SduLength   = PduInfo->length;
                    result = CanIf_TriggerTransmit(PduInfo->swPduHandle, &info);
                    if ((result == E_OK) && (info.SduLength <= PduInfo->length)) {
                        frame.length = (uint8)info.SduLength;
                    } else {
                        result = E_NOT_OK;
                    }
                }

                if (result == E_OK) {
                    if ((frame.id & CAN_ID_FD_FLAG) != 0u) {
                        const uint8 padded = Can_FdRoundUp(frame.length);

                        if (padded > frame.length) {
                            (void)memset(&frame.data[frame.length], object->FdPaddingValue,
                                         (size_t)padded - (size_t)frame.length);
                            frame.length = padded;
                        }
                    }
                    channel = Can_ConfigPtr->Controllers[object->ControllerId].HwChannel;
                    result  = Can_Hw_Transmit(channel, object->HwMailbox, &frame);
                }

                if (result != E_OK) {
                    SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
                    Can_TxObjects[Hth].Busy = FALSE;
                    SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
                    retVal = (result == CAN_BUSY) ? (Std_ReturnType)CAN_BUSY : (Std_ReturnType)E_NOT_OK;
                } else {
                    retVal = E_OK;
                }
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Scheduled functions                                                        */
/* ------------------------------------------------------------------------- */

void Can_MainFunction_Write(void)
{
    if (Can_ConfigPtr == NULL_PTR) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < Can_ConfigPtr->ControllerCount; i++) {
            if (Can_ConfigPtr->Controllers[i].TxProcessing == CAN_PROCESSING_POLLING) {
                Can_ProcessTx(i);
            }
        }
    }
}

void Can_MainFunction_Read(void)
{
    if (Can_ConfigPtr == NULL_PTR) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < Can_ConfigPtr->ControllerCount; i++) {
            if (Can_ConfigPtr->Controllers[i].RxProcessing == CAN_PROCESSING_POLLING) {
                Can_ProcessRx(i);
            }
        }
    }
}

void Can_MainFunction_BusOff(void)
{
    if (Can_ConfigPtr == NULL_PTR) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < Can_ConfigPtr->ControllerCount; i++) {
            if (Can_ConfigPtr->Controllers[i].BusOffProcessing == CAN_PROCESSING_POLLING) {
                Can_ProcessBusOff(i);
            }
        }
    }
}

void Can_MainFunction_Wakeup(void)
{
    /* Wake-up by bus is not supported: a sleeping controller is woken by
     * Can_SetControllerMode(CAN_CS_STOPPED).                                 */
}

void Can_MainFunction_Mode(void)
{
    if (Can_ConfigPtr == NULL_PTR) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < Can_ConfigPtr->ControllerCount; i++) {
            Can_ControllerRuntimeType* runtime = &Can_Controllers[i];
            Can_ControllerStateType    reached = CAN_CS_UNINIT;
            boolean                    notify  = FALSE;

            if (runtime->TransitionPending == FALSE) {
                continue;
            }
            if (Can_Hw_GetMode(Can_ConfigPtr->Controllers[i].HwChannel) != runtime->Requested) {
                continue;
            }
            SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0();
            if (runtime->TransitionPending != FALSE) {
                runtime->TransitionPending = FALSE;
                runtime->State             = runtime->Requested;
                reached                    = runtime->State;
                notify                     = TRUE;
            }
            SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0();
            if (notify != FALSE) {
                CanIf_ControllerModeIndication(i, reached);
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Interrupt entry points (called by the port)                                */
/* ------------------------------------------------------------------------- */

void Can_Isr_Rx(uint8 HwChannel)
{
    const uint8 controller = Can_ControllerOfChannel(HwChannel);

    if (controller != CAN_INVALID_CONTROLLER) {
        Can_ProcessRx(controller);
    }
}

void Can_Isr_Tx(uint8 HwChannel)
{
    const uint8 controller = Can_ControllerOfChannel(HwChannel);

    if (controller != CAN_INVALID_CONTROLLER) {
        Can_ProcessTx(controller);
    }
}

void Can_Isr_BusOff(uint8 HwChannel)
{
    const uint8 controller = Can_ControllerOfChannel(HwChannel);

    if (controller != CAN_INVALID_CONTROLLER) {
        Can_ProcessBusOff(controller);
    }
}
