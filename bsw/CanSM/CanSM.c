/**
 * @file    CanSM.c
 * @brief   CAN State Manager (SWS_CANStateManager).
 *
 * Network state machine (CANSM_BSM) with its sub state machines:
 *
 *   S_PRE_NOCOM       S_CC_STOPPED -> S_CC_SLEEP                       -> S_NOCOM
 *   WUVALIDATION      S_CC_STOPPED -> S_CC_STARTED -> WAIT_LEAVE
 *   S_PRE_FULLCOM     S_CC_STOPPED -> S_CC_STARTED                     -> S_FULLCOM
 *   S_FULLCOM         S_BUS_OFF_CHECK <-> S_NO_BUS_OFF
 *                     bus-off: S_RESTART_CC -> S_TX_OFF -> S_BUS_OFF_CHECK
 *                     Tx timeout: S_CC_STOPPED -> S_CC_STARTED -> S_NO_BUS_OFF
 *   S_SILENTCOM_BOR   S_RESTART_CC                                     -> S_SILENTCOM
 *
 * Every transition runs in CanSM_MainFunction().  Controller mode changes are
 * requested through the CanIf and are complete when all controllers of the
 * network indicated the mode; in addition to the mode indication callback the
 * controller mode is polled while a request is pending, so a missing callback
 * cannot stall the network.  A request that is not answered within
 * CanSMModeRequestRepetitionTime is repeated without limit;
 * CANSM_E_MODE_REQUEST_TIMEOUT is reported each time
 * CanSMModeRequestRepetitionMax repetitions were exceeded.
 */
#include "CanSM.h"
#include "CanSM_Cfg.h"
#include "SchM_CanSM.h"
#include "CanIf.h"
#include "ComM_BusSM.h"
#include "BswM_CanSM.h"
#include "Det.h"

#if (CANSM_DEM_EVENT_REPORTING == STD_ON)
#include "Dem.h"
#endif

#if (CANSM_DEV_ERROR_DETECT == STD_ON)
#define CANSM_DET_REPORT(api, err)   ((void)Det_ReportError(CANSM_MODULE_ID, 0u, (api), (err)))
#else
#define CANSM_DET_REPORT(api, err)
#endif

#define CANSM_INVALID_INDEX                 0xFFu
/* Upper bound of state changes handled within one main function call. */
#define CANSM_MAX_TRANSITIONS_PER_CALL      6u

typedef enum {
    CANSM_BSM_S_NOT_INITIALIZED = 0,
    CANSM_BSM_S_PRE_NOCOM,
    CANSM_BSM_S_NOCOM,
    CANSM_BSM_WUVALIDATION,
    CANSM_BSM_S_PRE_FULLCOM,
    CANSM_BSM_S_FULLCOM,
    CANSM_BSM_S_SILENTCOM,
    CANSM_BSM_S_SILENTCOM_BOR
} CanSM_BsmStateType;

typedef enum {
    CANSM_SUB_NONE = 0,
    CANSM_SUB_CC_STOPPED,
    CANSM_SUB_CC_SLEEP,
    CANSM_SUB_CC_STARTED,
    CANSM_SUB_WAIT_WUVALIDATION_LEAVE,
    CANSM_SUB_BUS_OFF_CHECK,
    CANSM_SUB_NO_BUS_OFF,
    CANSM_SUB_RESTART_CC,
    CANSM_SUB_TX_OFF,
    CANSM_SUB_TXTO_CC_STOPPED,
    CANSM_SUB_TXTO_CC_STARTED
} CanSM_SubStateType;

/* Triggers latched by the API and the CanIf callbacks, consumed by the main function. */
typedef struct {
    boolean BusOff;
    boolean TxTimeout;
    boolean WakeupStart;
    boolean WakeupStop;
} CanSM_TriggerType;

typedef struct {
    CanSM_BsmStateType      State;
    CanSM_SubStateType      SubState;
    ComM_ModeType           CurrentMode;            /* SWS_CanSM_00266                              */
    ComM_ModeType           RequestedMode;          /* latest accepted request (SWS_CanSM_00635)    */
    boolean                 RequestPresent;
    boolean                 InitialTransitionDone;  /* S_NOCOM reached after CanSM_Init             */
    CanSM_TriggerType       Latched;
    boolean                 ModeRequestWaiting;     /* requests accepted, mode indications pending  */
    uint32                  ModeRequestTimer;
    uint8                   ModeRequestRepetitions;
    uint32                  BorTimer;               /* remaining Tx-off time after the last bus-off */
    uint32                  TxEnsuredTimer;         /* remaining time until bus-off counts as gone  */
    uint8                   BusOffCounter;          /* level 1 recoveries without success           */
    Can_ControllerStateType ControllerModes[CANSM_MAX_CONTROLLERS_PER_NETWORK];   /* SWS_CanSM_00638 */
} CanSM_NetworkRuntimeType;

