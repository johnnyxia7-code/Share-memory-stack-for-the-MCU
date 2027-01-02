/**
 * @file    CanNm.c
 * @brief   CAN Network Management (SWS_CANNetworkManagement).
 *
 * Timer model: every timer holds the number of main-function calls that are
 * left.  CanNm_MainFunction() first decrements the running timers, then
 * evaluates the latched Rx/Tx events (which may restart timers), then acts on
 * the timers that reached zero and finally transmits.  A timer started with N
 * therefore expires in the N-th main-function call after its start, and an NM
 * PDU received in the same cycle in which the NM-Timeout would have expired
 * still keeps the node awake.
 */
#include <string.h>

#include "CanNm.h"
#include "CanNm_Cfg.h"
#include "SchM_CanNm.h"
#include "CanIf.h"
#include "Det.h"

#if (CANNM_DEV_ERROR_DETECT == STD_ON)
#define CANNM_DET_REPORT(api, err)   ((void)Det_ReportError(CANNM_MODULE_ID, 0u, (api), (err)))
#else
#define CANNM_DET_REPORT(api, err)
#endif

#define CANNM_RUNTIME_ERROR(api, err) ((void)Det_ReportRuntimeError(CANNM_MODULE_ID, 0u, (api), (err)))

#define CANNM_INVALID_CHANNEL        0xFFu

typedef struct {
    Nm_StateType State;
    boolean      NetworkRequested;        /* network state 'requested' / 'released'               */
    boolean      TxEnabled;               /* NM PDU transmission ability (communication control)  */
    boolean      TimeoutRunning;          /* NM-Timeout Timer                                     */
    boolean      MsgCycleRunning;         /* Message Cycle Timer: cyclic transmission started     */
    boolean      MsgTimeoutRunning;       /* NM Message Tx Timeout Timer                          */
    boolean      RemoteSleepRunning;      /* Remote Sleep Indication detection                    */
    boolean      RemoteSleepDetected;
    boolean      RepeatMsgIndicated;      /* Nm_RepeatMessageIndication given for this request    */
    boolean      BusLoadReduction;        /* bus load reduction currently applied                 */
    boolean      TxRequestPending;        /* one additional NM PDU as soon as possible            */
    boolean      RxLatched;               /* set by CanNm_RxIndication                            */
    boolean      TxOkLatched;             /* set by CanNm_TxConfirmation(E_OK)                    */
    boolean      TxFailedLatched;         /* set by CanNm_TxConfirmation(E_NOT_OK)                */
    uint8        ImmediateTxRemaining;
    uint8        Cbv;                     /* Control Bit Vector of the transmitted PDUs           */
    uint32       TimeoutTimer;
    uint32       RepeatMessageTimer;
    uint32       WaitBusSleepTimer;
    uint32       MsgCycleTimer;
    uint32       MsgTimeoutTimer;
    uint32       RemoteSleepTimer;
    uint8        TxPdu[CANNM_MAX_PDU_LENGTH];
    uint8        RxPdu[CANNM_MAX_PDU_LENGTH];
} CanNm_ChannelRuntimeType;

static const CanNm_ConfigType*  CanNm_ConfigPtr;
static boolean                  CanNm_Initialized = FALSE;
static CanNm_ChannelRuntimeType CanNm_Channels[CANNM_MAX_CHANNELS];

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static uint8 CanNm_FindChannel(NetworkHandleType nmChannelHandle)
{
    uint8 retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < CanNm_ConfigPtr->NumChannels); i++) {
        if (CanNm_ConfigPtr->Channels[i].NetworkHandle == nmChannelHandle) {
            retVal = i;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = CANNM_INVALID_CHANNEL;
    }

    return retVal;
}

/* Checks initialisation and channel handle; returns the channel index or CANNM_INVALID_CHANNEL. */
static uint8 CanNm_CheckChannel(NetworkHandleType nmChannelHandle, uint8 ApiId)
{
    uint8 retVal;

    (void)ApiId;
    if (CanNm_Initialized == FALSE) {
        CANNM_DET_REPORT(ApiId, CANNM_E_UNINIT);
        retVal = CANNM_INVALID_CHANNEL;
    } else {
        uint8 index;

        index = CanNm_FindChannel(nmChannelHandle);
        if (index == CANNM_INVALID_CHANNEL) {
            CANNM_DET_REPORT(ApiId, CANNM_E_INVALID_CHANNEL);
        }
        retVal = index;
    }

    return retVal;
}

/* Number of leading PDU bytes occupied by the system bytes (NID, CBV). */
static uint8 CanNm_UserDataOffset(const CanNm_ChannelConfigType* Cfg)
{
    uint8 offset = 0u;

    if ((Cfg->NidPosition == CANNM_PDU_BYTE_1) || (Cfg->CbvPosition == CANNM_PDU_BYTE_1)) {
        offset = 2u;
    } else if ((Cfg->NidPosition == CANNM_PDU_BYTE_0) || (Cfg->CbvPosition == CANNM_PDU_BYTE_0)) {
        offset = 1u;
    } else {
        /* no system bytes: the whole PDU carries user data */
    }
    return offset;
}

