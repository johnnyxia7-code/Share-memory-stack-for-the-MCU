/**
 * @file    CanNm.h
 * @brief   CAN Network Management (SWS_CANNetworkManagement) - public API and
 *          configuration types.
 *
 * Implements the AUTOSAR NM coordination algorithm for CAN:
 *
 *   Bus-Sleep  --->  Network Mode { Repeat Message -> Normal Operation <-> Ready Sleep }
 *       ^                                                                     |
 *       +----------------  Prepare Bus-Sleep  <-------------------------------+
 *
 * Integration notes
 *  - CanNm_RxIndication() and CanNm_TxConfirmation() only latch their
 *    information and may be called in interrupt context; they are evaluated by
 *    CanNm_MainFunction().
 *  - The service functions and CanNm_MainFunction() must not preempt each
 *    other for the same channel.
 *  - All times of the configuration are given in calls of CanNm_MainFunction().
 *  - Partial networking, COM user data and the bus load reduction of several
 *    coordinators are not supported.
 */
#ifndef CANNM_H
#define CANNM_H

#include "Nm.h"
#include "CanNm_Cbk.h"

#define CANNM_VENDOR_ID                         STD_VENDOR_ID
#define CANNM_MODULE_ID                         31u
#define CANNM_AR_RELEASE_MAJOR_VERSION          4u
#define CANNM_AR_RELEASE_MINOR_VERSION          8u
#define CANNM_AR_RELEASE_REVISION_VERSION       0u
#define CANNM_SW_MAJOR_VERSION                  1u
#define CANNM_SW_MINOR_VERSION                  0u
#define CANNM_SW_PATCH_VERSION                  0u

/* Service IDs */
#define CANNM_SID_INIT                          0x00u
#define CANNM_SID_PASSIVE_START_UP              0x01u
#define CANNM_SID_NETWORK_REQUEST               0x02u
#define CANNM_SID_NETWORK_RELEASE               0x03u
#define CANNM_SID_SET_USER_DATA                 0x04u
#define CANNM_SID_GET_USER_DATA                 0x05u
#define CANNM_SID_GET_NODE_IDENTIFIER           0x06u
#define CANNM_SID_GET_LOCAL_NODE_IDENTIFIER     0x07u
#define CANNM_SID_REPEAT_MESSAGE_REQUEST        0x08u
#define CANNM_SID_GET_PDU_DATA                  0x0Au
#define CANNM_SID_GET_STATE                     0x0Bu
#define CANNM_SID_DISABLE_COMMUNICATION         0x0Cu
#define CANNM_SID_ENABLE_COMMUNICATION          0x0Du
#define CANNM_SID_DEINIT                        0x10u
#define CANNM_SID_MAIN_FUNCTION                 0x13u
#define CANNM_SID_SET_SLEEP_READY_BIT           0x17u
#define CANNM_SID_TX_CONFIRMATION               0x40u
#define CANNM_SID_RX_INDICATION                 0x42u
#define CANNM_SID_REQUEST_BUS_SYNCHRONIZATION   0xC0u
#define CANNM_SID_CHECK_REMOTE_SLEEP_INDICATION 0xD0u
#define CANNM_SID_GET_VERSION_INFO              0xF1u

/* Development errors */
#define CANNM_E_UNINIT                          0x01u
#define CANNM_E_INVALID_CHANNEL                 0x02u
#define CANNM_E_INVALID_PDUID                   0x03u
#define CANNM_E_INIT_FAILED                     0x05u
#define CANNM_E_PARAM_POINTER                   0x12u
#define CANNM_E_NOT_IN_BUS_SLEEP                0x13u

/* Runtime errors */
#define CANNM_E_NET_START_IND                   0x04u
#define CANNM_E_NETWORK_TIMEOUT                 0x11u

/* Control Bit Vector */
#define CANNM_CBV_REPEAT_MESSAGE_REQUEST        0x01u
#define CANNM_CBV_PN_SHUTDOWN_REQUEST           0x02u
#define CANNM_CBV_NM_COORDINATOR_SLEEP_READY    0x08u
#define CANNM_CBV_ACTIVE_WAKEUP                 0x10u
#define CANNM_CBV_PN_LEARNING                   0x20u
#define CANNM_CBV_PN_INFORMATION                0x40u

/** Position of a system byte in the NM PDU. */
typedef enum {
    CANNM_PDU_BYTE_0 = 0x00,
    CANNM_PDU_BYTE_1 = 0x01,
    CANNM_PDU_OFF    = 0xFF
} CanNm_PduPositionType;

