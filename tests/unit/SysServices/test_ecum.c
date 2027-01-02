/* Unit test of the ECU State Manager with stubbed OS and BswM. */
#include "EcuM.h"
#include "EcuM_Cfg.h"
#include "BswM_EcuM.h"
#include "Os.h"
#include "Det.h"
#include "utest.h"

static char trace[64];
static int  ntrace;
static void log_char(char c) { if (ntrace < 63) { trace[ntrace++] = c; trace[ntrace] = '\0'; } }

static EcuM_StateType        bswm_state;
static EcuM_WakeupSourceType bswm_wk_source, validated_callout;
static EcuM_WakeupStatusType bswm_wk_status;
static EcuM_RunStatusType    bswm_run_status;
static int                   n_run_ind;
static EcuM_ShutdownModeType reset_mode;
static boolean               validate_in_callout;

/* ---- stubs ---- */
void StartOS(AppModeType Mode) { (void)Mode; log_char('O'); }
void ShutdownOS(StatusType Error) { (void)Error; log_char('X'); EcuM_Shutdown(); }   /* shutdown hook */
void BswM_EcuM_CurrentState(EcuM_StateType CurrentState) { bswm_state = CurrentState; }
void BswM_EcuM_CurrentWakeup(EcuM_WakeupSourceType source, EcuM_WakeupStatusType state)
{ bswm_wk_source = source; bswm_wk_status = state; }
void BswM_EcuM_RequestedState(EcuM_StateType State, EcuM_RunStatusType CurrentState)
{ (void)State; bswm_run_status = CurrentState; n_run_ind++; }

/* ---- callouts ---- */
static void init_zero(void) { log_char('0'); }
static void init_one(void)  { log_char('1'); }
static void init_two(void)  { log_char('2'); }
static void off_one(void)   { log_char('a'); }
static void off_two(void)   { log_char('b'); }
static void switch_off(void) { log_char('P'); }
static void do_reset(EcuM_ShutdownModeType mode) { log_char('R'); reset_mode = mode; }
static void check_validation(EcuM_WakeupSourceType pending)
{ if (validate_in_callout) { EcuM_ValidateWakeupEvent(pending); } }
static void wakeup_validated(EcuM_WakeupSourceType sources) { validated_callout |= sources; }

#define WK_CAN  0x20u
#define WK_PIN  0x40u

const EcuM_ConfigType EcuM_Config = {
    0u, ECUM_SHUTDOWN_TARGET_OFF, 0u, WK_CAN, 3u,
    init_zero, init_one, init_two, off_one, off_two, switch_off, do_reset, check_validation, wakeup_validated
};

static void setup(void)
{
    Det_Init(NULL_PTR);
    ntrace = 0;
    trace[0] = '\0';
    n_run_ind = 0;
    validated_callout = 0u;
    validate_in_callout = FALSE;
    EcuM_Init();
}

static void test_startup_sequence(void)
{
    setup();
    UT_CHECK(strcmp(trace, "01O") == 0);
    UT_CHECK_EQ(EcuM_GetState(), ECUM_STATE_STARTUP_ONE);
    EcuM_StartupTwo();
    UT_CHECK(strcmp(trace, "01O2") == 0);
    UT_CHECK_EQ(bswm_state, ECUM_STATE_STARTUP_TWO);
    EcuM_SetState(ECUM_STATE_RUN);
    UT_CHECK_EQ(EcuM_GetState(), ECUM_STATE_RUN);
    EcuM_SetState(0x77u);
    UT_CHECK_EQ(EcuM_GetState(), ECUM_STATE_RUN);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
}

static void test_shutdown_targets(void)
{
    EcuM_ShutdownTargetType target = 0xFFu;
    EcuM_ShutdownModeType   mode = 0xFFu;
    EcuM_ShutdownCauseType  cause = 0xFFu;

    setup();
    EcuM_StartupTwo();
    UT_CHECK_EQ(EcuM_GetShutdownTarget(&target, &mode), E_OK);
    UT_CHECK_EQ(target, ECUM_SHUTDOWN_TARGET_OFF);
    UT_CHECK_EQ(EcuM_SelectShutdownTarget(ECUM_SHUTDOWN_TARGET_SLEEP, 0u), E_OK);
    UT_CHECK_EQ(EcuM_GoDownHaltPoll(0u), E_NOT_OK);             /* sleep is not supported */
    UT_CHECK_EQ(EcuM_SelectShutdownTarget(7u, 0u), E_NOT_OK);
    UT_CHECK_EQ(EcuM_SelectShutdownTarget(ECUM_SHUTDOWN_TARGET_RESET, ECUM_RESET_MCU), E_OK);
    UT_CHECK_EQ(EcuM_SelectShutdownCause(ECUM_CAUSE_DCM), E_OK);
    UT_CHECK_EQ(EcuM_GetShutdownCause(&cause), E_OK);
    UT_CHECK_EQ(cause, ECUM_CAUSE_DCM);

    ntrace = 0;
    UT_CHECK_EQ(EcuM_GoDownHaltPoll(0u), E_OK);
    UT_CHECK(strcmp(trace, "aXbR") == 0);
    UT_CHECK_EQ(reset_mode, ECUM_RESET_MCU);
    UT_CHECK_EQ(EcuM_GetState(), ECUM_STATE_RESET);

    /* after the restart the previous target is reported */
    setup();
    UT_CHECK_EQ(EcuM_GetLastShutdownTarget(&target, &mode), E_OK);
    UT_CHECK_EQ(target, ECUM_SHUTDOWN_TARGET_RESET);
    ntrace = 0;
    UT_CHECK_EQ(EcuM_GoDownHaltPoll(0u), E_OK);
    UT_CHECK(strcmp(trace, "aXbP") == 0);
    UT_CHECK_EQ(EcuM_GetState(), ECUM_STATE_OFF);
}