static boolean CanNm_InNetworkMode(const CanNm_ChannelRuntimeType* Ch)
{
    return (boolean)((Ch->State == NM_STATE_REPEAT_MESSAGE) || (Ch->State == NM_STATE_NORMAL_OPERATION) ||
                     (Ch->State == NM_STATE_READY_SLEEP));
}

static void CanNm_SetCbvBit(uint8 Index, uint8 Mask, boolean Value)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
    if (Value == TRUE) {
        ch->Cbv |= Mask;
    } else {
        ch->Cbv &= (uint8)(~Mask);
    }
    if (cfg->CbvPosition != CANNM_PDU_OFF) {
        ch->TxPdu[(uint8)cfg->CbvPosition] = ch->Cbv;
    }
    SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
}

static void CanNm_SetState(uint8 Index, Nm_StateType NewState)
{
    CanNm_ChannelRuntimeType* ch       = &CanNm_Channels[Index];
    Nm_StateType              previous = ch->State;

    ch->State = NewState;
    if ((CanNm_ConfigPtr->StateChangeIndEnabled == TRUE) && (previous != NewState)) {
        Nm_StateChangeNotification(CanNm_ConfigPtr->Channels[Index].NetworkHandle, previous, NewState);   /* SWS_CanNm_00166 */
    }
}

static void CanNm_RestartTimeout(uint8 Index)
{
    CanNm_ChannelRuntimeType* ch = &CanNm_Channels[Index];

    ch->TimeoutTimer   = CanNm_ConfigPtr->Channels[Index].TimeoutTime;   /* SWS_CanNm_00206 */
    ch->TimeoutRunning = TRUE;
}

static void CanNm_CancelRemoteSleep(uint8 Index)
{
    CanNm_ChannelRuntimeType* ch = &CanNm_Channels[Index];

    if (ch->RemoteSleepDetected == TRUE) {
        ch->RemoteSleepDetected = FALSE;
        Nm_RemoteSleepCancellation(CanNm_ConfigPtr->Channels[Index].NetworkHandle);
    }
}

/* ------------------------------------------------------------------------- */
/* State transitions                                                          */
/* ------------------------------------------------------------------------- */

/**
 * Enters the Repeat Message State.
 * @param ActiveWakeup  TRUE when Network Mode is entered because of CanNm_NetworkRequest().
 */
static void CanNm_EnterRepeatMessage(uint8 Index, boolean ActiveWakeup)
{
    const CanNm_ChannelConfigType* cfg      = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch       = &CanNm_Channels[Index];
    Nm_StateType                   previous = ch->State;
    boolean                        fromNetworkMode = CanNm_InNetworkMode(ch);

    if (fromNetworkMode == FALSE) {
        CanNm_RestartTimeout(Index);                                        /* SWS_CanNm_00096 */
        if ((ActiveWakeup == TRUE) && (cfg->ActiveWakeupBitEnabled == TRUE)) {
            CanNm_SetCbvBit(Index, CANNM_CBV_ACTIVE_WAKEUP, TRUE);          /* SWS_CanNm_00401 */
        }
    } else {
        CanNm_CancelRemoteSleep(Index);                                     /* SWS_CanNm_00152 */
        ch->RemoteSleepRunning = FALSE;
    }

    ch->RepeatMessageTimer = cfg->RepeatMessageTime;                        /* SWS_CanNm_00102 */
    ch->BusLoadReduction   = FALSE;                                         /* SWS_CanNm_00156 */

    if (CanNm_ConfigPtr->PassiveModeEnabled == FALSE) {
        ch->MsgCycleRunning = TRUE;                                         /* SWS_CanNm_00100 */
        if ((fromNetworkMode == FALSE) && (ActiveWakeup == TRUE) && (cfg->ImmediateNmTransmissions > 0u)) {
            ch->ImmediateTxRemaining = cfg->ImmediateNmTransmissions;       /* SWS_CanNm_00334 */
            ch->MsgCycleTimer        = 0u;
        } else {
            ch->ImmediateTxRemaining = 0u;
            ch->MsgCycleTimer        = cfg->MsgCycleOffset;                 /* SWS_CanNm_00005 */
            if ((previous == NM_STATE_PREPARE_BUS_SLEEP) && (ActiveWakeup == TRUE) &&
                (cfg->ImmediateRestartEnabled == TRUE)) {
                ch->TxRequestPending = TRUE;                                /* SWS_CanNm_00122 */
            }
        }
    }

    CanNm_SetState(Index, NM_STATE_REPEAT_MESSAGE);
    if (fromNetworkMode == FALSE) {
        Nm_NetworkMode(cfg->NetworkHandle);                                 /* SWS_CanNm_00097 */
    }
}