static const CanSM_ConfigType*  CanSM_ConfigPtr;
static boolean                  CanSM_Initialized = FALSE;
static boolean                  CanSM_EcuPassive  = FALSE;
static CanSM_NetworkRuntimeType CanSM_Networks[CANSM_MAX_NETWORKS];

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static uint8 CanSM_FindNetwork(NetworkHandleType network)
{
    uint8 retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < CanSM_ConfigPtr->NumNetworks); i++) {
        if (CanSM_ConfigPtr->Networks[i].ComMNetworkHandle == network) {
            retVal = i;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = CANSM_INVALID_INDEX;
    }

    return retVal;
}

/* Finds the network and the position of a controller; TRUE if it is configured. */
static boolean CanSM_FindController(uint8 ControllerId, uint8* NetworkIndex, uint8* ControllerIndex)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 n;
    uint8 c;

    for (n = 0u; (retDone == FALSE) && (n < CanSM_ConfigPtr->NumNetworks); n++) {
        const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[n];

        for (c = 0u; (retDone == FALSE) && (c < cfg->NumControllers); c++) {
            if (cfg->ControllerIds[c] == ControllerId) {
                *NetworkIndex    = n;
                *ControllerIndex = c;
                retVal = TRUE;
                retDone = TRUE;
            }
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* Checks initialisation and network handle; returns the index or CANSM_INVALID_INDEX. */
static uint8 CanSM_CheckNetwork(NetworkHandleType network, uint8 ApiId)
{
    uint8 retVal;

    (void)ApiId;
    if (CanSM_Initialized == FALSE) {
        CANSM_DET_REPORT(ApiId, CANSM_E_UNINIT);
        retVal = CANSM_INVALID_INDEX;
    } else {
        uint8 index;

        index = CanSM_FindNetwork(network);
        if (index == CANSM_INVALID_INDEX) {
            CANSM_DET_REPORT(ApiId, CANSM_E_INVALID_NETWORK_HANDLE);
        }
        retVal = index;
    }

    return retVal;
}

static void CanSM_SetSubState(uint8 Index, CanSM_SubStateType SubState)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];

    rt->SubState               = SubState;
    rt->ModeRequestWaiting     = FALSE;
    rt->ModeRequestRepetitions = 0u;
}

static void CanSM_ReportBusOffEvent(uint8 Index, boolean Passed)
{
#if (CANSM_DEM_EVENT_REPORTING == STD_ON)
    uint16 eventId = CanSM_ConfigPtr->Networks[Index].BusOffEventId;

    if (eventId != CANSM_NO_DEM_EVENT) {
        (void)Dem_SetEventStatus((Dem_EventIdType)eventId,
                                 (Passed == TRUE) ? DEM_EVENT_STATUS_PASSED : DEM_EVENT_STATUS_PREFAILED);
    }
#else
    (void)Index;
    (void)Passed;
#endif
}

static void CanSM_SetPduMode(uint8 Index, CanIf_PduModeType PduMode)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    uint8 c;

    for (c = 0u; c < cfg->NumControllers; c++) {
        (void)CanIf_SetPduMode(cfg->ControllerIds[c], PduMode);
    }
}

/* PDU mode of a network in full communication (SWS_CanSM_00539, 00647). */
static CanIf_PduModeType CanSM_TxOnPduMode(void)
{
    return (CanSM_EcuPassive == TRUE) ? CANIF_TX_OFFLINE_ACTIVE : CANIF_ONLINE;
}

/* ------------------------------------------------------------------------- */
/* Controller mode requests                                                   */
/* ------------------------------------------------------------------------- */
static boolean CanSM_AllControllersIn(uint8 Index, Can_ControllerStateType Mode)
{
    boolean retVal;
    boolean retDone = FALSE;
    const CanSM_NetworkConfigType*  cfg = &CanSM_ConfigPtr->Networks[Index];
    const CanSM_NetworkRuntimeType* rt  = &CanSM_Networks[Index];
    uint8 c;

    for (c = 0u; (retDone == FALSE) && (c < cfg->NumControllers); c++) {
        if (rt->ControllerModes[c] != Mode) {
            retVal = FALSE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = TRUE;
    }

    return retVal;
}

/* Reads the controller modes back from the CanIf (fallback for missing mode indications). */
static void CanSM_PollControllerModes(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];
    uint8 c;

    for (c = 0u; c < cfg->NumControllers; c++) {
        Can_ControllerStateType mode = CAN_CS_UNINIT;

        if ((CanIf_GetControllerMode(cfg->ControllerIds[c], &mode) == E_OK) && (mode != CAN_CS_UNINIT)) {
            SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
            rt->ControllerModes[c] = mode;
            SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
        }
    }
}

