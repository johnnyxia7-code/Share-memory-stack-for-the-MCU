/**
 * @file    test_crc.c
 * @brief   Unit tests of the CRC library against the result tables, check
 *          values and magic checks of SWS_CRCLibrary.
 */
#include "Crc.h"
#include "utest.h"

/* The seven data patterns of the SWS result tables (7.2 ff.). */
static const uint8 vec0[] = { 0x00u, 0x00u, 0x00u, 0x00u };
static const uint8 vec1[] = { 0xF2u, 0x01u, 0x83u };
static const uint8 vec2[] = { 0x0Fu, 0xAAu, 0x00u, 0x55u };
static const uint8 vec3[] = { 0x00u, 0xFFu, 0x55u, 0x11u };
static const uint8 vec4[] = { 0x33u, 0x22u, 0x55u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu, 0xFFu };
static const uint8 vec5[] = { 0x92u, 0x6Bu, 0x55u };
static const uint8 vec6[] = { 0xFFu, 0xFFu, 0xFFu, 0xFFu };

#define NUM_VECTORS 7u

static const uint8* const vectors[NUM_VECTORS] = { vec0, vec1, vec2, vec3, vec4, vec5, vec6 };
static const uint32 vector_len[NUM_VECTORS]    = { 4u, 3u, 4u, 4u, 9u, 3u, 4u };

/* "123456789": input of the "Check" value of each polynomial. */
static const uint8 check_input[9] = { 0x31u, 0x32u, 0x33u, 0x34u, 0x35u, 0x36u, 0x37u, 0x38u, 0x39u };

/* Long buffer for the chained-call tests. */
static uint8 pattern[300];

static void fill_pattern(void)
{
    uint32 i;

    for (i = 0u; i < sizeof(pattern); i++) {
        pattern[i] = (uint8)((i * 37u) + (i >> 3) + 0x5Au);
    }
}

/* ------------------------------------------------------------------------- */
static void test_crc8_results(void)
{
    static const uint8 expected[NUM_VECTORS] = { 0x59u, 0x37u, 0x79u, 0xB8u, 0xCBu, 0x8Cu, 0x74u };
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC8(vectors[i], vector_len[i], 0xFFu, TRUE), expected[i]);
        /* the start value is a don't care on the first call */
        UT_CHECK_EQ(Crc_CalculateCRC8(vectors[i], vector_len[i], 0x12u, TRUE), expected[i]);
    }
    UT_CHECK_EQ(Crc_CalculateCRC8(check_input, 9u, 0xFFu, TRUE), 0x4Bu);
}

static void test_crc8_magic_check(void)
{
    uint8 buffer[10];
    uint8 crc;

    memcpy(buffer, check_input, 9u);
    buffer[9] = Crc_CalculateCRC8(check_input, 9u, 0xFFu, TRUE);
    crc = Crc_CalculateCRC8(buffer, 10u, 0xFFu, TRUE);
    /* magic check = CRC result XORed with the XOR value */
    UT_CHECK_EQ((uint8)(crc ^ 0xFFu), 0xC4u);
}

static void test_crc8h2f_results(void)
{
    static const uint8 expected[NUM_VECTORS] = { 0x12u, 0xC2u, 0xC6u, 0x77u, 0x11u, 0x33u, 0x6Cu };
    uint8  buffer[10];
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC8H2F(vectors[i], vector_len[i], 0xFFu, TRUE), expected[i]);
    }
    UT_CHECK_EQ(Crc_CalculateCRC8H2F(check_input, 9u, 0xFFu, TRUE), 0xDFu);

    memcpy(buffer, check_input, 9u);
    buffer[9] = 0xDFu;
    UT_CHECK_EQ((uint8)(Crc_CalculateCRC8H2F(buffer, 10u, 0xFFu, TRUE) ^ 0xFFu), 0x42u);
}

static void test_crc16_results(void)
{
    static const uint16 expected[NUM_VECTORS] = {
        0x84C0u, 0xD374u, 0x2023u, 0xB8F9u, 0xF53Fu, 0x0745u, 0x1D0Fu
    };
    uint8  buffer[11];
    uint16 crc;
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC16(vectors[i], vector_len[i], 0xFFFFu, TRUE), expected[i]);
    }
    crc = Crc_CalculateCRC16(check_input, 9u, 0xFFFFu, TRUE);
    UT_CHECK_EQ(crc, 0x29B1u);

    /* magic check: data + CRC (big endian) gives 0x0000 */
    memcpy(buffer, check_input, 9u);
    buffer[9]  = (uint8)(crc >> 8);
    buffer[10] = (uint8)crc;
    UT_CHECK_EQ(Crc_CalculateCRC16(buffer, 11u, 0xFFFFu, TRUE), 0x0000u);
}

