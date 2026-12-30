/**
 * @file    test_limits.c
 * @brief   The stack at the upper limits of its configuration.
 *
 * 16 partitions, 64 channels, 8 readers on a state channel, payloads of
 * 4000 bytes, a queue of 1024 slots, 16 read attempts, an authenticated
 * channel with the largest message. The other suites use the small example
 * configuration; the limits themselves (limit + 1 is refused) are part of
 * TC-05.
 */
#include <string.h>

#include "ShM.h"
#include "ShM_Prv.h"
#include "ShM_Port_Posix.h"
#include "test_util.h"

#define NUM_PARTITIONS  SHM_MAX_PARTITIONS
#define NUM_CHANNELS    SHM_MAX_CHANNELS
#define CH_BIG_STATE    ((ShM_ChannelIdType)0U)
#define CH_BIG_QUEUE    ((ShM_ChannelIdType)1U)
#define FIRST_SMALL     (2U)
#define BIG_LEN         SHM_MAX_PAYLOAD_LEN
#define BIG_DEPTH       SHM_MAX_QUEUE_DEPTH
#define SMALL_LEN       (1U)
#define QUEUE_WRITER    ((ShM_PartitionIdType)(NUM_PARTITIONS - 1U))
#define QUEUE_READER    ((ShM_PartitionIdType)0U)

static volatile uint32_t g_bigStateArea[SHM_STATE_AREA_WORDS(BIG_LEN)];
static volatile uint32_t g_bigQueueArea[SHM_QUEUE_WAREA_WORDS(BIG_LEN, BIG_DEPTH)];
static volatile uint32_t g_bigQueueReaderArea[SHM_QUEUE_RAREA_WORDS];
static volatile uint32_t g_smallArea[NUM_CHANNELS][SHM_STATE_AREA_WORDS(SMALL_LEN)];

static ShM_WriterCtxType g_writerCtx[NUM_CHANNELS];
static ShM_ReaderCtxType g_readerCtx[NUM_CHANNELS];
static ShM_ReaderCtxType g_bigStateReaderCtx[SHM_MAX_READERS];
static ShM_ReaderCfgType g_readers[NUM_CHANNELS];
static ShM_ReaderCfgType g_bigStateReaders[SHM_MAX_READERS];
static ShM_PartitionStateType g_states[NUM_PARTITIONS];

/* The tables are filled before ShM_Init; the stack sees them as constant. */
static ShM_ChannelCfgType g_channels[NUM_CHANNELS];
static ShM_PartitionCfgType g_partitions[NUM_PARTITIONS];

const ShM_ConfigType ShM_Config = { g_channels, NUM_CHANNELS, g_partitions, NUM_PARTITIONS };

static uint8_t g_data[BIG_LEN + 1U];
static uint8_t g_expected[BIG_LEN];
static uint8_t g_buffer[BIG_LEN];

static void fill(uint8_t *data, uint32_t length, uint32_t seed)
{
    uint32_t i;

    for (i = 0U; i < length; i++)
    {
        data[i] = (uint8_t)(seed + (i * 13U) + (i >> 8U));
    }
}

/* lengths of the queue messages: both limits and values in between */
static uint32_t queue_length(uint32_t message)
{
    uint32_t length = 1U + ((message * 37U) % BIG_LEN);

    if ((message % 5U) == 0U)
    {
        length = BIG_LEN;
    }
    else if ((message % 7U) == 0U)
    {
        length = 1U;
    }
    else
    {
        /* as computed */
    }

    return length;
}

