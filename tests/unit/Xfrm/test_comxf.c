/* Unit test of the COM based transformer. */
#include "ComXf.h"
#include "Det.h"
#include "utest.h"

typedef struct {
    uint16  speed;      /* 16 bit little endian in bytes 3..4                  */
    sint16  torque;     /* 12 bit big endian: byte 5 and bits 7..4 of byte 6   */
    boolean valid;      /* byte 6 bit 0                                        */
    uint8   mode;       /* 3 bit in byte 6 bits 3..1                           */
    uint8   raw[2];     /* bytes 7..8                                          */
    float32 ratio;      /* bytes 9..12, big endian                             */
} Wheel;

/* bytes 0..2 are reserved for the E2E header of a following transformer */
static const ComXf_SignalMappingType Map[] = {
    COMXF_MAPPING(Wheel, speed,  COMXF_UINT16,  24u, 16u, COMXF_LITTLE_ENDIAN),
    COMXF_MAPPING(Wheel, torque, COMXF_SINT16,  47u, 12u, COMXF_BIG_ENDIAN),
    COMXF_MAPPING(Wheel, valid,  COMXF_BOOLEAN, 48u, 1u,  COMXF_LITTLE_ENDIAN),
    COMXF_MAPPING(Wheel, mode,   COMXF_UINT8,   49u, 3u,  COMXF_LITTLE_ENDIAN),
    COMXF_MAPPING(Wheel, raw,    COMXF_UINT8_N, 56u, 16u, COMXF_OPAQUE),
    COMXF_MAPPING(Wheel, ratio,  COMXF_FLOAT32, 79u, 32u, COMXF_BIG_ENDIAN)
};
static const ComXf_TransformerConfigType Cfg = { Map, 6u, 14u, 0xFFu };
static const ComXf_SignalMappingType BadMap[] = { { 0u, COMXF_UINT16, 104u, 16u, COMXF_LITTLE_ENDIAN } };
static const ComXf_TransformerConfigType BadCfg = { BadMap, 1u, 14u, 0x00u };

static void test_roundtrip_and_layout(void)
{
    static const uint8 expected[14] = {
        0xFF, 0xFF, 0xFF,               /* gap (E2E header area) holds the unused-area default */
        0x34, 0x12,
        0xFF, 0x9B,                     /* -7 = 0xFF9 big endian; mode 5 << 1; valid */
        0xDE, 0xAD,
        0x3F, 0xC0, 0x00, 0x00,         /* 1.5f big endian */
        0xFF
    };
    const Wheel in = { 0x1234u, -7, TRUE, 5u, { 0xDEu, 0xADu }, 1.5f };
    Wheel  out;
    uint8  buffer[16];
    uint32 length = 0u;

    Det_Init(NULL_PTR);
    ComXf_Init(NULL_PTR);
    memset(buffer, 0, sizeof(buffer));
    UT_CHECK_EQ(ComXf_Serialize(&Cfg, buffer, &length, &in), E_OK);
    UT_REQUIRE_EQ(length, 14);
    UT_CHECK_MEM(buffer, expected, 14);

    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(ComXf_Deserialize(&Cfg, buffer, 14u, &out), E_OK);
    UT_CHECK_EQ(out.speed, 0x1234);
    UT_CHECK_EQ(out.torque, -7);
    UT_CHECK_EQ(out.valid, TRUE);
    UT_CHECK_EQ(out.mode, 5);
    UT_CHECK_EQ(out.raw[1], 0xAD);
    UT_CHECK(out.ratio == 1.5f);
    UT_CHECK_EQ(ComXf_Deserialize(&Cfg, buffer, 16u, &out), E_OK);      /* longer representation accepted */
}

/* Non-overlapping layout to verify sign extension and single bits exactly. */
static const ComXf_SignalMappingType Map2[] = {
    COMXF_MAPPING(Wheel, torque, COMXF_SINT16,  7u,  12u, COMXF_BIG_ENDIAN),      /* byte 0, bits 7..4 of byte 1 */
    COMXF_MAPPING(Wheel, valid,  COMXF_BOOLEAN, 8u,  1u,  COMXF_LITTLE_ENDIAN),   /* byte 1 bit 0 */
    COMXF_MAPPING(Wheel, mode,   COMXF_UINT8,   9u,  3u,  COMXF_LITTLE_ENDIAN),   /* byte 1 bits 3..1 */
    COMXF_MAPPING(Wheel, speed,  COMXF_UINT16,  20u, 10u, COMXF_LITTLE_ENDIAN)    /* bits 20..29 */
};
static const ComXf_TransformerConfigType Cfg2 = { Map2, 4u, 4u, 0x00u };

static void test_bit_fields_and_sign_extension(void)
{
    const Wheel in = { 0x2A5u, -7, TRUE, 6u, { 0u, 0u }, 0.0f };
    Wheel  out;
    uint8  buffer[4];
    uint32 length = 0u;

    Det_Init(NULL_PTR);
    ComXf_Init(NULL_PTR);
    UT_CHECK_EQ(ComXf_Serialize(&Cfg2, buffer, &length, &in), E_OK);
    UT_CHECK_EQ(length, 4);
    UT_CHECK_EQ(buffer[0], 0xFF);                   /* 0xFF9 -> 0xFF | 0x9. */
    UT_CHECK_EQ(buffer[1], 0x9D);                   /* 0x90 | mode 6 << 1 | valid */
    UT_CHECK_EQ(buffer[2], 0x50);                   /* 0x2A5 << 4 = 0x2A50 -> low byte 0x50 */
    UT_CHECK_EQ(buffer[3], 0x2A);
    memset(&out, 0, sizeof(out));
    UT_CHECK_EQ(ComXf_Deserialize(&Cfg2, buffer, 4u, &out), E_OK);
    UT_CHECK_EQ(out.torque, -7);
    UT_CHECK_EQ(out.valid, TRUE);
    UT_CHECK_EQ(out.mode, 6);
    UT_CHECK_EQ(out.speed, 0x2A5);
}

static void test_errors(void)
{
    const Wheel in = { 0u, 0, FALSE, 0u, { 0u, 0u }, 0.0f };
    Wheel  out;
    uint8  buffer[16];
    uint32 length = 0u;

    Det_Init(NULL_PTR);
    ComXf_Init(NULL_PTR);
    UT_CHECK_EQ(ComXf_Deserialize(&Cfg, NULL_PTR, 0u, &out), E_NO_DATA);
    UT_CHECK_EQ(ComXf_Deserialize(&Cfg, buffer, 13u, &out), E_SER_GENERIC_ERROR);   /* too short */
    UT_CHECK_EQ(ComXf_Serialize(&BadCfg, buffer, &length, &in), E_SER_GENERIC_ERROR);
    UT_CHECK_EQ(ComXf_Serialize(&Cfg, buffer, NULL_PTR, &in), E_SER_GENERIC_ERROR);
    ComXf_DeInit();
    UT_CHECK_EQ(ComXf_Serialize(&Cfg, buffer, &length, &in), E_SER_GENERIC_ERROR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
}

int main(void)
{
    UT_RUN(test_roundtrip_and_layout);
    UT_RUN(test_bit_fields_and_sign_extension);
    UT_RUN(test_errors);
    return UT_RESULT();
}