static void test_crc16arc_results(void)
{
    static const uint16 expected[NUM_VECTORS] = {
        0x0000u, 0xC2E1u, 0x0BE3u, 0x6CCFu, 0xAE98u, 0xE24Eu, 0x9401u
    };
    uint8  buffer[11];
    uint16 crc;
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC16ARC(vectors[i], vector_len[i], 0x0000u, TRUE), expected[i]);
    }
    crc = Crc_CalculateCRC16ARC(check_input, 9u, 0x0000u, TRUE);
    UT_CHECK_EQ(crc, 0xBB3Du);

    /* magic check: data + CRC (little endian, reflected algorithm) gives 0x0000 */
    memcpy(buffer, check_input, 9u);
    buffer[9]  = (uint8)crc;
    buffer[10] = (uint8)(crc >> 8);
    UT_CHECK_EQ(Crc_CalculateCRC16ARC(buffer, 11u, 0x0000u, TRUE), 0x0000u);
}

static void test_crc32_results(void)
{
    static const uint32 expected[NUM_VECTORS] = {
        0x2144DF1Cu, 0x24AB9D77u, 0xB6C9B287u, 0x32A06212u, 0xB0AE863Du, 0x9CDEA29Bu, 0xFFFFFFFFu
    };
    uint8  buffer[13];
    uint32 crc;
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC32(vectors[i], vector_len[i], 0xFFFFFFFFu, TRUE), expected[i]);
    }
    crc = Crc_CalculateCRC32(check_input, 9u, 0xFFFFFFFFu, TRUE);
    UT_CHECK_EQ(crc, 0xCBF43926u);

    /* magic check: CRC appended low byte first */
    memcpy(buffer, check_input, 9u);
    for (i = 0u; i < 4u; i++) {
        buffer[9u + i] = (uint8)(crc >> (8u * i));
    }
    UT_CHECK_EQ(Crc_CalculateCRC32(buffer, 13u, 0xFFFFFFFFu, TRUE) ^ 0xFFFFFFFFu, 0xDEBB20E3u);
}

static void test_crc32_spec_chained_example(void)
{
    /* SWS_CRCLibrary example 8.3 */
    static const uint8 data[8] = { 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u };
    uint32 intermediate;

    UT_CHECK_EQ(Crc_CalculateCRC32(data, 8u, 0xFFFFFFFFu, TRUE), 0x3FCA88C5u);
    intermediate = Crc_CalculateCRC32(&data[0], 4u, 0xFFFFFFFFu, TRUE);
    UT_CHECK_EQ(intermediate, 0xB63CFBCDu);
    UT_CHECK_EQ(Crc_CalculateCRC32(&data[4], 4u, intermediate, FALSE), 0x3FCA88C5u);
}

static void test_crc32p4_results(void)
{
    static const uint32 expected[NUM_VECTORS] = {
        0x6FB32240u, 0x4F721A25u, 0x20662DF8u, 0x9BD7996Eu, 0xA65A343Du, 0xEE688A78u, 0xFFFFFFFFu
    };
    uint8  buffer[13];
    uint32 crc;
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK_EQ(Crc_CalculateCRC32P4(vectors[i], vector_len[i], 0xFFFFFFFFu, TRUE), expected[i]);
    }
    crc = Crc_CalculateCRC32P4(check_input, 9u, 0xFFFFFFFFu, TRUE);
    UT_CHECK_EQ(crc, 0x1697D06Au);

    memcpy(buffer, check_input, 9u);
    for (i = 0u; i < 4u; i++) {
        buffer[9u + i] = (uint8)(crc >> (8u * i));
    }
    UT_CHECK_EQ(Crc_CalculateCRC32P4(buffer, 13u, 0xFFFFFFFFu, TRUE) ^ 0xFFFFFFFFu, 0x904CDDBFu);
}

