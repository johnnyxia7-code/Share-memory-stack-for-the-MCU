/**
 * @file    test_e2e_p11_p22.c
 * @brief   Unit tests of E2E profiles 11 and 22: protocol examples of
 *          PRS_E2EProtocol and the check-side behaviour.
 */
#include "E2E.h"
#include "utest.h"

/* ========================================================================= */
/* Profile 11                                                                */
/* ========================================================================= */

/* Configuration of the protocol examples (PRS_E2EProtocol table 6.86). */
static E2E_P11ConfigType p11_cfg(E2E_P11DataIDMode mode)
{
    E2E_P11ConfigType cfg;

    cfg.DataLength         = 64u;
    cfg.DataID             = 0x123u;
    cfg.MaxDeltaCounter    = 1u;
    cfg.DataIDMode         = mode;
    cfg.CRCOffset          = 0u;
    cfg.CounterOffset      = 8u;
    cfg.DataIDNibbleOffset = (mode == E2E_P11_DATAID_NIBBLE) ? 12u : 0u;
    return cfg;
}

static void p11_expect_protect(E2E_P11DataIDMode mode, uint8 crc0, uint8 byte1_0, uint8 crc1, uint8 byte1_1)
{
    const E2E_P11ConfigType cfg = p11_cfg(mode);
    E2E_P11ProtectStateType state;
    uint8 data[8];
    uint8 expected[8];

    UT_CHECK_EQ(E2E_P11ProtectInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0);

    memset(data, 0, sizeof(data));
    memset(expected, 0, sizeof(expected));
    expected[0] = crc0;
    expected[1] = byte1_0;
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &state, data, 8u), E2E_E_OK);
    UT_CHECK_MEM(data, expected, 8u);

    memset(data, 0, sizeof(data));
    expected[0] = crc1;
    expected[1] = byte1_1;
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &state, data, 8u), E2E_E_OK);
    UT_CHECK_MEM(data, expected, 8u);
    UT_CHECK_EQ(state.Counter, 2);
}

static void test_p11_protect_examples(void)
{
    p11_expect_protect(E2E_P11_DATAID_BOTH,   0xCCu, 0x00u, 0x91u, 0x01u);
    p11_expect_protect(E2E_P11_DATAID_NIBBLE, 0x2Au, 0x10u, 0x77u, 0x11u);
}

static void test_p11_protect_example_with_upper_header(void)
{
    /* header behind an 8 byte upper header (SOME/IP use case, table 6.92) */
    static const uint8 expected[16] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x7Du, 0x10u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_NIBBLE);
    E2E_P11ProtectStateType pstate;
    E2E_P11CheckStateType cstate;
    uint8 data[16];

    cfg.DataLength         = 128u;
    cfg.CRCOffset          = 64u;
    cfg.CounterOffset      = 72u;
    cfg.DataIDNibbleOffset = 76u;
    (void)E2E_P11ProtectInit(&pstate);
    (void)E2E_P11CheckInit(&cstate);

    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, data, 16u), E2E_E_OK);
    UT_CHECK_MEM(data, expected, 16u);

    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, data, 16u), E2E_E_OK);
    UT_CHECK_EQ(cstate.Status, E2E_P11STATUS_OK);
    data[3] ^= 0x08u;                           /* the upper header is covered by the CRC */
    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, data, 16u), E2E_E_OK);
    UT_CHECK_EQ(cstate.Status, E2E_P11STATUS_ERROR);
}

static void p11_make(const E2E_P11ConfigType* cfg, uint8 counter, uint8 payload, uint8* data)
{
    E2E_P11ProtectStateType state;
    const uint16 length = (uint16)(cfg->DataLength / 8u);

    state.Counter = counter;
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P11Protect(cfg, &state, data, length), E2E_E_OK);
}