static void test_wakeup_validation(void)
{
    setup();
    EcuM_SetWakeupEvent(WK_PIN);                                /* needs no validation */
    UT_CHECK_EQ(EcuM_GetValidatedWakeupEvents(), WK_PIN);
    UT_CHECK_EQ(bswm_wk_status, ECUM_WKSTATUS_VALIDATED);
    UT_CHECK_EQ(validated_callout, WK_PIN);

    EcuM_SetWakeupEvent(WK_CAN);                                /* pending until validated */
    UT_CHECK_EQ(EcuM_GetPendingWakeupEvents(), WK_CAN);
    UT_CHECK_EQ(bswm_wk_status, ECUM_WKSTATUS_PENDING);
    EcuM_MainFunction();
    EcuM_MainFunction();
    UT_CHECK_EQ(EcuM_GetExpiredWakeupEvents(), 0);
    EcuM_MainFunction();                                        /* timeout after 3 cycles */
    UT_CHECK_EQ(EcuM_GetExpiredWakeupEvents(), WK_CAN);
    UT_CHECK_EQ(EcuM_GetPendingWakeupEvents(), 0);
    UT_CHECK_EQ(bswm_wk_status, ECUM_WKSTATUS_EXPIRED);

    validate_in_callout = TRUE;
    EcuM_SetWakeupEvent(WK_CAN);
    EcuM_MainFunction();
    UT_CHECK_EQ(EcuM_GetValidatedWakeupEvents(), WK_PIN | WK_CAN);
    UT_CHECK_EQ(EcuM_GetExpiredWakeupEvents(), 0);
    UT_CHECK_EQ(validated_callout, WK_PIN | WK_CAN);

    EcuM_ClearWakeupEvent(WK_PIN | WK_CAN);
    UT_CHECK_EQ(EcuM_GetValidatedWakeupEvents(), 0);
    UT_CHECK_EQ(bswm_wk_status, ECUM_WKSTATUS_NONE);
}

static void test_run_requests(void)
{
    EcuM_BootTargetType boot = 0xFFu;

    setup();
    UT_CHECK_EQ(EcuM_RequestRUN(1u), E_OK);
    UT_CHECK_EQ(bswm_run_status, ECUM_RUNSTATUS_REQUESTED);
    UT_CHECK_EQ(EcuM_RequestRUN(1u), E_NOT_OK);                 /* already requested */
    UT_CHECK_EQ(EcuM_RequestRUN(2u), E_OK);
    UT_CHECK_EQ(n_run_ind, 1);
    UT_CHECK_EQ(EcuM_ReleaseRUN(1u), E_OK);
    UT_CHECK_EQ(n_run_ind, 1);
    UT_CHECK_EQ(EcuM_ReleaseRUN(2u), E_OK);
    UT_CHECK_EQ(bswm_run_status, ECUM_RUNSTATUS_RELEASED);
    UT_CHECK_EQ(EcuM_ReleaseRUN(2u), E_NOT_OK);
    UT_CHECK_EQ(EcuM_RequestPOST_RUN(40u), E_NOT_OK);
    UT_CHECK_EQ(EcuM_RequestPOST_RUN(3u), E_OK);
    UT_CHECK_EQ(EcuM_ReleasePOST_RUN(3u), E_OK);

    UT_CHECK_EQ(EcuM_SelectBootTarget(ECUM_BOOT_TARGET_OEM_BOOTLOADER), E_OK);
    UT_CHECK_EQ(EcuM_GetBootTarget(&boot), E_OK);
    UT_CHECK_EQ(boot, ECUM_BOOT_TARGET_OEM_BOOTLOADER);
    UT_CHECK_EQ(EcuM_SelectBootTarget(9u), E_NOT_OK);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

int main(void)
{
    UT_RUN(test_startup_sequence);
    UT_RUN(test_shutdown_targets);
    UT_RUN(test_wakeup_validation);
    UT_RUN(test_run_requests);
    return UT_RESULT();
}