static void test_crc64_results(void)
{
    static const uint64 expected[NUM_VECTORS] = {
        0xF4A586351E1B9F4BuLL, 0x319C27668164F1C6uLL, 0x54C5D0F7667C1575uLL, 0xA63822BE7E0704E6uLL,
        0x701ECEB219A8E5D5uLL, 0x5FAA96A9B59F3E4EuLL, 0xFFFFFFFF00000000uLL
    };
    uint8  buffer[17];
    uint64 crc;
    uint32 i;

    for (i = 0u; i < NUM_VECTORS; i++) {
        UT_CHECK(Crc_CalculateCRC64(vectors[i], vector_len[i], 0xFFFFFFFFFFFFFFFFuLL, TRUE) == expected[i]);
    }
    crc = Crc_CalculateCRC64(check_input, 9u, 0xFFFFFFFFFFFFFFFFuLL, TRUE);
    UT_CHECK(crc == 0x995DC9BBDF1939FAuLL);

    memcpy(buffer, check_input, 9u);
    for (i = 0u; i < 8u; i++) {
        buffer[9u + i] = (uint8)(crc >> (8u * i));
    }
    UT_CHECK((Crc_CalculateCRC64(buffer, 17u, 0xFFFFFFFFFFFFFFFFuLL, TRUE) ^ 0xFFFFFFFFFFFFFFFFuLL)
             == 0x49958C9ABD7D353FuLL);
}

/* A chain of calls over consecutive blocks equals one call over all data, for
 * every split position and also for a three-way split.                        */
static void test_chained_calls_equal_single_call(void)
{
    const uint32 total = (uint32)sizeof(pattern);
    const uint8  one8      = Crc_CalculateCRC8(pattern, total, 0xFFu, TRUE);
    const uint8  one8h2f   = Crc_CalculateCRC8H2F(pattern, total, 0xFFu, TRUE);
    const uint16 one16     = Crc_CalculateCRC16(pattern, total, 0xFFFFu, TRUE);
    const uint16 one16arc  = Crc_CalculateCRC16ARC(pattern, total, 0u, TRUE);
    const uint32 one32     = Crc_CalculateCRC32(pattern, total, 0xFFFFFFFFu, TRUE);
    const uint32 one32p4   = Crc_CalculateCRC32P4(pattern, total, 0xFFFFFFFFu, TRUE);
    const uint64 one64     = Crc_CalculateCRC64(pattern, total, 0xFFFFFFFFFFFFFFFFuLL, TRUE);
    uint32 split;
    int    mismatches = 0;

    for (split = 0u; split <= total; split++) {
        uint8  c8    = Crc_CalculateCRC8(pattern, split, 0xFFu, TRUE);
        uint8  c8h   = Crc_CalculateCRC8H2F(pattern, split, 0xFFu, TRUE);
        uint16 c16   = Crc_CalculateCRC16(pattern, split, 0xFFFFu, TRUE);
        uint16 c16a  = Crc_CalculateCRC16ARC(pattern, split, 0u, TRUE);
        uint32 c32   = Crc_CalculateCRC32(pattern, split, 0xFFFFFFFFu, TRUE);
        uint32 c32p4 = Crc_CalculateCRC32P4(pattern, split, 0xFFFFFFFFu, TRUE);
        uint64 c64   = Crc_CalculateCRC64(pattern, split, 0xFFFFFFFFFFFFFFFFuLL, TRUE);

        c8    = Crc_CalculateCRC8(&pattern[split], total - split, c8, FALSE);
        c8h   = Crc_CalculateCRC8H2F(&pattern[split], total - split, c8h, FALSE);
        c16   = Crc_CalculateCRC16(&pattern[split], total - split, c16, FALSE);
        c16a  = Crc_CalculateCRC16ARC(&pattern[split], total - split, c16a, FALSE);
        c32   = Crc_CalculateCRC32(&pattern[split], total - split, c32, FALSE);
        c32p4 = Crc_CalculateCRC32P4(&pattern[split], total - split, c32p4, FALSE);
        c64   = Crc_CalculateCRC64(&pattern[split], total - split, c64, FALSE);

        if ((c8 != one8) || (c8h != one8h2f) || (c16 != one16) || (c16a != one16arc) ||
            (c32 != one32) || (c32p4 != one32p4) || (c64 != one64)) {
            mismatches++;
        }
    }
    UT_CHECK_EQ(mismatches, 0);

    {
        uint32 c32 = Crc_CalculateCRC32P4(&pattern[0], 7u, 0u, TRUE);
        uint64 c64 = Crc_CalculateCRC64(&pattern[0], 7u, 0u, TRUE);
        uint8  c8  = Crc_CalculateCRC8(&pattern[0], 7u, 0u, TRUE);

        c32 = Crc_CalculateCRC32P4(&pattern[7], 100u, c32, FALSE);
        c32 = Crc_CalculateCRC32P4(&pattern[107], total - 107u, c32, FALSE);
        c64 = Crc_CalculateCRC64(&pattern[7], 100u, c64, FALSE);
        c64 = Crc_CalculateCRC64(&pattern[107], total - 107u, c64, FALSE);
        c8  = Crc_CalculateCRC8(&pattern[7], 100u, c8, FALSE);
        c8  = Crc_CalculateCRC8(&pattern[107], total - 107u, c8, FALSE);
        UT_CHECK_EQ(c32, one32p4);
        UT_CHECK(c64 == one64);
        UT_CHECK_EQ(c8, one8);
    }
}

