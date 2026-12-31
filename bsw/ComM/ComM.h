/**
 * @file    ComM.h
 * @brief   Communication Manager (SWS_COMManager) - public API and configuration types.
 *
 * The ComM collects the communication requests of its users and of the Dcm,
 * runs one state machine per channel and drives the bus state manager and the
 * network management of that channel accordingly.
 *
 * Integration notes
 *  - The handle of a channel is its index in ComM_ConfigType::Channels.  The
 *    same value is used as NetworkHandleType towards the bus state manager,
 *    Nm, BswM and Dcm.
 *  - The bus state manager is called through the function pointers of the
 *    channel configuration; Nm, BswM and Dcm are called directly.
 *  - All state transitions are executed by ComM_MainFunction(); API calls and
 *    callbacks only latch their request and may be issued from any context.
 */
#ifndef COMM_H
#define COMM_H

#include "ComM_Types.h"
#include "ComM_Dcm.h"
#include "ComM_BusSM.h"
#include "ComM_Nm.h"
#include "ComM_EcuMBswM.h"

#define COMM_VENDOR_ID                          STD_VENDOR_ID
#define COMM_MODULE_ID                          12u
#define COMM_AR_RELEASE_MAJOR_VERSION           4u
#define COMM_AR_RELEASE_MINOR_VERSION           8u
#define COMM_AR_RELEASE_REVISION_VERSION        0u
#define COMM_SW_MAJOR_VERSION                   1u
#define COMM_SW_MINOR_VERSION                   0u
#define COMM_SW_PATCH_VERSION                   0u

/* ------------------------------------------------------------------------- */
/* Service IDs                                                                */
/* ------------------------------------------------------------------------- */
#define COMM_SID_INIT                           0x01u
#define COMM_SID_DEINIT                         0x02u
#define COMM_SID_GET_STATUS                     0x03u
#define COMM_SID_GET_INHIBITION_STATUS          0x04u
#define COMM_SID_REQUEST_COM_MODE               0x05u
#define COMM_SID_GET_MAX_COM_MODE               0x06u
#define COMM_SID_GET_REQUESTED_COM_MODE         0x07u
#define COMM_SID_GET_CURRENT_COM_MODE           0x08u
#define COMM_SID_PREVENT_WAKE_UP                0x09u
#define COMM_SID_LIMIT_CHANNEL_TO_NO_COM_MODE   0x0Bu
#define COMM_SID_LIMIT_ECU_TO_NO_COM_MODE       0x0Cu
#define COMM_SID_READ_INHIBIT_COUNTER           0x0Du
#define COMM_SID_RESET_INHIBIT_COUNTER          0x0Eu
#define COMM_SID_SET_ECU_GROUP_CLASSIFICATION   0x0Fu
#define COMM_SID_GET_VERSION_INFO               0x10u
#define COMM_SID_NM_NETWORK_START_INDICATION    0x15u
#define COMM_SID_NM_NETWORK_MODE                0x18u
#define COMM_SID_NM_PREPARE_BUS_SLEEP_MODE      0x19u
#define COMM_SID_NM_BUS_SLEEP_MODE              0x1Au
#define COMM_SID_NM_RESTART_INDICATION          0x1Bu
#define COMM_SID_DCM_ACTIVE_DIAGNOSTIC          0x1Fu
#define COMM_SID_DCM_INACTIVE_DIAGNOSTIC        0x20u
#define COMM_SID_ECUM_WAKE_UP_INDICATION        0x2Au
#define COMM_SID_BUSSM_MODE_INDICATION          0x33u
#define COMM_SID_BUSSM_BUS_SLEEP_MODE           0x34u
#define COMM_SID_COMMUNICATION_ALLOWED          0x35u
#define COMM_SID_GET_STATE                      0x36u   /* not standardised in R22-11 */
#define COMM_SID_MAIN_FUNCTION                  0x60u

/* ------------------------------------------------------------------------- */
/* Development errors                                                         */
/* ------------------------------------------------------------------------- */
#define COMM_E_UNINIT                           0x01u
#define COMM_E_WRONG_PARAMETERS                 0x02u
#define COMM_E_PARAM_POINTER                    0x03u
#define COMM_E_INIT_FAILED                      0x04u

/* ------------------------------------------------------------------------- */
/* Inhibition status bits (ComM_InhibitionStatusType, ECU group classification)*/
/* ------------------------------------------------------------------------- */
#define COMM_INHIBITION_WAKEUP                  0x01u   /* wake-up inhibition active      */
#define COMM_INHIBITION_LIMIT_TO_NO_COM         0x02u   /* limitation to NO_COMMUNICATION */

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
typedef enum {
    COMM_NM_VARIANT_NONE          = 0,  /* no shutdown coordination, channel stays awake      */
    COMM_NM_VARIANT_LIGHT         = 1,  /* shutdown after ComMNmLightTimeout                   */
    COMM_NM_VARIANT_PASSIVE       = 2,  /* Nm in passive mode, never keeps the bus awake       */
    COMM_NM_VARIANT_FULL          = 3,  /* AUTOSAR NM coordinates start-up and shutdown        */
    COMM_NM_VARIANT_SLAVE_ACTIVE  = 4,  /* shutdown commanded by the bus state manager         */
    COMM_NM_VARIANT_SLAVE_PASSIVE = 5
} ComM_NmVariantType;