static E2E_P11CheckStatusType p11_check(const E2E_P11ConfigType* cfg, E2E_P11CheckStateType* state,
                                        const uint8* data, uint16 length)
{
    UT_CHECK_EQ(E2E_P11Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p11_counter_range(void)
{
    const E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_BOTH);
    E2E_P11ProtectStateType pstate;
    E2E_P11CheckStateType cstate;
    uint8 data[8];
    uint8 i;

    (void)E2E_P11ProtectInit(&pstate);
    UT_CHECK_EQ(E2E_P11CheckInit(&cstate), E2E_E_OK);
    UT_CHECK_EQ(cstate.Counter, 0x0E);
    UT_CHECK_EQ(cstate.Status, E2E_P11STATUS_ERROR);

    /* 0..14, then 0 again: every Data follows its predecessor, 0xF is never used */
    for (i = 0u; i < 40u; i++) {
        memset(data, 0xC3, sizeof(data));
        UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, data, 8u), E2E_E_OK);
        UT_CHECK_EQ(data[1] & 0x0Fu, i % 15u);
        UT_CHECK_EQ(data[1] & 0xF0u, 0xC0u);    /* user nibble preserved in BOTH mode */
        UT_CHECK_EQ(p11_check(&cfg, &cstate, data, 8u), E2E_P11STATUS_OK);
    }
}

static void test_p11_check_sequence(void)
{
    E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_NIBBLE);
    E2E_P11ConfigType other;
    E2E_P11CheckStateType state;
    uint8 data[8];

    cfg.MaxDeltaCounter = 3u;
    other = cfg;
    (void)E2E_P11CheckInit(&state);

    p11_make(&cfg, 0u, 0x11u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OK);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_REPEATED);
    p11_make(&cfg, 3u, 0x22u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OKSOMELOST);
    p11_make(&cfg, 7u, 0x33u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.Counter, 7);
    /* 13 -> 1 across the wrap after 0xE is a gap of 3 */
    p11_make(&cfg, 10u, 0x44u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OKSOMELOST);
    p11_make(&cfg, 13u, 0x44u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OKSOMELOST);
    p11_make(&cfg, 1u, 0x44u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OKSOMELOST);
    p11_make(&cfg, 2u, 0x44u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OK);

    UT_CHECK_EQ(p11_check(&cfg, &state, NULL_PTR, 0u), E2E_P11STATUS_NONEWDATA);
    UT_CHECK_EQ(state.Counter, 2);

    p11_make(&cfg, 3u, 0x55u, data);
    data[6] ^= 0x20u;
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_ERROR);

    /* masquerading: low byte (implicit) or explicit nibble of the Data ID differs */
    other.DataID = 0x124u;
    p11_make(&other, 3u, 0x55u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_ERROR);
    other.DataID = 0x223u;
    p11_make(&other, 3u, 0x55u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 2);

    p11_make(&cfg, 3u, 0x66u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OK);
}

static void test_p11_both_mode_data_id(void)
{
    const E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_BOTH);
    E2E_P11ConfigType other = cfg;
    E2E_P11CheckStateType state;
    uint8 data[8];

    (void)E2E_P11CheckInit(&state);
    other.DataID = 0x0223u;                     /* high byte differs */
    p11_make(&other, 0u, 0u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_ERROR);
    other.DataID = 0x0122u;                     /* low byte differs */
    p11_make(&other, 0u, 0u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_ERROR);
    p11_make(&cfg, 0u, 0u, data);
    UT_CHECK_EQ(p11_check(&cfg, &state, data, 8u), E2E_P11STATUS_OK);
}

static void test_p11_invalid_counter_value(void)
{
    /* A frame carrying the reserved counter value 0xF with a matching CRC is rejected. */
    const E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_BOTH);
    E2E_P11CheckStateType state;
    uint8 data[8];
    uint8 crc;

    (void)E2E_P11CheckInit(&state);
    p11_make(&cfg, 14u, 0u, data);
    data[1] = 0x0Fu;
    for (crc = 0u; ; crc++) {                   /* find the CRC that matches the manipulated frame */
        data[0] = crc;
        UT_CHECK_EQ(E2E_P11Check(&cfg, &state, data, 8u), E2E_E_OK);
        UT_CHECK_EQ(state.Status, E2E_P11STATUS_ERROR);
        if (crc == 0xFFu) {
            break;
        }
    }
    UT_CHECK_EQ(state.Counter, 0x0E);
}

