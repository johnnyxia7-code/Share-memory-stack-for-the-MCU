/**
 * @file    EcuM.c
 * @brief   ECU State Manager implementation.
 */
#include "EcuM.h"
#include "EcuM_Cfg.h"
#include "BswM_EcuM.h"
#include "SchM.h"
#include "Os.h"

#if (ECUM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define ECUM_DET_REPORT(api, err)   (void)Det_ReportError(ECUM_MODULE_ID, 0u, (api), (err))
#else
#define ECUM_DET_REPORT(api, err)
#endif

#define ECUM_MAX_USERS              32u

static boolean                 EcuM_Initialized = FALSE;
static EcuM_StateType          EcuM_State = ECUM_STATE_OFF;
static EcuM_ShutdownTargetType EcuM_Target;
static EcuM_ShutdownModeType   EcuM_Mode;
static EcuM_ShutdownTargetType EcuM_LastTarget;
static EcuM_ShutdownModeType   EcuM_LastMode;
static EcuM_ShutdownCauseType  EcuM_Cause;
static EcuM_BootTargetType     EcuM_BootTarget;
static EcuM_WakeupSourceType   EcuM_Pending;
static EcuM_WakeupSourceType   EcuM_Validated;
static EcuM_WakeupSourceType   EcuM_Expired;
static uint16                  EcuM_ValidationTimer;
static uint32                  EcuM_RunRequests;
static uint32                  EcuM_PostRunRequests;

static void EcuM_EnterState(EcuM_StateType state)
{
    EcuM_State = state;
    BswM_EcuM_CurrentState(state);
}

static boolean EcuM_CheckInit(uint8 apiId)
{
    boolean retVal;

    if (EcuM_Initialized == FALSE) {
        ECUM_DET_REPORT(apiId, ECUM_E_UNINIT);
        (void)apiId;
        retVal = FALSE;
    } else {
        retVal = TRUE;
    }

    return retVal;
}

void EcuM_Init(void)
{
    EcuM_State = ECUM_STATE_STARTUP_ONE;
    if (EcuM_Config.driverInitZero != NULL_PTR) {
        EcuM_Config.driverInitZero();
    }
    if (EcuM_Config.driverInitOne != NULL_PTR) {
        EcuM_Config.driverInitOne();
    }
    EcuM_LastTarget      = EcuM_Target;         /* survives a warm restart of the EcuM in RAM */
    EcuM_LastMode        = EcuM_Mode;
    EcuM_Target          = EcuM_Config.defaultShutdownTarget;
    EcuM_Mode            = EcuM_Config.defaultShutdownMode;
    EcuM_Cause           = ECUM_CAUSE_UNKNOWN;
    EcuM_Pending         = 0u;
    EcuM_Validated       = 0u;
    EcuM_Expired         = 0u;
    EcuM_ValidationTimer = 0u;
    EcuM_RunRequests     = 0u;
    EcuM_PostRunRequests = 0u;
    EcuM_Initialized     = TRUE;

    StartOS((AppModeType)EcuM_Config.defaultAppMode);
}

void EcuM_StartupTwo(void)
{
    if (EcuM_CheckInit(ECUM_SID_STARTUP_TWO) == FALSE) {
        /* nothing to do */
    } else {
        SchM_Init();
        if (EcuM_Config.driverInitTwo != NULL_PTR) {
            EcuM_Config.driverInitTwo();            /* BswM_Init and whatever must precede the BSW tasks */
        }
        SchM_Start();
        EcuM_EnterState(ECUM_STATE_STARTUP_TWO);
    }
}

Std_ReturnType EcuM_GoDownHaltPoll(EcuM_UserType UserID)
{
    Std_ReturnType retVal;
    (void)UserID;
    if (EcuM_CheckInit(ECUM_SID_GO_DOWN_HALT_POLL) == FALSE) {
        retVal = E_NOT_OK;
    } else if (EcuM_Target == ECUM_SHUTDOWN_TARGET_SLEEP) {
        retVal = E_NOT_OK;                        /* no sleep modes */
    } else {
        EcuM_EnterState(ECUM_STATE_GO_OFF_ONE);
        if (EcuM_Config.onGoOffOne != NULL_PTR) {
            EcuM_Config.onGoOffOne();
        }
        SchM_Deinit();
        ShutdownOS(E_OK);                           /* the shutdown hook calls EcuM_Shutdown */
        retVal = E_OK;
    }

    return retVal;
}

