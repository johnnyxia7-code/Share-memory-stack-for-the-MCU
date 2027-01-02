/* Unit test of the E2E transformer. */
#include "E2EXf.h"
#include "Det.h"
#include "utest.h"

/* ---- profile 4 behind a serializer with an 8 byte header (SOME/IP), out-of-place ---- */
static const E2E_P04ConfigType P04Cfg = { 0x0A0B0C0Du, 64u, 160u, 4096u, 2u };
static E2E_P04ProtectStateType P04Tx;
static E2E_P04CheckStateType   P04Rx;
static const E2E_SMConfigType  SmCfg = { 5u, 1u, 1u, 1u, 2u, 3u, 1u, 3u, 5u, FALSE, TRUE };
static E2E_SMCheckStateType    Sm04;
static uint8                   Sm04Window[5];
static const E2EXf_P04Type Xf04_Objects = { &P04Cfg, &P04Tx, &P04Rx };
static const E2EXf_TransformerConfigType Xf04 = {
    .profile = E2EXF_PROFILE_04, .p04 = &Xf04_Objects,
    .smConfig = &SmCfg, .smState = &Sm04, .smWindow = Sm04Window,
    .inPlace = FALSE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* ---- the same, in-place and without state machine ---- */
static E2E_P04ProtectStateType P04TxIp;
static E2E_P04CheckStateType   P04RxIp;
static const E2EXf_P04Type Xf04Ip_Objects = { &P04Cfg, &P04TxIp, &P04RxIp };
static const E2EXf_TransformerConfigType Xf04Ip = {
    .profile = E2EXF_PROFILE_04, .p04 = &Xf04Ip_Objects,
    .smConfig = NULL_PTR, .smState = NULL_PTR, .smWindow = NULL_PTR,
    .inPlace = TRUE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* ---- profile 5 inside a signal group array (COM based transformer): no header inserted ---- */
static const E2E_P05ConfigType P05Cfg = { 0u, 64u, 0x1234u, 1u };
static E2E_P05ProtectStateType P05Tx;
static E2E_P05CheckStateType   P05Rx;
static E2E_SMCheckStateType    Sm05;
static uint8                   Sm05Window[5];
static const E2EXf_P05Type Xf05_Objects = { &P05Cfg, &P05Tx, &P05Rx };
static const E2EXf_TransformerConfigType Xf05 = {
    .profile = E2EXF_PROFILE_05, .p05 = &Xf05_Objects,
    .smConfig = &SmCfg, .smState = &Sm05, .smWindow = Sm05Window,
    .inPlace = TRUE, .headerLength = 0u, .upperHeaderBitsToShift = 0u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* ---- profile 2 (fixed data length, no length parameter) ---- */
static const E2E_P02ConfigType P02Cfg = {
    64u, { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u }, 2u, 3u, 0u, 0u
};
static E2E_P02ProtectStateType P02Tx;
static E2E_P02CheckStateType   P02Rx;
static const E2EXf_P02Type Xf02_Objects = { &P02Cfg, &P02Tx, &P02Rx };
static const E2EXf_TransformerConfigType Xf02 = {
    .profile = E2EXF_PROFILE_02, .p02 = &Xf02_Objects,
    .smConfig = NULL_PTR, .smState = NULL_PTR, .smWindow = NULL_PTR,
    .inPlace = TRUE, .headerLength = 0u, .upperHeaderBitsToShift = 0u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* ---- buffer handling only ---- */
static E2E_P04ProtectStateType P04TxOff;
static E2E_P04CheckStateType   P04RxOff;
static const E2EXf_P04Type XfOff_Objects = { &P04Cfg, &P04TxOff, &P04RxOff };
static const E2EXf_TransformerConfigType XfOff = {
    .profile = E2EXF_PROFILE_04, .p04 = &XfOff_Objects,
    .smConfig = NULL_PTR, .smState = NULL_PTR, .smWindow = NULL_PTR,
    .inPlace = FALSE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = TRUE
};

static const E2EXf_TransformerConfigType* const List[] = { &Xf04, &Xf04Ip, &Xf05, &Xf02, &XfOff };
static const E2EXf_ConfigType ModuleCfg = { List, 5u };

static void setup(void)
{
    Det_Init(NULL_PTR);
    E2EXf_Init(&ModuleCfg);
}

static void fill(uint8* data, uint32 length, uint8 seed)
{
    uint32 i;
    for (i = 0u; i < length; i++) { data[i] = (uint8)(seed + i); }
}

static void test_out_of_place_with_upper_header(void)
{
    uint8  input[20];
    uint8  wire[64];
    uint8  output[64];
    uint32 wireLength = 0u;
    uint32 outLength = 0u;

    setup();
    fill(input, 20u, 0x10u);                        /* 8 byte upper header + 12 byte payload */
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &wireLength, input, 20u), E_OK);
    UT_REQUIRE_EQ(wireLength, 32);
    UT_CHECK_MEM(wire, input, 8);                   /* upper header stays in front */
    UT_CHECK_EQ(wire[8], 0x00);                     /* E2E header: length 32 */
    UT_CHECK_EQ(wire[9], 0x20);
    UT_CHECK_EQ(wire[10], 0x00);                    /* counter 0 */
    UT_CHECK_EQ(wire[11], 0x00);
    UT_CHECK_EQ(wire[12], 0x0A);                    /* data id */
    UT_CHECK_EQ(wire[15], 0x0D);
    UT_CHECK_MEM(&wire[20], &input[8], 12);         /* payload behind the 12 byte header */

    /* first reception: state machine leaves NODATA for INIT */
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &outLength, wire, wireLength), E_SAFETY_INIT_OK);
    UT_REQUIRE_EQ(outLength, 20);
    UT_CHECK_MEM(output, input, 20);

    /* second good reception: VALID */
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &wireLength, input, 20u), E_OK);
    UT_CHECK_EQ(wire[11], 0x01);
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &outLength, wire, wireLength), E_OK);

    /* the same message again: repeated counter */
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &outLength, wire, wireLength), E_SAFETY_VALID_REP);

    /* corrupted payload: CRC error, data is still handed on with a soft error */
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &wireLength, input, 20u), E_OK);
    wire[25] ^= 0x01u;
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &outLength, wire, wireLength) & 0x0Fu, 0x03);
    UT_CHECK_EQ(outLength, 20);

    /* no new data */
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &outLength, NULL_PTR, 0u) & 0x0Fu, 0x05);
    UT_CHECK_EQ(outLength, 0);

    /* persistent loss drives the state machine to INVALID */
    {
        uint8 i;
        uint8 last = 0u;
        for (i = 0u; i < 8u; i++) { last = E2EXf_Check(&Xf04, output, &outLength, NULL_PTR, 0u); }
        UT_CHECK_EQ(last, E_SAFETY_INVALID_NND);
    }
}

