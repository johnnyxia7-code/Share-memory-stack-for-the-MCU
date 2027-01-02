/**
 * @file    ComM.c
 * @brief   Communication Manager (SWS_COMManager).
 *
 * One state machine per channel:
 *
 *   NO_COMMUNICATION            FULL_COMMUNICATION              SILENT_COMMUNICATION
 *   NO_PENDING_REQUEST  <---->  NETWORK_REQUESTED  <---+
 *   REQUEST_PENDING     ----->  READY_SLEEP  ----------+---->  SILENT_COM
 *
 * API calls and callbacks only latch their information; every transition is
 * executed by ComM_MainFunction() of the channel, which therefore is the only
 * context that calls the bus state manager and the Nm.  Mode indications of
 * the bus state manager are forwarded to BswM, Dcm and the users in the
 * context of ComM_BusSM_ModeIndication().
 */
#include "ComM.h"
#include "ComM_Cfg.h"
#include "SchM_ComM.h"
#include "Nm.h"
#include "BswM_ComM.h"
#include "Dcm_Cbk.h"

#if (COMM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define COMM_DET_REPORT(api, err)   ((void)Det_ReportError(COMM_MODULE_ID, 0u, (api), (err)))
#else
#define COMM_DET_REPORT(api, err)
#endif

/* Events delivered by Nm and the bus state manager, processed in order. */
#define COMM_EVENT_NONE                 0x00u
#define COMM_EVENT_NM_NETWORK_MODE      0x01u
#define COMM_EVENT_NM_PREPARE_BUS_SLEEP 0x02u
#define COMM_EVENT_NM_BUS_SLEEP         0x03u
#define COMM_EVENT_BUSSM_BUS_SLEEP      0x04u

#define COMM_EVENT_QUEUE_SIZE           8u

/* Passive wake-up reasons, pending until the channel enters FULL_COMMUNICATION. */
#define COMM_WAKE_ECUM                  0x01u
#define COMM_WAKE_NM_RESTART            0x02u
#define COMM_WAKE_NM_NETWORK_START      0x04u

/* Upper bound of state changes handled within one main function call. */
#define COMM_MAX_TRANSITIONS_PER_CALL   4u

typedef struct {
    ComM_StateType            State;
    ComM_ModeType             IndicatedMode;      /* last mode indicated by the bus state manager   */
    ComM_ModeType             BusRequestMode;     /* mode last requested from the bus state manager */
    boolean                   BusRequestPending;  /* the request was refused and has to be repeated */
    boolean                   CommunicationAllowed;
    boolean                   DcmActive;
    boolean                   NmRequested;        /* Nm_NetworkRequest issued and not yet released  */
    boolean                   ForcedNoCom;        /* READY_SLEEP was forced by the mode limitation  */
    boolean                   LightTimerRunning;
    uint8                     WakeReasons;
    ComM_InhibitionStatusType Inhibition;
    uint32                    MinFullComTimer;
    uint32                    LightTimer;
    uint8                     EventQueue[COMM_EVENT_QUEUE_SIZE];
    uint8                     EventHead;
    uint8                     EventCount;
} ComM_ChannelRuntimeType;

typedef struct {
    ComM_ModeType Request;        /* latest request of the user          */
    ComM_ModeType NotifiedMode;   /* mode last indicated to the user     */
} ComM_UserRuntimeType;

static const ComM_ConfigType*    ComM_ConfigPtr;
static ComM_InitStatusType       ComM_InitStatus = COMM_UNINIT;
static ComM_ChannelRuntimeType   ComM_Channels[COMM_MAX_CHANNELS];
static ComM_UserRuntimeType      ComM_Users[COMM_MAX_USERS];
static ComM_InhibitionStatusType ComM_EcuGroupClassification;
static uint16                    ComM_InhibitCounter;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static ComM_ModeType ComM_MainMode(ComM_StateType State)
{
    ComM_ModeType mode;

    switch (State) {
    case COMM_FULL_COM_NETWORK_REQUESTED:
    case COMM_FULL_COM_READY_SLEEP:
        mode = COMM_FULL_COMMUNICATION;
        break;
    case COMM_SILENT_COM:
        mode = COMM_SILENT_COMMUNICATION;
        break;
    default:
        mode = COMM_NO_COMMUNICATION;
        break;
    }
    return mode;
}

