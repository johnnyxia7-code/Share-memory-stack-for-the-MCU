/**
 * @file    NmStack_PBcfg.c
 * @brief   Example configuration that wires ComM, CanSM, Nm and CanNm together.
 */
#include "NmStack_Cfg.h"

/* ------------------------------------------------------------------------- */
/* ComM: one CAN channel with full NM, two users                              */
/* ------------------------------------------------------------------------- */
static const ComM_ChannelConfigType ComM_Channels[] = {
    {
        COMM_BUS_TYPE_CAN,
        COMM_NM_VARIANT_FULL,
        CanSM_RequestComMode,           /* bus state manager of the channel */
        CanSM_GetCurrentComMode,
        0u,                             /* TMinFullComModeDuration: not used with full NM */
        0u,                             /* NmLightTimeout: not used with full NM          */
        FALSE,                          /* ComMNoCom    */
        FALSE                           /* ComMNoWakeup */
    }
};

static const NetworkHandleType ComM_UserChannels[] = { NMSTACK_NETWORK };

static const ComM_UserConfigType ComM_Users[] = {
    { ComM_UserChannels, 1u, NmStack_UserModeNotification },   /* NMSTACK_USER_APPLICATION */
    { ComM_UserChannels, 1u, NULL_PTR }                        /* NMSTACK_USER_GATEWAY     */
};

const ComM_ConfigType ComM_Config = {
    ComM_Channels, 1u,
    ComM_Users, 2u,
    TRUE,                               /* ComMModeLimitationEnabled   */
    TRUE,                               /* ComMWakeupInhibitionEnabled */
    FALSE,                              /* ComMSynchronousWakeUp       */
    FALSE,                              /* ComMResetAfterForcingNoComm */
    (ComM_InhibitionStatusType)(COMM_INHIBITION_WAKEUP | COMM_INHIBITION_LIMIT_TO_NO_COM)
};

/* ------------------------------------------------------------------------- */
/* CanSM: the network consists of one controller                              */
/* ------------------------------------------------------------------------- */
static const uint8 CanSM_Controllers[] = { NMSTACK_CAN_CONTROLLER };

static const CanSM_NetworkConfigType CanSM_Networks[] = {
    {
        NMSTACK_NETWORK,
        CanSM_Controllers, 1u,
        NMSTACK_BOR_TIME_L1,
        NMSTACK_BOR_TIME_L2,
        NMSTACK_BOR_TIME_TX_ENSURED,
        5u,                             /* CanSMBorCounterL1ToL2         */
        FALSE,                          /* CanSMBorTxConfirmationPolling */
        NMSTACK_DEM_EVENT_BUS_OFF
    }
};

const CanSM_ConfigType CanSM_Config = {
    CanSM_Networks, 1u,
    NMSTACK_MS_TO_TICKS(50u),           /* CanSMModeRequestRepetitionTime */
    5u,                                 /* CanSMModeRequestRepetitionMax  */
    NULL_PTR
};

/* ------------------------------------------------------------------------- */
/* Nm: the channel is served by CanNm; a Tx time-out restarts the controller  */
/* ------------------------------------------------------------------------- */
static const Nm_ChannelConfigType Nm_Channels[] = {
    { NMSTACK_NETWORK, NM_BUSNM_CANNM, &CanNm_BusNmApi }
};

static const Nm_CalloutConfigType Nm_Callouts = {
    NULL_PTR,                           /* PduRxIndication         */
    NULL_PTR,                           /* StateChangeNotification */
    NULL_PTR,                           /* RemoteSleepIndication   */
    NULL_PTR,                           /* RemoteSleepCancellation */
    NULL_PTR,                           /* RepeatMessageIndication */
    CanSM_TxTimeoutException,           /* TxTimeoutException      */
    NULL_PTR                            /* CarWakeUpIndication     */
};

const Nm_ConfigType Nm_Config = { Nm_Channels, 1u, &Nm_Callouts };

/* ------------------------------------------------------------------------- */
/* CanNm                                                                      */
/* ------------------------------------------------------------------------- */
static const PduIdType CanNm_RxPdus[] = { NMSTACK_CANNM_RX_PDU };

static const CanNm_ChannelConfigType CanNm_Channels[] = {
    {
        NMSTACK_NETWORK,
        NMSTACK_CANIF_TX_NM_PDU,
        NMSTACK_CANNM_TX_CONFIRMATION,
        CanNm_RxPdus, 1u,
        8u,                             /* PDU length                    */
        CANNM_PDU_BYTE_0,               /* node identifier               */
        CANNM_PDU_BYTE_1,               /* control bit vector            */
        NMSTACK_NODE_ID,
        NMSTACK_NM_TIMEOUT,
        NMSTACK_NM_REPEAT_MESSAGE,
        NMSTACK_NM_WAIT_BUS_SLEEP,
        NMSTACK_NM_MSG_CYCLE,
        NMSTACK_NM_MSG_CYCLE_OFFSET,
        0u,                             /* CanNmMsgReducedTime           */
        NMSTACK_MS_TO_TICKS(100u),      /* CanNmMsgTimeoutTime           */
        0u,                             /* CanNmRemoteSleepIndTime       */
        NMSTACK_MS_TO_TICKS(20u),       /* CanNmImmediateNmCycleTime     */
        3u,                             /* CanNmImmediateNmTransmissions */
        TRUE,                           /* node detection                */
        FALSE,                          /* repeat message indication     */
        TRUE,                           /* active wake-up bit            */
        FALSE,                          /* immediate restart             */
        FALSE,                          /* bus load reduction            */
        FALSE                           /* stay in Prepare Bus-Sleep     */
    }
};

const CanNm_ConfigType CanNm_Config = {
    CanNm_Channels, 1u,
    FALSE,                              /* passive mode                  */
    FALSE,                              /* immediate Tx confirmation     */
    TRUE,                               /* user data                     */
    TRUE,                               /* communication control         */
    FALSE,                              /* bus synchronization           */
    FALSE,                              /* remote sleep indication       */
    FALSE,                              /* PDU Rx indication             */
    FALSE,                              /* state change indication       */
    FALSE                               /* coordinator sync support      */
};