static void test_in_place_with_upper_header(void)
{
    uint8  buffer[64];
    uint8  original[20];
    uint32 length = 0u;

    setup();
    fill(original, 20u, 0x40u);
    memset(buffer, 0xEE, sizeof(buffer));
    memcpy(&buffer[12], original, 20u);             /* data behind the reserved E2E header space */
    UT_CHECK_EQ(E2EXf_Protect(&Xf04Ip, buffer, &length, NULL_PTR, 20u), E_OK);
    UT_REQUIRE_EQ(length, 32);
    UT_CHECK_MEM(buffer, original, 8);              /* upper header moved to the front */
    UT_CHECK_EQ(buffer[9], 0x20);
    UT_CHECK_MEM(&buffer[20], &original[8], 12);

    /* without state machine the high nibble is 6 */
    UT_CHECK_EQ(E2EXf_Check(&Xf04Ip, buffer, &length, NULL_PTR, 32u), E_SAFETY_NOSM_OK);
    UT_REQUIRE_EQ(length, 20);
    UT_CHECK_MEM(&buffer[12], original, 20);        /* result starts behind the header space again */
    UT_CHECK_EQ(E2EXf_Check(&Xf04Ip, NULL_PTR, &length, NULL_PTR, 0u), E_SAFETY_NOSM_NND);
}

