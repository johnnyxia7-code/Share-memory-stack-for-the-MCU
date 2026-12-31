/**
 * @file    test_e2e_p04_p07.c
 * @brief   Unit tests of E2E profiles 4, 5, 6 and 7: protocol examples of
 *          PRS_E2EProtocol and the check-side behaviour.
 */
#include "E2E.h"
#include "Crc.h"
#include "utest.h"

/* ========================================================================= */
/* Profile 4                                                                 */
/* ========================================================================= */

/* Configuration of the protocol examples (PRS_E2EProtocol table 6.40). */
static E2E_P04ConfigType p04_cfg(uint16 offsetBits)
{
    E2E_P04ConfigType cfg;

    cfg.DataID          = 0x0A0B0C0Du;
    cfg.Offset          = offsetBits;
    cfg.MinDataLength   = 96u;
    cfg.MaxDataLength   = 32768u;
    cfg.MaxDeltaCounter = 1u;
    return cfg;
}

static void test_p04_protect_examples(void)
{
    static const uint8 expected_short[16] = {
        0x00u, 0x10u, 0x00u, 0x00u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du,
        0x86u, 0x2Bu, 0x05u, 0x56u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    static const uint8 expected_someip[24] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x00u, 0x18u, 0x00u, 0x00u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du,
        0x69u, 0xD7u, 0x50u, 0x2Eu, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P04ConfigType cfg = p04_cfg(0u);
    E2E_P04ProtectStateType state;
    uint8 data[24];

    UT_CHECK_EQ(E2E_P04ProtectInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &state, data, 16u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_short, 16u);
    UT_CHECK_EQ(state.Counter, 1);

    /* header behind an 8 byte upper header (SOME/IP use case) */
    cfg = p04_cfg(64u);
    (void)E2E_P04ProtectInit(&state);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &state, data, 24u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_someip, 24u);
}

static void p04_make(const E2E_P04ConfigType* cfg, uint16 counter, uint8 payload, uint8* data, uint16 length)
{
    E2E_P04ProtectStateType state;

    state.Counter = counter;
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P04Protect(cfg, &state, data, length), E2E_E_OK);
}

static E2E_P04CheckStatusType p04_check(const E2E_P04ConfigType* cfg, E2E_P04CheckStateType* state,
                                        const uint8* data, uint16 length)
{
    UT_CHECK_EQ(E2E_P04Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p04_check_sequence(void)
{
    E2E_P04ConfigType cfg = p04_cfg(0u);
    E2E_P04ConfigType other = p04_cfg(0u);
    E2E_P04CheckStateType state;
    uint8 data[20];
    uint32 crc;

    cfg.MaxDeltaCounter = 3u;
    UT_CHECK_EQ(E2E_P04CheckInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0xFFFF);
    UT_CHECK_EQ(state.Status, E2E_P04STATUS_ERROR);

    /* the first Data of a sender (counter 0) directly follows the initial 0xFFFF */
    p04_make(&cfg, 0u, 0x11u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_OK);
    UT_CHECK_EQ(state.Counter, 0);
    p04_make(&cfg, 1u, 0x22u, data, 16u);       /* variable length */
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 16u), E2E_P04STATUS_OK);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 16u), E2E_P04STATUS_REPEATED);
    p04_make(&cfg, 4u, 0x33u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_OKSOMELOST);
    p04_make(&cfg, 8u, 0x44u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.Counter, 8);              /* the new counter is the reference from now on */
    p04_make(&cfg, 9u, 0x55u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_OK);
    /* an older counter is far outside of the tolerance (modulo 2^16) */
    p04_make(&cfg, 8u, 0x55u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_WRONGSEQUENCE);

    /* no new data */
    UT_CHECK_EQ(p04_check(&cfg, &state, NULL_PTR, 0u), E2E_P04STATUS_NONEWDATA);
    UT_CHECK_EQ(state.Counter, 8);

    /* corrupted payload, corrupted header */
    p04_make(&cfg, 9u, 0x66u, data, 20u);
    data[19] ^= 0x01u;
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_ERROR);
    p04_make(&cfg, 9u, 0x66u, data, 20u);
    data[3] ^= 0x01u;
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 8);

    /* correct CRC but a different Data ID */
    other.DataID = 0x0A0B0C0Eu;
    p04_make(&other, 9u, 0x66u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_ERROR);

    /* correct CRC but the transmitted length does not match the received length */
    p04_make(&cfg, 9u, 0x66u, data, 20u);
    data[1] = 16u;
    crc = Crc_CalculateCRC32P4(&data[0], 8u, 0xFFFFFFFFu, TRUE);
    crc = Crc_CalculateCRC32P4(&data[12], 8u, crc, FALSE);
    data[8]  = (uint8)(crc >> 24);
    data[9]  = (uint8)(crc >> 16);
    data[10] = (uint8)(crc >> 8);
    data[11] = (uint8)crc;
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_ERROR);

    /* the stream continues normally afterwards */
    p04_make(&cfg, 9u, 0x77u, data, 20u);
    UT_CHECK_EQ(p04_check(&cfg, &state, data, 20u), E2E_P04STATUS_OK);
}