static boolean ComM_UserUsesChannel(const ComM_UserConfigType* User, NetworkHandleType Channel)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < User->NumChannels); i++) {
        if (User->Channels[i] == Channel) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* TRUE if at least one user of the channel requests FULL_COMMUNICATION. */
static boolean ComM_UserRequestsFull(NetworkHandleType Channel)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 user;

    for (user = 0u; (retDone == FALSE) && (user < ComM_ConfigPtr->NumUsers); user++) {
        if ((ComM_Users[user].Request == COMM_FULL_COMMUNICATION) &&
            (ComM_UserUsesChannel(&ComM_ConfigPtr->Users[user], Channel) == TRUE)) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

static boolean ComM_LimitActive(NetworkHandleType Channel)
{
    return (boolean)((ComM_ConfigPtr->ModeLimitationEnabled == TRUE) &&
                     ((ComM_Channels[Channel].Inhibition & ComM_EcuGroupClassification &
                       COMM_INHIBITION_LIMIT_TO_NO_COM) != 0u));
}

static boolean ComM_WakeupInhibited(NetworkHandleType Channel)
{
    return (boolean)((ComM_ConfigPtr->WakeupInhibitionEnabled == TRUE) &&
                     ((ComM_Channels[Channel].Inhibition & ComM_EcuGroupClassification &
                       COMM_INHIBITION_WAKEUP) != 0u));
}

/* A FULL_COMMUNICATION request of a user is currently not granted on the channel. */
static boolean ComM_RequestInhibited(NetworkHandleType Channel)
{
    boolean inhibited = FALSE;

    if (ComM_LimitActive(Channel) == TRUE) {
        inhibited = TRUE;                                          /* SWS_ComM_00215 */
    } else if ((ComM_WakeupInhibited(Channel) == TRUE) &&
               (ComM_MainMode(ComM_Channels[Channel].State) != COMM_FULL_COMMUNICATION)) {
        inhibited = TRUE;                                          /* SWS_ComM_00218, 00219 */
    } else {
        /* request is granted */
    }
    return inhibited;
}

static boolean ComM_UserFullEffective(NetworkHandleType Channel)
{
    return (boolean)((ComM_UserRequestsFull(Channel) == TRUE) && (ComM_RequestInhibited(Channel) == FALSE));
}

/* Active diagnostics counts as a request for the NM variants FULL, LIGHT and NONE (SWS_ComM_00866). */
static boolean ComM_DcmRequest(NetworkHandleType Channel)
{
    ComM_NmVariantType variant = ComM_ConfigPtr->Channels[Channel].NmVariant;

    return (boolean)((ComM_Channels[Channel].DcmActive == TRUE) &&
                     ((variant == COMM_NM_VARIANT_FULL) || (variant == COMM_NM_VARIANT_LIGHT) ||
                      (variant == COMM_NM_VARIANT_NONE)));
}

static void ComM_PushEvent(NetworkHandleType Channel, uint8 Event)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];
    uint8 slot;

    SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
    if (ch->EventCount == COMM_EVENT_QUEUE_SIZE) {
        /* Queue full: drop the oldest event, the newest state information wins. */
        ch->EventHead = (uint8)((ch->EventHead + 1u) % COMM_EVENT_QUEUE_SIZE);
        ch->EventCount--;
    }
    slot = (uint8)((ch->EventHead + ch->EventCount) % COMM_EVENT_QUEUE_SIZE);
    ch->EventQueue[slot] = Event;
    ch->EventCount++;
    SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
}

static uint8 ComM_PopEvent(NetworkHandleType Channel)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];
    uint8 event = COMM_EVENT_NONE;

    SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
    if (ch->EventCount > 0u) {
        event = ch->EventQueue[ch->EventHead];
        ch->EventHead = (uint8)((ch->EventHead + 1u) % COMM_EVENT_QUEUE_SIZE);
        ch->EventCount--;
    }
    SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
    return event;
}

/* ------------------------------------------------------------------------- */
/* Mode indications towards BswM, Dcm and the users                           */
/* ------------------------------------------------------------------------- */
static void ComM_NotifyUsers(NetworkHandleType Channel)
{
    uint8 user;

    for (user = 0u; user < ComM_ConfigPtr->NumUsers; user++) {
        const ComM_UserConfigType* cfg = &ComM_ConfigPtr->Users[user];

        if (ComM_UserUsesChannel(cfg, Channel) == TRUE) {
            ComM_ModeType lowest = COMM_FULL_COMMUNICATION;
            boolean       changed;
            uint8         i;

            /* A user mapped to several channels sees the lowest mode (SWS_ComM_00663). */
            for (i = 0u; i < cfg->NumChannels; i++) {
                ComM_ModeType mode = ComM_Channels[cfg->Channels[i]].IndicatedMode;

                if (mode < lowest) {
                    lowest = mode;
                }
            }
            SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
            changed = (boolean)(ComM_Users[user].NotifiedMode != lowest);
            ComM_Users[user].NotifiedMode = lowest;
            SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();

            if ((changed == TRUE) && (cfg->ModeNotification != NULL_PTR)) {
                cfg->ModeNotification((ComM_UserHandleType)user, lowest);
            }
        }
    }
}

static void ComM_HandleModeIndication(NetworkHandleType Channel, ComM_ModeType ComMode)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];
    boolean changed;

    SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
    changed = (boolean)(ch->IndicatedMode != ComMode);
    ch->IndicatedMode = ComMode;
    SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();

    if (changed == TRUE) {
        BswM_ComM_CurrentMode(Channel, ComMode);                   /* SWS_ComM_00976 */
        switch (ComMode) {
        case COMM_FULL_COMMUNICATION:
            Dcm_ComM_FullComModeEntered(Channel);
            break;
        case COMM_SILENT_COMMUNICATION:
            Dcm_ComM_SilentComModeEntered(Channel);
            break;
        default:
            Dcm_ComM_NoComModeEntered(Channel);
            break;
        }
        ComM_NotifyUsers(Channel);
    }
}

/* ------------------------------------------------------------------------- */
/* Actions of the channel state machine                                       */
/* ------------------------------------------------------------------------- */
static void ComM_RequestBusMode(NetworkHandleType Channel, ComM_ModeType ComMode)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    ComM_ChannelRuntimeType*      ch  = &ComM_Channels[Channel];

    ch->BusRequestMode = ComMode;
    if (cfg->BusType == COMM_BUS_TYPE_INTERNAL) {
        /* No bus: the requested mode is reached at once (SWS_ComM_00664). */
        ch->BusRequestPending = FALSE;
        ComM_HandleModeIndication(Channel, ComMode);
    } else {
        ch->BusRequestPending = (boolean)(cfg->BusSMRequestComMode(Channel, ComMode) != E_OK);
    }
}