static void CanNm_EnterNormalOperation(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    if ((ch->State == NM_STATE_READY_SLEEP) && (CanNm_ConfigPtr->PassiveModeEnabled == FALSE)) {
        ch->MsgCycleRunning      = TRUE;                                    /* SWS_CanNm_00116, 00006 */
        ch->MsgCycleTimer        = 0u;
        ch->ImmediateTxRemaining = 0u;
    }
    if ((CanNm_ConfigPtr->RemoteSleepIndEnabled == TRUE) && (ch->TxEnabled == TRUE)) {
        ch->RemoteSleepTimer   = cfg->RemoteSleepIndTime;
        ch->RemoteSleepRunning = TRUE;
    }
    ch->BusLoadReduction = cfg->BusLoadReductionActive;                     /* SWS_CanNm_00157 */
    CanNm_SetState(Index, NM_STATE_NORMAL_OPERATION);
}

static void CanNm_EnterReadySleep(uint8 Index)
{
    CanNm_ChannelRuntimeType* ch = &CanNm_Channels[Index];

    ch->MsgCycleRunning      = FALSE;                                       /* SWS_CanNm_00108, 00051 */
    ch->ImmediateTxRemaining = 0u;
    ch->TxRequestPending     = FALSE;
    ch->RemoteSleepRunning   = FALSE;
    ch->BusLoadReduction     = FALSE;
    CanNm_SetState(Index, NM_STATE_READY_SLEEP);
}

static void CanNm_LeaveRepeatMessage(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    ch->RepeatMsgIndicated = FALSE;
    if (cfg->NodeDetectionEnabled == TRUE) {
        CanNm_SetCbvBit(Index, CANNM_CBV_REPEAT_MESSAGE_REQUEST, FALSE);    /* SWS_CanNm_00107 */
    }
    if (ch->NetworkRequested == TRUE) {
        CanNm_EnterNormalOperation(Index);                                  /* SWS_CanNm_00103 */
    } else {
        CanNm_EnterReadySleep(Index);                                       /* SWS_CanNm_00106 */
    }
}

static void CanNm_EnterPrepareBusSleep(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    ch->TimeoutRunning       = FALSE;
    ch->MsgCycleRunning      = FALSE;
    ch->MsgTimeoutRunning    = FALSE;
    ch->RemoteSleepRunning   = FALSE;
    ch->RemoteSleepDetected  = FALSE;
    ch->RepeatMsgIndicated   = FALSE;
    ch->TxRequestPending     = FALSE;
    ch->ImmediateTxRemaining = 0u;
    CanNm_SetCbvBit(Index, (uint8)(CANNM_CBV_ACTIVE_WAKEUP | CANNM_CBV_REPEAT_MESSAGE_REQUEST), FALSE);   /* SWS_CanNm_00402 */
    ch->WaitBusSleepTimer = cfg->WaitBusSleepTime;
    CanNm_SetState(Index, NM_STATE_PREPARE_BUS_SLEEP);
    Nm_PrepareBusSleepMode(cfg->NetworkHandle);                             /* SWS_CanNm_00114 */
}

static void CanNm_EnterBusSleep(uint8 Index)
{
    CanNm_SetState(Index, NM_STATE_BUS_SLEEP);
    Nm_BusSleepMode(CanNm_ConfigPtr->Channels[Index].NetworkHandle);        /* SWS_CanNm_00126 */
}

/* ------------------------------------------------------------------------- */
/* Transmission                                                               */
/* ------------------------------------------------------------------------- */
static Std_ReturnType CanNm_TransmitPdu(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];
    uint8                          buffer[CANNM_MAX_PDU_LENGTH];
    PduInfoType                    info;
    Std_ReturnType                 result;

    SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
    (void)memcpy(buffer, ch->TxPdu, cfg->PduLength);
    SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();

    info.SduDataPtr  = buffer;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = cfg->PduLength;

    result = CanIf_Transmit(cfg->TxPduId, &info);
    if (result == E_OK) {
        if (CanNm_ConfigPtr->ImmediateTxConfEnabled == TRUE) {
            /* The request itself counts as confirmation (SWS_CanNm_00071, 00099). */
            CanNm_RestartTimeout(Index);
        } else if (cfg->MsgTimeoutTime > 0u) {
            ch->MsgTimeoutTimer   = cfg->MsgTimeoutTime;                    /* SWS_CanNm_00064 */
            ch->MsgTimeoutRunning = TRUE;
        } else {
            /* confirmation is awaited without supervision */
        }
    }
    return result;
}

static void CanNm_ProcessTransmission(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    if ((CanNm_ConfigPtr->PassiveModeEnabled == TRUE) || (ch->TxEnabled == FALSE) ||
        (CanNm_InNetworkMode(ch) == FALSE)) {
        /* nothing to do */
    } else if ((ch->MsgCycleRunning == TRUE) && (ch->MsgCycleTimer == 0u)) {
        Std_ReturnType result = CanNm_TransmitPdu(Index);                   /* SWS_CanNm_00512 */

        if (ch->ImmediateTxRemaining > 0u) {
            /* Immediate transmissions have to be requested successfully; a
             * refused request is repeated in the next cycle (SWS_CanNm_00335). */
            if (result == E_OK) {
                ch->ImmediateTxRemaining--;
                ch->MsgCycleTimer = (ch->ImmediateTxRemaining > 0u) ? cfg->ImmediateNmCycleTime
                                                                    : cfg->MsgCycleTime;
            }
        } else {
            ch->MsgCycleTimer = cfg->MsgCycleTime;                          /* SWS_CanNm_00040 */
        }
        if (result == E_OK) {
            ch->TxRequestPending = FALSE;
        }
    } else if (ch->TxRequestPending == TRUE) {
        if (CanNm_TransmitPdu(Index) == E_OK) {
            ch->TxRequestPending = FALSE;
        }
    } else {
        /* nothing to send in this cycle */
    }
}

