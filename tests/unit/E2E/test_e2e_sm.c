/**
 * @file    test_e2e_sm.c
 * @brief   Unit tests of the E2E state machine (PRS_E2EProtocol 6.19) and of
 *          a complete receive path: profile check -> status mapping -> state
 *          machine.
 */
#include "E2E.h"
#include "utest.h"

#define WINDOW_MAX 8u

static uint8 window[WINDOW_MAX];

/* All windows 5 checks long; VALID after 2 OK in INIT, stays VALID with at
 * least 3 OK and at most 1 ERROR, recovers from INVALID with 4 OK and no ERROR. */
static E2E_SMConfigType sm_cfg(void)
{
    E2E_SMConfigType cfg;

    cfg.WindowSizeValid          = 5u;
    cfg.MinOkStateInit           = 2u;
    cfg.MaxErrorStateInit        = 1u;
    cfg.MinOkStateValid          = 3u;
    cfg.MaxErrorStateValid       = 1u;
    cfg.MinOkStateInvalid        = 4u;
    cfg.MaxErrorStateInvalid     = 0u;
    cfg.WindowSizeInit           = 5u;
    cfg.WindowSizeInvalid        = 5u;
    cfg.ClearToInvalid           = FALSE;
    cfg.transitToInvalidExtended = FALSE;
    return cfg;
}

static void sm_init(E2E_SMCheckStateType* state, const E2E_SMConfigType* cfg)
{
    memset(window, 0xEE, sizeof(window));
    memset(state, 0, sizeof(*state));
    state->ProfileStatusWindow = window;
    UT_CHECK_EQ(E2E_SMCheckInit(state, cfg), E2E_E_OK);
}

static E2E_SMStateType sm_step(E2E_PCheckStatusType status, const E2E_SMConfigType* cfg,
                               E2E_SMCheckStateType* state)
{
    UT_CHECK_EQ(E2E_SMCheck(status, cfg, state), E2E_E_OK);
    return state->SMState;
}

/* Feeds the same status n times and returns the resulting state. */
static E2E_SMStateType sm_feed(E2E_PCheckStatusType status, uint8 n, const E2E_SMConfigType* cfg,
                               E2E_SMCheckStateType* state)
{
    uint8 i;

    for (i = 0u; i < n; i++) {
        (void)sm_step(status, cfg, state);
    }
    return state->SMState;
}

/* Brings a freshly initialised state machine to VALID with a full window of OKs. */
static void sm_to_valid(const E2E_SMConfigType* cfg, E2E_SMCheckStateType* state)
{
    sm_init(state, cfg);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 12u, cfg, state), E2E_SM_VALID);
    UT_CHECK_EQ(state->OkCount, cfg->WindowSizeValid);
    UT_CHECK_EQ(state->ErrorCount, 0);
}

/* ------------------------------------------------------------------------- */
static void test_init(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;
    uint8 i;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(state.SMState, E2E_SM_NODATA);
    UT_CHECK_EQ(state.WindowTopIndex, 0);
    UT_CHECK_EQ(state.OkCount, 0);
    UT_CHECK_EQ(state.ErrorCount, 0);
    for (i = 0u; i < cfg.WindowSizeValid; i++) {
        UT_CHECK_EQ(window[i], E2E_P_NOTAVAILABLE);
    }
    UT_CHECK_EQ(window[cfg.WindowSizeValid], 0xEE);    /* nothing written behind the window */
}

static void test_input_errors(void)
{
    E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(E2E_SMCheckInit(NULL_PTR, &cfg), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_SMCheckInit(&state, NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, NULL_PTR, &state), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, NULL_PTR), E2E_E_INPUTERR_NULL);

    state.ProfileStatusWindow = NULL_PTR;
    UT_CHECK_EQ(E2E_SMCheckInit(&state, &cfg), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_INPUTERR_NULL);
    state.ProfileStatusWindow = window;

    /* windows of INIT and INVALID must fit into the status array */
    cfg.WindowSizeInit = 6u;
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_INPUTERR_WRONG);
    cfg = sm_cfg();
    cfg.WindowSizeInvalid = 0u;
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_INPUTERR_WRONG);
    cfg = sm_cfg();
    cfg.WindowSizeValid = 0u;
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_INPUTERR_WRONG);
    cfg = sm_cfg();
    state.WindowTopIndex = 5u;                  /* corrupted index */
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(state.SMState, E2E_SM_NODATA);
}