typedef enum {
    COMM_BUS_TYPE_CAN      = 0,
    COMM_BUS_TYPE_ETH      = 1,
    COMM_BUS_TYPE_FR       = 2,
    COMM_BUS_TYPE_INTERNAL = 3,         /* no bus state manager is called */
    COMM_BUS_TYPE_LIN      = 4,
    COMM_BUS_TYPE_CDD      = 5
} ComM_BusTypeType;

/** <Bus>SM_RequestComMode */
typedef Std_ReturnType (*ComM_BusSMRequestComModeFnType)(NetworkHandleType Network, ComM_ModeType ComM_Mode);
/** <Bus>SM_GetCurrentComMode */
typedef Std_ReturnType (*ComM_BusSMGetCurrentComModeFnType)(NetworkHandleType Network, ComM_ModeType* ComM_ModePtr);
/** Mode switch notification of one user (Rte_Switch_ComM_UM<user>_currentMode). */
typedef void (*ComM_UserModeNotificationFnType)(ComM_UserHandleType User, ComM_ModeType ComMode);

typedef struct {
    ComM_BusTypeType                  BusType;
    ComM_NmVariantType                NmVariant;
    /** Bus state manager of the channel; both NULL_PTR for COMM_BUS_TYPE_INTERNAL. */
    ComM_BusSMRequestComModeFnType    BusSMRequestComMode;
    ComM_BusSMGetCurrentComModeFnType BusSMGetCurrentComMode;
    /** ComMTMinFullComModeDuration in main-function ticks (NM variants LIGHT and NONE). */
    uint32                            MinFullComModeDuration;
    /** ComMNmLightTimeout in main-function ticks (NM variant LIGHT). */
    uint32                            NmLightTimeout;
    /** ComMNoCom: limitation to NO_COMMUNICATION active after initialisation. */
    boolean                           NoCom;
    /** ComMNoWakeup: wake-up inhibition active after initialisation. */
    boolean                           NoWakeup;
} ComM_ChannelConfigType;

typedef struct {
    /** Channels (indices into ComM_ConfigType::Channels) the user is mapped to. */
    const NetworkHandleType*          Channels;
    uint8                             NumChannels;
    /** Optional: called when the lowest mode of the user's channels changes. */
    ComM_UserModeNotificationFnType   ModeNotification;
} ComM_UserConfigType;

typedef struct ComM_ConfigType_s {
    const ComM_ChannelConfigType*     Channels;
    uint8                             NumChannels;
    const ComM_UserConfigType*        Users;
    uint8                             NumUsers;
    /** ComMModeLimitationEnabled: ComM_LimitChannelToNoComMode/ComM_LimitECUToNoComMode usable. */
    boolean                           ModeLimitationEnabled;
    /** ComMWakeupInhibitionEnabled: ComM_PreventWakeUp usable. */
    boolean                           WakeupInhibitionEnabled;
    /** ComMSynchronousWakeUp: a wake-up of one channel wakes all channels. */
    boolean                           SynchronousWakeUp;
    /** ComMResetAfterForcingNoComm: request a reset once a limited channel reached NO_COM. */
    boolean                           ResetAfterForcingNoComm;
    /** ComMEcuGroupClassification: inhibition kinds this ECU takes part in (COMM_INHIBITION_*). */
    ComM_InhibitionStatusType         EcuGroupClassification;
} ComM_ConfigType;

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */
void ComM_Init(const ComM_ConfigType* ConfigPtr);
void ComM_DeInit(void);
Std_ReturnType ComM_GetStatus(ComM_InitStatusType* Status);
Std_ReturnType ComM_GetState(NetworkHandleType Channel, ComM_StateType* State);
Std_ReturnType ComM_GetInhibitionStatus(NetworkHandleType Channel, ComM_InhibitionStatusType* Status);
Std_ReturnType ComM_RequestComMode(ComM_UserHandleType User, ComM_ModeType ComMode);
Std_ReturnType ComM_GetMaxComMode(ComM_UserHandleType User, ComM_ModeType* ComMode);
Std_ReturnType ComM_GetRequestedComMode(ComM_UserHandleType User, ComM_ModeType* ComMode);
Std_ReturnType ComM_GetCurrentComMode(ComM_UserHandleType User, ComM_ModeType* ComMode);
Std_ReturnType ComM_PreventWakeUp(NetworkHandleType Channel, boolean Status);
Std_ReturnType ComM_LimitChannelToNoComMode(NetworkHandleType Channel, boolean Status);
Std_ReturnType ComM_LimitECUToNoComMode(boolean Status);
Std_ReturnType ComM_ReadInhibitCounter(uint16* CounterValue);
Std_ReturnType ComM_ResetInhibitCounter(void);
Std_ReturnType ComM_SetECUGroupClassification(ComM_InhibitionStatusType Status);
void ComM_GetVersionInfo(Std_VersionInfoType* Versioninfo);

/**
 * Channel main function (ComM_MainFunction_<Channel> of the specification).
 * Has to be called cyclically for every configured channel.
 */
void ComM_MainFunction(NetworkHandleType Channel);

#endif /* COMM_H */