static void CanSM_CountRepetition(uint8 Index)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];

    rt->ModeRequestRepetitions++;
    if (rt->ModeRequestRepetitions > CanSM_ConfigPtr->ModeRequestRepetitionMax) {
        rt->ModeRequestRepetitions = 0u;
        (void)Det_ReportRuntimeError(CANSM_MODULE_ID, 0u, CANSM_SID_MAIN_FUNCTION,
                                     CANSM_E_MODE_REQUEST_TIMEOUT);          /* SWS_CanSM_00385 */
    }
}

/**
 * DO_SET_CC_MODE_<Target> with its guard and its INDICATED / TIMEOUT triggers.
 * @return TRUE once every controller of the network is in the target mode.
 */
static boolean CanSM_DriveControllers(uint8 Index, Can_ControllerStateType Target)
{
    boolean retVal;
    boolean retDone = FALSE;
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];
    boolean accepted = TRUE;

    if (rt->ModeRequestWaiting == TRUE) {
        /* S_..._WAIT: T_..._INDICATED or T_..._TIMEOUT */
        CanSM_PollControllerModes(Index);
        if (CanSM_AllControllersIn(Index, Target) == TRUE) {
            rt->ModeRequestWaiting     = FALSE;
            rt->ModeRequestRepetitions = 0u;
            retVal = TRUE;
            retDone = TRUE;
        } else if (rt->ModeRequestTimer > 0u) {
            retVal = FALSE;
            retDone = TRUE;
        } else {
            rt->ModeRequestWaiting = FALSE;
            CanSM_CountRepetition(Index);
        }
    } else if (CanSM_AllControllersIn(Index, Target) == TRUE) {
        rt->ModeRequestRepetitions = 0u;
        retVal = TRUE;
        retDone = TRUE;
    } else {
        /* nothing to do */
    }
    if (retDone == FALSE) {
        uint8 c;

        for (c = 0u; c < cfg->NumControllers; c++) {
            if (rt->ControllerModes[c] != Target) {
                if (CanIf_SetControllerMode(cfg->ControllerIds[c], Target) != E_OK) {
                    accepted = FALSE;
                }
            }
        }

        if (accepted == TRUE) {
            /* The CanIf may have indicated the new mode synchronously. */
            CanSM_PollControllerModes(Index);
            if (CanSM_AllControllersIn(Index, Target) == TRUE) {
                rt->ModeRequestRepetitions = 0u;
                retVal = TRUE;
                retDone = TRUE;
            } else {
                rt->ModeRequestWaiting = TRUE;
                rt->ModeRequestTimer   = CanSM_ConfigPtr->ModeRequestRepetitionTime;
            }
        } else {
            /* Guard not passed: the request is repeated in the next cycle. */
            CanSM_CountRepetition(Index);
        }
        if (retDone == FALSE) {
            retVal = FALSE;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Effects                                                                    */
/* ------------------------------------------------------------------------- */
static void CanSM_EffectPreNoCom(uint8 Index)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];

    BswM_CanSM_CurrentState(CanSM_ConfigPtr->Networks[Index].ComMNetworkHandle,
                            CANSM_BSWM_NO_COMMUNICATION);                    /* SWS_CanSM_00431 */
    rt->State = CANSM_BSM_S_PRE_NOCOM;
    CanSM_SetSubState(Index, CANSM_SUB_CC_STOPPED);
}

static void CanSM_EffectNoCom(uint8 Index)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];

    rt->CurrentMode           = COMM_NO_COMMUNICATION;                       /* SWS_CanSM_00430 */
    rt->InitialTransitionDone = TRUE;
    rt->State                 = CANSM_BSM_S_NOCOM;
    CanSM_SetSubState(Index, CANSM_SUB_NONE);
    if ((rt->RequestPresent == TRUE) && (rt->RequestedMode == COMM_NO_COMMUNICATION)) {
        ComM_BusSM_ModeIndication(CanSM_ConfigPtr->Networks[Index].ComMNetworkHandle,
                                  COMM_NO_COMMUNICATION);                    /* SWS_CanSM_00651 */
    }
}

/* E_FULL_COM, E_SILENT_TO_FULL_COM */
static void CanSM_EffectFullCom(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];

    CanSM_SetPduMode(Index, CanSM_TxOnPduMode());                            /* SWS_CanSM_00539, 00647 */
    rt->CurrentMode = COMM_FULL_COMMUNICATION;
    ComM_BusSM_ModeIndication(cfg->ComMNetworkHandle, COMM_FULL_COMMUNICATION);          /* SWS_CanSM_00435 */
    BswM_CanSM_CurrentState(cfg->ComMNetworkHandle, CANSM_BSWM_FULL_COMMUNICATION);      /* SWS_CanSM_00540 */

    rt->State          = CANSM_BSM_S_FULLCOM;
    rt->BusOffCounter  = 0u;
    rt->TxEnsuredTimer = cfg->BorTimeTxEnsured;
    CanSM_SetSubState(Index, CANSM_SUB_BUS_OFF_CHECK);
}