static void test_deinit_state_is_rejected(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    state.SMState = E2E_SM_DEINIT;
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_WRONGSTATE);
    UT_CHECK_EQ(state.SMState, E2E_SM_DEINIT);
    UT_CHECK_EQ(state.WindowTopIndex, 0);
    state.SMState = (E2E_SMStateType)0x55;      /* corrupted state variable */
    UT_CHECK_EQ(E2E_SMCheck(E2E_P_OK, &cfg, &state), E2E_E_WRONGSTATE);
    /* E2E_SMCheckInit() leaves DEINIT */
    UT_CHECK_EQ(E2E_SMCheckInit(&state, &cfg), E2E_E_OK);
    UT_CHECK_EQ(state.SMState, E2E_SM_NODATA);
}

static void test_nodata_waits_for_first_data(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    /* neither errors nor missing data leave NODATA (no extended transitions) */
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 20u, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(sm_feed(E2E_P_ERROR, 20u, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(state.OkCount, 0);
    UT_CHECK_EQ(state.ErrorCount, 0);           /* no window evaluation in NODATA */

    /* the first status that is neither ERROR nor NONEWDATA starts the initialisation */
    UT_CHECK_EQ(sm_step(E2E_P_WRONGSEQUENCE, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(state.WindowTopIndex, 0);       /* window cleared with the transition */
    UT_CHECK_EQ(window[0], E2E_P_NOTAVAILABLE);

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_REPEATED, &cfg, &state), E2E_SM_INIT);
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
}

static void test_nominal_startup(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);      /* NODATA -> INIT */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);      /* 1 OK in INIT    */
    UT_CHECK_EQ(state.OkCount, 1);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);     /* MinOkStateInit  */
    UT_CHECK_EQ(state.OkCount, 2);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 3);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 10u, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 5);              /* never more than the window */
    UT_CHECK_EQ(state.ErrorCount, 0);
}

static void test_init_tolerates_counter_faults_without_extension(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_WRONGSEQUENCE, 20u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 20u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_REPEATED, 20u, &cfg, &state), E2E_SM_INIT);
    /* still able to become VALID */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
}

static void test_init_to_invalid_on_errors(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INIT);       /* MaxErrorStateInit = 1 */
    UT_CHECK_EQ(state.ErrorCount, 1);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 2);

    /* one error and enough OKs are fine */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
}

static void test_valid_to_invalid_on_errors_and_recovery(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_VALID);      /* MaxErrorStateValid = 1 */
    UT_CHECK_EQ(state.ErrorCount, 1);
    UT_CHECK_EQ(state.OkCount, 4);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 2);

    /* ClearToInvalid = FALSE: both errors have to leave the window (5 checks) */
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 4u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 1);
    UT_CHECK_EQ(state.OkCount, 4);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.OkCount, 5);
}

static void test_single_error_is_forgotten_after_one_window(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 4u, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.ErrorCount, 1);           /* still inside the window */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.ErrorCount, 0);
    /* a second error after that is tolerated again */
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_VALID);
}

static void test_valid_to_invalid_on_too_few_ok(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    /* timeout: no new data */
    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_VALID);  /* 4 OK */
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_VALID);  /* 3 OK */
    UT_CHECK_EQ(state.OkCount, 3);
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_INVALID);/* 2 OK < MinOkStateValid */
    UT_CHECK_EQ(state.ErrorCount, 0);

    /* counter faults count neither as OK nor as ERROR */
    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_feed(E2E_P_WRONGSEQUENCE, 2u, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_REPEATED, &cfg, &state), E2E_SM_INVALID);

    /* recovery needs MinOkStateInvalid OKs within the window */
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 4);
}

static void test_error_in_invalid_restarts_recovery(void)
{
    const E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;
    uint8 i;

    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.OkCount, 3);

    /* an error in INVALID clears the whole window */
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.OkCount, 0);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.WindowTopIndex, 0);
    for (i = 0u; i < cfg.WindowSizeValid; i++) {
        UT_CHECK_EQ(window[i], E2E_P_NOTAVAILABLE);
    }
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
}

static void test_clear_to_invalid(void)
{
    E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    cfg.ClearToInvalid = TRUE;

    /* VALID -> INVALID: the window is cleared, so the old errors do not delay the recovery */
    sm_to_valid(&cfg, &state);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.OkCount, 0);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.WindowTopIndex, 0);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);         /* 4 instead of 5 checks */

    /* INIT -> INVALID clears as well */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_ERROR, 2u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.WindowTopIndex, 0);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 4u, &cfg, &state), E2E_SM_VALID);
}