/* ------------------------------------------------------------------------- */
/* Event and timer processing                                                 */
/* ------------------------------------------------------------------------- */
static void CanNm_ProcessReception(uint8 Index, boolean RepeatMessageBit)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    switch (ch->State) {
    case NM_STATE_BUS_SLEEP:
        /* The upper layers decide about the wake-up (SWS_CanNm_00127, 00336). */
        CANNM_RUNTIME_ERROR(CANNM_SID_RX_INDICATION, CANNM_E_NET_START_IND);
        Nm_NetworkStartIndication(cfg->NetworkHandle);
        break;

    case NM_STATE_PREPARE_BUS_SLEEP:
        CanNm_EnterRepeatMessage(Index, FALSE);                             /* SWS_CanNm_00124 */
        break;

    default: /* Network Mode */
        if (ch->TxEnabled == TRUE) {
            CanNm_RestartTimeout(Index);                                    /* SWS_CanNm_00098 */
        }
        if (ch->State != NM_STATE_REPEAT_MESSAGE) {
            CanNm_CancelRemoteSleep(Index);                                 /* SWS_CanNm_00151 */
        }
        if ((CanNm_ConfigPtr->RemoteSleepIndEnabled == TRUE) && (ch->TxEnabled == TRUE) &&
            (ch->State == NM_STATE_NORMAL_OPERATION)) {
            ch->RemoteSleepTimer   = cfg->RemoteSleepIndTime;               /* detection starts anew */
            ch->RemoteSleepRunning = TRUE;
        }
        if ((ch->BusLoadReduction == TRUE) && (ch->TxEnabled == TRUE) && (ch->MsgCycleRunning == TRUE)) {
            ch->MsgCycleTimer = cfg->MsgReducedTime;                        /* SWS_CanNm_00069 */
        }
        if ((cfg->NodeDetectionEnabled == TRUE) && (RepeatMessageBit == TRUE)) {
            if ((cfg->RepeatMsgIndEnabled == TRUE) && (ch->RepeatMsgIndicated == FALSE)) {
                ch->RepeatMsgIndicated = TRUE;
                Nm_RepeatMessageIndication(cfg->NetworkHandle, FALSE);      /* SWS_CanNm_00014 */
            }
            if (ch->State != NM_STATE_REPEAT_MESSAGE) {
                CanNm_EnterRepeatMessage(Index, FALSE);                     /* SWS_CanNm_00119, 00111 */
            }
        }
        break;
    }

    if (CanNm_ConfigPtr->PduRxIndicationEnabled == TRUE) {
        Nm_PduRxIndication(cfg->NetworkHandle);                             /* SWS_CanNm_00037 */
    }
}

static void CanNm_ProcessTimers(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];

    /* NM-Timeout Timer */
    if ((ch->TimeoutRunning == TRUE) && (ch->TimeoutTimer == 0u) && (CanNm_InNetworkMode(ch) == TRUE)) {
        if (ch->State == NM_STATE_READY_SLEEP) {
            CanNm_EnterPrepareBusSleep(Index);                              /* SWS_CanNm_00109 */
        } else {
            CanNm_RestartTimeout(Index);                                    /* SWS_CanNm_00101, 00117 */
            CANNM_RUNTIME_ERROR(CANNM_SID_MAIN_FUNCTION, CANNM_E_NETWORK_TIMEOUT);   /* SWS_CanNm_00193, 00194 */
        }
    }

    switch (ch->State) {
    case NM_STATE_REPEAT_MESSAGE:
        if (ch->RepeatMessageTimer == 0u) {
            CanNm_LeaveRepeatMessage(Index);
        }
        break;

    case NM_STATE_NORMAL_OPERATION:
        if ((ch->RemoteSleepRunning == TRUE) && (ch->RemoteSleepTimer == 0u)) {
            ch->RemoteSleepRunning  = FALSE;
            ch->RemoteSleepDetected = TRUE;
            Nm_RemoteSleepIndication(cfg->NetworkHandle);                   /* SWS_CanNm_00150 */
        }
        break;

    case NM_STATE_PREPARE_BUS_SLEEP:
        if ((cfg->StayInPbsEnabled == FALSE) && (ch->WaitBusSleepTimer == 0u)) {
            CanNm_EnterBusSleep(Index);                                     /* SWS_CanNm_00115 */
        }
        break;

    default:
        break;
    }

    /* NM Message Tx Timeout Timer */
    if ((ch->MsgTimeoutRunning == TRUE) && (ch->MsgTimeoutTimer == 0u)) {
        ch->MsgTimeoutRunning = FALSE;
        Nm_TxTimeoutException(cfg->NetworkHandle);                          /* SWS_CanNm_00066 */
    }
}