static void CanSM_EffectFullToSilentCom(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];
    boolean controllersStopped = (boolean)((rt->SubState == CANSM_SUB_RESTART_CC) ||
                                           (rt->SubState == CANSM_SUB_TXTO_CC_STOPPED) ||
                                           (rt->SubState == CANSM_SUB_TXTO_CC_STARTED));

    BswM_CanSM_CurrentState(cfg->ComMNetworkHandle, CANSM_BSWM_SILENT_COMMUNICATION);    /* SWS_CanSM_00434 */
    CanSM_SetPduMode(Index, CANIF_TX_OFFLINE);                                           /* SWS_CanSM_00541 */
    rt->CurrentMode = COMM_SILENT_COMMUNICATION;
    ComM_BusSM_ModeIndication(cfg->ComMNetworkHandle, COMM_SILENT_COMMUNICATION);        /* SWS_CanSM_00538 */

    if (controllersStopped == TRUE) {
        /* The request arrived while the controllers were being restarted:
         * finish the restart before the network listens silently.           */
        rt->State = CANSM_BSM_S_SILENTCOM_BOR;
        CanSM_SetSubState(Index, CANSM_SUB_RESTART_CC);
    } else {
        rt->State = CANSM_BSM_S_SILENTCOM;
        CanSM_SetSubState(Index, CANSM_SUB_NONE);
    }
}

/* E_BUS_OFF of S_FULLCOM */
static void CanSM_EffectBusOff(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];
    uint8 delay = 0u;
    uint8 c;

    BswM_CanSM_CurrentState(cfg->ComMNetworkHandle, CANSM_BSWM_BUS_OFF);                 /* SWS_CanSM_00508 */
    rt->CurrentMode = COMM_SILENT_COMMUNICATION;
    ComM_BusSM_ModeIndication(cfg->ComMNetworkHandle, COMM_SILENT_COMMUNICATION);        /* SWS_CanSM_00521 */
    CanSM_ReportBusOffEvent(Index, FALSE);                                               /* SWS_CanSM_00522 */

    /* The other controllers of the network are stopped as well (SWS_CanSM_00653). */
    for (c = 0u; c < cfg->NumControllers; c++) {
        if (rt->ControllerModes[c] != CAN_CS_STOPPED) {
            (void)CanIf_SetControllerMode(cfg->ControllerIds[c], CAN_CS_STOPPED);
        }
    }

    if (CanSM_ConfigPtr->GetBusOffDelay != NULL_PTR) {
        CanSM_ConfigPtr->GetBusOffDelay(cfg->ComMNetworkHandle, &delay);                 /* SWS_CanSM_00636 */
    }
    if (rt->BusOffCounter < cfg->BorCounterL1ToL2) {
        rt->BusOffCounter++;
        rt->BorTimer = cfg->BorTimeL1 + delay;                                           /* SWS_CanSM_00514 */
    } else {
        rt->BorTimer = cfg->BorTimeL2 + delay;                                           /* SWS_CanSM_00515 */
    }
    CanSM_SetSubState(Index, CANSM_SUB_RESTART_CC);
}

static void CanSM_EffectTxOn(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    CanSM_NetworkRuntimeType*      rt  = &CanSM_Networks[Index];

    CanSM_SetPduMode(Index, CanSM_TxOnPduMode());                                        /* SWS_CanSM_00516, 00648 */
    BswM_CanSM_CurrentState(cfg->ComMNetworkHandle, CANSM_BSWM_FULL_COMMUNICATION);      /* SWS_CanSM_00517 */
    rt->CurrentMode = COMM_FULL_COMMUNICATION;
    ComM_BusSM_ModeIndication(cfg->ComMNetworkHandle, COMM_FULL_COMMUNICATION);          /* SWS_CanSM_00518 */

    rt->TxEnsuredTimer = cfg->BorTimeTxEnsured;
    CanSM_SetSubState(Index, CANSM_SUB_BUS_OFF_CHECK);
}

/* G_BUS_OFF_PASSIVE */
static boolean CanSM_BusOffPassive(uint8 Index)
{
    const CanSM_NetworkConfigType* cfg = &CanSM_ConfigPtr->Networks[Index];
    boolean passive = TRUE;

    if (cfg->BorTxConfirmationPolling == TRUE) {
        uint8 c;

        for (c = 0u; c < cfg->NumControllers; c++) {
            if (CanIf_GetTxConfirmationState(cfg->ControllerIds[c]) != CANIF_TX_RX_NOTIFICATION) {
                passive = FALSE;                                                         /* SWS_CanSM_00497 */
            }
        }
    } else {
        passive = (boolean)(CanSM_Networks[Index].TxEnsuredTimer == 0u);                 /* SWS_CanSM_00496 */
    }
    return passive;
}

