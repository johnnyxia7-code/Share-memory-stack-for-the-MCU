/**
 * @file    test_e2e_p01_p02.c
 * @brief   Unit tests of E2E profiles 1 and 2: protocol examples of
 *          PRS_E2EProtocol and the check-side behaviour.
 */
#include "E2E.h"
#include "utest.h"

/* ========================================================================= */
/* Profile 1                                                                 */
/* ========================================================================= */

/* Configuration of the protocol examples (PRS_E2EProtocol table 6.18). */
static E2E_P01ConfigType p01_cfg(E2E_P01DataIDMode mode)
{
    E2E_P01ConfigType cfg;

    cfg.CounterOffset          = 8u;
    cfg.CRCOffset              = 0u;
    cfg.DataID                 = 0x123u;
    cfg.DataIDNibbleOffset     = (mode == E2E_P01_DATAID_NIBBLE) ? 12u : 0u;
    cfg.DataIDMode             = mode;
    cfg.DataLength             = 64u;
    cfg.MaxDeltaCounterInit    = 1u;
    cfg.MaxNoNewOrRepeatedData = 15u;
    cfg.SyncCounterInit        = 0u;
    return cfg;
}

static void p01_expect_protect(E2E_P01DataIDMode mode, uint8 crc0, uint8 byte1_0, uint8 crc1, uint8 byte1_1)
{
    const E2E_P01ConfigType cfg = p01_cfg(mode);
    E2E_P01ProtectStateType state;
    uint8 data[8];
    uint8 expected[8];

    UT_CHECK_EQ(E2E_P01ProtectInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0);

    memset(data, 0, sizeof(data));
    memset(expected, 0, sizeof(expected));
    expected[0] = crc0;
    expected[1] = byte1_0;
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &state, data), E2E_E_OK);
    UT_CHECK_MEM(data, expected, 8u);
    UT_CHECK_EQ(state.Counter, 1);

    memset(data, 0, sizeof(data));
    expected[0] = crc1;
    expected[1] = byte1_1;
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &state, data), E2E_E_OK);
    UT_CHECK_MEM(data, expected, 8u);
    UT_CHECK_EQ(state.Counter, 2);
}

static void test_p01_protect_examples(void)
{
    p01_expect_protect(E2E_P01_DATAID_BOTH,   0xCCu, 0x00u, 0x91u, 0x01u);
    p01_expect_protect(E2E_P01_DATAID_ALT,    0xCEu, 0x00u, 0x02u, 0x01u);
    p01_expect_protect(E2E_P01_DATAID_LOW,    0xCEu, 0x00u, 0x93u, 0x01u);
    p01_expect_protect(E2E_P01_DATAID_NIBBLE, 0x2Au, 0x10u, 0x77u, 0x11u);
}

static void test_p01_protect_counter_and_user_bits(void)
{
    const E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    E2E_P01ProtectStateType state;
    uint8 data[8];
    uint8 i;

    (void)E2E_P01ProtectInit(&state);
    for (i = 0u; i < 32u; i++) {
        memset(data, 0xA5, sizeof(data));
        UT_CHECK_EQ(E2E_P01Protect(&cfg, &state, data), E2E_E_OK);
        /* counter runs 0..14, 0xF is never used; the user nibble is preserved */
        UT_CHECK_EQ(data[1] & 0x0Fu, i % 15u);
        UT_CHECK_EQ(data[1] & 0xF0u, 0xA0u);
        UT_CHECK_EQ(data[7], 0xA5u);
    }
    UT_CHECK_EQ(state.Counter, 32u % 15u);
}