void EcuM_Shutdown(void)
{
    if (EcuM_CheckInit(ECUM_SID_SHUTDOWN) == FALSE) {
        /* nothing to do */
    } else {
        EcuM_State = ECUM_STATE_GO_OFF_TWO;
        if (EcuM_Config.onGoOffTwo != NULL_PTR) {
            EcuM_Config.onGoOffTwo();
        }
        if (EcuM_Target == ECUM_SHUTDOWN_TARGET_RESET) {
            EcuM_State = ECUM_STATE_RESET;
            if (EcuM_Config.reset != NULL_PTR) {
                EcuM_Config.reset(EcuM_Mode);
            }
        } else {
            EcuM_State = ECUM_STATE_OFF;
            if (EcuM_Config.switchOff != NULL_PTR) {
                EcuM_Config.switchOff();
            }
        }
    }
}

void EcuM_SetState(EcuM_StateType state)
{
    if (EcuM_CheckInit(ECUM_SID_SET_STATE) == FALSE) {
        /* nothing to do */
    } else if ((state != ECUM_STATE_STARTUP) && (state != ECUM_STATE_RUN) && (state != ECUM_STATE_APP_RUN) &&
        (state != ECUM_STATE_APP_POST_RUN) && (state != ECUM_STATE_POST_RUN_ALIAS) &&
        (state != ECUM_STATE_SHUTDOWN) && (state != ECUM_STATE_SLEEP)) {
        ECUM_DET_REPORT(ECUM_SID_SET_STATE, ECUM_E_STATE_PAR_OUT_OF_RANGE);
    } else {
        EcuM_State = state;                         /* set by the BswM: no indication back to it */
    }
}

EcuM_StateType EcuM_GetState(void)
{
    return EcuM_State;
}

void EcuM_MainFunction(void)
{
    if ((EcuM_Initialized == FALSE) || (EcuM_Pending == 0u)) {
        /* nothing to do */
    } else {
        if (EcuM_Config.checkValidation != NULL_PTR) {
            EcuM_Config.checkValidation(EcuM_Pending);
        }
        if (EcuM_Pending == 0u) {
            /* validated by the callout */
        } else {
            EcuM_WakeupSourceType expired;

            /* EcuM_SetWakeupEvent() may be called from an interrupt: the timer and the
             * pending set are evaluated in one piece, so that a source which becomes
             * pending now is neither expired with the old timer nor dropped.         */
            expired = 0u;
            SchM_EnterCritical();
            if (EcuM_ValidationTimer > 0u) {
                EcuM_ValidationTimer--;
            }
            if (EcuM_ValidationTimer == 0u) {
                expired       = EcuM_Pending;
                EcuM_Pending  = 0u;
                EcuM_Expired |= expired;
            }
            SchM_ExitCritical();
            if (expired != 0u) {
                BswM_EcuM_CurrentWakeup(expired, ECUM_WKSTATUS_EXPIRED);
            }
        }
    }
}

void EcuM_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        ECUM_DET_REPORT(ECUM_SID_GET_VERSION_INFO, ECUM_E_NULL_POINTER);
    } else {
        versioninfo->vendorID         = ECUM_VENDOR_ID;
        versioninfo->moduleID         = ECUM_MODULE_ID;
        versioninfo->sw_major_version = ECUM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = ECUM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = ECUM_SW_PATCH_VERSION;
    }
}

/* ---- shutdown and boot targets -------------------------------------------- */