static void ComM_EnterReadySleep(NetworkHandleType Channel)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    ComM_ChannelRuntimeType*      ch  = &ComM_Channels[Channel];

    ch->State           = COMM_FULL_COM_READY_SLEEP;
    ch->MinFullComTimer = 0u;
    if (cfg->NmVariant == COMM_NM_VARIANT_FULL) {
        (void)Nm_NetworkRelease(Channel);                          /* SWS_ComM_00133 */
        ch->NmRequested = FALSE;
    } else if (cfg->NmVariant == COMM_NM_VARIANT_LIGHT) {
        ch->LightTimer        = cfg->NmLightTimeout;               /* SWS_ComM_00891 */
        ch->LightTimerRunning = TRUE;
    } else {
        /* nothing to do for the other variants */
    }
}

static void ComM_EnterNetworkRequested(NetworkHandleType Channel)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    ComM_ChannelRuntimeType*      ch  = &ComM_Channels[Channel];

    ch->State             = COMM_FULL_COM_NETWORK_REQUESTED;
    ch->LightTimerRunning = FALSE;                                 /* SWS_ComM_00892 */
    ch->ForcedNoCom       = FALSE;

    switch (cfg->NmVariant) {
    case COMM_NM_VARIANT_LIGHT:
    case COMM_NM_VARIANT_NONE:
        ch->MinFullComTimer = cfg->MinFullComModeDuration;         /* SWS_ComM_00886 */
        break;
    case COMM_NM_VARIANT_FULL:
        if ((ComM_UserFullEffective(Channel) == TRUE) || (ComM_DcmRequest(Channel) == TRUE)) {
            (void)Nm_NetworkRequest(Channel);                      /* SWS_ComM_00869, 00870 */
            ch->NmRequested = TRUE;
        } else {
            (void)Nm_PassiveStartUp(Channel);                      /* SWS_ComM_00665, 00902, 00903 */
        }
        break;
    case COMM_NM_VARIANT_PASSIVE:
        (void)Nm_PassiveStartUp(Channel);
        break;
    default:
        /* slave variants: the bus state manager coordinates the shutdown */
        break;
    }
    ch->WakeReasons = 0u;
}

static void ComM_EnterFullCom(NetworkHandleType Channel, ComM_StateType SubState)
{
    ComM_RequestBusMode(Channel, COMM_FULL_COMMUNICATION);         /* SWS_ComM_00069 */
    if (SubState == COMM_FULL_COM_READY_SLEEP) {
        ComM_Channels[Channel].WakeReasons = 0u;
        ComM_EnterReadySleep(Channel);
    } else {
        ComM_EnterNetworkRequested(Channel);
    }
}

static void ComM_EnterSilentCom(NetworkHandleType Channel)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];

    ch->State             = COMM_SILENT_COM;
    ch->MinFullComTimer   = 0u;
    ch->LightTimerRunning = FALSE;
    ComM_RequestBusMode(Channel, COMM_SILENT_COMMUNICATION);       /* SWS_ComM_00071 */
}

static void ComM_ClearRequestsOfSleepingUsers(NetworkHandleType Channel)
{
    uint8 user;

    for (user = 0u; user < ComM_ConfigPtr->NumUsers; user++) {
        const ComM_UserConfigType* cfg = &ComM_ConfigPtr->Users[user];

        if (ComM_UserUsesChannel(cfg, Channel) == TRUE) {
            boolean allNoCom = TRUE;
            uint8   i;

            for (i = 0u; i < cfg->NumChannels; i++) {
                if (ComM_MainMode(ComM_Channels[cfg->Channels[i]].State) != COMM_NO_COMMUNICATION) {
                    allNoCom = FALSE;
                }
            }
            if (allNoCom == TRUE) {
                SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
                ComM_Users[user].Request = COMM_NO_COMMUNICATION;  /* SWS_ComM_00582 */
                SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
            }
        }
    }
}