static void test_p11_input_errors(void)
{
    E2E_P11ConfigType cfg = p11_cfg(E2E_P11_DATAID_BOTH);
    E2E_P11ProtectStateType pstate;
    E2E_P11CheckStateType cstate;
    uint8 data[8] = { 0u };

    (void)E2E_P11ProtectInit(&pstate);
    (void)E2E_P11CheckInit(&cstate);
    UT_CHECK_EQ(E2E_P11ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Protect(NULL_PTR, &pstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Protect(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, NULL_PTR, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, data, 7u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P11Check(NULL_PTR, &cstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Check(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, NULL_PTR, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, data, 9u), E2E_E_INPUTERR_WRONG);

    cfg.CounterOffset = 0u;                     /* inside the CRC byte */
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, data, 8u), E2E_E_INPUTERR_WRONG);
    cfg = p11_cfg(E2E_P11_DATAID_NIBBLE);
    cfg.DataIDNibbleOffset = 64u;               /* outside of the data */
    UT_CHECK_EQ(E2E_P11Protect(&cfg, &pstate, data, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P11Check(&cfg, &cstate, data, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(pstate.Counter, 0);

    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_OK, E2E_P11STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P11MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P11STATUS_OK), E2E_P_ERROR);
}

/* ========================================================================= */
/* Profile 22                                                                */
/* ========================================================================= */

/* Configuration of the protocol examples (PRS_E2EProtocol table 6.99). */
static E2E_P22ConfigType p22_cfg(uint16 offsetBits, uint16 lengthBits)
{
    E2E_P22ConfigType cfg;
    uint8 i;

    cfg.DataLength = lengthBits;
    for (i = 0u; i < 16u; i++) {
        cfg.DataIDList[i] = (uint8)(i + 1u);
    }
    cfg.MaxDeltaCounter = 1u;
    cfg.Offset          = offsetBits;
    return cfg;
}

static void test_p22_protect_examples(void)
{
    /* CRC of the Data with counter 1, 2, ..., 15, 0 (PRS_E2EProtocol table 6.101) */
    static const uint8 expected_crc[16] = {
        0x1Bu, 0x98u, 0x31u, 0x0Du, 0x18u, 0x9Bu, 0x65u, 0x08u,
        0x1Du, 0x9Eu, 0x37u, 0x0Bu, 0x1Eu, 0x9Du, 0xCDu, 0x0Eu
    };
    static const uint8 expected_someip[16] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x14u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P22ConfigType cfg = p22_cfg(0u, 64u);
    E2E_P22ProtectStateType state;
    uint8 data[16];
    uint8 expected[8];
    uint8 i;

    UT_CHECK_EQ(E2E_P22ProtectInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0);
    for (i = 0u; i < 16u; i++) {
        memset(data, 0, sizeof(data));
        memset(expected, 0, sizeof(expected));
        expected[0] = expected_crc[i];
        expected[1] = (uint8)((i + 1u) & 0x0Fu);    /* the counter is incremented before use */
        UT_CHECK_EQ(E2E_P22Protect(&cfg, &state, data, 8u), E2E_E_OK);
        UT_CHECK_MEM(data, expected, 8u);
    }
    UT_CHECK_EQ(state.Counter, 0);

    /* header behind an 8 byte upper header (SOME/IP use case, table 6.102) */
    cfg = p22_cfg(64u, 128u);
    (void)E2E_P22ProtectInit(&state);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P22Protect(&cfg, &state, data, 16u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_someip, 16u);
}

static void p22_make(const E2E_P22ConfigType* cfg, uint8 counter, uint8 payload, uint8* data)
{
    E2E_P22ProtectStateType state;
    const uint16 length = (uint16)(cfg->DataLength / 8u);

    /* E2E_P22Protect increments before use */
    state.Counter = (uint8)((counter + 15u) & 0x0Fu);
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P22Protect(cfg, &state, data, length), E2E_E_OK);
    UT_CHECK_EQ(data[(cfg->Offset / 8u) + 1u] & 0x0Fu, counter);
}

static E2E_P22CheckStatusType p22_check(const E2E_P22ConfigType* cfg, E2E_P22CheckStateType* state,
                                        const uint8* data, uint16 length)
{
    UT_CHECK_EQ(E2E_P22Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p22_check_sequence(void)
{
    E2E_P22ConfigType cfg = p22_cfg(16u, 64u);
    E2E_P22ConfigType other;
    E2E_P22CheckStateType state;
    uint8 data[8];

    cfg.MaxDeltaCounter = 2u;
    other = cfg;
    UT_CHECK_EQ(E2E_P22CheckInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0x0F);
    UT_CHECK_EQ(state.Status, E2E_P22STATUS_ERROR);

    /* the first Data of a sender carries counter 1: one step is "missing" after the initial 0xF */
    p22_make(&cfg, 1u, 0xA1u, data);
    UT_CHECK_EQ(data[3] & 0xF0u, 0xA0u);        /* user nibble next to the counter preserved */
    UT_CHECK_EQ(data[0], 0xA1u);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_OKSOMELOST);
    p22_make(&cfg, 2u, 0xA2u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_OK);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_REPEATED);
    p22_make(&cfg, 5u, 0xA3u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.Counter, 5);
    /* wrap-around 15 -> 0 */
    p22_make(&cfg, 15u, 0xA4u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_WRONGSEQUENCE);
    p22_make(&cfg, 0u, 0xA5u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_OK);
    p22_make(&cfg, 2u, 0xA6u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_OKSOMELOST);

    UT_CHECK_EQ(p22_check(&cfg, &state, NULL_PTR, 0u), E2E_P22STATUS_NONEWDATA);
    UT_CHECK_EQ(state.Counter, 2);

    p22_make(&cfg, 3u, 0xA7u, data);
    data[1] ^= 0x01u;                           /* byte in front of the header is covered */
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_ERROR);
    p22_make(&cfg, 3u, 0xA7u, data);
    data[3] ^= 0x10u;                           /* user nibble next to the counter is covered */
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_ERROR);

    other.DataIDList[3] = 0x77u;                /* different Data ID for this counter value */
    p22_make(&other, 3u, 0xA7u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 2);

    p22_make(&cfg, 3u, 0xA8u, data);
    UT_CHECK_EQ(p22_check(&cfg, &state, data, 8u), E2E_P22STATUS_OK);
}