Std_ReturnType EcuM_SelectShutdownTarget(EcuM_ShutdownTargetType shutdownTarget, EcuM_ShutdownModeType shutdownMode)
{
    Std_ReturnType retVal;

    if (EcuM_CheckInit(ECUM_SID_SELECT_SHUTDOWN_TARGET) == FALSE) {
        retVal = E_NOT_OK;
    } else if (shutdownTarget > ECUM_SHUTDOWN_TARGET_OFF) {
        ECUM_DET_REPORT(ECUM_SID_SELECT_SHUTDOWN_TARGET, ECUM_E_STATE_PAR_OUT_OF_RANGE);
        retVal = E_NOT_OK;
    } else {
        EcuM_Target = shutdownTarget;
        EcuM_Mode   = shutdownMode;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_GetShutdownTarget(EcuM_ShutdownTargetType* shutdownTarget, EcuM_ShutdownModeType* shutdownMode)
{
    Std_ReturnType retVal;

    if (EcuM_CheckInit(ECUM_SID_GET_SHUTDOWN_TARGET) == FALSE) {
        retVal = E_NOT_OK;
    } else if ((shutdownTarget == NULL_PTR) || (shutdownMode == NULL_PTR)) {
        ECUM_DET_REPORT(ECUM_SID_GET_SHUTDOWN_TARGET, ECUM_E_NULL_POINTER);
        retVal = E_NOT_OK;
    } else {
        *shutdownTarget = EcuM_Target;
        *shutdownMode   = EcuM_Mode;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_GetLastShutdownTarget(EcuM_ShutdownTargetType* shutdownTarget, EcuM_ShutdownModeType* shutdownMode)
{
    Std_ReturnType retVal;

    if (EcuM_CheckInit(ECUM_SID_GET_LAST_SHUTDOWN_TARGET) == FALSE) {
        retVal = E_NOT_OK;
    } else if ((shutdownTarget == NULL_PTR) || (shutdownMode == NULL_PTR)) {
        ECUM_DET_REPORT(ECUM_SID_GET_LAST_SHUTDOWN_TARGET, ECUM_E_NULL_POINTER);
        retVal = E_NOT_OK;
    } else {
        *shutdownTarget = EcuM_LastTarget;
        *shutdownMode   = EcuM_LastMode;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_SelectShutdownCause(EcuM_ShutdownCauseType target)
{
    Std_ReturnType retVal;

    if (EcuM_CheckInit(ECUM_SID_SELECT_SHUTDOWN_CAUSE) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        EcuM_Cause = target;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_GetShutdownCause(EcuM_ShutdownCauseType* shutdownCause)
{
    Std_ReturnType retVal;

    if (EcuM_CheckInit(ECUM_SID_GET_SHUTDOWN_CAUSE) == FALSE) {
        retVal = E_NOT_OK;
    } else if (shutdownCause == NULL_PTR) {
        ECUM_DET_REPORT(ECUM_SID_GET_SHUTDOWN_CAUSE, ECUM_E_NULL_POINTER);
        retVal = E_NOT_OK;
    } else {
        *shutdownCause = EcuM_Cause;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_SelectBootTarget(EcuM_BootTargetType target)
{
    Std_ReturnType retVal;

    if (target > ECUM_BOOT_TARGET_SYS_BOOTLOADER) {
        ECUM_DET_REPORT(ECUM_SID_SELECT_BOOT_TARGET, ECUM_E_INVALID_PAR);
        retVal = E_NOT_OK;
    } else {
        EcuM_BootTarget = target;       /* kept in RAM; a bootloader hand-over needs no-init RAM */
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType EcuM_GetBootTarget(EcuM_BootTargetType* target)
{
    Std_ReturnType retVal;

    if (target == NULL_PTR) {
        ECUM_DET_REPORT(ECUM_SID_GET_BOOT_TARGET, ECUM_E_NULL_POINTER);
        retVal = E_NOT_OK;
    } else {
        *target = EcuM_BootTarget;
        retVal = E_OK;
    }

    return retVal;
}

/* ---- wakeup sources -------------------------------------------------------- */

void EcuM_SetWakeupEvent(EcuM_WakeupSourceType sources)
{
    if (EcuM_CheckInit(ECUM_SID_SET_WAKEUP_EVENT) == FALSE) {
        /* nothing to do */
    } else {
        EcuM_WakeupSourceType fresh;
        EcuM_WakeupSourceType direct;
        EcuM_WakeupSourceType toValidate;

        SchM_EnterCritical();
        fresh           = sources & ~(EcuM_Pending | EcuM_Validated);
        toValidate      = fresh & EcuM_Config.validationRequired;
        direct          = fresh & ~EcuM_Config.validationRequired;
        EcuM_Expired   &= ~fresh;
        EcuM_Pending   |= toValidate;
        EcuM_Validated |= direct;
        if (toValidate != 0u) {
            EcuM_ValidationTimer = EcuM_Config.validationTimeout;
        }
        SchM_ExitCritical();

        if (toValidate != 0u) {
            BswM_EcuM_CurrentWakeup(toValidate, ECUM_WKSTATUS_PENDING);
        }
        if (direct != 0u) {
            BswM_EcuM_CurrentWakeup(direct, ECUM_WKSTATUS_VALIDATED);
            if (EcuM_Config.wakeupValidated != NULL_PTR) {
                EcuM_Config.wakeupValidated(direct);
            }
        }
    }
}

void EcuM_ValidateWakeupEvent(EcuM_WakeupSourceType sources)
{
    if (EcuM_CheckInit(ECUM_SID_VALIDATE_WAKEUP_EVENT) == FALSE) {
        /* nothing to do */
    } else {
        EcuM_WakeupSourceType validated;

        SchM_EnterCritical();
        validated       = sources & EcuM_Pending;
        EcuM_Pending   &= ~validated;
        EcuM_Validated |= validated;
        SchM_ExitCritical();

        if (validated != 0u) {
            BswM_EcuM_CurrentWakeup(validated, ECUM_WKSTATUS_VALIDATED);
            if (EcuM_Config.wakeupValidated != NULL_PTR) {
                EcuM_Config.wakeupValidated(validated);
            }
        }
    }
}

void EcuM_ClearWakeupEvent(EcuM_WakeupSourceType sources)
{
    if (EcuM_CheckInit(ECUM_SID_CLEAR_WAKEUP_EVENT) == FALSE) {
        /* nothing to do */
    } else {
        SchM_EnterCritical();
        EcuM_Pending   &= ~sources;
        EcuM_Validated &= ~sources;
        EcuM_Expired   &= ~sources;
        SchM_ExitCritical();
        BswM_EcuM_CurrentWakeup(sources, ECUM_WKSTATUS_NONE);
    }
}

EcuM_WakeupSourceType EcuM_GetPendingWakeupEvents(void)
{
    return EcuM_Pending;
}

EcuM_WakeupSourceType EcuM_GetValidatedWakeupEvents(void)
{
    return EcuM_Validated;
}

EcuM_WakeupSourceType EcuM_GetExpiredWakeupEvents(void)
{
    return EcuM_Expired;
}

/* ---- run request protocol --------------------------------------------------- */

static Std_ReturnType EcuM_ChangeRequest(uint32* requests, EcuM_UserType user, boolean request,
                                         EcuM_StateType state, uint8 apiId)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint32 bit;
    uint32 before;

    if (EcuM_CheckInit(apiId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (user >= ECUM_MAX_USERS) {
        ECUM_DET_REPORT(apiId, ECUM_E_INVALID_PAR);
        retVal = E_NOT_OK;
    } else {
        bit    = (uint32)1u << user;
        before = *requests;
        if (request == TRUE) {
            if ((before & bit) != 0u) {
                retVal = E_NOT_OK;                    /* multiple request by the same user */
                retDone = TRUE;
            } else {
                *requests = before | bit;
                if (before == 0u) {
                    BswM_EcuM_RequestedState(state, ECUM_RUNSTATUS_REQUESTED);
                }
            }
        } else if ((before & bit) == 0u) {
            retVal = E_NOT_OK;                    /* release without request */
            retDone = TRUE;
        } else {
            *requests = before & ~bit;
            if (*requests == 0u) {
                BswM_EcuM_RequestedState(state, ECUM_RUNSTATUS_RELEASED);
            }
        }
        if (retDone == FALSE) {
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType EcuM_RequestRUN(EcuM_UserType user)
{
    return EcuM_ChangeRequest(&EcuM_RunRequests, user, TRUE, ECUM_STATE_RUN, ECUM_SID_REQUEST_RUN);
}

Std_ReturnType EcuM_ReleaseRUN(EcuM_UserType user)
{
    return EcuM_ChangeRequest(&EcuM_RunRequests, user, FALSE, ECUM_STATE_RUN, ECUM_SID_RELEASE_RUN);
}

Std_ReturnType EcuM_RequestPOST_RUN(EcuM_UserType user)
{
    return EcuM_ChangeRequest(&EcuM_PostRunRequests, user, TRUE, ECUM_STATE_APP_POST_RUN, ECUM_SID_REQUEST_POST_RUN);
}

Std_ReturnType EcuM_ReleasePOST_RUN(EcuM_UserType user)
{
    return EcuM_ChangeRequest(&EcuM_PostRunRequests, user, FALSE, ECUM_STATE_APP_POST_RUN, ECUM_SID_RELEASE_POST_RUN);
}