/* ------------------------------------------------------------------------- */
/* State machine                                                              */
/* ------------------------------------------------------------------------- */
static void CanSM_StateFullCom(uint8 Index, const CanSM_TriggerType* Trigger)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];

    switch (rt->SubState) {
    case CANSM_SUB_BUS_OFF_CHECK:
        if (Trigger->BusOff == TRUE) {
            CanSM_EffectBusOff(Index);
        } else if (Trigger->TxTimeout == TRUE) {
            CanSM_SetSubState(Index, CANSM_SUB_TXTO_CC_STOPPED);
        } else if (CanSM_BusOffPassive(Index) == TRUE) {
            CanSM_ReportBusOffEvent(Index, TRUE);                            /* SWS_CanSM_00498 */
            rt->BusOffCounter = 0u;
            CanSM_SetSubState(Index, CANSM_SUB_NO_BUS_OFF);
        } else {
            /* keep checking */
        }
        break;

    case CANSM_SUB_NO_BUS_OFF:
        if (Trigger->BusOff == TRUE) {
            CanSM_EffectBusOff(Index);
        } else if (Trigger->TxTimeout == TRUE) {
            CanSM_SetSubState(Index, CANSM_SUB_TXTO_CC_STOPPED);
        } else {
            /* nothing to do (chapter 7.2.23.15) */
        }
        break;

    case CANSM_SUB_RESTART_CC:
        if (CanSM_DriveControllers(Index, CAN_CS_STARTED) == TRUE) {
            /* E_TX_OFF: the CanIf keeps the Tx path offline after the restart */
            CanSM_SetSubState(Index, CANSM_SUB_TX_OFF);
        }
        break;

    case CANSM_SUB_TX_OFF:
        if (Trigger->BusOff == TRUE) {
            CanSM_SetSubState(Index, CANSM_SUB_RESTART_CC);   /* stopped again: restart, keep the timing */
        } else if (rt->BorTimer == 0u) {
            CanSM_EffectTxOn(Index);                                         /* G_TX_ON */
        } else {
            /* wait for CanSMBorTimeL1 / CanSMBorTimeL2 */
        }
        break;

    case CANSM_SUB_TXTO_CC_STOPPED:
        if (CanSM_DriveControllers(Index, CAN_CS_STOPPED) == TRUE) {
            CanSM_SetSubState(Index, CANSM_SUB_TXTO_CC_STARTED);
        }
        break;

    case CANSM_SUB_TXTO_CC_STARTED:
        if (CanSM_DriveControllers(Index, CAN_CS_STARTED) == TRUE) {
            CanSM_SetPduMode(Index, CanSM_TxOnPduMode());                    /* SWS_CanSM_00655 */
            CanSM_SetSubState(Index, CANSM_SUB_NO_BUS_OFF);
        }
        break;

    default:
        CanSM_SetSubState(Index, CANSM_SUB_BUS_OFF_CHECK);
        break;
    }
}