static void test_p04_counter_wraparound(void)
{
    const E2E_P04ConfigType cfg = p04_cfg(0u);
    E2E_P04ProtectStateType pstate;
    E2E_P04CheckStateType cstate;
    uint8 data[12];

    (void)E2E_P04CheckInit(&cstate);
    pstate.Counter = 0xFFFEu;
    cstate.Counter = 0xFFFDu;

    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 12u), E2E_E_OK);   /* minimum length: header only */
    UT_CHECK_EQ(p04_check(&cfg, &cstate, data, 12u), E2E_P04STATUS_OK);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 12u), E2E_E_OK);
    UT_CHECK_EQ(data[2], 0xFFu);
    UT_CHECK_EQ(data[3], 0xFFu);
    UT_CHECK_EQ(p04_check(&cfg, &cstate, data, 12u), E2E_P04STATUS_OK);
    UT_CHECK_EQ(pstate.Counter, 0);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 12u), E2E_E_OK);
    UT_CHECK_EQ(p04_check(&cfg, &cstate, data, 12u), E2E_P04STATUS_OK);
    UT_CHECK_EQ(cstate.Counter, 0);
}

static void test_p04_input_errors(void)
{
    E2E_P04ConfigType cfg = p04_cfg(0u);
    E2E_P04ProtectStateType pstate;
    E2E_P04CheckStateType cstate;
    uint8 data[32] = { 0u };

    cfg.MaxDataLength = 160u;
    (void)E2E_P04ProtectInit(&pstate);
    (void)E2E_P04CheckInit(&cstate);

    UT_CHECK_EQ(E2E_P04ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Protect(NULL_PTR, &pstate, data, 16u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, NULL_PTR, data, 16u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, NULL_PTR, 16u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 11u), E2E_E_INPUTERR_WRONG);   /* < MinDataLength */
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 21u), E2E_E_INPUTERR_WRONG);   /* > MaxDataLength */
    UT_CHECK_EQ(pstate.Counter, 0);

    UT_CHECK_EQ(E2E_P04Check(NULL_PTR, &cstate, data, 16u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Check(&cfg, NULL_PTR, data, 16u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P04Check(&cfg, &cstate, NULL_PTR, 16u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P04Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P04Check(&cfg, &cstate, data, 11u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P04Check(&cfg, &cstate, data, 21u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(cstate.Status, E2E_P04STATUS_ERROR);   /* untouched by the rejected calls */

    /* header would not fit behind the configured offset */
    cfg = p04_cfg(64u);
    UT_CHECK_EQ(E2E_P04Protect(&cfg, &pstate, data, 16u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P04Check(&cfg, &cstate, data, 16u), E2E_E_INPUTERR_WRONG);
}

static void test_p04_map_status(void)
{
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_OK, E2E_P04STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P04MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P04STATUS_OK), E2E_P_ERROR);
}

/* ========================================================================= */
/* Profile 5                                                                 */
/* ========================================================================= */

static E2E_P05ConfigType p05_cfg(uint16 offsetBits, uint16 lengthBits)
{
    E2E_P05ConfigType cfg;

    cfg.Offset          = offsetBits;
    cfg.DataLength      = lengthBits;
    cfg.DataID          = 0x1234u;
    cfg.MaxDeltaCounter = 1u;
    return cfg;
}

static void test_p05_protect_examples(void)
{
    static const uint8 expected_short[8] = { 0x1Cu, 0xCAu, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u };
    static const uint8 expected_someip[16] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x28u, 0x91u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P05ConfigType cfg = p05_cfg(0u, 64u);
    E2E_P05ProtectStateType state;
    uint8 data[16];

    UT_CHECK_EQ(E2E_P05ProtectInit(&state), E2E_E_OK);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P05Protect(&cfg, &state, data, 8u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_short, 8u);
    UT_CHECK_EQ(state.Counter, 1);

    cfg = p05_cfg(64u, 128u);
    (void)E2E_P05ProtectInit(&state);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P05Protect(&cfg, &state, data, 16u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_someip, 16u);
}

static void p05_make(const E2E_P05ConfigType* cfg, uint8 counter, uint8 payload, uint8* data)
{
    E2E_P05ProtectStateType state;
    const uint16 length = (uint16)(cfg->DataLength / 8u);

    state.Counter = counter;
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P05Protect(cfg, &state, data, length), E2E_E_OK);
}

static E2E_P05CheckStatusType p05_check(const E2E_P05ConfigType* cfg, E2E_P05CheckStateType* state,
                                        const uint8* data, uint16 length)
{
    UT_CHECK_EQ(E2E_P05Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p05_check_sequence(void)
{
    E2E_P05ConfigType cfg = p05_cfg(8u, 80u);
    E2E_P05ConfigType other = cfg;
    E2E_P05CheckStateType state;
    uint8 data[10];

    cfg.MaxDeltaCounter = 2u;
    UT_CHECK_EQ(E2E_P05CheckInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0xFF);
    UT_CHECK_EQ(state.Status, E2E_P05STATUS_ERROR);

    p05_make(&cfg, 0u, 0x11u, data);
    UT_CHECK_EQ(data[3], 0x00u);                /* counter behind the two CRC bytes */
    UT_CHECK_EQ(data[0], 0x11u);                /* byte in front of the header untouched */
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_OK);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_REPEATED);
    p05_make(&cfg, 2u, 0x22u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_OKSOMELOST);
    p05_make(&cfg, 5u, 0x33u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.Counter, 5);
    UT_CHECK_EQ(p05_check(&cfg, &state, NULL_PTR, 0u), E2E_P05STATUS_NONEWDATA);

    p05_make(&cfg, 6u, 0x44u, data);
    data[0] ^= 0x10u;                           /* byte in front of the header is covered */
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 5);

    other.DataID = 0x3412u;                     /* byte-swapped Data ID must not pass */
    p05_make(&other, 6u, 0x44u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_ERROR);

    /* counter wrap-around 0xFF -> 0 */
    p05_make(&cfg, 0xFEu, 0x55u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_WRONGSEQUENCE);
    p05_make(&cfg, 0xFFu, 0x55u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_OK);
    p05_make(&cfg, 0x00u, 0x55u, data);
    UT_CHECK_EQ(p05_check(&cfg, &state, data, 10u), E2E_P05STATUS_OK);
}

static void test_p05_input_errors(void)
{
    const E2E_P05ConfigType cfg = p05_cfg(0u, 64u);
    E2E_P05ProtectStateType pstate;
    E2E_P05CheckStateType cstate;
    uint8 data[16] = { 0u };

    (void)E2E_P05ProtectInit(&pstate);
    (void)E2E_P05CheckInit(&cstate);
    UT_CHECK_EQ(E2E_P05ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Protect(NULL_PTR, &pstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Protect(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Protect(&cfg, &pstate, NULL_PTR, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Protect(&cfg, &pstate, data, 7u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P05Protect(&cfg, &pstate, data, 9u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P05Check(NULL_PTR, &cstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Check(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P05Check(&cfg, &cstate, NULL_PTR, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P05Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P05Check(&cfg, &cstate, data, 9u), E2E_E_INPUTERR_WRONG);

    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_OK, E2E_P05STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P05MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P05STATUS_OK), E2E_P_ERROR);
}

/* ========================================================================= */
/* Profile 6                                                                 */
/* ========================================================================= */

static E2E_P06ConfigType p06_cfg(uint16 offsetBits)
{
    E2E_P06ConfigType cfg;

    cfg.Offset          = offsetBits;
    cfg.MinDataLength   = 40u;
    cfg.MaxDataLength   = 32768u;
    cfg.DataID          = 0x1234u;
    cfg.MaxDeltaCounter = 1u;
    return cfg;
}

static void test_p06_protect_examples(void)
{
    static const uint8 expected_short[8] = { 0xB1u, 0x55u, 0x00u, 0x08u, 0x00u, 0x00u, 0x00u, 0x00u };
    static const uint8 expected_someip[16] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x4Eu, 0xB7u, 0x00u, 0x10u, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P06ConfigType cfg = p06_cfg(0u);
    E2E_P06ProtectStateType state;
    uint8 data[16];

    UT_CHECK_EQ(E2E_P06ProtectInit(&state), E2E_E_OK);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P06Protect(&cfg, &state, data, 8u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_short, 8u);
    UT_CHECK_EQ(state.Counter, 1);

    cfg = p06_cfg(64u);
    (void)E2E_P06ProtectInit(&state);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P06Protect(&cfg, &state, data, 16u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_someip, 16u);
}

static void p06_make(const E2E_P06ConfigType* cfg, uint8 counter, uint8 payload, uint8* data, uint16 length)
{
    E2E_P06ProtectStateType state;

    state.Counter = counter;
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P06Protect(cfg, &state, data, length), E2E_E_OK);
}

static E2E_P06CheckStatusType p06_check(const E2E_P06ConfigType* cfg, E2E_P06CheckStateType* state,
                                        const uint8* data, uint16 length)
{
    UT_CHECK_EQ(E2E_P06Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p06_check_sequence(void)
{
    E2E_P06ConfigType cfg = p06_cfg(0u);
    E2E_P06ConfigType other = cfg;
    E2E_P06CheckStateType state;
    uint8 data[12];
    uint16 crc;
    uint8 id[2];

    cfg.MaxDeltaCounter = 2u;
    UT_CHECK_EQ(E2E_P06CheckInit(&state), E2E_E_OK);
    UT_CHECK_EQ(state.Counter, 0xFF);
    UT_CHECK_EQ(state.Status, E2E_P06STATUS_ERROR);

    p06_make(&cfg, 0u, 0x11u, data, 12u);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_OK);
    p06_make(&cfg, 1u, 0x22u, data, 9u);        /* variable length */
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 9u), E2E_P06STATUS_OK);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 9u), E2E_P06STATUS_REPEATED);
    p06_make(&cfg, 3u, 0x33u, data, 12u);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_OKSOMELOST);
    p06_make(&cfg, 0xF0u, 0x44u, data, 12u);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_WRONGSEQUENCE);
    UT_CHECK_EQ(state.Counter, 0xF0);
    UT_CHECK_EQ(p06_check(&cfg, &state, NULL_PTR, 0u), E2E_P06STATUS_NONEWDATA);

    p06_make(&cfg, 0xF1u, 0x55u, data, 12u);
    data[11] ^= 0x04u;
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_ERROR);

    other.DataID = 0x3412u;
    p06_make(&other, 0xF1u, 0x55u, data, 12u);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_ERROR);

    /* correct CRC but the transmitted length does not match the received length */
    p06_make(&cfg, 0xF1u, 0x55u, data, 12u);
    data[3] = 10u;
    id[0] = 0x12u;
    id[1] = 0x34u;
    crc = Crc_CalculateCRC16(&data[2], 10u, 0xFFFFu, TRUE);
    crc = Crc_CalculateCRC16(id, 2u, crc, FALSE);
    data[0] = (uint8)(crc >> 8);
    data[1] = (uint8)crc;
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 0xF0);

    p06_make(&cfg, 0xF1u, 0x66u, data, 12u);
    UT_CHECK_EQ(p06_check(&cfg, &state, data, 12u), E2E_P06STATUS_OK);
}