static void ComM_EnterNoCom(NetworkHandleType Channel)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    ComM_ChannelRuntimeType*      ch  = &ComM_Channels[Channel];
    boolean                       forced = ch->ForcedNoCom;

    ch->State             = COMM_NO_COM_NO_PENDING_REQUEST;        /* SWS_ComM_00898 */
    ch->MinFullComTimer   = 0u;
    ch->LightTimerRunning = FALSE;
    ch->ForcedNoCom       = FALSE;

    ComM_RequestBusMode(Channel, COMM_NO_COMMUNICATION);           /* SWS_ComM_00073 */
    if ((cfg->NmVariant == COMM_NM_VARIANT_FULL) && (ch->NmRequested == TRUE)) {
        (void)Nm_NetworkRelease(Channel);                          /* SWS_ComM_00288 */
        ch->NmRequested = FALSE;
    }
    if (forced == TRUE) {
        ComM_ClearRequestsOfSleepingUsers(Channel);
        if (ComM_ConfigPtr->ResetAfterForcingNoComm == TRUE) {
            BswM_ComM_InitiateReset();                             /* SWS_ComM_00355 */
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Channel state machine                                                      */
/* ------------------------------------------------------------------------- */
static boolean ComM_IsSlaveVariant(ComM_NmVariantType Variant)
{
    return (boolean)((Variant == COMM_NM_VARIANT_SLAVE_ACTIVE) || (Variant == COMM_NM_VARIANT_SLAVE_PASSIVE));
}

/* Shutdown events common to both sub-states of FULL_COMMUNICATION; TRUE if the state was left. */
static boolean ComM_FullComShutdownEvent(NetworkHandleType Channel, uint8 Event)
{
    ComM_NmVariantType variant = ComM_ConfigPtr->Channels[Channel].NmVariant;
    boolean            handled = FALSE;

    if (Event == COMM_EVENT_NM_BUS_SLEEP) {
        ComM_EnterNoCom(Channel);                                  /* SWS_ComM_00637 */
        handled = TRUE;
    } else if ((Event == COMM_EVENT_BUSSM_BUS_SLEEP) && (ComM_IsSlaveVariant(variant) == TRUE)) {
        ComM_EnterNoCom(Channel);                                  /* SWS_ComM_01018 */
        handled = TRUE;
    } else if ((Event == COMM_EVENT_NM_PREPARE_BUS_SLEEP) &&
               ((variant == COMM_NM_VARIANT_FULL) || (variant == COMM_NM_VARIANT_PASSIVE))) {
        ComM_EnterSilentCom(Channel);                              /* SWS_ComM_00826 */
        handled = TRUE;
    } else {
        /* event not relevant in FULL_COMMUNICATION */
    }
    return handled;
}

static void ComM_StateNetworkRequested(NetworkHandleType Channel)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    ComM_ChannelRuntimeType*      ch  = &ComM_Channels[Channel];
    boolean userFull = ComM_UserFullEffective(Channel);
    boolean dcm      = ComM_DcmRequest(Channel);

    if ((ComM_LimitActive(Channel) == TRUE) && (dcm == FALSE)) {
        /* SWS_ComM_00303, 00890: the limitation forces the shutdown of the channel */
        boolean forced = ComM_UserRequestsFull(Channel);

        ComM_EnterReadySleep(Channel);
        ch->ForcedNoCom = forced;
    } else {
        switch (cfg->NmVariant) {
        case COMM_NM_VARIANT_FULL:
        case COMM_NM_VARIANT_SLAVE_ACTIVE:
            if ((userFull == FALSE) && (dcm == FALSE)) {
                ComM_EnterReadySleep(Channel);                     /* SWS_ComM_00888, 01017 */
            }
            break;
        case COMM_NM_VARIANT_PASSIVE:
        case COMM_NM_VARIANT_SLAVE_PASSIVE:
            ComM_EnterReadySleep(Channel);                         /* SWS_ComM_00915 */
            break;
        default: /* LIGHT, NONE */
            if ((ch->MinFullComTimer == 0u) && (userFull == FALSE) && (dcm == FALSE)) {
                ComM_EnterReadySleep(Channel);                     /* SWS_ComM_00889 */
            }
            break;
        }
    }
}

static void ComM_StateReadySleep(NetworkHandleType Channel)
{
    const ComM_ChannelConfigType* cfg = &ComM_ConfigPtr->Channels[Channel];
    const ComM_ChannelRuntimeType* ch  = &ComM_Channels[Channel];
    boolean canRequest = (boolean)((cfg->NmVariant != COMM_NM_VARIANT_PASSIVE) &&
                                   (cfg->NmVariant != COMM_NM_VARIANT_SLAVE_PASSIVE));

    if ((canRequest == TRUE) &&
        ((ComM_UserFullEffective(Channel) == TRUE) || (ComM_DcmRequest(Channel) == TRUE))) {
        ComM_EnterNetworkRequested(Channel);                       /* SWS_ComM_00882, 00883 */
    } else if (cfg->BusType == COMM_BUS_TYPE_INTERNAL) {
        ComM_EnterNoCom(Channel);                                  /* SWS_ComM_00671 */
    } else if ((cfg->NmVariant == COMM_NM_VARIANT_LIGHT) && (ch->LightTimerRunning == TRUE) &&
               (ch->LightTimer == 0u)) {
        ComM_EnterNoCom(Channel);                                  /* SWS_ComM_00610 */
    } else {
        /* wait for the network management or the bus state manager */
    }
}

static void ComM_Step(NetworkHandleType Channel, uint8 Event)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];
    boolean wanted = (boolean)((ComM_UserFullEffective(Channel) == TRUE) ||
                               (ComM_DcmRequest(Channel) == TRUE) || (ch->WakeReasons != 0u));

    switch (ch->State) {
    case COMM_NO_COM_NO_PENDING_REQUEST:
        if (wanted == TRUE) {
            ch->State = COMM_NO_COM_REQUEST_PENDING;               /* SWS_ComM_00875, 00876, 00893, 00894 */
        }
        break;

    case COMM_NO_COM_REQUEST_PENDING:
        if (wanted == FALSE) {
            ch->State = COMM_NO_COM_NO_PENDING_REQUEST;            /* SWS_ComM_00897 */
        } else if (ch->CommunicationAllowed == TRUE) {
            ComM_EnterFullCom(Channel, COMM_FULL_COM_NETWORK_REQUESTED);   /* SWS_ComM_00895 */
        } else {
            /* wait for ComM_CommunicationAllowed(TRUE) */
        }
        break;

    case COMM_FULL_COM_NETWORK_REQUESTED:
        if (ComM_FullComShutdownEvent(Channel, Event) == FALSE) {
            ComM_StateNetworkRequested(Channel);
        }
        break;

    case COMM_FULL_COM_READY_SLEEP:
        if (ComM_FullComShutdownEvent(Channel, Event) == FALSE) {
            ComM_StateReadySleep(Channel);
        }
        break;

    case COMM_SILENT_COM:
        if (Event == COMM_EVENT_NM_BUS_SLEEP) {
            ComM_EnterNoCom(Channel);                              /* SWS_ComM_00295 */
        } else if (Event == COMM_EVENT_NM_NETWORK_MODE) {
            ComM_EnterFullCom(Channel, COMM_FULL_COM_READY_SLEEP); /* SWS_ComM_00296 */
        } else if ((ComM_UserFullEffective(Channel) == TRUE) || (ComM_DcmRequest(Channel) == TRUE)) {
            ComM_EnterFullCom(Channel, COMM_FULL_COM_NETWORK_REQUESTED);   /* SWS_ComM_00877, 00878 */
        } else {
            /* wait for the network management */
        }
        break;

    default:
        ch->State = COMM_NO_COM_NO_PENDING_REQUEST;
        break;
    }
}