static void CanSM_Step(uint8 Index, const CanSM_TriggerType* Trigger)
{
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];
    boolean noComRequested  = (boolean)((rt->RequestPresent == TRUE) && (rt->RequestedMode == COMM_NO_COMMUNICATION));
    boolean fullRequested   = (boolean)((rt->RequestPresent == TRUE) && (rt->RequestedMode == COMM_FULL_COMMUNICATION));
    boolean silentRequested = (boolean)((rt->RequestPresent == TRUE) && (rt->RequestedMode == COMM_SILENT_COMMUNICATION));

    switch (rt->State) {
    case CANSM_BSM_S_PRE_NOCOM:
        if (rt->SubState == CANSM_SUB_CC_STOPPED) {
            if (CanSM_DriveControllers(Index, CAN_CS_STOPPED) == TRUE) {
                CanSM_SetSubState(Index, CANSM_SUB_CC_SLEEP);
            }
        } else if (CanSM_DriveControllers(Index, CAN_CS_SLEEP) == TRUE) {
            CanSM_EffectNoCom(Index);
        } else {
            /* wait for the controllers */
        }
        break;

    case CANSM_BSM_S_NOCOM:
        if (fullRequested == TRUE) {
            rt->State = CANSM_BSM_S_PRE_FULLCOM;                             /* SWS_CanSM_00425 */
            CanSM_SetSubState(Index, CANSM_SUB_CC_STOPPED);
        } else if (Trigger->WakeupStart == TRUE) {
            rt->State = CANSM_BSM_WUVALIDATION;                              /* SWS_CanSM_00607 */
            CanSM_SetSubState(Index, CANSM_SUB_CC_STOPPED);
        } else {
            /* stay in no communication */
        }
        break;

    case CANSM_BSM_WUVALIDATION:
        if (fullRequested == TRUE) {
            rt->State = CANSM_BSM_S_PRE_FULLCOM;
            CanSM_SetSubState(Index, CANSM_SUB_CC_STOPPED);
        } else if (Trigger->WakeupStop == TRUE) {
            CanSM_EffectPreNoCom(Index);                                     /* SWS_CanSM_00608 */
        } else if (rt->SubState == CANSM_SUB_CC_STOPPED) {
            if (CanSM_DriveControllers(Index, CAN_CS_STOPPED) == TRUE) {
                CanSM_SetSubState(Index, CANSM_SUB_CC_STARTED);
            }
        } else if (rt->SubState == CANSM_SUB_CC_STARTED) {
            if (CanSM_DriveControllers(Index, CAN_CS_STARTED) == TRUE) {
                CanSM_SetSubState(Index, CANSM_SUB_WAIT_WUVALIDATION_LEAVE);
            }
        } else {
            /* WAIT_WUVALIDATION_LEAVE: the controllers listen for the wake-up validation */
        }
        break;

    case CANSM_BSM_S_PRE_FULLCOM:
        if (noComRequested == TRUE) {
            CanSM_EffectPreNoCom(Index);
        } else if (rt->SubState == CANSM_SUB_CC_STOPPED) {
            if (CanSM_DriveControllers(Index, CAN_CS_STOPPED) == TRUE) {
                CanSM_SetSubState(Index, CANSM_SUB_CC_STARTED);
            }
        } else if (CanSM_DriveControllers(Index, CAN_CS_STARTED) == TRUE) {
            CanSM_EffectFullCom(Index);
        } else {
            /* wait for the controllers */
        }
        break;

    case CANSM_BSM_S_FULLCOM:
        if (noComRequested == TRUE) {
            CanSM_EffectPreNoCom(Index);                                     /* SWS_CanSM_00426 */
        } else if (silentRequested == TRUE) {
            CanSM_EffectFullToSilentCom(Index);                              /* SWS_CanSM_00499 */
        } else {
            CanSM_StateFullCom(Index, Trigger);
        }
        break;

    case CANSM_BSM_S_SILENTCOM:
        if (noComRequested == TRUE) {
            CanSM_EffectPreNoCom(Index);
        } else if (fullRequested == TRUE) {
            CanSM_EffectFullCom(Index);                                      /* SWS_CanSM_00550 */
        } else if (Trigger->BusOff == TRUE) {
            CanSM_ReportBusOffEvent(Index, FALSE);                           /* SWS_CanSM_00605 */
            rt->State = CANSM_BSM_S_SILENTCOM_BOR;
            CanSM_SetSubState(Index, CANSM_SUB_RESTART_CC);
        } else {
            /* listen only */
        }
        break;

    case CANSM_BSM_S_SILENTCOM_BOR:
        if (noComRequested == TRUE) {
            CanSM_EffectPreNoCom(Index);
        } else if (CanSM_DriveControllers(Index, CAN_CS_STARTED) == TRUE) {
            rt->State = CANSM_BSM_S_SILENTCOM;                               /* E_TX_OFF: nothing to do */
            CanSM_SetSubState(Index, CANSM_SUB_NONE);
        } else {
            /* wait for the controllers */
        }
        break;

    default:
        break;
    }
}

static void CanSM_MainFunctionNetwork(uint8 Index)
{
    static const CanSM_TriggerType noTrigger = { FALSE, FALSE, FALSE, FALSE };
    CanSM_NetworkRuntimeType* rt = &CanSM_Networks[Index];
    CanSM_TriggerType trigger;
    uint8 i;

    SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
    trigger     = rt->Latched;
    rt->Latched = noTrigger;
    SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();

    if ((rt->ModeRequestWaiting == TRUE) && (rt->ModeRequestTimer > 0u)) {
        rt->ModeRequestTimer--;
    }
    if (rt->BorTimer > 0u) {
        rt->BorTimer--;
    }
    if (rt->TxEnsuredTimer > 0u) {
        rt->TxEnsuredTimer--;
    }

    for (i = 0u; i < CANSM_MAX_TRANSITIONS_PER_CALL; i++) {
        CanSM_BsmStateType state    = rt->State;
        CanSM_SubStateType subState = rt->SubState;

        CanSM_Step(Index, &trigger);
        trigger = noTrigger;
        if ((rt->State == state) && (rt->SubState == subState)) {
            break;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Initialisation                                                             */
/* ------------------------------------------------------------------------- */
static boolean CanSM_ConfigIsValid(const CanSM_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr->Networks == NULL_PTR) || (ConfigPtr->NumNetworks == 0u) ||
        (ConfigPtr->NumNetworks > CANSM_MAX_NETWORKS)) {
        retVal = FALSE;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumNetworks); i++) {
            const CanSM_NetworkConfigType* cfg = &ConfigPtr->Networks[i];

            if ((cfg->ControllerIds == NULL_PTR) || (cfg->NumControllers == 0u) ||
                (cfg->NumControllers > CANSM_MAX_CONTROLLERS_PER_NETWORK)) {
                retVal = FALSE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = TRUE;
        }
    }

    return retVal;
}