static void CanNm_MainFunctionChannel(uint8 Index)
{
    const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[Index];
    CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[Index];
    boolean rx;
    boolean txOk;
    boolean txFailed;
    boolean repeatBit = FALSE;

    /* 1. time base */
    if ((ch->TimeoutRunning == TRUE) && (ch->TimeoutTimer > 0u)) {
        ch->TimeoutTimer--;
    }
    if ((ch->State == NM_STATE_REPEAT_MESSAGE) && (ch->RepeatMessageTimer > 0u)) {
        ch->RepeatMessageTimer--;
    }
    if ((ch->State == NM_STATE_PREPARE_BUS_SLEEP) && (ch->WaitBusSleepTimer > 0u)) {
        ch->WaitBusSleepTimer--;
    }
    if ((ch->MsgCycleRunning == TRUE) && (ch->TxEnabled == TRUE) && (ch->MsgCycleTimer > 0u)) {
        ch->MsgCycleTimer--;
    }
    if ((ch->MsgTimeoutRunning == TRUE) && (ch->MsgTimeoutTimer > 0u)) {
        ch->MsgTimeoutTimer--;
    }
    if ((ch->RemoteSleepRunning == TRUE) && (ch->RemoteSleepTimer > 0u)) {
        ch->RemoteSleepTimer--;
    }

    /* 2. events latched by CanNm_RxIndication / CanNm_TxConfirmation */
    SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
    rx       = ch->RxLatched;
    txOk     = ch->TxOkLatched;
    txFailed = ch->TxFailedLatched;
    ch->RxLatched       = FALSE;
    ch->TxOkLatched     = FALSE;
    ch->TxFailedLatched = FALSE;
    if ((rx == TRUE) && (cfg->CbvPosition != CANNM_PDU_OFF)) {
        repeatBit = (boolean)((ch->RxPdu[(uint8)cfg->CbvPosition] & CANNM_CBV_REPEAT_MESSAGE_REQUEST) != 0u);
    }
    SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();

    if (txOk == TRUE) {
        ch->MsgTimeoutRunning = FALSE;                                      /* SWS_CanNm_00065 */
        if ((CanNm_InNetworkMode(ch) == TRUE) && (ch->TxEnabled == TRUE)) {
            CanNm_RestartTimeout(Index);                                    /* SWS_CanNm_00099 */
        }
    }
    if (txFailed == TRUE) {
        ch->MsgTimeoutRunning = FALSE;
        Nm_TxTimeoutException(cfg->NetworkHandle);                          /* SWS_CanNm_00066 */
    }
    if (rx == TRUE) {
        CanNm_ProcessReception(Index, repeatBit);
    }

    /* 3. expired timers, 4. transmission */
    CanNm_ProcessTimers(Index);
    CanNm_ProcessTransmission(Index);
}

/* ------------------------------------------------------------------------- */
/* Initialisation                                                             */
/* ------------------------------------------------------------------------- */
static boolean CanNm_ConfigIsValid(const CanNm_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr->Channels == NULL_PTR) || (ConfigPtr->NumChannels == 0u) ||
        (ConfigPtr->NumChannels > CANNM_MAX_CHANNELS)) {
        retVal = FALSE;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumChannels); i++) {
            const CanNm_ChannelConfigType* cfg = &ConfigPtr->Channels[i];

            if ((cfg->PduLength == 0u) || (cfg->PduLength > CANNM_MAX_PDU_LENGTH) ||
                (cfg->PduLength < CanNm_UserDataOffset(cfg))) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((cfg->NidPosition != CANNM_PDU_OFF) && (cfg->NidPosition == cfg->CbvPosition)) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((cfg->NumRxPdus > 0u) && (cfg->RxPduIds == NULL_PTR)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            retVal = TRUE;
        }
    }

    return retVal;
}

void CanNm_Init(const CanNm_ConfigType* cannmConfigPtr)
{
    uint8 i;

    CanNm_Initialized = FALSE;
    if (cannmConfigPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_INIT, CANNM_E_PARAM_POINTER);
    } else if (CanNm_ConfigIsValid(cannmConfigPtr) == FALSE) {
        CANNM_DET_REPORT(CANNM_SID_INIT, CANNM_E_INIT_FAILED);
    } else {
        CanNm_ConfigPtr = cannmConfigPtr;

        for (i = 0u; i < cannmConfigPtr->NumChannels; i++) {
            const CanNm_ChannelConfigType* cfg = &cannmConfigPtr->Channels[i];
            CanNm_ChannelRuntimeType*      ch  = &CanNm_Channels[i];

            (void)memset(ch, 0, sizeof(*ch));
            ch->State     = NM_STATE_BUS_SLEEP;                                 /* SWS_CanNm_00141, 00144 */
            ch->TxEnabled = TRUE;
            /* network 'released' (SWS_CanNm_00143), cyclic transmission stopped
             * (SWS_CanNm_00033), CBV 0x00 (SWS_CanNm_00085), user data 0xFF
             * (SWS_CanNm_00025).                                                */
            (void)memset(ch->TxPdu, 0xFF, sizeof(ch->TxPdu));
            if (cfg->NidPosition != CANNM_PDU_OFF) {
                ch->TxPdu[(uint8)cfg->NidPosition] = cfg->NodeId;               /* SWS_CanNm_00013 */
            }
            if (cfg->CbvPosition != CANNM_PDU_OFF) {
                ch->TxPdu[(uint8)cfg->CbvPosition] = 0x00u;
            }
        }
        CanNm_Initialized = TRUE;
    }
}