static void test_extended_nodata_to_invalid(void)
{
    E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    cfg.transitToInvalidExtended = TRUE;

    /* a complete window without usable data ends the waiting */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 4u, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_INVALID);

    /* ... and the channel can recover from there */
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 3u, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);

    /* errors and missing data mixed */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 3u, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);

    /* data arriving before the window is full still starts the initialisation */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 3u, &cfg, &state), E2E_SM_NODATA);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 2u, &cfg, &state), E2E_SM_VALID);
}

static void test_extended_init_to_invalid_on_counter_faults(void)
{
    E2E_SMConfigType cfg = sm_cfg();
    E2E_SMCheckStateType state;

    cfg.transitToInvalidExtended = TRUE;

    /* MinOkStateInit = 2 of 5: after 4 checks without OK it cannot be reached any more */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_WRONGSEQUENCE, 3u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_WRONGSEQUENCE, &cfg, &state), E2E_SM_INVALID);

    /* same with a timeout */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_NONEWDATA, 3u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_INVALID);

    /* one OK among four checks: decided with the last check of the window */
    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_REPEATED, 3u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(state.WindowTopIndex, 4);
    UT_CHECK_EQ(sm_step(E2E_P_REPEATED, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.WindowTopIndex, 0);       /* the window was full */

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_feed(E2E_P_REPEATED, 3u, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
}

/* INIT and INVALID use shorter windows than VALID. */
static E2E_SMConfigType sm_cfg_small_windows(void)
{
    E2E_SMConfigType cfg;

    cfg.WindowSizeValid          = 6u;
    cfg.MinOkStateInit           = 2u;
    cfg.MaxErrorStateInit        = 0u;
    cfg.MinOkStateValid          = 2u;
    cfg.MaxErrorStateValid       = 1u;
    cfg.MinOkStateInvalid        = 3u;
    cfg.MaxErrorStateInvalid     = 0u;
    cfg.WindowSizeInit           = 2u;
    cfg.WindowSizeInvalid        = 3u;
    cfg.ClearToInvalid           = FALSE;
    cfg.transitToInvalidExtended = FALSE;
    return cfg;
}

static void test_different_window_sizes(void)
{
    const E2E_SMConfigType cfg = sm_cfg_small_windows();
    E2E_SMCheckStateType state;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    /* in INIT only the last two checks count */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_REPEATED, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(state.OkCount, 1);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(state.OkCount, 1);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 2);

    /* In VALID the window is 6 checks long.  The transition invalidated what
     * was older than the INIT window, so exactly the 2 OKs are carried over. */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 3);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 2);

    /* In INVALID only the last three checks count: recovered after 3 OKs. */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 2);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(state.ErrorCount, 1);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.OkCount, 3);

    /* Back in VALID the two old errors are still within the last six checks,
     * but they were invalidated with the transition and must not count.     */
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.ErrorCount, 0);
    UT_CHECK_EQ(state.OkCount, 4);
    UT_CHECK_EQ(sm_feed(E2E_P_OK, 10u, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(state.OkCount, 6);
}

static void test_window_of_one(void)
{
    E2E_SMConfigType cfg;
    E2E_SMCheckStateType state;

    cfg.WindowSizeValid          = 1u;
    cfg.MinOkStateInit           = 1u;
    cfg.MaxErrorStateInit        = 0u;
    cfg.MinOkStateValid          = 1u;
    cfg.MaxErrorStateValid       = 0u;
    cfg.MinOkStateInvalid        = 1u;
    cfg.MaxErrorStateInvalid     = 0u;
    cfg.WindowSizeInit           = 1u;
    cfg.WindowSizeInvalid        = 1u;
    cfg.ClearToInvalid           = FALSE;
    cfg.transitToInvalidExtended = FALSE;

    sm_init(&state, &cfg);
    UT_CHECK_EQ(window[1], 0xEE);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_INIT);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_NONEWDATA, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_ERROR, &cfg, &state), E2E_SM_INVALID);
    UT_CHECK_EQ(sm_step(E2E_P_OK, &cfg, &state), E2E_SM_VALID);
    UT_CHECK_EQ(window[1], 0xEE);               /* never written outside of the window */
}