void CanSM_Init(const CanSM_ConfigType* ConfigPtr)
{
    uint8 i;
    uint8 c;

    CanSM_Initialized = FALSE;
    if (ConfigPtr == NULL_PTR) {
        CANSM_DET_REPORT(CANSM_SID_INIT, CANSM_E_PARAM_POINTER);
    } else if (CanSM_ConfigIsValid(ConfigPtr) == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_INIT, CANSM_E_INIT_FAILED);
    } else {
        CanSM_ConfigPtr  = ConfigPtr;
        CanSM_EcuPassive = FALSE;

        for (i = 0u; i < ConfigPtr->NumNetworks; i++) {
            CanSM_NetworkRuntimeType* rt = &CanSM_Networks[i];

            rt->CurrentMode           = COMM_NO_COMMUNICATION;
            rt->RequestedMode         = COMM_NO_COMMUNICATION;
            rt->RequestPresent        = FALSE;
            rt->InitialTransitionDone = FALSE;
            rt->Latched.BusOff        = FALSE;
            rt->Latched.TxTimeout     = FALSE;
            rt->Latched.WakeupStart   = FALSE;
            rt->Latched.WakeupStop    = FALSE;
            rt->ModeRequestTimer      = 0u;
            rt->BorTimer              = 0u;
            rt->TxEnsuredTimer        = 0u;
            rt->BusOffCounter         = 0u;
            for (c = 0u; c < CANSM_MAX_CONTROLLERS_PER_NETWORK; c++) {
                rt->ControllerModes[c] = CAN_CS_UNINIT;   /* unknown: forces the stop and sleep requests */
            }
            /* Trigger CanSM_Init: the controllers are brought to sleep by the main function (SWS_CanSM_00423). */
            rt->State = CANSM_BSM_S_PRE_NOCOM;
            CanSM_SetSubState(i, CANSM_SUB_CC_STOPPED);
        }
        CanSM_Initialized = TRUE;
    }
}

void CanSM_DeInit(void)
{
    boolean retDone = FALSE;

    if (CanSM_Initialized == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_DEINIT, CANSM_E_UNINIT);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < CanSM_ConfigPtr->NumNetworks); i++) {
            if (CanSM_Networks[i].State != CANSM_BSM_S_NOCOM) {
                CANSM_DET_REPORT(CANSM_SID_DEINIT, CANSM_E_NOT_IN_NO_COM);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; i < CanSM_ConfigPtr->NumNetworks; i++) {
                CanSM_Networks[i].State = CANSM_BSM_S_NOT_INITIALIZED;               /* SWS_CanSM_00658 */
            }
            CanSM_Initialized = FALSE;
        }
    }
}

void CanSM_GetVersionInfo(Std_VersionInfoType* VersionInfo)
{
    if (VersionInfo == NULL_PTR) {
        CANSM_DET_REPORT(CANSM_SID_GET_VERSION_INFO, CANSM_E_PARAM_POINTER);
    } else {
        VersionInfo->vendorID         = CANSM_VENDOR_ID;
        VersionInfo->moduleID         = CANSM_MODULE_ID;
        VersionInfo->sw_major_version = CANSM_SW_MAJOR_VERSION;
        VersionInfo->sw_minor_version = CANSM_SW_MINOR_VERSION;
        VersionInfo->sw_patch_version = CANSM_SW_PATCH_VERSION;
    }
}