static void test_p06_input_errors(void)
{
    E2E_P06ConfigType cfg = p06_cfg(0u);
    E2E_P06ProtectStateType pstate;
    E2E_P06CheckStateType cstate;
    uint8 data[16] = { 0u };

    cfg.MaxDataLength = 96u;
    (void)E2E_P06ProtectInit(&pstate);
    (void)E2E_P06CheckInit(&cstate);
    UT_CHECK_EQ(E2E_P06ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Protect(NULL_PTR, &pstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Protect(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Protect(&cfg, &pstate, NULL_PTR, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Protect(&cfg, &pstate, data, 4u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P06Protect(&cfg, &pstate, data, 13u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P06Check(NULL_PTR, &cstate, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Check(&cfg, NULL_PTR, data, 8u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P06Check(&cfg, &cstate, NULL_PTR, 8u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P06Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P06Check(&cfg, &cstate, data, 4u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P06Check(&cfg, &cstate, data, 13u), E2E_E_INPUTERR_WRONG);

    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_OK, E2E_P06STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P06MapStatusToSM(E2E_E_INPUTERR_NULL, E2E_P06STATUS_OK), E2E_P_ERROR);
}

/* ========================================================================= */
/* Profile 7                                                                 */
/* ========================================================================= */

static E2E_P07ConfigType p07_cfg(uint32 offsetBits)
{
    E2E_P07ConfigType cfg;

    cfg.DataID          = 0x0A0B0C0Du;
    cfg.Offset          = offsetBits;
    cfg.MinDataLength   = 160u;
    cfg.MaxDataLength   = 32768u;
    cfg.MaxDeltaCounter = 1u;
    return cfg;
}

static void test_p07_protect_examples(void)
{
    static const uint8 expected_short[24] = {
        0x1Fu, 0xB2u, 0xE7u, 0x37u, 0xFCu, 0xEDu, 0xBCu, 0xD9u,
        0x00u, 0x00u, 0x00u, 0x18u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x00u, 0x00u, 0x00u, 0x00u
    };
    static const uint8 expected_someip[32] = {
        0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x17u, 0xF7u, 0xC8u, 0x17u, 0x32u, 0x38u, 0x65u, 0xA8u,
        0x00u, 0x00u, 0x00u, 0x20u, 0x00u, 0x00u, 0x00u, 0x00u,
        0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x00u, 0x00u, 0x00u, 0x00u
    };
    E2E_P07ConfigType cfg = p07_cfg(0u);
    E2E_P07ProtectStateType state;
    uint8 data[32];

    UT_CHECK_EQ(E2E_P07ProtectInit(&state), E2E_E_OK);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &state, data, 24u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_short, 24u);
    UT_CHECK_EQ(state.Counter, 1);

    cfg = p07_cfg(64u);
    (void)E2E_P07ProtectInit(&state);
    memset(data, 0, sizeof(data));
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &state, data, 32u), E2E_E_OK);
    UT_CHECK_MEM(data, expected_someip, 32u);
}

static void p07_make(const E2E_P07ConfigType* cfg, uint32 counter, uint8 payload, uint8* data, uint32 length)
{
    E2E_P07ProtectStateType state;

    state.Counter = counter;
    memset(data, payload, length);
    UT_CHECK_EQ(E2E_P07Protect(cfg, &state, data, length), E2E_E_OK);
}

static E2E_P07CheckStatusType p07_check(const E2E_P07ConfigType* cfg, E2E_P07CheckStateType* state,
                                        const uint8* data, uint32 length)
{
    UT_CHECK_EQ(E2E_P07Check(cfg, state, data, length), E2E_E_OK);
    return state->Status;
}

static void test_p07_check_sequence(void)
{
    E2E_P07ConfigType cfg = p07_cfg(16u);
    E2E_P07ConfigType other = cfg;
    E2E_P07CheckStateType state;
    uint8 data[40];

    cfg.MaxDeltaCounter = 2u;
    UT_CHECK_EQ(E2E_P07CheckInit(&state), E2E_E_OK);
    UT_CHECK(state.Counter == 0xFFFFFFFFu);
    UT_CHECK_EQ(state.Status, E2E_P07STATUS_ERROR);

    p07_make(&cfg, 0u, 0x11u, data, 40u);
    UT_CHECK_EQ(data[0], 0x11u);                /* bytes in front of the header untouched */
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_OK);
    p07_make(&cfg, 1u, 0x22u, data, 30u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 30u), E2E_P07STATUS_OK);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 30u), E2E_P07STATUS_REPEATED);
    p07_make(&cfg, 3u, 0x33u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_OKSOMELOST);
    p07_make(&cfg, 0xFFFFFFFEu, 0x44u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_WRONGSEQUENCE);
    /* counter wrap-around 0xFFFFFFFF -> 0 */
    p07_make(&cfg, 0xFFFFFFFFu, 0x44u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_OK);
    p07_make(&cfg, 0u, 0x44u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_OK);
    UT_CHECK_EQ(p07_check(&cfg, &state, NULL_PTR, 0u), E2E_P07STATUS_NONEWDATA);

    p07_make(&cfg, 1u, 0x55u, data, 40u);
    data[1] ^= 0x40u;                           /* byte in front of the header is covered */
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_ERROR);
    p07_make(&cfg, 1u, 0x55u, data, 40u);
    data[39] ^= 0x40u;
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_ERROR);
    UT_CHECK_EQ(state.Counter, 0);

    other.DataID = 0x0A0B0C0Cu;
    p07_make(&other, 1u, 0x55u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_ERROR);

    p07_make(&cfg, 1u, 0x66u, data, 40u);
    UT_CHECK_EQ(p07_check(&cfg, &state, data, 40u), E2E_P07STATUS_OK);
}