static void build_configuration(void)
{
    uint32_t i;

    for (i = 0U; i < NUM_PARTITIONS; i++)
    {
        g_states[i].state.v = SHM_STATE_UNINIT;
        g_states[i].state.n = ~SHM_STATE_UNINIT;
        g_states[i].cfgSignature.v = 0U;
        g_states[i].cfgSignature.n = ~0U;
        g_partitions[i].state = &g_states[i];
        g_partitions[i].memProtReaction = SHM_REACTION_FAIL_SILENT;
    }

    /* state channel: largest payload, most readers, most read attempts */
    for (i = 0U; i < SHM_MAX_READERS; i++)
    {
        g_bigStateReaders[i].partition = (ShM_PartitionIdType)(i + 1U);
        g_bigStateReaders[i].ctx = &g_bigStateReaderCtx[i];
    }
    g_channels[CH_BIG_STATE] = (ShM_ChannelCfgType)
    {
        .dataId = 0xFFFFFFFFUL, .kind = SHM_KIND_STATE, .sec = SHM_SEC_CRC, .maxLen = BIG_LEN,
        .depth = SHM_STATE_SLOTS, .maxReadRetries = SHM_MAX_READ_RETRIES, .writer = 0U,
        .writerCtx = &g_writerCtx[CH_BIG_STATE], .readers = g_bigStateReaders,
        .numReaders = SHM_MAX_READERS,
        .writerArea = { g_bigStateArea, SHM_STATE_AREA_WORDS(BIG_LEN) }
    };

    /* queue: largest payload, most slots, authenticated */
    g_readers[CH_BIG_QUEUE].partition = QUEUE_READER;
    g_readers[CH_BIG_QUEUE].ctx = &g_readerCtx[CH_BIG_QUEUE];
    g_channels[CH_BIG_QUEUE] = (ShM_ChannelCfgType)
    {
        .dataId = 0x80000000UL, .kind = SHM_KIND_QUEUE, .sec = SHM_SEC_MAC, .maxLen = BIG_LEN,
        .depth = BIG_DEPTH, .keyId = 0U, .writer = QUEUE_WRITER,
        .writerCtx = &g_writerCtx[CH_BIG_QUEUE], .readers = &g_readers[CH_BIG_QUEUE],
        .numReaders = 1U,
        .writerArea = { g_bigQueueArea, SHM_QUEUE_WAREA_WORDS(BIG_LEN, BIG_DEPTH) },
        .readerArea = { g_bigQueueReaderArea, SHM_QUEUE_RAREA_WORDS }
    };

    /* the remaining channels: smallest payload, every partition writes and reads */
    for (i = FIRST_SMALL; i < NUM_CHANNELS; i++)
    {
        g_readers[i].partition = (ShM_PartitionIdType)((i + 1U) % NUM_PARTITIONS);
        g_readers[i].ctx = &g_readerCtx[i];
        g_channels[i] = (ShM_ChannelCfgType)
        {
            .dataId = i, .kind = SHM_KIND_STATE, .sec = SHM_SEC_CRC, .maxLen = SMALL_LEN,
            .depth = SHM_STATE_SLOTS, .maxReadRetries = 1U,
            .writer = (ShM_PartitionIdType)(i % NUM_PARTITIONS), .writerCtx = &g_writerCtx[i],
            .readers = &g_readers[i], .numReaders = 1U,
            .writerArea = { g_smallArea[i], SHM_STATE_AREA_WORDS(SMALL_LEN) }
        };
    }
}

static void as(ShM_PartitionIdType partition)
{
    ShM_PortPosix_SetCaller(partition);
}