/* Legacy (AUTOSAR R3.2) CRC8 behaviour, start value 0x00 and XOR value 0x00,
 * obtained as described in the SWS: start with 0xFF / FALSE, undo the last XOR. */
static void test_crc8_legacy_compensation(void)
{
    static const uint8 data[4] = { 0x00u, 0x00u, 0x00u, 0x00u };
    uint8 crc;

    crc = Crc_CalculateCRC8(&data[0], 2u, 0xFFu, FALSE);
    crc = Crc_CalculateCRC8(&data[2], 1u, crc, FALSE);
    crc = Crc_CalculateCRC8(&data[3], 1u, crc, FALSE);
    UT_CHECK_EQ((uint8)(crc ^ 0xFFu), 0x00u);   /* CRC of zeros with init 0 is 0 */
}

static void test_zero_length_and_null(void)
{
    /* No data: the result is initial value XOR "XOR value". */
    UT_CHECK_EQ(Crc_CalculateCRC8(vec1, 0u, 0xFFu, TRUE), 0x00u);
    UT_CHECK_EQ(Crc_CalculateCRC8H2F(vec1, 0u, 0xFFu, TRUE), 0x00u);
    UT_CHECK_EQ(Crc_CalculateCRC16(vec1, 0u, 0u, TRUE), 0xFFFFu);
    UT_CHECK_EQ(Crc_CalculateCRC16ARC(vec1, 0u, 0u, TRUE), 0x0000u);
    UT_CHECK_EQ(Crc_CalculateCRC32(vec1, 0u, 0u, TRUE), 0x00000000u);
    UT_CHECK_EQ(Crc_CalculateCRC32P4(vec1, 0u, 0u, TRUE), 0x00000000u);
    UT_CHECK(Crc_CalculateCRC64(vec1, 0u, 0u, TRUE) == 0u);

    /* A zero-length continuation returns the previous result unchanged. */
    UT_CHECK_EQ(Crc_CalculateCRC8(vec1, 0u, 0x37u, FALSE), 0x37u);
    UT_CHECK_EQ(Crc_CalculateCRC16(vec1, 0u, 0xD374u, FALSE), 0xD374u);
    UT_CHECK_EQ(Crc_CalculateCRC32(vec1, 0u, 0x24AB9D77u, FALSE), 0x24AB9D77u);
    UT_CHECK(Crc_CalculateCRC64(vec1, 0u, 0x319C27668164F1C6uLL, FALSE) == 0x319C27668164F1C6uLL);

    /* A null data pointer is treated like an empty block. */
    UT_CHECK_EQ(Crc_CalculateCRC8(NULL_PTR, 5u, 0xFFu, TRUE), 0x00u);
    UT_CHECK_EQ(Crc_CalculateCRC32P4(NULL_PTR, 5u, 0u, TRUE), 0x00000000u);
}

static void test_version_info(void)
{
    Std_VersionInfoType info;

    memset(&info, 0, sizeof(info));
    Crc_GetVersionInfo(&info);
    UT_CHECK_EQ(info.moduleID, 201);
    UT_CHECK_EQ(info.vendorID, CRC_VENDOR_ID);
    UT_CHECK_EQ(info.sw_major_version, CRC_SW_MAJOR_VERSION);
    Crc_GetVersionInfo(NULL_PTR);   /* must not crash */
}

int main(void)
{
    fill_pattern();
    UT_RUN(test_crc8_results);
    UT_RUN(test_crc8_magic_check);
    UT_RUN(test_crc8h2f_results);
    UT_RUN(test_crc16_results);
    UT_RUN(test_crc16arc_results);
    UT_RUN(test_crc32_results);
    UT_RUN(test_crc32_spec_chained_example);
    UT_RUN(test_crc32p4_results);
    UT_RUN(test_crc64_results);
    UT_RUN(test_chained_calls_equal_single_call);
    UT_RUN(test_crc8_legacy_compensation);
    UT_RUN(test_zero_length_and_null);
    UT_RUN(test_version_info);
    return UT_RESULT();
}