static void test_in_place_inside_signal_group(void)
{
    uint8  buffer[8] = { 0xFFu, 0xFFu, 0xFFu, 1u, 2u, 3u, 4u, 5u };
    uint32 length = 0u;

    setup();
    UT_CHECK_EQ(E2EXf_Protect(&Xf05, buffer, &length, NULL_PTR, 8u), E_OK);
    UT_REQUIRE_EQ(length, 8);                       /* nothing inserted */
    UT_CHECK_EQ(buffer[2], 0x00);                   /* counter */
    UT_CHECK_EQ(buffer[3], 1);
    UT_CHECK_EQ(E2EXf_Check(&Xf05, buffer, &length, NULL_PTR, 8u), E_SAFETY_INIT_OK);
    UT_CHECK_EQ(length, 8);
    UT_CHECK_EQ(buffer[7], 5);

    UT_CHECK_EQ(E2EXf_Protect(&Xf05, buffer, &length, NULL_PTR, 8u), E_OK);
    UT_CHECK_EQ(buffer[2], 0x01);
    UT_CHECK_EQ(E2EXf_Check(&Xf05, buffer, &length, NULL_PTR, 8u), E_OK);

    /* two messages lost with MaxDeltaCounter 1: wrong sequence */
    UT_CHECK_EQ(E2EXf_Protect(&Xf05, buffer, &length, NULL_PTR, 8u), E_OK);
    UT_CHECK_EQ(E2EXf_Protect(&Xf05, buffer, &length, NULL_PTR, 8u), E_OK);
    UT_CHECK_EQ(E2EXf_Check(&Xf05, buffer, &length, NULL_PTR, 8u) & 0x0Fu, 0x02);

    /* wrong length is a profile error, not a hard error */
    UT_CHECK_EQ(E2EXf_Check(&Xf05, buffer, &length, NULL_PTR, 7u) & 0x0Fu, 0x03);
}

static void test_legacy_profile_length_check(void)
{
    uint8  buffer[8] = { 0u, 0u, 1u, 2u, 3u, 4u, 5u, 6u };
    uint32 length = 0u;

    setup();
    UT_CHECK_EQ(E2EXf_Protect(&Xf02, buffer, &length, NULL_PTR, 8u), E_OK);
    UT_CHECK_EQ(buffer[1] & 0x0F, 0x01);            /* profile 2 counter starts with 1 */
    UT_CHECK_EQ(E2EXf_Check(&Xf02, buffer, &length, NULL_PTR, 8u) & 0xF0u, 0x60);
    UT_CHECK_EQ(E2EXf_Protect(&Xf02, buffer, &length, NULL_PTR, 7u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Check(&Xf02, buffer, &length, NULL_PTR, 9u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Check(&Xf02, NULL_PTR, &length, NULL_PTR, 0u) & 0x0Fu, 0x05);
}

static void test_disabled_check_and_errors(void)
{
    uint8  input[20];
    uint8  wire[64];
    uint8  output[64];
    uint32 length = 0u;

    setup();
    fill(input, 20u, 0x70u);
    UT_CHECK_EQ(E2EXf_Protect(&XfOff, wire, &length, input, 20u), E_OK);
    UT_CHECK_EQ(length, 32);
    UT_CHECK_EQ(E2EXf_Check(&XfOff, output, &length, wire, 32u), E_OK);
    UT_CHECK_EQ(length, 20);
    UT_CHECK_MEM(output, input, 20);

    UT_CHECK_EQ(E2EXf_Protect(&Xf04, NULL_PTR, &length, input, 20u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, NULL_PTR, input, 20u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &length, NULL_PTR, 20u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &length, input, 4u), E_SAFETY_HARD_RUNTIMEERROR);      /* shorter than the upper header */
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &length, wire, 10u), E_SAFETY_HARD_RUNTIMEERROR);      /* shorter than both headers */
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &length, NULL_PTR, 5u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Check(&Xf04, NULL_PTR, &length, wire, 32u), E_SAFETY_HARD_RUNTIMEERROR);

    E2EXf_DeInit();
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &length, input, 20u), E_SAFETY_HARD_RUNTIMEERROR);
    UT_CHECK_EQ(E2EXf_Check(&Xf04, output, &length, wire, 32u), E_SAFETY_HARD_RUNTIMEERROR);
    E2EXf_Init(NULL_PTR);
    UT_CHECK_EQ(E2EXf_Protect(&Xf04, wire, &length, input, 20u), E_SAFETY_HARD_RUNTIMEERROR);
}

int main(void)
{
    UT_RUN(test_out_of_place_with_upper_header);
    UT_RUN(test_in_place_with_upper_header);
    UT_RUN(test_in_place_inside_signal_group);
    UT_RUN(test_legacy_profile_length_check);
    UT_RUN(test_disabled_check_and_errors);
    return UT_RESULT();
}
