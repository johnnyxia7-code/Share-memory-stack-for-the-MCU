/**
 * @file    CanSM.h
 * @brief   CAN State Manager (SWS_CANStateManager) - public API and
 *          configuration types.
 *
 * The CanSM realises the communication modes requested by the ComM on the CAN
 * controllers of a network and performs the bus-off recovery:
 *
 *   NOT_INITIALIZED -> PRE_NOCOM -> NOCOM -> PRE_FULLCOM -> FULLCOM <-> SILENTCOM
 *                          ^                                   |            |
 *                          +-----------------------------------+------------+
 *
 * Integration notes
 *  - All state transitions are executed by CanSM_MainFunction(); requests and
 *    the CanIf callbacks only latch their information.
 *  - After CanSM_Init() the controllers are stopped and set to sleep; mode
 *    requests are refused until this initial transition is finished.
 *  - All times of the configuration are given in calls of CanSM_MainFunction().
 *  - Transceiver handling, partial networking and baud rate changes are not
 *    supported.
 */
#ifndef CANSM_H
#define CANSM_H

#include "Can_GeneralTypes.h"
#include "CanSM_BswM.h"
#include "CanSM_ComM.h"
#include "CanSM_CanIf.h"

#define CANSM_VENDOR_ID                         STD_VENDOR_ID
#define CANSM_MODULE_ID                         140u
#define CANSM_AR_RELEASE_MAJOR_VERSION          4u
#define CANSM_AR_RELEASE_MINOR_VERSION          8u
#define CANSM_AR_RELEASE_REVISION_VERSION       0u
#define CANSM_SW_MAJOR_VERSION                  1u
#define CANSM_SW_MINOR_VERSION                  0u
#define CANSM_SW_PATCH_VERSION                  0u

/* Service IDs */
#define CANSM_SID_INIT                          0x00u
#define CANSM_SID_GET_VERSION_INFO              0x01u
#define CANSM_SID_REQUEST_COM_MODE              0x02u
#define CANSM_SID_GET_CURRENT_COM_MODE          0x03u
#define CANSM_SID_CONTROLLER_BUS_OFF            0x04u
#define CANSM_SID_MAIN_FUNCTION                 0x05u
#define CANSM_SID_CONTROLLER_MODE_INDICATION    0x07u
#define CANSM_SID_TX_TIMEOUT_EXCEPTION          0x0Bu
#define CANSM_SID_START_WAKEUP_SOURCE           0x11u
#define CANSM_SID_STOP_WAKEUP_SOURCE            0x12u
#define CANSM_SID_DEINIT                        0x14u
#define CANSM_SID_SET_ECU_PASSIVE               0x13u

/* Development errors */
#define CANSM_E_UNINIT                          0x01u
#define CANSM_E_PARAM_POINTER                   0x02u
#define CANSM_E_INVALID_NETWORK_HANDLE          0x03u
#define CANSM_E_PARAM_CONTROLLER                0x04u
#define CANSM_E_PARAM_TRANSCEIVER               0x05u
#define CANSM_E_NOT_IN_NO_COM                   0x0Bu
#define CANSM_E_INIT_FAILED                     0x0Cu   /* not standardised: invalid configuration */

/* Runtime errors */
#define CANSM_E_MODE_REQUEST_TIMEOUT            0x0Au

/** Value of CanSM_NetworkConfigType::BusOffEventId when no Dem event is configured. */
#define CANSM_NO_DEM_EVENT                      0u

/** <User_GetBusOffDelay>: additional delay (main-function ticks) before the Tx path is re-enabled. */
typedef void (*CanSM_GetBusOffDelayFnType)(NetworkHandleType network, uint8* delayCyclesPtr);

typedef struct {
    /** CanSMComMNetworkHandleRef: handle of the network towards ComM and BswM. */
    NetworkHandleType ComMNetworkHandle;
    /** CAN controllers of the network (CanSMControllerId). */
    const uint8*      ControllerIds;
    uint8             NumControllers;
    /** CanSMBorTimeL1 / CanSMBorTimeL2: Tx-off time after a bus-off (level 1 / level 2). */
    uint32            BorTimeL1;
    uint32            BorTimeL2;
    /** CanSMBorTimeTxEnsured: time without bus-off after which the recovery counts as successful. */
    uint32            BorTimeTxEnsured;
    /** CanSMBorCounterL1ToL2: number of level 1 recoveries before level 2 timing is used. */
    uint8             BorCounterL1ToL2;
    /** CanSMBorTxConfirmationPolling: use CanIf_GetTxConfirmationState() instead of BorTimeTxEnsured. */
    boolean           BorTxConfirmationPolling;
    /** CANSM_E_BUS_OFF: Dem event of the network or CANSM_NO_DEM_EVENT. */
    uint16            BusOffEventId;
} CanSM_NetworkConfigType;

typedef struct CanSM_ConfigType_s {
    const CanSM_NetworkConfigType* Networks;
    uint8                          NumNetworks;
    /** CanSMModeRequestRepetitionTime: time to wait for a mode indication before the request is repeated. */
    uint32                         ModeRequestRepetitionTime;
    /** CanSMModeRequestRepetitionMax: repetitions after which CANSM_E_MODE_REQUEST_TIMEOUT is reported. */
    uint8                          ModeRequestRepetitionMax;
    /** Optional (CanSMEnableBusOffDelay): NULL_PTR = no additional delay. */
    CanSM_GetBusOffDelayFnType     GetBusOffDelay;
} CanSM_ConfigType;

void CanSM_Init(const CanSM_ConfigType* ConfigPtr);
void CanSM_DeInit(void);
Std_ReturnType CanSM_StartWakeupSource(NetworkHandleType network);
Std_ReturnType CanSM_StopWakeupSource(NetworkHandleType network);
/** Switches all networks between normal transmission and passive mode (Tx path offline, confirmations simulated). */
Std_ReturnType CanSM_SetEcuPassive(boolean CanSM_Passive);
/** The network management did not get a Tx confirmation in time: the controllers of the network are restarted. */
void CanSM_TxTimeoutException(NetworkHandleType Channel);
void CanSM_GetVersionInfo(Std_VersionInfoType* VersionInfo);
void CanSM_MainFunction(void);

#endif /* CANSM_H */