static void test_configuration_limits(void)
{
    static const uint8_t key[16] =
    {
        0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF
    };
    uint32_t length;
    uint32_t i;

    build_configuration();
    ShM_PortPosix_Reset();
    ShM_PortPosix_SetKey(0U, key, QUEUE_WRITER);
    ShM_PortPosix_SetTrusted(true);
    CHECK_EQ(ShM_Init(), SHM_E_OK);
    ShM_PortPosix_SetTrusted(false);

    for (i = 0U; i < NUM_PARTITIONS; i++)
    {
        as((ShM_PartitionIdType)i);
        CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    }

    /* --- state channel: 4000 bytes to 8 readers --------------------------- */
    fill(g_data, sizeof(g_data), 1U);
    as(0U);
    CHECK_EQ(ShM_Write(CH_BIG_STATE, g_data, BIG_LEN + 1U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(CH_BIG_STATE, g_data, BIG_LEN), SHM_E_OK);
    for (i = 1U; i <= SHM_MAX_READERS; i++)
    {
        as((ShM_PartitionIdType)i);
        (void)memset(g_buffer, 0, sizeof(g_buffer));
        length = 0U;
        CHECK_EQ(ShM_Read(CH_BIG_STATE, g_buffer, BIG_LEN, &length), SHM_E_OK);
        CHECK_EQ(length, BIG_LEN);
        CHECK(memcmp(g_buffer, g_data, BIG_LEN) == 0);
        CHECK_EQ(ShM_Read(CH_BIG_STATE, g_buffer, BIG_LEN, &length), SHM_E_NO_NEW_DATA);
    }
    /* the partition behind the last reader has no access */
    as((ShM_PartitionIdType)(SHM_MAX_READERS + 1U));
    CHECK_EQ(ShM_Read(CH_BIG_STATE, g_buffer, BIG_LEN, &length), SHM_E_ACCESS);
    /* a buffer one byte too small for the message */
    as(0U);
    CHECK_EQ(ShM_Write(CH_BIG_STATE, g_data, BIG_LEN), SHM_E_OK);
    as(1U);
    CHECK_EQ(ShM_Read(CH_BIG_STATE, g_buffer, BIG_LEN - 1U, &length), SHM_E_PARAM);
    /* smallest message in the largest slot */
    as(0U);
    CHECK_EQ(ShM_Write(CH_BIG_STATE, g_data, 1U), SHM_E_OK);
    as(1U);
    CHECK_EQ(ShM_Read(CH_BIG_STATE, g_buffer, BIG_LEN, &length), SHM_E_OK);
    CHECK_EQ(length, 1U);
    CHECK_EQ(g_buffer[0], g_data[0]);

    /* --- queue: 1024 authenticated messages of up to 4000 bytes ------------ */
    as(QUEUE_WRITER);
    for (i = 0U; i < BIG_DEPTH; i++)
    {
        fill(g_data, queue_length(i), i);
        CHECK_EQ(ShM_Write(CH_BIG_QUEUE, g_data, queue_length(i)), SHM_E_OK);
    }
    CHECK_EQ(ShM_Write(CH_BIG_QUEUE, g_data, 1U), SHM_E_FULL);
    as(QUEUE_READER);
    for (i = 0U; i < BIG_DEPTH; i++)
    {
        fill(g_expected, queue_length(i), i);
        length = 0U;
        CHECK_EQ(ShM_Read(CH_BIG_QUEUE, g_buffer, BIG_LEN, &length), SHM_E_OK);
        CHECK_EQ(length, queue_length(i));
        CHECK(memcmp(g_buffer, g_expected, queue_length(i)) == 0);
    }
    CHECK_EQ(ShM_Read(CH_BIG_QUEUE, g_buffer, BIG_LEN, &length), SHM_E_NO_NEW_DATA);

    /* a modified bit in the last word of the largest message is found (the
     * ring is back at slot 0) */
    as(QUEUE_WRITER);
    fill(g_data, BIG_LEN, 3U);
    CHECK_EQ(ShM_Write(CH_BIG_QUEUE, g_data, BIG_LEN), SHM_E_OK);
    g_bigQueueArea[SHM_AREA_W_SLOTS + SHM_SLOT_WORDS(BIG_LEN) - 1U] ^= 0x01000000UL;
    as(QUEUE_READER);
    CHECK_EQ(ShM_Read(CH_BIG_QUEUE, g_buffer, BIG_LEN, &length), SHM_E_INTEGRITY);
    CHECK_EQ(length, 0U);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTEGRITY), 1U);
    ShM_PortPosix_ClearEvents();

    /* --- 62 further channels, every partition writes and reads ------------- */
    for (i = FIRST_SMALL; i < NUM_CHANNELS; i++)
    {
        const uint8_t value = (uint8_t)(0x80U + i);

        as(g_channels[i].writer);
        CHECK_EQ(ShM_Write((ShM_ChannelIdType)i, &value, SMALL_LEN), SHM_E_OK);
    }
    for (i = FIRST_SMALL; i < NUM_CHANNELS; i++)
    {
        as(g_readers[i].partition);
        g_buffer[0] = 0U;
        CHECK_EQ(ShM_Read((ShM_ChannelIdType)i, g_buffer, SMALL_LEN, &length), SHM_E_OK);
        CHECK_EQ(length, SMALL_LEN);
        CHECK_EQ(g_buffer[0], 0x80U + i);
    }
    /* channel id at and behind the limit */
    as(0U);
    CHECK_EQ(ShM_Read((ShM_ChannelIdType)NUM_CHANNELS, g_buffer, BIG_LEN, &length), SHM_E_PARAM);

    /* --- cyclic supervision of every partition: nothing to report ---------- */
    for (i = 0U; i < NUM_PARTITIONS; i++)
    {
        as((ShM_PartitionIdType)i);
        ShM_MainFunction();
        CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    }
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

int main(void)
{
    RUN("TC-37", "FR-001 FR-002 SSR-009 SSR-010", test_configuration_limits);

    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