static void test_p22_is_bus_compatible_with_p02(void)
{
    const E2E_P22ConfigType cfg22 = p22_cfg(0u, 64u);
    E2E_P02ConfigType cfg02;
    E2E_P22ProtectStateType s22;
    E2E_P02ProtectStateType s02;
    uint8 d22[8];
    uint8 d02[8];
    uint8 i;

    cfg02.DataLength = 64u;
    memcpy(cfg02.DataIDList, cfg22.DataIDList, 16u);
    cfg02.MaxDeltaCounterInit    = 1u;
    cfg02.MaxNoNewOrRepeatedData = 15u;
    cfg02.SyncCounterInit        = 0u;
    cfg02.Offset                 = 0u;
    (void)E2E_P22ProtectInit(&s22);
    (void)E2E_P02ProtectInit(&s02);

    for (i = 0u; i < 20u; i++) {
        memset(d22, (int)(0x10u + i), sizeof(d22));
        memset(d02, (int)(0x10u + i), sizeof(d02));
        UT_CHECK_EQ(E2E_P22Protect(&cfg22, &s22, d22, 8u), E2E_E_OK);
        UT_CHECK_EQ(E2E_P02Protect(&cfg02, &s02, d02), E2E_E_OK);
        UT_CHECK_MEM(d22, d02, 8u);
    }
}

static void test_p22_input_errors(void)
{
    E2E_P22ConfigType cfg = p22_cfg(0u, 64u);
    E2E_P22ProtectStateType pstate;
    E2E_P22CheckStateType cstate;
    uint8 data[8] = { 0u };

    (void)E2E_P22ProtectInit(&pstate);
    (void)E2E_P22CheckInit(&cstate);
    UT_CHECK_EQ(E2E_P22ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Protect(NULL_PTR, &pstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Protect(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Protect(&cfg, &pstate, NULL_PTR, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Protect(&cfg, &pstate, data, 7u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P22Check(NULL_PTR, &cstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Check(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P22Check(&cfg, &cstate, NULL_PTR, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P22Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P22Check(&cfg, &cstate, data, 9u), E2E_E_INPUTERR_WRONG);
    cfg = p22_cfg(56u, 64u);                    /* header would exceed the data */
    UT_CHECK_EQ(E2E_P22Protect(&cfg, &pstate, data, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P22Check(&cfg, &cstate, data, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(pstate.Counter, 0);

    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_OK, E2E_P22STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P22MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P22STATUS_OK), E2E_P_ERROR);
}

int main(void)
{
    UT_RUN(test_p11_protect_examples);
    UT_RUN(test_p11_protect_example_with_upper_header);
    UT_RUN(test_p11_counter_range);
    UT_RUN(test_p11_check_sequence);
    UT_RUN(test_p11_both_mode_data_id);
    UT_RUN(test_p11_invalid_counter_value);
    UT_RUN(test_p11_input_errors);
    UT_RUN(test_p22_protect_examples);
    UT_RUN(test_p22_check_sequence);
    UT_RUN(test_p22_is_bus_compatible_with_p02);
    UT_RUN(test_p22_input_errors);
    return UT_RESULT();
}