typedef struct {
    /** CanNmComMNetworkHandleRef: handle of the channel in the API and towards Nm. */
    NetworkHandleType     NetworkHandle;
    /** Handle passed to CanIf_Transmit() for the NM PDU of this node. */
    PduIdType             TxPduId;
    /** Handle the CanIf passes to CanNm_TxConfirmation(). */
    PduIdType             TxConfirmationPduId;
    /** Handles the CanIf passes to CanNm_RxIndication() for this channel. */
    const PduIdType*      RxPduIds;
    uint8                 NumRxPdus;
    /** Length of the NM PDU in bytes (system bytes followed by user data). */
    uint8                 PduLength;
    CanNm_PduPositionType NidPosition;              /* CanNmPduNidPosition */
    CanNm_PduPositionType CbvPosition;              /* CanNmPduCbvPosition */
    uint8                 NodeId;                   /* CanNmNodeId         */

    uint32                TimeoutTime;              /* CanNmTimeoutTime: NM-Timeout                     */
    uint32                RepeatMessageTime;        /* CanNmRepeatMessageTime                           */
    uint32                WaitBusSleepTime;         /* CanNmWaitBusSleepTime                            */
    uint32                MsgCycleTime;             /* CanNmMsgCycleTime                                */
    uint32                MsgCycleOffset;           /* CanNmMsgCycleOffset                              */
    uint32                MsgReducedTime;           /* CanNmMsgReducedTime (bus load reduction)         */
    uint32                MsgTimeoutTime;           /* CanNmMsgTimeoutTime, 0 = no Tx supervision       */
    uint32                RemoteSleepIndTime;       /* CanNmRemoteSleepIndTime                          */
    uint32                ImmediateNmCycleTime;     /* CanNmImmediateNmCycleTime                        */
    uint8                 ImmediateNmTransmissions; /* CanNmImmediateNmTransmissions, 0 = disabled      */

    boolean               NodeDetectionEnabled;     /* Repeat Message Request handling                  */
    boolean               RepeatMsgIndEnabled;      /* forward Nm_RepeatMessageIndication               */
    boolean               ActiveWakeupBitEnabled;   /* set the Active Wakeup Bit on active wake-up      */
    boolean               ImmediateRestartEnabled;  /* immediate NM PDU on request in Prepare Bus-Sleep */
    boolean               BusLoadReductionActive;   /* CanNmBusLoadReductionActive                      */
    boolean               StayInPbsEnabled;         /* never leave Prepare Bus-Sleep by timeout         */
} CanNm_ChannelConfigType;

typedef struct CanNm_ConfigType_s {
    const CanNm_ChannelConfigType* Channels;
    uint8                          NumChannels;
    boolean                        PassiveModeEnabled;         /* node only receives NM PDUs           */
    boolean                        ImmediateTxConfEnabled;     /* treat a Tx request as confirmed      */
    boolean                        UserDataEnabled;
    boolean                        ComControlEnabled;          /* CanNm_Disable/EnableCommunication    */
    boolean                        BusSynchronizationEnabled;  /* CanNm_RequestBusSynchronization      */
    boolean                        RemoteSleepIndEnabled;
    boolean                        PduRxIndicationEnabled;
    boolean                        StateChangeIndEnabled;
    boolean                        CoordinatorSyncSupport;     /* CanNm_SetSleepReadyBit               */
} CanNm_ConfigType;

void CanNm_Init(const CanNm_ConfigType* cannmConfigPtr);
void CanNm_DeInit(void);
Std_ReturnType CanNm_PassiveStartUp(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_NetworkRequest(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_NetworkRelease(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_DisableCommunication(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_EnableCommunication(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_SetUserData(NetworkHandleType nmChannelHandle, const uint8* nmUserDataPtr);
Std_ReturnType CanNm_GetUserData(NetworkHandleType nmChannelHandle, uint8* nmUserDataPtr);
Std_ReturnType CanNm_GetNodeIdentifier(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr);
Std_ReturnType CanNm_GetLocalNodeIdentifier(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr);
Std_ReturnType CanNm_RepeatMessageRequest(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_GetPduData(NetworkHandleType nmChannelHandle, uint8* nmPduDataPtr);
Std_ReturnType CanNm_GetState(NetworkHandleType nmChannelHandle, Nm_StateType* nmStatePtr, Nm_ModeType* nmModePtr);
Std_ReturnType CanNm_RequestBusSynchronization(NetworkHandleType nmChannelHandle);
Std_ReturnType CanNm_CheckRemoteSleepIndication(NetworkHandleType nmChannelHandle, boolean* nmRemoteSleepIndPtr);
Std_ReturnType CanNm_SetSleepReadyBit(NetworkHandleType nmChannelHandle, boolean nmSleepReadyBit);
void CanNm_GetVersionInfo(Std_VersionInfoType* versioninfo);
void CanNm_MainFunction(void);

/** CanNm services in the form expected by Nm_ChannelConfigType::BusNm. */
extern const Nm_BusNmApiType CanNm_BusNmApi;

#endif /* CANNM_H */