static void test_p01_input_errors(void)
{
    E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    E2E_P01ProtectStateType pstate;
    E2E_P01CheckStateType cstate;
    uint8 data[8] = { 0u };

    (void)E2E_P01ProtectInit(&pstate);
    (void)E2E_P01CheckInit(&cstate);

    UT_CHECK_EQ(E2E_P01ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Protect(NULL_PTR, &pstate, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Protect(&cfg, NULL_PTR, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Check(NULL_PTR, &cstate, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Check(&cfg, NULL_PTR, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P01Check(&cfg, &cstate, NULL_PTR), E2E_E_INPUTERR_NULL);

    cfg.DataLength = 60u;                       /* not a multiple of 8 */
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P01Check(&cfg, &cstate, data), E2E_E_INPUTERR_WRONG);
    cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    cfg.CRCOffset = 64u;                        /* outside of the data */
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    cfg.CounterOffset = 4u;                     /* inside the CRC byte */
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    cfg = p01_cfg(E2E_P01_DATAID_NIBBLE);
    cfg.DataIDNibbleOffset = 8u;                /* collides with the counter */
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(pstate.Counter, 0);             /* nothing was protected */

    /* received counter 0xF is not a valid profile 1 counter */
    cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    data[1] = 0x0Fu;
    UT_CHECK_EQ(E2E_P01Check(&cfg, &cstate, data), E2E_E_INPUTERR_WRONG);
}

/* Produces Data with the given counter value. */
static void p01_make(const E2E_P01ConfigType* cfg, uint8 counter, uint8 payload, uint8* data)
{
    E2E_P01ProtectStateType state;

    state.Counter = counter;
    memset(data, payload, 8u);
    UT_CHECK_EQ(E2E_P01Protect(cfg, &state, data), E2E_E_OK);
}

static E2E_P01CheckStatusType p01_check(const E2E_P01ConfigType* cfg, E2E_P01CheckStateType* state,
                                        const uint8* data, boolean newData)
{
    state->NewDataAvailable = newData;
    UT_CHECK_EQ(E2E_P01Check(cfg, state, data), E2E_E_OK);
    return state->Status;
}

static void test_p01_check_init_state(void)
{
    E2E_P01CheckStateType state;

    memset(&state, 0xFF, sizeof(state));
    UT_CHECK_EQ(E2E_P01CheckInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.LastValidCounter, 0);
    UT_CHECK_EQ(state.MaxDeltaCounter, 0);
    UT_CHECK_EQ(state.WaitForFirstData, TRUE);
    UT_CHECK_EQ(state.NewDataAvailable, TRUE);
    UT_CHECK_EQ(state.LostData, 0);
    UT_CHECK_EQ(state.Status, E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 0);
    UT_CHECK_EQ(state.SyncCounter, 0);
}

static void test_p01_check_sequence(void)
{
    E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    E2E_P01CheckStateType state;
    uint8 data[8];

    cfg.MaxDeltaCounterInit = 2u;
    (void)E2E_P01CheckInit(&state);

    /* first Data after initialisation */
    p01_make(&cfg, 3u, 0x11u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_INITIAL);
    UT_CHECK_EQ(state.WaitForFirstData, FALSE);
    UT_CHECK_EQ(state.LastValidCounter, 3);

    /* counter + 1 */
    p01_make(&cfg, 4u, 0x22u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);
    UT_CHECK_EQ(state.LostData, 0);

    /* same counter again */
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_REPEATED);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 1);
    UT_CHECK_EQ(state.LastValidCounter, 4);

    /* two Data lost: the tolerance is incremented in every check cycle, so the
     * gap of 3 is within the limit (2 after the last valid Data, +1 per cycle) */
    p01_make(&cfg, 7u, 0x33u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OKSOMELOST);
    UT_CHECK_EQ(state.LostData, 2);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 0);

    /* directly after a valid Data the limit is MaxDeltaCounterInit + 1 = 3 */
    p01_make(&cfg, 10u, 0x44u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OKSOMELOST);
    UT_CHECK_EQ(state.LostData, 2);

    /* delta 4 is too much */
    p01_make(&cfg, 14u, 0x55u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.LastValidCounter, 10);    /* SyncCounterInit = 0: reference is kept */

    /* corrupted Data */
    p01_make(&cfg, 11u, 0x66u, data);
    data[5] ^= 0x01u;
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_WRONGCRC);
    UT_CHECK_EQ(state.LastValidCounter, 10);

    /* no new Data */
    UT_CHECK_EQ(p01_check(&cfg, &state, data, FALSE), E2E_P01STATUS_NONEWDATA);
}