void CanNm_DeInit(void)
{
    boolean retDone = FALSE;

    if (CanNm_Initialized == FALSE) {
        CANNM_DET_REPORT(CANNM_SID_DEINIT, CANNM_E_UNINIT);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < CanNm_ConfigPtr->NumChannels); i++) {
            if (CanNm_Channels[i].State != NM_STATE_BUS_SLEEP) {
                CANNM_DET_REPORT(CANNM_SID_DEINIT, CANNM_E_NOT_IN_BUS_SLEEP);
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            CanNm_Initialized = FALSE;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Services                                                                   */
/* ------------------------------------------------------------------------- */
Std_ReturnType CanNm_PassiveStartUp(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_PASSIVE_START_UP);

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (CanNm_InNetworkMode(&CanNm_Channels[index]) == TRUE) {
        retVal = E_NOT_OK;                                                    /* SWS_CanNm_00147 */
    } else {
        CanNm_EnterRepeatMessage(index, FALSE);                                 /* SWS_CanNm_00128 */
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_NetworkRequest(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_NETWORK_REQUEST);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        ch->NetworkRequested = TRUE;                                            /* SWS_CanNm_00104 */

        if ((ch->State == NM_STATE_BUS_SLEEP) || (ch->State == NM_STATE_PREPARE_BUS_SLEEP)) {
            CanNm_EnterRepeatMessage(index, TRUE);                              /* SWS_CanNm_00129, 00123 */
        } else if (ch->State == NM_STATE_READY_SLEEP) {
            CanNm_EnterNormalOperation(index);                                  /* SWS_CanNm_00110 */
        } else {
            /* Repeat Message / Normal Operation: the request is evaluated there */
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_NetworkRelease(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_NETWORK_RELEASE);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        ch->NetworkRequested = FALSE;                                           /* SWS_CanNm_00105 */
        if (ch->State == NM_STATE_NORMAL_OPERATION) {
            CanNm_EnterReadySleep(index);                                       /* SWS_CanNm_00118 */
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_DisableCommunication(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_DISABLE_COMMUNICATION);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->ComControlEnabled == FALSE) ||
        (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        if (CanNm_InNetworkMode(ch) == FALSE) {
            retVal = E_NOT_OK;                                                    /* SWS_CanNm_00172 */
        } else {
            ch->TxEnabled          = FALSE;                                         /* SWS_CanNm_00170, 00173 */
            ch->TimeoutRunning     = FALSE;                                         /* SWS_CanNm_00174 */
            ch->RemoteSleepRunning = FALSE;                                         /* SWS_CanNm_00175 */
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_EnableCommunication(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_ENABLE_COMMUNICATION);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->ComControlEnabled == FALSE) ||
        (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        if ((CanNm_InNetworkMode(ch) == FALSE) || (ch->TxEnabled == TRUE)) {
            retVal = E_NOT_OK;                                                    /* SWS_CanNm_00295, 00177 */
        } else {
            ch->TxEnabled = TRUE;                                                   /* SWS_CanNm_00176 */
            if (ch->MsgCycleRunning == TRUE) {
                ch->MsgCycleTimer = 0u;                                             /* SWS_CanNm_00178 */
            }
            CanNm_RestartTimeout(index);                                            /* SWS_CanNm_00179 */
            if ((CanNm_ConfigPtr->RemoteSleepIndEnabled == TRUE) && (ch->State == NM_STATE_NORMAL_OPERATION)) {
                ch->RemoteSleepTimer   = CanNm_ConfigPtr->Channels[index].RemoteSleepIndTime;   /* SWS_CanNm_00180 */
                ch->RemoteSleepRunning = TRUE;
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_SetUserData(NetworkHandleType nmChannelHandle, const uint8* nmUserDataPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_SET_USER_DATA);
    const CanNm_ChannelConfigType* cfg;
    uint8 offset;

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmUserDataPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_SET_USER_DATA, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if ((CanNm_ConfigPtr->UserDataEnabled == FALSE) || (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        cfg    = &CanNm_ConfigPtr->Channels[index];
        offset = CanNm_UserDataOffset(cfg);

        SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
        (void)memcpy(&CanNm_Channels[index].TxPdu[offset], nmUserDataPtr, (size_t)cfg->PduLength - offset);   /* SWS_CanNm_00159 */
        SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_GetUserData(NetworkHandleType nmChannelHandle, uint8* nmUserDataPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_GET_USER_DATA);
    const CanNm_ChannelConfigType* cfg;
    uint8 offset;

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmUserDataPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_GET_USER_DATA, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (CanNm_ConfigPtr->UserDataEnabled == FALSE) {
        retVal = E_NOT_OK;
    } else {
        cfg    = &CanNm_ConfigPtr->Channels[index];
        offset = CanNm_UserDataOffset(cfg);

        SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
        (void)memcpy(nmUserDataPtr, &CanNm_Channels[index].RxPdu[offset], (size_t)cfg->PduLength - offset);   /* SWS_CanNm_00160 */
        SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_GetNodeIdentifier(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_GET_NODE_IDENTIFIER);
    const CanNm_ChannelConfigType* cfg;

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmNodeIdPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_GET_NODE_IDENTIFIER, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        cfg = &CanNm_ConfigPtr->Channels[index];
        if (cfg->NidPosition == CANNM_PDU_OFF) {
            retVal = E_NOT_OK;
        } else {
            *nmNodeIdPtr = CanNm_Channels[index].RxPdu[(uint8)cfg->NidPosition];    /* SWS_CanNm_00132 */
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_GetLocalNodeIdentifier(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_GET_LOCAL_NODE_IDENTIFIER);

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmNodeIdPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_GET_LOCAL_NODE_IDENTIFIER, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *nmNodeIdPtr = CanNm_ConfigPtr->Channels[index].NodeId;                 /* SWS_CanNm_00133 */
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_RepeatMessageRequest(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_REPEAT_MESSAGE_REQUEST);

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else {
        const CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        if ((CanNm_ConfigPtr->Channels[index].NodeDetectionEnabled == FALSE) ||
            ((ch->State != NM_STATE_NORMAL_OPERATION) && (ch->State != NM_STATE_READY_SLEEP))) {
            retVal = E_NOT_OK;                                                    /* SWS_CanNm_00137 */
        } else {
            CanNm_SetCbvBit(index, CANNM_CBV_REPEAT_MESSAGE_REQUEST, TRUE);         /* SWS_CanNm_00121, 00113 */
            CanNm_EnterRepeatMessage(index, FALSE);                                 /* SWS_CanNm_00120, 00112 */
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_GetPduData(NetworkHandleType nmChannelHandle, uint8* nmPduDataPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_GET_PDU_DATA);

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmPduDataPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_GET_PDU_DATA, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
        (void)memcpy(nmPduDataPtr, CanNm_Channels[index].RxPdu, CanNm_ConfigPtr->Channels[index].PduLength);   /* SWS_CanNm_00138 */
        SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_GetState(NetworkHandleType nmChannelHandle, Nm_StateType* nmStatePtr, Nm_ModeType* nmModePtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_GET_STATE);
    const CanNm_ChannelRuntimeType* ch;

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if ((nmStatePtr == NULL_PTR) || (nmModePtr == NULL_PTR)) {
        CANNM_DET_REPORT(CANNM_SID_GET_STATE, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        ch          = &CanNm_Channels[index];
        *nmStatePtr = ch->State;                                                /* SWS_CanNm_00091 */
        if (ch->State == NM_STATE_BUS_SLEEP) {
            *nmModePtr = NM_MODE_BUS_SLEEP;
        } else if (ch->State == NM_STATE_PREPARE_BUS_SLEEP) {
            *nmModePtr = NM_MODE_PREPARE_BUS_SLEEP;
        } else {
            *nmModePtr = NM_MODE_NETWORK;
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanNm_RequestBusSynchronization(NetworkHandleType nmChannelHandle)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_REQUEST_BUS_SYNCHRONIZATION);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->BusSynchronizationEnabled == FALSE) ||
        (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_ChannelRuntimeType* ch;

        ch = &CanNm_Channels[index];
        if ((CanNm_InNetworkMode(ch) == FALSE) || (ch->TxEnabled == FALSE)) {
            retVal = E_NOT_OK;                                                    /* SWS_CanNm_00187, 00181 */
        } else {
            ch->TxRequestPending = TRUE;                                            /* SWS_CanNm_00130 */
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_CheckRemoteSleepIndication(NetworkHandleType nmChannelHandle, boolean* nmRemoteSleepIndPtr)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_CHECK_REMOTE_SLEEP_INDICATION);
    const CanNm_ChannelRuntimeType* ch;

    if (index == CANNM_INVALID_CHANNEL) {
        retVal = E_NOT_OK;
    } else if (nmRemoteSleepIndPtr == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_CHECK_REMOTE_SLEEP_INDICATION, CANNM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        ch = &CanNm_Channels[index];
        if ((CanNm_ConfigPtr->RemoteSleepIndEnabled == FALSE) ||
            ((ch->State != NM_STATE_NORMAL_OPERATION) && (ch->State != NM_STATE_READY_SLEEP))) {
            retVal = E_NOT_OK;                                                    /* SWS_CanNm_00154 */
        } else {
            *nmRemoteSleepIndPtr = ch->RemoteSleepDetected;                         /* SWS_CanNm_00153 */
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType CanNm_SetSleepReadyBit(NetworkHandleType nmChannelHandle, boolean nmSleepReadyBit)
{
    Std_ReturnType retVal;
    uint8 index = CanNm_CheckChannel(nmChannelHandle, CANNM_SID_SET_SLEEP_READY_BIT);

    if ((index == CANNM_INVALID_CHANNEL) || (CanNm_ConfigPtr->CoordinatorSyncSupport == FALSE) ||
        (CanNm_ConfigPtr->PassiveModeEnabled == TRUE)) {
        retVal = E_NOT_OK;
    } else {
        CanNm_SetCbvBit(index, CANNM_CBV_NM_COORDINATOR_SLEEP_READY, (boolean)(nmSleepReadyBit != FALSE));
        CanNm_Channels[index].TxRequestPending = TRUE;                          /* SWS_CanNm_00342 */
        retVal = E_OK;
    }

    return retVal;
}

void CanNm_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        CANNM_DET_REPORT(CANNM_SID_GET_VERSION_INFO, CANNM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = CANNM_VENDOR_ID;
        versioninfo->moduleID         = CANNM_MODULE_ID;
        versioninfo->sw_major_version = CANNM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = CANNM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = CANNM_SW_PATCH_VERSION;
    }
}

/* ------------------------------------------------------------------------- */
/* Callbacks of the CAN Interface                                             */
/* ------------------------------------------------------------------------- */
void CanNm_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    boolean retDone = FALSE;
    uint8 i;
    uint8 k;

    if (CanNm_Initialized == FALSE) {
        CANNM_DET_REPORT(CANNM_SID_RX_INDICATION, CANNM_E_UNINIT);
    } else if ((PduInfoPtr == NULL_PTR) || (PduInfoPtr->SduDataPtr == NULL_PTR)) {
        CANNM_DET_REPORT(CANNM_SID_RX_INDICATION, CANNM_E_PARAM_POINTER);
    } else {
        for (i = 0u; (retDone == FALSE) && (i < CanNm_ConfigPtr->NumChannels); i++) {
            const CanNm_ChannelConfigType* cfg = &CanNm_ConfigPtr->Channels[i];

            for (k = 0u; (retDone == FALSE) && (k < cfg->NumRxPdus); k++) {
                if (cfg->RxPduIds[k] == RxPduId) {
                    CanNm_ChannelRuntimeType* ch = &CanNm_Channels[i];
                    PduLengthType length = PduInfoPtr->SduLength;

                    if (length > cfg->PduLength) {
                        length = cfg->PduLength;
                    }
                    SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
                    (void)memcpy(ch->RxPdu, PduInfoPtr->SduDataPtr, length);    /* SWS_CanNm_00035 */
                    ch->RxLatched = TRUE;
                    SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
                    retDone = TRUE;
                }
            }
        }
        if (retDone == FALSE) {
            CANNM_DET_REPORT(CANNM_SID_RX_INDICATION, CANNM_E_INVALID_PDUID);
        }
    }
}

void CanNm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    boolean retDone = FALSE;

    if (CanNm_Initialized == FALSE) {
        CANNM_DET_REPORT(CANNM_SID_TX_CONFIRMATION, CANNM_E_UNINIT);
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < CanNm_ConfigPtr->NumChannels); i++) {
            if (CanNm_ConfigPtr->Channels[i].TxConfirmationPduId == TxPduId) {
                /* With immediate Tx confirmation the request already counted (SWS_CanNm_00073). */
                if ((CanNm_ConfigPtr->ImmediateTxConfEnabled == FALSE) &&
                    (CanNm_ConfigPtr->PassiveModeEnabled == FALSE)) {
                    SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0();
                    if (result == E_OK) {
                        CanNm_Channels[i].TxOkLatched = TRUE;
                    } else {
                        CanNm_Channels[i].TxFailedLatched = TRUE;
                    }
                    SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0();
                }
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            CANNM_DET_REPORT(CANNM_SID_TX_CONFIRMATION, CANNM_E_INVALID_PDUID);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Scheduled function                                                         */
/* ------------------------------------------------------------------------- */
void CanNm_MainFunction(void)
{
    if (CanNm_Initialized == FALSE) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < CanNm_ConfigPtr->NumChannels; i++) {
            CanNm_MainFunctionChannel(i);
        }
    }
}

const Nm_BusNmApiType CanNm_BusNmApi = {
    CanNm_PassiveStartUp,
    CanNm_NetworkRequest,
    CanNm_NetworkRelease,
    CanNm_DisableCommunication,
    CanNm_EnableCommunication,
    CanNm_SetUserData,
    CanNm_GetUserData,
    CanNm_GetPduData,
    CanNm_RepeatMessageRequest,
    CanNm_GetNodeIdentifier,
    CanNm_GetLocalNodeIdentifier,
    CanNm_CheckRemoteSleepIndication,
    CanNm_GetState
};