/* Runs the state machine until it is stable (bounded). */
static void ComM_Settle(NetworkHandleType Channel, uint8 Event)
{
    const ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];
    uint8 event = Event;
    uint8 i;

    for (i = 0u; i < COMM_MAX_TRANSITIONS_PER_CALL; i++) {
        ComM_StateType before = ch->State;

        ComM_Step(Channel, event);
        event = COMM_EVENT_NONE;
        if (ch->State == before) {
            break;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Parameter checks                                                           */
/* ------------------------------------------------------------------------- */
static boolean ComM_CheckChannel(NetworkHandleType Channel, uint8 ApiId)
{
    boolean ok = TRUE;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(ApiId, COMM_E_UNINIT);
        ok = FALSE;
    } else if (Channel >= ComM_ConfigPtr->NumChannels) {
        COMM_DET_REPORT(ApiId, COMM_E_WRONG_PARAMETERS);
        ok = FALSE;
    } else {
        /* valid */
    }
    (void)ApiId;
    return ok;
}

static boolean ComM_CheckUser(ComM_UserHandleType User, uint8 ApiId)
{
    boolean ok = TRUE;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(ApiId, COMM_E_UNINIT);
        ok = FALSE;
    } else if (User >= ComM_ConfigPtr->NumUsers) {
        COMM_DET_REPORT(ApiId, COMM_E_WRONG_PARAMETERS);
        ok = FALSE;
    } else {
        /* valid */
    }
    (void)ApiId;
    return ok;
}