static void test_p01_check_wraparound_and_tolerance_growth(void)
{
    E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    E2E_P01CheckStateType state;
    uint8 data[8];
    uint8 dummy = 0u;

    (void)E2E_P01CheckInit(&state);

    p01_make(&cfg, 13u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_INITIAL);
    p01_make(&cfg, 14u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);
    /* 14 -> 0 is an increment by one */
    p01_make(&cfg, 0u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);

    /* three cycles without Data: the tolerated gap grows from 1 to 4 */
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 3);
    p01_make(&cfg, 4u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OKSOMELOST);
    UT_CHECK_EQ(state.LostData, 3);
    UT_CHECK_EQ(state.MaxDeltaCounter, 1);      /* reset to MaxDeltaCounterInit */

    /* without the grace cycles the same gap is a wrong sequence */
    p01_make(&cfg, 8u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_WRONGSEQUENCE);
}

static void test_p01_check_sync(void)
{
    E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_BOTH);
    E2E_P01CheckStateType state;
    uint8 data[8];
    uint8 dummy = 0u;

    cfg.SyncCounterInit        = 2u;
    cfg.MaxNoNewOrRepeatedData = 2u;
    (void)E2E_P01CheckInit(&state);

    p01_make(&cfg, 0u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_INITIAL);
    p01_make(&cfg, 1u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);

    /* unexpected jump: re-synchronisation over SyncCounterInit valid Data */
    p01_make(&cfg, 9u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.SyncCounter, 2);
    UT_CHECK_EQ(state.LastValidCounter, 9);     /* new reference because SyncCounter > 0 */
    p01_make(&cfg, 10u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_SYNC);
    p01_make(&cfg, 11u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_SYNC);
    UT_CHECK_EQ(state.SyncCounter, 0);
    p01_make(&cfg, 12u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);

    /* too many cycles without new Data also force a re-synchronisation */
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    UT_CHECK_EQ(p01_check(&cfg, &state, &dummy, FALSE), E2E_P01STATUS_NONEWDATA);
    p01_make(&cfg, 13u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_SYNC);
    UT_CHECK_EQ(state.SyncCounter, 2);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 0);
    p01_make(&cfg, 14u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_SYNC);
    p01_make(&cfg, 0u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_SYNC);
    p01_make(&cfg, 1u, 0u, data);
    UT_CHECK_EQ(p01_check(&cfg, &state, data, TRUE), E2E_P01STATUS_OK);
}

static void test_p01_check_data_id(void)
{
    static const E2E_P01DataIDMode modes[4] = {
        E2E_P01_DATAID_BOTH, E2E_P01_DATAID_ALT, E2E_P01_DATAID_LOW, E2E_P01_DATAID_NIBBLE
    };
    uint8 m;

    for (m = 0u; m < 4u; m++) {
        E2E_P01ConfigType tx = p01_cfg(modes[m]);
        E2E_P01ConfigType rx = tx;
        E2E_P01CheckStateType state;
        uint8 data[8];
        uint8 counter;

        (void)E2E_P01CheckInit(&state);
        /* matching configuration: every counter value passes the CRC check */
        for (counter = 0u; counter < 15u; counter++) {
            p01_make(&tx, counter, (uint8)(0x30u + counter), data);
            UT_CHECK(p01_check(&rx, &state, data, TRUE) != E2E_P01STATUS_WRONGCRC);
        }

        /* masquerading: low byte of the Data ID differs */
        rx.DataID = 0x124u;
        p01_make(&tx, 0u, 0x77u, data);
        UT_CHECK_EQ(p01_check(&rx, &state, data, TRUE), E2E_P01STATUS_WRONGCRC);
    }

    {
        /* high byte differs: detected by BOTH, by ALT for odd counters, by the explicit nibble */
        E2E_P01ConfigType tx = p01_cfg(E2E_P01_DATAID_BOTH);
        E2E_P01ConfigType rx = tx;
        E2E_P01CheckStateType state;
        uint8 data[8];

        (void)E2E_P01CheckInit(&state);
        rx.DataID = 0x223u;
        p01_make(&tx, 0u, 0u, data);
        UT_CHECK_EQ(p01_check(&rx, &state, data, TRUE), E2E_P01STATUS_WRONGCRC);

        tx = p01_cfg(E2E_P01_DATAID_ALT);
        rx = tx;
        rx.DataID = 0x223u;
        p01_make(&tx, 1u, 0u, data);
        UT_CHECK_EQ(p01_check(&rx, &state, data, TRUE), E2E_P01STATUS_WRONGCRC);
        p01_make(&tx, 2u, 0u, data);            /* even counter: only the low byte is covered */
        UT_CHECK(p01_check(&rx, &state, data, TRUE) != E2E_P01STATUS_WRONGCRC);

        tx = p01_cfg(E2E_P01_DATAID_NIBBLE);
        rx = tx;
        rx.DataID = 0x223u;
        p01_make(&tx, 3u, 0u, data);
        UT_CHECK_EQ(p01_check(&rx, &state, data, TRUE), E2E_P01STATUS_WRONGCRC);
    }
}

