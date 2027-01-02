/**
 * @file    EcuM.h
 * @brief   ECU State Manager (SWS_ECUStateManager, flexible variant).
 *
 * Start-up:  EcuM_Init -> driver init blocks 0 and 1 -> StartOS -> (init task)
 *            EcuM_StartupTwo -> SchM_Init, driver init block 2 (BswM_Init),
 *            SchM_Start.  From there the BswM runs the ECU through its mode
 *            rules and action lists.
 * Shut-down: EcuM_GoDownHaltPoll -> OffPreOS callout, SchM_Deinit, ShutdownOS
 *            -> (shutdown hook) EcuM_Shutdown -> OffPostOS callout, then reset
 *            or power off.  Sleep targets are not supported.
 */
#ifndef ECUM_H
#define ECUM_H

#include "EcuM_Types.h"

#define ECUM_VENDOR_ID                        STD_VENDOR_ID
#define ECUM_MODULE_ID                        10u
#define ECUM_SW_MAJOR_VERSION                 1u
#define ECUM_SW_MINOR_VERSION                 0u
#define ECUM_SW_PATCH_VERSION                 0u

/* Service IDs */
#define ECUM_SID_GET_VERSION_INFO             0x00u
#define ECUM_SID_INIT                         0x01u
#define ECUM_SID_SHUTDOWN                     0x02u
#define ECUM_SID_REQUEST_RUN                  0x03u
#define ECUM_SID_RELEASE_RUN                  0x04u
#define ECUM_SID_SELECT_SHUTDOWN_TARGET       0x06u
#define ECUM_SID_GET_LAST_SHUTDOWN_TARGET     0x08u
#define ECUM_SID_GET_SHUTDOWN_TARGET          0x09u
#define ECUM_SID_REQUEST_POST_RUN             0x0Au
#define ECUM_SID_RELEASE_POST_RUN             0x0Bu
#define ECUM_SID_SET_WAKEUP_EVENT             0x0Cu
#define ECUM_SID_SELECT_BOOT_TARGET           0x12u
#define ECUM_SID_GET_BOOT_TARGET              0x13u
#define ECUM_SID_VALIDATE_WAKEUP_EVENT        0x14u
#define ECUM_SID_CLEAR_WAKEUP_EVENT           0x16u
#define ECUM_SID_MAIN_FUNCTION                0x18u
#define ECUM_SID_STARTUP_TWO                  0x1Au
#define ECUM_SID_SELECT_SHUTDOWN_CAUSE        0x1Bu
#define ECUM_SID_GET_SHUTDOWN_CAUSE           0x1Cu
#define ECUM_SID_SET_STATE                    0x2Bu
#define ECUM_SID_GO_DOWN_HALT_POLL            0x2Cu

/* Development errors */
#define ECUM_E_UNINIT                         0x10u
#define ECUM_E_SERVICE_DISABLED               0x11u
#define ECUM_E_NULL_POINTER                   0x12u
#define ECUM_E_INVALID_PAR                    0x13u
#define ECUM_E_STATE_PAR_OUT_OF_RANGE         0x16u
#define ECUM_E_UNKNOWN_WAKEUP_SOURCE          0x17u

/** Integration callouts and defaults.  Unused callouts are NULL_PTR. */
typedef struct EcuM_ConfigType_s {
    uint8                   defaultAppMode;         /**< AppModeType passed to StartOS            */
    EcuM_ShutdownTargetType defaultShutdownTarget;
    EcuM_ShutdownModeType   defaultShutdownMode;
    EcuM_WakeupSourceType   validationRequired;     /**< wakeup sources that need validation      */
    uint16                  validationTimeout;      /**< [EcuM_MainFunction ticks]                */
    void (*driverInitZero)(void);                   /**< EcuM_AL_DriverInitZero: Det, Dem pre-init */
    void (*driverInitOne)(void);                    /**< EcuM_AL_DriverInitOne: MCAL               */
    void (*driverInitTwo)(void);                    /**< after SchM_Init: BswM_Init                */
    void (*onGoOffOne)(void);                       /**< EcuM_OnGoOffOne (OS still running)        */
    void (*onGoOffTwo)(void);                       /**< EcuM_OnGoOffTwo (OS stopped)              */
    void (*switchOff)(void);                        /**< EcuM_AL_SwitchOff                         */
    void (*reset)(EcuM_ShutdownModeType mode);      /**< EcuM_AL_Reset                             */
    void (*checkValidation)(EcuM_WakeupSourceType pending);     /**< EcuM_CheckValidation          */
    void (*wakeupValidated)(EcuM_WakeupSourceType sources);     /**< e.g. ComM_EcuM_WakeUpIndication */
} EcuM_ConfigType;

void EcuM_Init(void);
void EcuM_StartupTwo(void);
void EcuM_Shutdown(void);
Std_ReturnType EcuM_GoDownHaltPoll(EcuM_UserType UserID);
void EcuM_SetState(EcuM_StateType state);
EcuM_StateType EcuM_GetState(void);
void EcuM_MainFunction(void);
void EcuM_GetVersionInfo(Std_VersionInfoType* versioninfo);

Std_ReturnType EcuM_SelectShutdownTarget(EcuM_ShutdownTargetType shutdownTarget, EcuM_ShutdownModeType shutdownMode);
Std_ReturnType EcuM_GetShutdownTarget(EcuM_ShutdownTargetType* shutdownTarget, EcuM_ShutdownModeType* shutdownMode);
Std_ReturnType EcuM_GetLastShutdownTarget(EcuM_ShutdownTargetType* shutdownTarget, EcuM_ShutdownModeType* shutdownMode);
Std_ReturnType EcuM_SelectShutdownCause(EcuM_ShutdownCauseType target);
Std_ReturnType EcuM_GetShutdownCause(EcuM_ShutdownCauseType* shutdownCause);
Std_ReturnType EcuM_SelectBootTarget(EcuM_BootTargetType target);
Std_ReturnType EcuM_GetBootTarget(EcuM_BootTargetType* target);

void EcuM_SetWakeupEvent(EcuM_WakeupSourceType sources);
void EcuM_ValidateWakeupEvent(EcuM_WakeupSourceType sources);
void EcuM_ClearWakeupEvent(EcuM_WakeupSourceType sources);
EcuM_WakeupSourceType EcuM_GetPendingWakeupEvents(void);
EcuM_WakeupSourceType EcuM_GetValidatedWakeupEvents(void);
EcuM_WakeupSourceType EcuM_GetExpiredWakeupEvents(void);

/* Run request protocol (EcuMModeHandling) */
Std_ReturnType EcuM_RequestRUN(EcuM_UserType user);
Std_ReturnType EcuM_ReleaseRUN(EcuM_UserType user);
Std_ReturnType EcuM_RequestPOST_RUN(EcuM_UserType user);
Std_ReturnType EcuM_ReleasePOST_RUN(EcuM_UserType user);

#endif /* ECUM_H */