/* Complete receive path as the E2E transformer uses it: profile 4 check,
 * status mapping, state machine.                                             */
static void test_profile_check_drives_state_machine(void)
{
    const E2E_SMConfigType smCfg = sm_cfg();
    E2E_SMCheckStateType smState;
    E2E_P04ConfigType cfg;
    E2E_P04ProtectStateType txState;
    E2E_P04CheckStateType rxState;
    uint8 data[16];
    uint8 cycle;

    cfg.DataID          = 0x00C0FFEEu;
    cfg.Offset          = 0u;
    cfg.MinDataLength   = 96u;
    cfg.MaxDataLength   = 128u;
    cfg.MaxDeltaCounter = 1u;
    (void)E2E_P04ProtectInit(&txState);
    (void)E2E_P04CheckInit(&rxState);
    sm_init(&smState, &smCfg);

    /* receiver runs before the first transmission */
    for (cycle = 0u; cycle < 3u; cycle++) {
        Std_ReturnType ret = E2E_P04Check(&cfg, &rxState, NULL_PTR, 0u);
        (void)sm_step(E2E_P04MapStatusToSM(ret, rxState.Status), &smCfg, &smState);
    }
    UT_CHECK_EQ(smState.SMState, E2E_SM_NODATA);

    /* cyclic transmission: VALID after three receptions */
    for (cycle = 0u; cycle < 3u; cycle++) {
        Std_ReturnType ret;

        memset(data, (int)cycle, sizeof(data));
        UT_CHECK_EQ(E2E_P04Protect(&cfg, &txState, data, 16u), E2E_E_OK);
        ret = E2E_P04Check(&cfg, &rxState, data, 16u);
        (void)sm_step(E2E_P04MapStatusToSM(ret, rxState.Status), &smCfg, &smState);
    }
    UT_CHECK_EQ(smState.SMState, E2E_SM_VALID);
    for (cycle = 0u; cycle < 5u; cycle++) {
        Std_ReturnType ret;

        UT_CHECK_EQ(E2E_P04Protect(&cfg, &txState, data, 16u), E2E_E_OK);
        ret = E2E_P04Check(&cfg, &rxState, data, 16u);
        (void)sm_step(E2E_P04MapStatusToSM(ret, rxState.Status), &smCfg, &smState);
    }
    UT_CHECK_EQ(smState.SMState, E2E_SM_VALID);

    /* a truncated frame is rejected by the check and counted as an error */
    {
        Std_ReturnType ret = E2E_P04Check(&cfg, &rxState, data, 8u);

        UT_CHECK_EQ(ret, E2E_E_INPUTERR_WRONG);
        UT_CHECK_EQ(sm_step(E2E_P04MapStatusToSM(ret, rxState.Status), &smCfg, &smState), E2E_SM_VALID);
        UT_CHECK_EQ(smState.ErrorCount, 1);
    }

    /* the sender stops: timeout after MinOkStateValid is undercut */
    for (cycle = 0u; cycle < 2u; cycle++) {
        Std_ReturnType ret = E2E_P04Check(&cfg, &rxState, NULL_PTR, 0u);
        (void)sm_step(E2E_P04MapStatusToSM(ret, rxState.Status), &smCfg, &smState);
    }
    UT_CHECK_EQ(smState.SMState, E2E_SM_INVALID);
}

int main(void)
{
    UT_RUN(test_init);
    UT_RUN(test_input_errors);
    UT_RUN(test_deinit_state_is_rejected);
    UT_RUN(test_nodata_waits_for_first_data);
    UT_RUN(test_nominal_startup);
    UT_RUN(test_init_tolerates_counter_faults_without_extension);
    UT_RUN(test_init_to_invalid_on_errors);
    UT_RUN(test_valid_to_invalid_on_errors_and_recovery);
    UT_RUN(test_single_error_is_forgotten_after_one_window);
    UT_RUN(test_valid_to_invalid_on_too_few_ok);
    UT_RUN(test_error_in_invalid_restarts_recovery);
    UT_RUN(test_clear_to_invalid);
    UT_RUN(test_extended_nodata_to_invalid);
    UT_RUN(test_extended_init_to_invalid_on_counter_faults);
    UT_RUN(test_different_window_sizes);
    UT_RUN(test_window_of_one);
    UT_RUN(test_profile_check_drives_state_machine);
    return UT_RESULT();
}