/* ------------------------------------------------------------------------- */
/* ComM                                                                       */
/* ------------------------------------------------------------------------- */
Std_ReturnType CanSM_RequestComMode(NetworkHandleType network, ComM_ModeType ComM_Mode)
{
    Std_ReturnType retVal;
    uint8 index = CanSM_CheckNetwork(network, CANSM_SID_REQUEST_COM_MODE);
    CanSM_NetworkRuntimeType* rt;

    if (index == CANSM_INVALID_INDEX) {
        retVal = E_NOT_OK;                                                     /* SWS_CanSM_00370, 00184 */
    } else if (ComM_Mode > COMM_FULL_COMMUNICATION) {
        retVal = E_NOT_OK;
    } else {
        rt = &CanSM_Networks[index];
        if (rt->InitialTransitionDone == FALSE) {
            retVal = E_NOT_OK;                                                     /* SWS_CanSM_00555 */
        } else {
            SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
            rt->RequestedMode  = ComM_Mode;                                          /* SWS_CanSM_00635 */
            rt->RequestPresent = TRUE;
            SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanSM_GetCurrentComMode(NetworkHandleType network, ComM_ModeType* ComM_ModePtr)
{
    Std_ReturnType retVal;
    uint8 index = CanSM_CheckNetwork(network, CANSM_SID_GET_CURRENT_COM_MODE);

    if (index == CANSM_INVALID_INDEX) {
        retVal = E_NOT_OK;                                                     /* SWS_CanSM_00372, 00188 */
    } else if (ComM_ModePtr == NULL_PTR) {
        CANSM_DET_REPORT(CANSM_SID_GET_CURRENT_COM_MODE, CANSM_E_PARAM_POINTER);   /* SWS_CanSM_00360 */
        retVal = E_NOT_OK;
    } else {
        *ComM_ModePtr = CanSM_Networks[index].CurrentMode;                       /* SWS_CanSM_00186 */
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* EcuM, Nm, diagnostics                                                      */
/* ------------------------------------------------------------------------- */
Std_ReturnType CanSM_StartWakeupSource(NetworkHandleType network)
{
    Std_ReturnType retVal;
    uint8 index = CanSM_CheckNetwork(network, CANSM_SID_START_WAKEUP_SOURCE);

    if (index == CANSM_INVALID_INDEX) {
        retVal = E_NOT_OK;
    } else {
        SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
        CanSM_Networks[index].Latched.WakeupStart = TRUE;
        CanSM_Networks[index].Latched.WakeupStop  = FALSE;
        SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
        retVal = E_OK;                                                             /* SWS_CanSM_00616 */
    }

    return retVal;
}

Std_ReturnType CanSM_StopWakeupSource(NetworkHandleType network)
{
    Std_ReturnType retVal;
    uint8 index = CanSM_CheckNetwork(network, CANSM_SID_STOP_WAKEUP_SOURCE);

    if (index == CANSM_INVALID_INDEX) {
        retVal = E_NOT_OK;
    } else {
        SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
        CanSM_Networks[index].Latched.WakeupStop  = TRUE;
        CanSM_Networks[index].Latched.WakeupStart = FALSE;
        SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
        retVal = E_OK;                                                             /* SWS_CanSM_00622 */
    }

    return retVal;
}

Std_ReturnType CanSM_SetEcuPassive(boolean CanSM_Passive)
{
    Std_ReturnType retVal;

    if (CanSM_Initialized == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_SET_ECU_PASSIVE, CANSM_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        uint8 i;

        CanSM_EcuPassive = (boolean)(CanSM_Passive != FALSE);                    /* SWS_CanSM_00646 */

        /* Networks whose Tx path currently is switched on follow at once (SWS_CanSM_00649, 00650). */
        for (i = 0u; i < CanSM_ConfigPtr->NumNetworks; i++) {
            const CanSM_NetworkRuntimeType* rt = &CanSM_Networks[i];

            if ((rt->State == CANSM_BSM_S_FULLCOM) &&
                ((rt->SubState == CANSM_SUB_BUS_OFF_CHECK) || (rt->SubState == CANSM_SUB_NO_BUS_OFF))) {
                CanSM_SetPduMode(i, CanSM_TxOnPduMode());
            }
        }
        retVal = E_OK;
    }

    return retVal;
}

void CanSM_TxTimeoutException(NetworkHandleType Channel)
{
    uint8 index = CanSM_CheckNetwork(Channel, CANSM_SID_TX_TIMEOUT_EXCEPTION);

    if (index != CANSM_INVALID_INDEX) {
        SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
        CanSM_Networks[index].Latched.TxTimeout = TRUE;                      /* SWS_CanSM_00584 */
        SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
    }
}

/* ------------------------------------------------------------------------- */
/* CanIf                                                                      */
/* ------------------------------------------------------------------------- */
void CanSM_ControllerBusOff(uint8 ControllerId)
{
    uint8 network    = 0u;
    uint8 controller = 0u;

    if (CanSM_Initialized == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_CONTROLLER_BUS_OFF, CANSM_E_UNINIT);      /* SWS_CanSM_00190 */
    } else if (CanSM_FindController(ControllerId, &network, &controller) == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_CONTROLLER_BUS_OFF, CANSM_E_PARAM_CONTROLLER);   /* SWS_CanSM_00189 */
    } else {
        SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
        CanSM_Networks[network].ControllerModes[controller] = CAN_CS_STOPPED;    /* SWS_CanSM_00638 */
        CanSM_Networks[network].Latched.BusOff              = TRUE;              /* SWS_CanSM_00606 */
        SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
    }
}

void CanSM_ControllerModeIndication(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    uint8 network    = 0u;
    uint8 controller = 0u;

    if (CanSM_Initialized == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_CONTROLLER_MODE_INDICATION, CANSM_E_UNINIT);   /* SWS_CanSM_00398 */
    } else if (CanSM_FindController(ControllerId, &network, &controller) == FALSE) {
        CANSM_DET_REPORT(CANSM_SID_CONTROLLER_MODE_INDICATION, CANSM_E_PARAM_CONTROLLER);   /* SWS_CanSM_00397 */
    } else {
        SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0();
        CanSM_Networks[network].ControllerModes[controller] = ControllerMode;    /* SWS_CanSM_00638 */
        SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0();
    }
}

/* ------------------------------------------------------------------------- */
/* Scheduled function                                                         */
/* ------------------------------------------------------------------------- */
void CanSM_MainFunction(void)
{
    if (CanSM_Initialized == FALSE) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < CanSM_ConfigPtr->NumNetworks; i++) {
            CanSM_MainFunctionNetwork(i);
        }
    }
}