static void test_p07_input_errors(void)
{
    E2E_P07ConfigType cfg = p07_cfg(0u);
    E2E_P07ProtectStateType pstate;
    E2E_P07CheckStateType cstate;
    uint8 data[40] = { 0u };

    cfg.MaxDataLength = 256u;
    (void)E2E_P07ProtectInit(&pstate);
    (void)E2E_P07CheckInit(&cstate);
    UT_CHECK_EQ(E2E_P07ProtectInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07CheckInit(NULL_PTR), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Protect(NULL_PTR, &pstate, data, 24u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Protect(&cfg, NULL_PTR, data, 24u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &pstate, NULL_PTR, 24u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &pstate, data, 19u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &pstate, data, 33u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P07Check(NULL_PTR, &cstate, data, 24u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Check(&cfg, NULL_PTR, data, 24u), E2E_E_INPUTERR_NULL);
    UT_CHECK_EQ(E2E_P07Check(&cfg, &cstate, NULL_PTR, 24u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P07Check(&cfg, &cstate, data, 0u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P07Check(&cfg, &cstate, data, 19u), E2E_E_INPUTERR_WRONG);
    UT_CHECK_EQ(E2E_P07Check(&cfg, &cstate, data, 33u), E2E_E_INPUTERR_WRONG);
    cfg = p07_cfg(64u);                         /* header does not fit behind the offset */
    UT_CHECK_EQ(E2E_P07Protect(&cfg, &pstate, data, 24u), E2E_E_INPUTERR_WRONG);

    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_OK), E2E_P_OK);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_OKSOMELOST), E2E_P_OK);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_ERROR), E2E_P_ERROR);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_REPEATED), E2E_P_REPEATED);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_NONEWDATA), E2E_P_NONEWDATA);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_OK, E2E_P07STATUS_WRONGSEQUENCE), E2E_P_WRONGSEQUENCE);
    UT_CHECK_EQ(E2E_P07MapStatusToSM(E2E_E_INPUTERR_WRONG, E2E_P07STATUS_OK), E2E_P_ERROR);
}

int main(void)
{
    UT_RUN(test_p04_protect_examples);
    UT_RUN(test_p04_check_sequence);
    UT_RUN(test_p04_counter_wraparound);
    UT_RUN(test_p04_input_errors);
    UT_RUN(test_p04_map_status);
    UT_RUN(test_p05_protect_examples);
    UT_RUN(test_p05_check_sequence);
    UT_RUN(test_p05_input_errors);
    UT_RUN(test_p06_protect_examples);
    UT_RUN(test_p06_check_sequence);
    UT_RUN(test_p06_input_errors);
    UT_RUN(test_p07_protect_examples);
    UT_RUN(test_p07_check_sequence);
    UT_RUN(test_p07_input_errors);
    return UT_RESULT();
}