static void test_p01_other_layout(void)
{
    /* CRC in the last byte, counter in a high nibble, Data ID nibble in a low nibble */
    E2E_P01ConfigType cfg = p01_cfg(E2E_P01_DATAID_NIBBLE);
    E2E_P01ProtectStateType pstate;
    E2E_P01CheckStateType cstate;
    uint8 data[4];

    cfg.DataLength         = 32u;
    cfg.CRCOffset          = 24u;
    cfg.CounterOffset      = 4u;
    cfg.DataIDNibbleOffset = 16u;
    cfg.DataID             = 0xABCu;
    (void)E2E_P01ProtectInit(&pstate);
    (void)E2E_P01CheckInit(&cstate);
    pstate.Counter = 5u;

    memset(data, 0, sizeof(data));
    data[1] = 0x5Au;
    UT_CHECK_EQ(E2E_P01Protect(&cfg, &pstate, data), E2E_E_OK);
    UT_CHECK_EQ(data[0], 0x50u);                /* counter 5 in the high nibble */
    UT_CHECK_EQ(data[1], 0x5Au);                /* user data untouched */
    UT_CHECK_EQ(data[2], 0x0Au);                /* low nibble of the high byte of the Data ID */

    UT_CHECK_EQ(p01_check(&cfg, &cstate, data, TRUE), E2E_P01STATUS_INITIAL);
    data[2] = 0x0Bu;                            /* wrong Data ID nibble */
    UT_CHECK_EQ(p01_check(&cfg, &cstate, data, TRUE), E2E_P01STATUS_WRONGCRC);
}

static void test_p01_map_status(void)
{
    /* R4.2 behaviour */
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_OK, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_OKSOMELOST, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_SYNC, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_WRONGCRC, TRUE), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_REPEATED, TRUE), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_NONEWDATA, TRUE), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_WRONGSEQUENCE, TRUE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_INITIAL, TRUE), E2E_P_WRONGSEQUENCE);
    /* legacy behaviour */
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_OK, FALSE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_OKSOMELOST, FALSE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_INITIAL, FALSE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_WRONGCRC, FALSE), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_REPEATED, FALSE), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_NONEWDATA, FALSE), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_WRONGSEQUENCE, FALSE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_OK, E2E_P01STATUS_SYNC, FALSE), E2E_P_WRONGSEQUENCE);
    /* a failed check is always an error */
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P01STATUS_OK, TRUE), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P01MapStatusToSM(E2E_E_INPUTERR_NULL, E2E_P01STATUS_OK, FALSE), E2E_P_ERROR);
}

/* ========================================================================= */
/* Profile 2                                                                 */
/* ========================================================================= */

/* Configuration of the protocol examples (PRS_E2EProtocol table 6.34). */
static E2E_P02ConfigType p02_cfg(void)
{
    E2E_P02ConfigType cfg;
    uint8 i;

    cfg.DataLength = 64u;
    for (i = 0u; i < 16u; i++) {
        cfg.DataIDList[i] = (uint8)(i + 1u);
    }
    cfg.MaxDeltaCounterInit    = 1u;
    cfg.MaxNoNewOrRepeatedData = 15u;
    cfg.SyncCounterInit        = 0u;
    cfg.Offset                 = 0u;
    return cfg;
}

static void test_p02_protect_examples(void)
{
    /* CRC of the Data with counter 1, 2, ..., 15, 0 (PRS_E2EProtocol table 6.36) */
    static const uint8 expected_crc[16] = {
        0x1Bu, 0x98u, 0x31u, 0x0Du, 0x18u, 0x9Bu, 0x65u, 0x08u,
        0x1Du, 0x9Eu, 0x37u, 0x0Bu, 0x1Eu, 0x9Du, 0xCDu, 0x0Eu
    };
    const E2E_P02ConfigType cfg = p02_cfg();
    E2E_P02ProtectStateType state;
    uint8 data[8];
    uint8 expected[8];
    uint8 i;

    UT_CHECK_EQ(E2E_P02ProtectInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0);
    for (i = 0u; i < 16u; i++) {
        memset(data, 0, sizeof(data));
        memset(expected, 0, sizeof(expected));
        expected[0] = expected_crc[i];
        expected[1] = (uint8)((i + 1u) & 0x0Fu);    /* the counter is incremented before use */
        UT_CHECK_EQ(E2E_P02Protect(&cfg, &state, data), E2E_E_OK);
        UT_CHECK_MEM(data, expected, 8u);
    }
    UT_CHECK_EQ(state.Counter, 0);
}

