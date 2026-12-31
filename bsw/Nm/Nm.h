/**
 * @file    Nm.h
 * @brief   Generic Network Management Interface (SWS_NetworkManagementInterface).
 *
 * The Nm adapts the bus independent requests of the ComM to the bus specific
 * network management of each channel and forwards the indications of the bus
 * NMs to the ComM.  The bus NM of a channel is described by a function table
 * in the configuration, so any <Bus>Nm with the standardised API can be
 * plugged in.  The NM coordinator functionality is not part of this module.
 */
#ifndef NM_H
#define NM_H

#include "NmStack_Types.h"
#include "Nm_Cbk.h"

#define NM_VENDOR_ID                          STD_VENDOR_ID
#define NM_MODULE_ID                          29u
#define NM_AR_RELEASE_MAJOR_VERSION           4u
#define NM_AR_RELEASE_MINOR_VERSION           8u
#define NM_AR_RELEASE_REVISION_VERSION        0u
#define NM_SW_MAJOR_VERSION                   1u
#define NM_SW_MINOR_VERSION                   0u
#define NM_SW_PATCH_VERSION                   0u

/* Service IDs */
#define NM_SID_INIT                           0x00u
#define NM_SID_PASSIVE_START_UP               0x01u
#define NM_SID_NETWORK_REQUEST                0x02u
#define NM_SID_NETWORK_RELEASE                0x03u
#define NM_SID_DISABLE_COMMUNICATION          0x04u
#define NM_SID_ENABLE_COMMUNICATION           0x05u
#define NM_SID_SET_USER_DATA                  0x06u
#define NM_SID_GET_USER_DATA                  0x07u
#define NM_SID_GET_PDU_DATA                   0x08u
#define NM_SID_REPEAT_MESSAGE_REQUEST         0x09u
#define NM_SID_GET_NODE_IDENTIFIER            0x0Au
#define NM_SID_GET_LOCAL_NODE_IDENTIFIER      0x0Bu
#define NM_SID_CHECK_REMOTE_SLEEP_INDICATION  0x0Du
#define NM_SID_GET_STATE                      0x0Eu
#define NM_SID_GET_VERSION_INFO               0x0Fu
#define NM_SID_MAIN_FUNCTION                  0x10u
#define NM_SID_NETWORK_START_INDICATION       0x11u
#define NM_SID_NETWORK_MODE                   0x12u
#define NM_SID_PREPARE_BUS_SLEEP_MODE         0x13u
#define NM_SID_BUS_SLEEP_MODE                 0x14u
#define NM_SID_PDU_RX_INDICATION              0x15u
#define NM_SID_STATE_CHANGE_NOTIFICATION      0x16u
#define NM_SID_REMOTE_SLEEP_INDICATION        0x17u
#define NM_SID_REMOTE_SLEEP_CANCELLATION      0x18u
#define NM_SID_SYNCHRONIZATION_POINT          0x19u
#define NM_SID_REPEAT_MESSAGE_INDICATION      0x1Au
#define NM_SID_TX_TIMEOUT_EXCEPTION           0x1Bu
#define NM_SID_CAR_WAKE_UP_INDICATION         0x1Du

/* Development errors */
#define NM_E_UNINIT                           0x00u
#define NM_E_INVALID_CHANNEL                  0x01u
#define NM_E_PARAM_POINTER                    0x02u

/**
 * API of one bus specific network management (CanNm, FrNm, UdpNm, a CDD ...).
 * Services a bus NM does not offer are left NULL_PTR; the corresponding Nm
 * service then returns E_NOT_OK.
 */