static boolean ComM_ConfigIsValid(const ComM_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr->NumChannels == 0u) || (ConfigPtr->NumChannels > COMM_MAX_CHANNELS) ||
        (ConfigPtr->Channels == NULL_PTR) || (ConfigPtr->NumUsers > COMM_MAX_USERS) ||
        ((ConfigPtr->NumUsers > 0u) && (ConfigPtr->Users == NULL_PTR))) {
        retVal = FALSE;
    } else {
        uint8 i;

        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumChannels); i++) {
            const ComM_ChannelConfigType* cfg = &ConfigPtr->Channels[i];

            if ((cfg->BusType != COMM_BUS_TYPE_INTERNAL) &&
                ((cfg->BusSMRequestComMode == NULL_PTR) || (cfg->BusSMGetCurrentComMode == NULL_PTR))) {
                retVal = FALSE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            uint8 k;

            for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumUsers); i++) {
                const ComM_UserConfigType* cfg = &ConfigPtr->Users[i];

                if ((cfg->NumChannels > 0u) && (cfg->Channels == NULL_PTR)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else {
                    for (k = 0u; (retDone == FALSE) && (k < cfg->NumChannels); k++) {
                        if (cfg->Channels[k] >= ConfigPtr->NumChannels) {
                            retVal = FALSE;
                            retDone = TRUE;
                        }
                    }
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
/* Initialisation                                                             */
/* ------------------------------------------------------------------------- */
void ComM_Init(const ComM_ConfigType* ConfigPtr)
{
    uint8 i;

    ComM_InitStatus = COMM_UNINIT;
    if (ConfigPtr == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_INIT, COMM_E_PARAM_POINTER);
    } else if (ComM_ConfigIsValid(ConfigPtr) == FALSE) {
        COMM_DET_REPORT(COMM_SID_INIT, COMM_E_INIT_FAILED);
    } else {
        ComM_ConfigPtr              = ConfigPtr;
        ComM_EcuGroupClassification = ConfigPtr->EcuGroupClassification;
        ComM_InhibitCounter         = 0u;

        for (i = 0u; i < ConfigPtr->NumChannels; i++) {
            ComM_ChannelRuntimeType* ch = &ComM_Channels[i];

            ch->State                = COMM_NO_COM_NO_PENDING_REQUEST;   /* SWS_ComM_00485 */
            ch->IndicatedMode        = COMM_NO_COMMUNICATION;
            ch->BusRequestMode       = COMM_NO_COMMUNICATION;
            ch->BusRequestPending    = FALSE;
            ch->CommunicationAllowed = FALSE;                            /* SWS_ComM_00884 */
            ch->DcmActive            = FALSE;
            ch->NmRequested          = FALSE;
            ch->ForcedNoCom          = FALSE;
            ch->LightTimerRunning    = FALSE;
            ch->WakeReasons          = 0u;
            ch->Inhibition           = 0u;
            if (ConfigPtr->Channels[i].NoWakeup == TRUE) {
                ch->Inhibition |= COMM_INHIBITION_WAKEUP;
            }
            if (ConfigPtr->Channels[i].NoCom == TRUE) {
                ch->Inhibition |= COMM_INHIBITION_LIMIT_TO_NO_COM;
            }
            ch->MinFullComTimer = 0u;
            ch->LightTimer      = 0u;
            ch->EventHead       = 0u;
            ch->EventCount      = 0u;
        }
        for (i = 0u; i < ConfigPtr->NumUsers; i++) {
            ComM_Users[i].Request      = COMM_NO_COMMUNICATION;
            ComM_Users[i].NotifiedMode = COMM_NO_COMMUNICATION;
        }
        ComM_InitStatus = COMM_INIT;
    }
}

void ComM_DeInit(void)
{
    boolean retDone = FALSE;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(COMM_SID_DEINIT, COMM_E_UNINIT);
    } else {
        uint8 i;

        /* De-initialisation is only performed when every channel is shut down (SWS_ComM_00794). */
        for (i = 0u; (retDone == FALSE) && (i < ComM_ConfigPtr->NumChannels); i++) {
            if (ComM_MainMode(ComM_Channels[i].State) != COMM_NO_COMMUNICATION) {
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            ComM_InitStatus = COMM_UNINIT;
        }
    }
}

Std_ReturnType ComM_GetStatus(ComM_InitStatusType* Status)
{
    Std_ReturnType retVal;

    if (Status == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_STATUS, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *Status = ComM_InitStatus;
        retVal = E_OK;
    }

    return retVal;
}

void ComM_GetVersionInfo(Std_VersionInfoType* Versioninfo)
{
    if (Versioninfo == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_VERSION_INFO, COMM_E_PARAM_POINTER);
    } else {
        Versioninfo->vendorID         = COMM_VENDOR_ID;
        Versioninfo->moduleID         = COMM_MODULE_ID;
        Versioninfo->sw_major_version = COMM_SW_MAJOR_VERSION;
        Versioninfo->sw_minor_version = COMM_SW_MINOR_VERSION;
        Versioninfo->sw_patch_version = COMM_SW_PATCH_VERSION;
    }
}

/* ------------------------------------------------------------------------- */
/* User interface                                                             */
/* ------------------------------------------------------------------------- */
static boolean ComM_UserInhibited(ComM_UserHandleType User)
{
    boolean retVal;
    boolean retDone = FALSE;
    const ComM_UserConfigType* cfg = &ComM_ConfigPtr->Users[User];
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < cfg->NumChannels); i++) {
        if (ComM_RequestInhibited(cfg->Channels[i]) == TRUE) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

Std_ReturnType ComM_RequestComMode(ComM_UserHandleType User, ComM_ModeType ComMode)
{
    Std_ReturnType retVal;
    Std_ReturnType result = E_OK;

    if (ComM_CheckUser(User, COMM_SID_REQUEST_COM_MODE) == FALSE) {
        retVal = E_NOT_OK;
    } else if ((ComMode != COMM_NO_COMMUNICATION) && (ComMode != COMM_FULL_COMMUNICATION)) {
        COMM_DET_REPORT(COMM_SID_REQUEST_COM_MODE, COMM_E_WRONG_PARAMETERS);   /* SWS_ComM_00151 */
        retVal = E_NOT_OK;
    } else {
        /* The request is stored even while it is inhibited (SWS_ComM_00839, 00840). */
        SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
        ComM_Users[User].Request = ComMode;
        SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();

        if ((ComMode == COMM_FULL_COMMUNICATION) && (ComM_UserInhibited(User) == TRUE)) {
            SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
            if (ComM_InhibitCounter < 0xFFFFu) {
                ComM_InhibitCounter++;
            }
            SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
            result = COMM_E_MODE_LIMITATION;
        }
        retVal = result;
    }

    return retVal;
}

Std_ReturnType ComM_GetMaxComMode(ComM_UserHandleType User, ComM_ModeType* ComMode)
{
    Std_ReturnType retVal;

    if (ComM_CheckUser(User, COMM_SID_GET_MAX_COM_MODE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (ComMode == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_MAX_COM_MODE, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *ComMode = (ComM_UserInhibited(User) == TRUE) ? COMM_NO_COMMUNICATION : COMM_FULL_COMMUNICATION;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_GetRequestedComMode(ComM_UserHandleType User, ComM_ModeType* ComMode)
{
    Std_ReturnType retVal;

    if (ComM_CheckUser(User, COMM_SID_GET_REQUESTED_COM_MODE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (ComMode == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_REQUESTED_COM_MODE, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *ComMode = ComM_Users[User].Request;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_GetCurrentComMode(ComM_UserHandleType User, ComM_ModeType* ComMode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const ComM_UserConfigType* cfg;
    ComM_ModeType lowest = COMM_FULL_COMMUNICATION;
    uint8 i;

    if (ComM_CheckUser(User, COMM_SID_GET_CURRENT_COM_MODE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (ComMode == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_CURRENT_COM_MODE, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        /* The actual mode is owned by the bus state managers (SWS_ComM_00084); a
         * user of several channels gets the lowest mode (SWS_ComM_00176).        */
        cfg = &ComM_ConfigPtr->Users[User];
        for (i = 0u; (retDone == FALSE) && (i < cfg->NumChannels); i++) {
            NetworkHandleType             channel = cfg->Channels[i];
            const ComM_ChannelConfigType* chCfg   = &ComM_ConfigPtr->Channels[channel];
            ComM_ModeType                 mode    = COMM_NO_COMMUNICATION;

            if (chCfg->BusType == COMM_BUS_TYPE_INTERNAL) {
                mode = ComM_MainMode(ComM_Channels[channel].State);
            } else if (chCfg->BusSMGetCurrentComMode(channel, &mode) != E_OK) {
                retVal = E_NOT_OK;
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
            if (retDone == FALSE) {
                if (mode < lowest) {
                    lowest = mode;
                }
            }
        }
        if (retDone == FALSE) {
            *ComMode = lowest;
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Channel status and mode inhibition                                         */
/* ------------------------------------------------------------------------- */
Std_ReturnType ComM_GetState(NetworkHandleType Channel, ComM_StateType* State)
{
    Std_ReturnType retVal;

    if (ComM_CheckChannel(Channel, COMM_SID_GET_STATE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (State == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_STATE, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *State = ComM_Channels[Channel].State;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_GetInhibitionStatus(NetworkHandleType Channel, ComM_InhibitionStatusType* Status)
{
    Std_ReturnType retVal;

    if (ComM_CheckChannel(Channel, COMM_SID_GET_INHIBITION_STATUS) == FALSE) {
        retVal = E_NOT_OK;
    } else if (Status == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_GET_INHIBITION_STATUS, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *Status = ComM_Channels[Channel].Inhibition;
        retVal = E_OK;
    }

    return retVal;
}

static void ComM_SetInhibition(NetworkHandleType Channel, ComM_InhibitionStatusType Bit, boolean Status)
{
    SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
    if (Status == TRUE) {
        ComM_Channels[Channel].Inhibition |= Bit;
    } else {
        ComM_Channels[Channel].Inhibition &= (ComM_InhibitionStatusType)(~Bit);
    }
    SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
}

Std_ReturnType ComM_PreventWakeUp(NetworkHandleType Channel, boolean Status)
{
    Std_ReturnType retVal;

    if (ComM_CheckChannel(Channel, COMM_SID_PREVENT_WAKE_UP) == FALSE) {
        retVal = E_NOT_OK;
    } else if (ComM_ConfigPtr->WakeupInhibitionEnabled == FALSE) {
        retVal = E_NOT_OK;
    } else {
        ComM_SetInhibition(Channel, COMM_INHIBITION_WAKEUP, Status);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_LimitChannelToNoComMode(NetworkHandleType Channel, boolean Status)
{
    Std_ReturnType retVal;

    if (ComM_CheckChannel(Channel, COMM_SID_LIMIT_CHANNEL_TO_NO_COM_MODE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (ComM_ConfigPtr->ModeLimitationEnabled == FALSE) {
        retVal = E_NOT_OK;
    } else {
        ComM_SetInhibition(Channel, COMM_INHIBITION_LIMIT_TO_NO_COM, Status);     /* SWS_ComM_00842 */
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_LimitECUToNoComMode(boolean Status)
{
    Std_ReturnType retVal;
    uint8 i;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(COMM_SID_LIMIT_ECU_TO_NO_COM_MODE, COMM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ComM_ConfigPtr->ModeLimitationEnabled == FALSE) {
        retVal = E_NOT_OK;
    } else {
        for (i = 0u; i < ComM_ConfigPtr->NumChannels; i++) {
            ComM_SetInhibition(i, COMM_INHIBITION_LIMIT_TO_NO_COM, Status);
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_ReadInhibitCounter(uint16* CounterValue)
{
    Std_ReturnType retVal;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(COMM_SID_READ_INHIBIT_COUNTER, COMM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (CounterValue == NULL_PTR) {
        COMM_DET_REPORT(COMM_SID_READ_INHIBIT_COUNTER, COMM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *CounterValue = ComM_InhibitCounter;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_ResetInhibitCounter(void)
{
    Std_ReturnType retVal;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(COMM_SID_RESET_INHIBIT_COUNTER, COMM_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        ComM_InhibitCounter = 0u;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType ComM_SetECUGroupClassification(ComM_InhibitionStatusType Status)
{
    Std_ReturnType retVal;

    if (ComM_InitStatus != COMM_INIT) {
        COMM_DET_REPORT(COMM_SID_SET_ECU_GROUP_CLASSIFICATION, COMM_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        ComM_EcuGroupClassification = Status;
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Dcm                                                                        */
/* ------------------------------------------------------------------------- */
void ComM_DCM_ActiveDiagnostic(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_DCM_ACTIVE_DIAGNOSTIC) == TRUE) {
        ComM_Channels[Channel].DcmActive = TRUE;
    }
}

void ComM_DCM_InactiveDiagnostic(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_DCM_INACTIVE_DIAGNOSTIC) == TRUE) {
        ComM_Channels[Channel].DcmActive = FALSE;
    }
}

/* ------------------------------------------------------------------------- */
/* EcuM / BswM                                                                */
/* ------------------------------------------------------------------------- */
static void ComM_SetWakeReason(NetworkHandleType Channel, uint8 Reason)
{
    ComM_ChannelRuntimeType* ch = &ComM_Channels[Channel];

    /* Passive wake-ups are only evaluated while the channel is shut down. */
    SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0();
    if (ComM_MainMode(ch->State) == COMM_NO_COMMUNICATION) {
        ch->WakeReasons |= Reason;
    }
    SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0();
}

void ComM_EcuM_WakeUpIndication(NetworkHandleType Channel)
{
    uint8 i;

    if (ComM_CheckChannel(Channel, COMM_SID_ECUM_WAKE_UP_INDICATION) == FALSE) {
        /* nothing to do */
    } else if (ComM_ConfigPtr->SynchronousWakeUp == TRUE) {
        for (i = 0u; i < ComM_ConfigPtr->NumChannels; i++) {
            ComM_SetWakeReason(i, COMM_WAKE_ECUM);                 /* SWS_ComM_00694 */
        }
    } else {
        ComM_SetWakeReason(Channel, COMM_WAKE_ECUM);               /* SWS_ComM_00893 */
    }
}

void ComM_CommunicationAllowed(NetworkHandleType Channel, boolean Allowed)
{
    if (ComM_CheckChannel(Channel, COMM_SID_COMMUNICATION_ALLOWED) == TRUE) {
        ComM_Channels[Channel].CommunicationAllowed = (boolean)(Allowed != FALSE);   /* SWS_ComM_00885 */
    }
}

/* ------------------------------------------------------------------------- */
/* Nm                                                                         */
/* ------------------------------------------------------------------------- */
void ComM_Nm_NetworkStartIndication(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_NM_NETWORK_START_INDICATION) == TRUE) {
        ComM_SetWakeReason(Channel, COMM_WAKE_NM_NETWORK_START);   /* SWS_ComM_00583 */
    }
}

void ComM_Nm_RestartIndication(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_NM_RESTART_INDICATION) == TRUE) {
        ComM_SetWakeReason(Channel, COMM_WAKE_NM_RESTART);         /* SWS_ComM_00894 */
    }
}

void ComM_Nm_NetworkMode(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_NM_NETWORK_MODE) == TRUE) {
        ComM_PushEvent(Channel, COMM_EVENT_NM_NETWORK_MODE);
    }
}

void ComM_Nm_PrepareBusSleepMode(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_NM_PREPARE_BUS_SLEEP_MODE) == TRUE) {
        ComM_PushEvent(Channel, COMM_EVENT_NM_PREPARE_BUS_SLEEP);
    }
}

void ComM_Nm_BusSleepMode(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_NM_BUS_SLEEP_MODE) == TRUE) {
        ComM_PushEvent(Channel, COMM_EVENT_NM_BUS_SLEEP);
    }
}

/* ------------------------------------------------------------------------- */
/* Bus state manager                                                          */
/* ------------------------------------------------------------------------- */
void ComM_BusSM_ModeIndication(NetworkHandleType Channel, ComM_ModeType ComMode)
{
    if (ComM_CheckChannel(Channel, COMM_SID_BUSSM_MODE_INDICATION) == FALSE) {
        /* nothing to do */
    } else if (ComMode > COMM_FULL_COMMUNICATION) {
        COMM_DET_REPORT(COMM_SID_BUSSM_MODE_INDICATION, COMM_E_WRONG_PARAMETERS);
    } else {
        ComM_HandleModeIndication(Channel, ComMode);
    }
}

void ComM_BusSM_BusSleepMode(NetworkHandleType Channel)
{
    if (ComM_CheckChannel(Channel, COMM_SID_BUSSM_BUS_SLEEP_MODE) == TRUE) {
        ComM_PushEvent(Channel, COMM_EVENT_BUSSM_BUS_SLEEP);
    }
}

/* ------------------------------------------------------------------------- */
/* Scheduled function                                                         */
/* ------------------------------------------------------------------------- */
void ComM_MainFunction(NetworkHandleType Channel)
{
    ComM_ChannelRuntimeType* ch;
    uint8 event;
    uint8 i;

    if (ComM_InitStatus != COMM_INIT) {
        /* main functions return silently before initialisation */
    } else if (Channel >= ComM_ConfigPtr->NumChannels) {
        COMM_DET_REPORT(COMM_SID_MAIN_FUNCTION, COMM_E_WRONG_PARAMETERS);
    } else {
        ch = &ComM_Channels[Channel];

        /* A request the bus state manager refused is repeated until it is accepted. */
        if (ch->BusRequestPending == TRUE) {
            ComM_RequestBusMode(Channel, ch->BusRequestMode);
        }

        if (ch->MinFullComTimer > 0u) {
            ch->MinFullComTimer--;
        }
        if ((ch->LightTimerRunning == TRUE) && (ch->LightTimer > 0u)) {
            ch->LightTimer--;
        }

        /* Indications of Nm and the bus state manager first, in order of arrival. */
        for (i = 0u; i < COMM_EVENT_QUEUE_SIZE; i++) {
            event = ComM_PopEvent(Channel);
            if (event == COMM_EVENT_NONE) {
                break;
            }
            ComM_Settle(Channel, event);
        }
        /* Then requests, releases, inhibitions and timers. */
        ComM_Settle(Channel, COMM_EVENT_NONE);
    }
}