static void p02_make(const E2E_P02ConfigType* cfg, uint8 counter, uint8 payload, uint8* data)
{
    E2E_P02ProtectStateType state;

    /* E2E_P02Protect increments before use */
    state.Counter = (uint8)((counter + 15u) & 0x0Fu);
    memset(data, payload, 8u);
    UT_CHECK_EQ(E2E_P02Protect(cfg, &state, data), E2E_E_OK);
    UT_CHECK_EQ(data[(cfg->Offset / 8u) + 1u] & 0x0Fu, counter);
}

static E2E_P02CheckStatusType p02_check(const E2E_P02ConfigType* cfg, E2E_P02CheckStateType* state,
                                        const uint8* data, boolean newData)
{
    state->NewDataAvailable = newData;
    UT_CHECK_EQ(E2E_P02Check(cfg, state, data), E2E_E_OK);
    return state->Status;
}

static void test_p02_input_errors(void)
{
    E2E_P02ConfigType cfg = p02_cfg();
    E2E_P02ProtectStateType pstate;
    E2E_P02CheckStateType cstate;
    uint8 data[8] = { 0u };

    (void)E2E_P02ProtectInit(&pstate);
    UT_CHECK_EQ(E2E_P02CheckInit(&cstate), E2E_E_OK);
    UT_CHECK_EQ(cstate.WaitForFirstData, TRUE);
    UT_CHECK_EQ(cstate.NewDataAvailable, TRUE);
    UT_CHECK_EQ(cstate.Status, E2E_P02STATUS_NONEWDATA);
    UT_CHECK_EQ(cstate.MaxDeltaCounter, 0);

    UT_CHECK_EQ(E2E_P02ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Protect(NULL_PTR, &pstate, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Protect(&cfg, NULL_PTR, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Protect(&cfg, &pstate, NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Check(NULL_PTR, &cstate, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Check(&cfg, NULL_PTR, data), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P02Check(&cfg, &cstate, NULL_PTR), E2E_E_INPUTERR_NULL);

    cfg.DataLength = 8u;                        /* no room for CRC and counter */
    UT_CHECK_EQ(E2E_P02Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P02Check(&cfg, &cstate, data), E2E_E_INPUTERR_WRONG);
    cfg = p02_cfg();
    cfg.Offset = 56u;                           /* header would exceed the data */
    UT_CHECK_EQ(E2E_P02Protect(&cfg, &pstate, data), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(pstate.Counter, 0);
}

static void test_p02_check_sequence(void)
{
    E2E_P02ConfigType cfg = p02_cfg();
    E2E_P02ConfigType other = p02_cfg();
    E2E_P02CheckStateType state;
    uint8 data[8];
    uint8 dummy = 0u;

    cfg.MaxDeltaCounterInit = 2u;
    (void)E2E_P02CheckInit(&state);

    p02_make(&cfg, 14u, 0x11u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_INITIAL);
    UT_CHECK_EQ(state.LastValidCounter, 14);
    p02_make(&cfg, 15u, 0x22u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_OK);
    /* 15 -> 0 is an increment by one: 0xF is a regular counter value in profile 2 */
    p02_make(&cfg, 0u, 0x33u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_OK);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_REPEATED);
    UT_CHECK_EQ(state.NoNewOrRepeatedDataCounter, 1);

    p02_make(&cfg, 3u, 0x44u, data);            /* delta 3 <= MaxDeltaCounterInit + 1 */
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_OKSOMELOST);
    UT_CHECK_EQ(state.LostData, 2);
    p02_make(&cfg, 7u, 0x55u, data);            /* delta 4 > 3 */
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.LastValidCounter, 3);

    p02_make(&cfg, 4u, 0x66u, data);
    data[7] ^= 0x80u;
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_WRONGCRC);

    /* Data protected with a different Data ID list */
    other.DataIDList[4] = 0x99u;
    p02_make(&other, 4u, 0x66u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_WRONGCRC);

    UT_CHECK_EQ(p02_check(&cfg, &state, &dummy, FALSE), E2E_P02STATUS_NONEWDATA);
    UT_CHECK_EQ(p02_check(&cfg, &state, &dummy, FALSE), E2E_P02STATUS_NONEWDATA);
    /* tolerance grew while nothing valid was received: 3 -> 9 is accepted now */
    p02_make(&cfg, 9u, 0x77u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_OKSOMELOST);
    UT_CHECK_EQ(state.LostData, 5);
    UT_CHECK_EQ(state.MaxDeltaCounter, 2);
}

static void test_p02_check_sync(void)
{
    E2E_P02ConfigType cfg = p02_cfg();
    E2E_P02CheckStateType state;
    uint8 data[8];

    cfg.SyncCounterInit = 1u;
    (void)E2E_P02CheckInit(&state);

    p02_make(&cfg, 1u, 0u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_INITIAL);
    p02_make(&cfg, 8u, 0u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.LastValidCounter, 8);
    p02_make(&cfg, 9u, 0u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_SYNC);
    p02_make(&cfg, 10u, 0u, data);
    UT_CHECK_EQ(p02_check(&cfg, &state, data, TRUE), E2E_P02STATUS_OK);
}

static void test_p02_offset(void)
{
    E2E_P02ConfigType cfg = p02_cfg();
    E2E_P02ProtectStateType pstate;
    E2E_P02CheckStateType cstate;
    uint8 data[8];

    cfg.Offset = 24u;
    (void)E2E_P02ProtectInit(&pstate);
    (void)E2E_P02CheckInit(&cstate);

    memset(data, 0x5A, sizeof(data));
    UT_CHECK_EQ(E2E_P02Protect(&cfg, &pstate, data), E2E_E_OK);
    UT_CHECK_EQ(data[4], 0x51u);                /* counter 1, user nibble preserved */
    UT_CHECK_EQ(data[0], 0x5Au);
    UT_CHECK_EQ(p02_check(&cfg, &cstate, data, TRUE), E2E_P02STATUS_INITIAL);
    data[0] ^= 0x01u;                           /* bytes in front of the header are protected */
    UT_CHECK_EQ(p02_check(&cfg, &cstate, data, TRUE), E2E_P02STATUS_WRONGCRC);
}

static void test_p02_map_status(void)
{
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_OK, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_OKSOMELOST, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_SYNC, TRUE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_WRONGCRC, TRUE), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_REPEATED, TRUE), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_NONEWDATA, TRUE), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_WRONGSEQUENCE, TRUE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_INITIAL, TRUE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_INITIAL, FALSE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_SYNC, FALSE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_OK, FALSE), E2E_P_OK);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_OK, E2E_P02STATUS_WRONGCRC, FALSE), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P02MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P02STATUS_OK, TRUE), E2E_P_ERROR);
}

static void test_version_info(void)
{
    Std_VersionInfoType info;

    memset(&info, 0, sizeof(info));
    E2E_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, 207);
    UT_CHECK_EQ(info.sw_major_version, E2E_SW_MAJOR_VERSION);
    E2E_GetVersionInfo(NULL_PTR);
}

int main(void)
{
    UT_RUN(test_p01_protect_examples);
    UT_RUN(test_p01_protect_counter_and_user_bits);
    UT_RUN(test_p01_input_errors);
    UT_RUN(test_p01_check_init_state);
    UT_RUN(test_p01_check_sequence);
    UT_RUN(test_p01_check_wraparound_and_tolerance_growth);
    UT_RUN(test_p01_check_sync);
    UT_RUN(test_p01_check_data_id);
    UT_RUN(test_p01_other_layout);
    UT_RUN(test_p01_map_status);
    UT_RUN(test_p02_protect_examples);
    UT_RUN(test_p02_input_errors);
    UT_RUN(test_p02_check_sequence);
    UT_RUN(test_p02_check_sync);
    UT_RUN(test_p02_offset);
    UT_RUN(test_p02_map_status);
    UT_RUN(test_version_info);
    return UT_RESULT();
}