typedef struct {
    Std_ReturnType (*PassiveStartUp)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*NetworkRequest)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*NetworkRelease)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*DisableCommunication)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*EnableCommunication)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*SetUserData)(NetworkHandleType nmChannelHandle, const uint8* nmUserDataPtr);
    Std_ReturnType (*GetUserData)(NetworkHandleType nmChannelHandle, uint8* nmUserDataPtr);
    Std_ReturnType (*GetPduData)(NetworkHandleType nmChannelHandle, uint8* nmPduDataPtr);
    Std_ReturnType (*RepeatMessageRequest)(NetworkHandleType nmChannelHandle);
    Std_ReturnType (*GetNodeIdentifier)(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr);
    Std_ReturnType (*GetLocalNodeIdentifier)(NetworkHandleType nmChannelHandle, uint8* nmNodeIdPtr);
    Std_ReturnType (*CheckRemoteSleepIndication)(NetworkHandleType nmChannelHandle, boolean* nmRemoteSleepIndPtr);
    Std_ReturnType (*GetState)(NetworkHandleType nmChannelHandle, Nm_StateType* nmStatePtr, Nm_ModeType* nmModePtr);
} Nm_BusNmApiType;

typedef struct {
    /** NmComMChannelRef: network handle used by the ComM and by the bus NM for this channel. */
    NetworkHandleType      NetworkHandle;
    Nm_BusNmType           BusNmType;
    const Nm_BusNmApiType* BusNm;
} Nm_ChannelConfigType;

/** Optional callouts for indications that are not consumed by the ComM (NULL_PTR = unused). */
typedef struct {
    void (*PduRxIndication)(NetworkHandleType nmNetworkHandle);
    void (*StateChangeNotification)(NetworkHandleType nmNetworkHandle, Nm_StateType nmPreviousState,
                                    Nm_StateType nmCurrentState);
    void (*RemoteSleepIndication)(NetworkHandleType nmNetworkHandle);
    void (*RemoteSleepCancellation)(NetworkHandleType nmNetworkHandle);
    void (*RepeatMessageIndication)(NetworkHandleType nmNetworkHandle, boolean pnLearningBitSet);
    void (*TxTimeoutException)(NetworkHandleType nmNetworkHandle);
    /** NmCarWakeUpCallout; when NULL_PTR the indication goes to BswM_Nm_CarWakeUpIndication(). */
    void (*CarWakeUpIndication)(NetworkHandleType nmNetworkHandle);
} Nm_CalloutConfigType;

typedef struct Nm_ConfigType_s {
    const Nm_ChannelConfigType* Channels;
    uint8                       NumChannels;
    const Nm_CalloutConfigType* Callouts;      /* may be NULL_PTR */
} Nm_ConfigType;

void Nm_Init(const Nm_ConfigType* ConfigPtr);
Std_ReturnType Nm_PassiveStartUp(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_NetworkRequest(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_NetworkRelease(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_DisableCommunication(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_EnableCommunication(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_SetUserData(NetworkHandleType NetworkHandle, const uint8* nmUserDataPtr);
Std_ReturnType Nm_GetUserData(NetworkHandleType NetworkHandle, uint8* nmUserDataPtr);
Std_ReturnType Nm_GetPduData(NetworkHandleType NetworkHandle, uint8* nmPduData);
Std_ReturnType Nm_RepeatMessageRequest(NetworkHandleType NetworkHandle);
Std_ReturnType Nm_GetNodeIdentifier(NetworkHandleType NetworkHandle, uint8* nmNodeIdPtr);
Std_ReturnType Nm_GetLocalNodeIdentifier(NetworkHandleType NetworkHandle, uint8* nmNodeIdPtr);
Std_ReturnType Nm_CheckRemoteSleepIndication(NetworkHandleType nmNetworkHandle, boolean* nmRemoteSleepIndPtr);
Std_ReturnType Nm_GetState(NetworkHandleType nmNetworkHandle, Nm_StateType* nmStatePtr, Nm_ModeType* nmModePtr);
void Nm_GetVersionInfo(Std_VersionInfoType* nmVerInfoPtr);
void Nm_MainFunction(void);

#endif /* NM_H */
