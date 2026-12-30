/**
 * @file    test_shm.c
 * @brief   Requirement based unit tests and fault injection tests.
 *
 * Methods (ISO 26262-6 Table 7 / 8): requirements-based test, interface test,
 * fault injection test, boundary value analysis, error guessing.
 * Every test case names the requirements it verifies, see
 * docs/06_Verification_Report.md for the traceability matrix.
 */
#include <string.h>
#include "ShM.h"
#include "ShM_Prv.h"
#include "ShM_Crc.h"
#include "ShM_Lcfg.h"
#include "ShM_Port_Posix.h"
#include "ShM_Cmac.h"
#include "test_util.h"

#define BUF_SIZE    (128U)
#define CANARY      (0xEEU)

static const uint8_t KEY_TORQUE[16] =
{
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F
};
static const uint8_t KEY_COMCMD[16] =
{
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F
};

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */
static void as(ShM_PartitionIdType partition)
{
    ShM_PortPosix_SetCaller(partition);
}

static ShM_ReturnType trusted_init(void)
{
    ShM_ReturnType ret;

    ShM_PortPosix_SetTrusted(true);
    ret = ShM_Init();
    ShM_PortPosix_SetTrusted(false);

    return ret;
}

static void setup(void)
{
    ShM_PortPosix_Reset();
    ShM_PortPosix_SetKey(SHM_KEY_TORQUE_REQUEST, KEY_TORQUE, SHM_PARTITION_CTRL);
    ShM_PortPosix_SetKey(SHM_KEY_COM_COMMAND, KEY_COMCMD, SHM_PARTITION_COM);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(trusted_init(), SHM_E_OK);
    ShM_PortPosix_ClearEvents();
}

static const ShM_ChannelCfgType *cfg(ShM_ChannelIdType channel)
{
    return &ShM_Config.channels[channel];
}

static volatile uint32_t *slot(ShM_ChannelIdType channel, uint32_t index)
{
    return &cfg(channel)->writerArea.base[SHM_AREA_W_SLOTS +
                                          (index * SHM_SLOT_WORDS(cfg(channel)->maxLen))];
}

static volatile uint32_t *active_slot(ShM_ChannelIdType channel)
{
    return slot(channel, cfg(channel)->writerArea.base[SHM_AREA_W_INDEX]);
}

static void fill(uint8_t *data, uint32_t length, uint8_t seed)
{
    uint32_t i;

    for (i = 0U; i < length; i++)
    {
        data[i] = (uint8_t)(seed + (uint8_t)(i * 7U));
    }
}

static bool all_bytes(const uint8_t *data, uint32_t length, uint8_t value)
{
    bool same = true;
    uint32_t i;

    for (i = 0U; i < length; i++)
    {
        same = same && (data[i] == value);
    }

    return same;
}

/* Recomputes the CRC of a slot the way an attacker without key could do. */
static void recompute_crc(ShM_ChannelIdType channel, volatile uint32_t *s)
{
    uint8_t packed[SHM_PROT_HDR_LEN];
    uint8_t payload[BUF_SIZE];
    const uint32_t length = s[SHM_SLOT_W_LENGTH];
    uint32_t crc;
    uint32_t i;

    (void)channel;

    for (i = 0U; i < 5U; i++)
    {
        const uint32_t word = s[SHM_SLOT_W_MAGIC + i];

        packed[(i * 4U)] = (uint8_t)word;
        packed[(i * 4U) + 1U] = (uint8_t)(word >> 8U);
        packed[(i * 4U) + 2U] = (uint8_t)(word >> 16U);
        packed[(i * 4U) + 3U] = (uint8_t)(word >> 24U);
    }

    ShM_Proto_LoadPayload(s, payload, length);
    crc = ShM_Crc_Start();
    crc = ShM_Crc_Update(crc, packed, SHM_PROT_HDR_LEN);
    crc = ShM_Crc_Update(crc, payload, length);
    s[SHM_SLOT_W_CRC] = ShM_Crc_Finish(crc);
}

static ShM_ReturnType write_as(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                               const uint8_t *data, uint32_t length)
{
    as(partition);
    return ShM_Write(channel, data, length);
}

static ShM_ReturnType read_as(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                              uint8_t *buffer, uint32_t *length)
{
    as(partition);
    return ShM_Read(channel, buffer, BUF_SIZE, length);
}

static ShM_ChannelStateType state_as(ShM_PartitionIdType partition, ShM_ChannelIdType channel)
{
    ShM_ChannelStateType state = 0U;

    as(partition);
    CHECK_EQ(ShM_GetChannelState(channel, &state), SHM_E_OK);

    return state;
}

static uint32_t popcount32(uint32_t value)
{
    uint32_t count = 0U;
    uint32_t v = value;

    while (v != 0U)
    {
        count += (v & 1U);
        v >>= 1U;
    }

    return count;
}

/* ------------------------------------------------------------------------- */
/* TC-01 .. TC-03: building blocks                                           */
/* ------------------------------------------------------------------------- */
static uint32_t crc_bitwise(const uint8_t *data, uint32_t length)
{
    uint32_t crc = 0xFFFFFFFFUL;
    uint32_t i;
    uint32_t bit;

    for (i = 0U; i < length; i++)
    {
        crc ^= data[i];

        for (bit = 0U; bit < 8U; bit++)
        {
            crc = ((crc & 1U) != 0U) ? ((crc >> 1U) ^ 0xC8DF352FUL) : (crc >> 1U);
        }
    }

    return crc ^ 0xFFFFFFFFUL;
}

static void test_crc(void)
{
    static const uint8_t check[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    uint8_t data[300];
    uint32_t length;
    uint32_t crc;

    CHECK_EQ(ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), check, 9U)), 0x1697D06AUL);

    fill(data, sizeof(data), 0x5AU);

    /* table driven implementation against the bit-wise reference */
    for (length = 0U; length <= sizeof(data); length++)
    {
        CHECK_EQ(ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), data, length)),
                 crc_bitwise(data, length));
    }

    /* chained calculation equals one-shot calculation */
    crc = ShM_Crc_Update(ShM_Crc_Start(), data, 100U);
    crc = ShM_Crc_Update(crc, &data[100], 200U);
    CHECK_EQ(ShM_Crc_Finish(crc), crc_bitwise(data, 300U));
}

static void test_code_distance(void)
{
    static const uint32_t codes[] =
    {
        SHM_E_OK, SHM_E_NO_NEW_DATA, SHM_E_FULL, SHM_E_BUSY, SHM_E_PARAM, SHM_E_UNINIT,
        SHM_E_ACCESS, SHM_E_INTEGRITY, SHM_E_AUTH, SHM_E_SEQUENCE, SHM_E_TIMEOUT,
        SHM_E_PROTOCOL, SHM_E_CRYPTO, SHM_E_FAULT, SHM_E_CONFIG,
        SHM_STATE_UNINIT, SHM_STATE_RUN, SHM_STATE_FAULT,
        SHM_CH_NO_DATA, SHM_CH_VALID, SHM_CH_TIMEOUT, SHM_CH_ERROR
    };
    const uint32_t count = (uint32_t)(sizeof(codes) / sizeof(codes[0]));
    uint32_t minimum = 32U;
    uint32_t i;
    uint32_t k;

    for (i = 0U; i < count; i++)
    {
        /* far away from the trivial patterns as well */
        CHECK(popcount32(codes[i]) >= 8U);
        CHECK(popcount32(~codes[i]) >= 8U);

        for (k = i + 1U; k < count; k++)
        {
            const uint32_t distance = popcount32(codes[i] ^ codes[k]);

            minimum = (distance < minimum) ? distance : minimum;
        }
    }

    CHECK(minimum >= 12U);
}

static void test_cmac_rfc4493(void)
{
    static const uint8_t key[16] =
    {
        0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6, 0xAB, 0xF7, 0x15, 0x88, 0x09, 0xCF, 0x4F, 0x3C
    };
    static const uint8_t msg[40] =
    {
        0x6B, 0xC1, 0xBE, 0xE2, 0x2E, 0x40, 0x9F, 0x96, 0xE9, 0x3D, 0x7E, 0x11, 0x73, 0x93, 0x17, 0x2A,
        0xAE, 0x2D, 0x8A, 0x57, 0x1E, 0x03, 0xAC, 0x9C, 0x9E, 0xB7, 0x6F, 0xAC, 0x45, 0xAF, 0x8E, 0x51,
        0x30, 0xC8, 0x1C, 0x46, 0xA3, 0x5C, 0xE4, 0x11
    };
    static const uint8_t mac0[16] =
    {
        0xBB, 0x1D, 0x69, 0x29, 0xE9, 0x59, 0x37, 0x28, 0x7F, 0xA3, 0x7D, 0x12, 0x9B, 0x75, 0x67, 0x46
    };
    static const uint8_t mac16[16] =
    {
        0x07, 0x0A, 0x16, 0xB4, 0x6B, 0x4D, 0x41, 0x44, 0xF7, 0x9B, 0xDD, 0x9D, 0xD0, 0x4A, 0x28, 0x7C
    };
    static const uint8_t mac40[16] =
    {
        0xDF, 0xA6, 0x67, 0x47, 0xDE, 0x9A, 0xE6, 0x30, 0x30, 0xCA, 0x32, 0x61, 0x14, 0x97, 0xC8, 0x27
    };
    ShM_CmacCtxType ctx;
    uint8_t mac[16];

    ShM_Cmac_Start(&ctx, key);
    ShM_Cmac_Finish(&ctx, mac);
    CHECK(memcmp(mac, mac0, 16U) == 0);

    ShM_Cmac_Start(&ctx, key);
    ShM_Cmac_Update(&ctx, msg, 16U);
    ShM_Cmac_Finish(&ctx, mac);
    CHECK(memcmp(mac, mac16, 16U) == 0);

    /* split update as used by the port (header || payload) */
    ShM_Cmac_Start(&ctx, key);
    ShM_Cmac_Update(&ctx, msg, 20U);
    ShM_Cmac_Update(&ctx, &msg[20], 20U);
    ShM_Cmac_Finish(&ctx, mac);
    CHECK(memcmp(mac, mac40, 16U) == 0);
}

/* ------------------------------------------------------------------------- */
/* TC-04: life cycle                                                         */
/* ------------------------------------------------------------------------- */
static void test_lifecycle(void)
{
    uint8_t data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 99U;
    ShM_ChannelStateType chState;
    uint32_t c;
    uint32_t i;

    ShM_PortPosix_Reset();
    ShM_PortPosix_SetTrusted(true);
    (void)ShM_DeInit();
    ShM_PortPosix_SetTrusted(false);
    ShM_PortPosix_ClearEvents();

    /* not initialised: every service refuses */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_UNINIT);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_UNINIT);
    CHECK_EQ(length, 0U);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &chState), SHM_E_UNINIT);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);

    /* initialisation is a privileged operation */
    CHECK_EQ(ShM_Init(), SHM_E_ACCESS);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), 1U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);

    CHECK_EQ(trusted_init(), SHM_E_OK);

    for (i = 0U; i < SHM_NUM_PARTITIONS; i++)
    {
        as((ShM_PartitionIdType)i);
        CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    }

    /* every area carries guards, index 0 and otherwise zero */
    for (c = 0U; c < SHM_NUM_CHANNELS; c++)
    {
        const ShM_AreaType *area = &ShM_Config.channels[c].writerArea;

        CHECK_EQ(area->base[0], SHM_GUARD_PATTERN ^ ShM_Config.channels[c].dataId);
        CHECK_EQ(area->base[area->words - 1U],
                 (uint32_t)(~(SHM_GUARD_PATTERN ^ ShM_Config.channels[c].dataId)));

        for (i = 1U; i < (area->words - 1U); i++)
        {
            CHECK_EQ(area->base[i], 0U);
        }
    }

    /* the MPU grants: state 1 + readers, queue 2 + 2 */
    CHECK_EQ(ShM_PortPosix_GrantCount(), 3U + 2U + 4U + 4U);

    /* de-initialisation is privileged and leaves no data behind */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_OK);
    CHECK_EQ(ShM_DeInit(), SHM_E_ACCESS);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    ShM_PortPosix_SetTrusted(true);
    CHECK_EQ(ShM_DeInit(), SHM_E_OK);
    ShM_PortPosix_SetTrusted(false);
    CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);

    for (c = 0U; c < SHM_NUM_CHANNELS; c++)
    {
        const ShM_AreaType *area = &ShM_Config.channels[c].writerArea;

        for (i = 0U; i < area->words; i++)
        {
            CHECK_EQ(area->base[i], 0U);
        }
    }

    /* unknown caller */
    as((ShM_PartitionIdType)9U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);

    /* no valid initialisation epoch: replay protection impossible, no start */
    as(SHM_PARTITION_SAFETY);
    ShM_PortPosix_SetEpoch(0U);
    CHECK_EQ(trusted_init(), SHM_E_FAULT);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    ShM_PortPosix_SetEpoch(SHM_EPOCH_MAX + 1U);
    CHECK_EQ(trusted_init(), SHM_E_FAULT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 2U);
    ShM_PortPosix_SetEpoch(SHM_EPOCH_MAX);
    CHECK_EQ(trusted_init(), SHM_E_OK);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    ShM_PortPosix_SetEpoch(1U);
}

/* ------------------------------------------------------------------------- */
/* TC-05: configuration validation                                           */
/* ------------------------------------------------------------------------- */
static ShM_ChannelCfgType g_channels[SHM_NUM_CHANNELS];
static ShM_PartitionCfgType g_partitions[SHM_NUM_PARTITIONS];
static ShM_ReaderCfgType g_readers[2];
static ShM_ConfigType g_cfg;

static void mutable_config(void)
{
    (void)memcpy(g_channels, ShM_Config.channels, sizeof(g_channels));
    (void)memcpy(g_partitions, ShM_Config.partitions, sizeof(g_partitions));
    (void)memcpy(g_readers, ShM_Config.channels[SHM_CH_VEHICLE_STATE].readers, sizeof(g_readers));
    g_channels[SHM_CH_VEHICLE_STATE].readers = g_readers;
    g_cfg.channels = g_channels;
    g_cfg.numChannels = SHM_NUM_CHANNELS;
    g_cfg.partitions = g_partitions;
    g_cfg.numPartitions = SHM_NUM_PARTITIONS;
}

#define EXPECT_CONFIG_REJECTED(mutation) \
    do { \
        mutable_config(); \
        mutation; \
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG); \
    } while (0)

static void test_config_validation(void)
{
    ShM_ChannelCfgType *st = &g_channels[SHM_CH_VEHICLE_STATE];
    ShM_ChannelCfgType *qu = &g_channels[SHM_CH_DIAG_EVENT];
    uint32_t reference;

    CHECK_EQ(ShM_CfgChk_Validate(&ShM_Config), SHM_E_OK);
    mutable_config();
    CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);
    reference = ShM_CfgChk_Signature(&g_cfg);
    CHECK_EQ(reference, ShM_CfgChk_Signature(&ShM_Config) );

    /* container */
    CHECK_EQ(ShM_CfgChk_Validate(NULL), SHM_E_CONFIG);
    EXPECT_CONFIG_REJECTED(g_cfg.channels = NULL);
    EXPECT_CONFIG_REJECTED(g_cfg.partitions = NULL);
    EXPECT_CONFIG_REJECTED(g_cfg.numChannels = 0U);
    EXPECT_CONFIG_REJECTED(g_cfg.numChannels = SHM_MAX_CHANNELS + 1U);
    EXPECT_CONFIG_REJECTED(g_cfg.numPartitions = 1U);
    EXPECT_CONFIG_REJECTED(g_cfg.numPartitions = SHM_MAX_PARTITIONS + 1U);
    EXPECT_CONFIG_REJECTED(g_partitions[1].state = NULL);
    EXPECT_CONFIG_REJECTED(g_partitions[2].state = g_partitions[0].state);
    EXPECT_CONFIG_REJECTED(g_partitions[0].memProtReaction = (ShM_ReactionType)0U);
    EXPECT_CONFIG_REJECTED(g_partitions[2].memProtReaction = (ShM_ReactionType)0x97U);

    /* common channel parameters */
    EXPECT_CONFIG_REJECTED(st->dataId = 0U);
    EXPECT_CONFIG_REJECTED(st->dataId = qu->dataId);
    EXPECT_CONFIG_REJECTED(st->kind = 0U);
    EXPECT_CONFIG_REJECTED(st->sec = 0U);
    EXPECT_CONFIG_REJECTED(st->maxLen = 0U);
    EXPECT_CONFIG_REJECTED(st->maxLen = SHM_MAX_PAYLOAD_LEN + 1U);
    EXPECT_CONFIG_REJECTED(st->writer = (ShM_PartitionIdType)SHM_NUM_PARTITIONS);
    EXPECT_CONFIG_REJECTED(st->writerCtx = NULL);
    EXPECT_CONFIG_REJECTED(st->writerCtx = qu->writerCtx);

    /* readers */
    EXPECT_CONFIG_REJECTED(st->readers = NULL);
    EXPECT_CONFIG_REJECTED(st->numReaders = 0U);
    EXPECT_CONFIG_REJECTED(st->numReaders = SHM_MAX_READERS + 1U);
    EXPECT_CONFIG_REJECTED(g_readers[1].partition = (ShM_PartitionIdType)SHM_NUM_PARTITIONS);
    EXPECT_CONFIG_REJECTED(g_readers[1].partition = st->writer);
    EXPECT_CONFIG_REJECTED(g_readers[1].partition = g_readers[0].partition);
    EXPECT_CONFIG_REJECTED(g_readers[1].ctx = NULL);
    EXPECT_CONFIG_REJECTED(g_readers[1].ctx = g_readers[0].ctx);
    EXPECT_CONFIG_REJECTED(g_readers[1].ctx = qu->readers[0].ctx);
    EXPECT_CONFIG_REJECTED(qu->readers = g_readers; qu->numReaders = 2U);

    /* state channel */
    EXPECT_CONFIG_REJECTED(st->depth = 3U);
    EXPECT_CONFIG_REJECTED(st->maxReadRetries = 0U);
    EXPECT_CONFIG_REJECTED(st->maxReadRetries = SHM_MAX_READ_RETRIES + 1U);
    EXPECT_CONFIG_REJECTED(st->writerArea.base = NULL);
    EXPECT_CONFIG_REJECTED(st->writerArea.words -= 1U);
    EXPECT_CONFIG_REJECTED(st->maxLen += 4U);
    EXPECT_CONFIG_REJECTED(st->readerArea = qu->readerArea);
    EXPECT_CONFIG_REJECTED(st->readerArea.words = 3U);
    /* unaligned base address */
    EXPECT_CONFIG_REJECTED(st->writerArea.base =
                               (volatile uint32_t *)((uintptr_t)st->writerArea.base + 1U));
    /* address range wraps around */
    EXPECT_CONFIG_REJECTED(st->writerArea.base = (volatile uint32_t *)(UINTPTR_MAX - 7U));

    /* queue channel */
    EXPECT_CONFIG_REJECTED(qu->depth = 0U);
    EXPECT_CONFIG_REJECTED(qu->depth = SHM_MAX_QUEUE_DEPTH + 1U);
    EXPECT_CONFIG_REJECTED(qu->writerArea.words += 1U);
    EXPECT_CONFIG_REJECTED(qu->readerArea.base = NULL);
    EXPECT_CONFIG_REJECTED(qu->readerArea.words = 4U);
    EXPECT_CONFIG_REJECTED(qu->readerArea.base = &qu->writerArea.base[4]);

    /* The depth of a queue is a power of two: the slot is the free running
     * ring position modulo the depth, and only then the slots stay in
     * sequence when the position wraps at 2^32. A smaller ring in the same
     * memory, once valid and once not: */
    mutable_config();
    qu->depth = 2U;
    qu->writerArea.words = SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT, 2U);
    CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);
    mutable_config();
    qu->depth = 1U;
    qu->writerArea.words = SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT, 1U);
    CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);
    EXPECT_CONFIG_REJECTED(qu->depth = 3U;
                           qu->writerArea.words = SHM_QUEUE_WAREA_WORDS(SHM_LEN_DIAG_EVENT, 3U));

    /* A private object (module state, endpoint context) must not lie in a
     * shared area: the peer partition could write the counters of the replay
     * protection, the ring positions and the redundant variables. The area
     * of the state channel is placed at an address of its own for this, the
     * validation does not access the memory. */
    {
        const uintptr_t start = (uintptr_t)0x40000000UL;
        const uintptr_t end = start + ((uintptr_t)st->writerArea.words * 4U);
        const uintptr_t size = (uintptr_t)sizeof(ShM_WriterCtxType);

#define RELOCATED() mutable_config(); st->writerArea.base = (volatile uint32_t *)start
        RELOCATED();
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);

        /* first byte, last byte, one byte of overlap at either end */
        RELOCATED(); st->writerCtx = (ShM_WriterCtxType *)start;
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG);
        RELOCATED(); st->writerCtx = (ShM_WriterCtxType *)(end - 1U);
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG);
        RELOCATED(); st->writerCtx = (ShM_WriterCtxType *)((start - size) + 1U);
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG);
        /* directly below and directly above the area: allowed */
        RELOCATED(); st->writerCtx = (ShM_WriterCtxType *)(start - size);
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);
        RELOCATED(); st->writerCtx = (ShM_WriterCtxType *)end;
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_OK);

        /* reader context and module state */
        RELOCATED(); g_readers[1].ctx = (ShM_ReaderCtxType *)(start + 8U);
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG);
        RELOCATED(); g_partitions[1].state = (ShM_PartitionStateType *)(start + 16U);
        CHECK_EQ(ShM_CfgChk_Validate(&g_cfg), SHM_E_CONFIG);
#undef RELOCATED
    }
    /* ... in an area of another channel, writer area and reader area */
    EXPECT_CONFIG_REJECTED(st->writerCtx =
                               (ShM_WriterCtxType *)(uintptr_t)&qu->writerArea.base[2]);
    EXPECT_CONFIG_REJECTED(g_readers[0].ctx =
                               (ShM_ReaderCtxType *)(uintptr_t)qu->readerArea.base);
    EXPECT_CONFIG_REJECTED(qu->writerCtx =
                               (ShM_WriterCtxType *)(uintptr_t)qu->readerArea.base);

    /* overlapping areas of different channels (all four combinations) */
    EXPECT_CONFIG_REJECTED(qu->readerArea.base = &st->writerArea.base[2]);
    EXPECT_CONFIG_REJECTED(g_channels[SHM_CH_COM_COMMAND].readerArea.base =
                               qu->readerArea.base);
    EXPECT_CONFIG_REJECTED(g_channels[SHM_CH_COM_COMMAND].readerArea.base =
                               &qu->writerArea.base[8]);
    EXPECT_CONFIG_REJECTED(g_channels[SHM_CH_TORQUE_REQUEST].writerArea.base =
                               &st->writerArea.base[0]);
    EXPECT_CONFIG_REJECTED(qu->readerArea.base =
                               &g_channels[SHM_CH_COM_COMMAND].writerArea.base[4]);

    /* every parameter is part of the signature */
    mutable_config(); st->timeoutTicks++;       CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); st->maxDeltaCounter++;    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); st->keyId++;              CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); st->sec = SHM_SEC_MAC;    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); st->writer = SHM_PARTITION_CTRL;
    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); g_readers[0].ctx = qu->readers[0].ctx;
    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); g_partitions[0].state = g_partitions[1].state;
    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); g_partitions[2].memProtReaction = SHM_REACTION_FAIL_SILENT;
    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
    mutable_config(); qu->readerArea.base = st->writerArea.base;
    CHECK(ShM_CfgChk_Signature(&g_cfg) != reference);
}

/* ------------------------------------------------------------------------- */
/* TC-06 .. TC-08: state channel, access control, parameters                 */
/* ------------------------------------------------------------------------- */
static void test_state_roundtrip(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    uint32_t n;

    setup();
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_NO_DATA);

    /* nothing written yet */
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_NO_NEW_DATA);
    CHECK(all_bytes(buffer, BUF_SIZE, CANARY));

    /* one writer, two readers */
    fill(data, sizeof(data), 0x11U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK_EQ(length, sizeof(data));
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);
    CHECK(all_bytes(&buffer[sizeof(data)], BUF_SIZE - sizeof(data), CANARY));
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_VALID);
    CHECK_EQ(state_as(SHM_PARTITION_COM, SHM_CH_VEHICLE_STATE), SHM_CH_NO_DATA);

    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);

    /* no update: buffer stays untouched, length 0 */
    (void)memset(buffer, CANARY, sizeof(buffer));
    length = 77U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_NO_NEW_DATA);
    CHECK_EQ(length, 0U);
    CHECK(all_bytes(buffer, BUF_SIZE, CANARY));

    /* last-is-best with variable length, both slots used many times */
    for (n = 1U; n <= 40U; n++)
    {
        const uint32_t len = 1U + (n % SHM_LEN_VEHICLE_STATE);

        fill(data, sizeof(data), (uint8_t)n);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, len), SHM_E_OK);

        if ((n % 3U) == 0U)
        {
            CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
            CHECK_EQ(length, len);
            CHECK(memcmp(buffer, data, len) == 0);
        }
    }

    /* boundary: exactly the capacity */
    fill(data, sizeof(data), 0xF0U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, SHM_LEN_VEHICLE_STATE),
             SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, SHM_LEN_VEHICLE_STATE, &length), SHM_E_OK);
    CHECK_EQ(length, SHM_LEN_VEHICLE_STATE);
    CHECK(memcmp(buffer, data, SHM_LEN_VEHICLE_STATE) == 0);

    /* supervision finds nothing to complain about */
    for (n = 0U; n < SHM_NUM_PARTITIONS; n++)
    {
        as((ShM_PartitionIdType)n);
        ShM_MainFunction();
    }
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

static void test_access_control(void)
{
    uint8_t data[8] = { 0 };
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    ShM_ChannelStateType chState;

    setup();

    /* only the configured writer may write */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_ACCESS);
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_ACCESS);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, data, 8U), SHM_E_ACCESS);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), 3U);
    CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CH_COM_COMMAND);

    /* nothing was published by the rejected writers */
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_NO_NEW_DATA);

    /* only configured readers may read (the writer itself is not a reader) */
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_ACCESS);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_ACCESS);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_ACCESS);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_COM_COMMAND, &chState), SHM_E_ACCESS);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), 7U);

    /* a caller that is no known partition at all */
    as((ShM_PartitionIdType)SHM_NUM_PARTITIONS);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_ACCESS);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_ACCESS);
    as(SHM_PARTITION_INVALID);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 8U), SHM_E_ACCESS);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), 11U);
    CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CHANNEL_NONE);

    /* The complete matrix: every partition calls every service on every
     * channel. Exactly the configured writer writes, exactly the configured
     * readers read; every other call is refused and reported. */
    setup();
    {
        uint32_t refused = 0U;
        uint32_t c;
        uint32_t p;
        uint32_t r;

        for (c = 0U; c < SHM_NUM_CHANNELS; c++)
        {
            const ShM_ChannelCfgType *ch = cfg((ShM_ChannelIdType)c);

            for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
            {
                bool isReader = false;

                for (r = 0U; r < ch->numReaders; r++)
                {
                    isReader = isReader || (ch->readers[r].partition == p);
                }

                as((ShM_PartitionIdType)p);
                if (p == ch->writer)
                {
                    CHECK_EQ(ShM_Write((ShM_ChannelIdType)c, data, 1U), SHM_E_OK);
                }
                else
                {
                    CHECK_EQ(ShM_Write((ShM_ChannelIdType)c, data, 1U), SHM_E_ACCESS);
                    refused++;
                    CHECK_EQ(ShM_PortPosix_LastEventChannel(), c);
                }

                if (isReader)
                {
                    CHECK_EQ(ShM_GetChannelState((ShM_ChannelIdType)c, &chState), SHM_E_OK);
                }
                else
                {
                    length = 99U;
                    CHECK_EQ(ShM_Read((ShM_ChannelIdType)c, buffer, BUF_SIZE, &length),
                             SHM_E_ACCESS);
                    CHECK_EQ(length, 0U);
                    CHECK_EQ(ShM_GetChannelState((ShM_ChannelIdType)c, &chState), SHM_E_ACCESS);
                    refused += 2U;
                }
            }
        }
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), refused);

        /* every reader gets the one message of the writer of its channel */
        for (c = 0U; c < SHM_NUM_CHANNELS; c++)
        {
            const ShM_ChannelCfgType *ch = cfg((ShM_ChannelIdType)c);

            for (r = 0U; r < ch->numReaders; r++)
            {
                as(ch->readers[r].partition);
                CHECK_EQ(ShM_Read((ShM_ChannelIdType)c, buffer, BUF_SIZE, &length), SHM_E_OK);
                CHECK_EQ(length, 1U);
                CHECK_EQ(buffer[0], data[0]);
            }
        }
        CHECK_EQ(ShM_PortPosix_EventTotal(), refused);
    }
}

static void test_parameters(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE + 1U] = { 0 };
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    ShM_ChannelStateType chState;

    setup();
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_NUM_CHANNELS, data, 8U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(SHM_CHANNEL_NONE, data, 8U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, NULL, 8U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 0U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, SHM_LEN_VEHICLE_STATE + 1U), SHM_E_PARAM);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 0xFFFFFFFFUL), SHM_E_PARAM);

    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_NUM_CHANNELS, buffer, BUF_SIZE, &length), SHM_E_PARAM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, NULL, BUF_SIZE, &length), SHM_E_PARAM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, NULL), SHM_E_PARAM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, SHM_LEN_VEHICLE_STATE - 1U, &length),
             SHM_E_PARAM);
    CHECK_EQ(ShM_GetChannelState(SHM_NUM_CHANNELS, &chState), SHM_E_PARAM);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, NULL), SHM_E_PARAM);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-09 .. TC-13: corruption of shared memory                               */
/* ------------------------------------------------------------------------- */
static void test_single_bit_faults(void)
{
    const uint32_t slotWords = SHM_SLOT_WORDS(SHM_LEN_VEHICLE_STATE);
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    uint32_t word;
    uint32_t bit;
    uint32_t detected = 0U;
    uint32_t harmless = 0U;
    uint8_t seed = 1U;

    setup();

    /* Flip every single bit of the active slot once. The safety property:
     * the reader never receives data that differs from what was written. */
    for (word = 0U; word < slotWords; word++)
    {
        for (bit = 0U; bit < 32U; bit++)
        {
            volatile uint32_t *s;
            ShM_ReturnType ret;

            seed++;
            fill(data, sizeof(data), seed);
            CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)),
                     SHM_E_OK);

            s = active_slot(SHM_CH_VEHICLE_STATE);
            s[word] ^= (1UL << bit);

            (void)memset(buffer, CANARY, sizeof(buffer));
            ret = read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length);

            if (ret == SHM_E_OK)
            {
                harmless++;
                CHECK_EQ(length, sizeof(data));
                CHECK(memcmp(buffer, data, sizeof(data)) == 0);
            }
            else
            {
                detected++;
                CHECK_EQ(length, 0U);
                CHECK(all_bytes(buffer, SHM_LEN_VEHICLE_STATE, 0U) ||
                      all_bytes(buffer, SHM_LEN_VEHICLE_STATE, CANARY));
            }

            CHECK(all_bytes(&buffer[SHM_LEN_VEHICLE_STATE], BUF_SIZE - SHM_LEN_VEHICLE_STATE,
                            CANARY));
        }
    }

    /* protected: magic, dataId, length, ctrLo, ctrHi, crc, rsvd, payload and
     * the lock bit. Unprotected by design: the other 31 seqlock bits and the
     * MAC field, which is unused on a CRC channel. */
    CHECK_EQ(harmless, 31U + (4U * 32U));
    CHECK_EQ(detected, (slotWords * 32U) - harmless);
    CHECK(ShM_PortPosix_EventCount(SHM_EVT_INTEGRITY) > 0U);

    /* a detected corruption sets the channel state and the next good value recovers */
    fill(data, sizeof(data), 0x42U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    ((volatile uint8_t *)&active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_PAYLOAD])[5] ^= 0x10U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_ERROR);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_VALID);
}

static void test_masquerade_and_length(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    volatile uint32_t *s;

    setup();
    fill(data, sizeof(data), 0x33U);

    /* a formally correct message of another channel (wrong data id) */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_VEHICLE_STATE);
    s[SHM_SLOT_W_DATAID] = cfg(SHM_CH_TORQUE_REQUEST)->dataId;
    recompute_crc(SHM_CH_VEHICLE_STATE, s);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);

    /* wrong layout version, reserved word used */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_VEHICLE_STATE);
    s[SHM_SLOT_W_MAGIC] = SHM_SLOT_MAGIC + 1U;
    recompute_crc(SHM_CH_VEHICLE_STATE, s);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);

    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_RSVD] = 1U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);

    /* length beyond the capacity: must not overrun the caller buffer */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_LENGTH] = SHM_LEN_VEHICLE_STATE + 1U;
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);
    CHECK(all_bytes(buffer, SHM_LEN_VEHICLE_STATE, 0U));
    CHECK(all_bytes(&buffer[SHM_LEN_VEHICLE_STATE], BUF_SIZE - SHM_LEN_VEHICLE_STATE, CANARY));

    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_LENGTH] = 0xFFFFFFFFUL;
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);
    CHECK(all_bytes(&buffer[SHM_LEN_VEHICLE_STATE], BUF_SIZE - SHM_LEN_VEHICLE_STATE, CANARY));

    /* length 0 with a matching CRC is still no valid message */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_VEHICLE_STATE);
    s[SHM_SLOT_W_LENGTH] = 0U;
    recompute_crc(SHM_CH_VEHICLE_STATE, s);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);

    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTEGRITY), 6U);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 6U);
}

static void test_state_index_and_lock(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    volatile uint32_t *area = cfg(SHM_CH_VEHICLE_STATE)->writerArea.base;
    volatile uint32_t *s;
    uint32_t saved;

    setup();
    fill(data, sizeof(data), 0x21U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);

    /* implausible published index: no access outside the area, error reported */
    area[SHM_AREA_W_INDEX] = 2U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_PROTOCOL);
    area[SHM_AREA_W_INDEX] = 0xFFFFFFFFUL;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_PROTOCOL);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_PROTOCOL), 2U);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_ERROR);

    /* the owner repairs it from its private copy */
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 1U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);

    /* index flipped to the other (older, formerly valid) slot: the stale
     * value is recognised by its counter */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    area[SHM_AREA_W_INDEX] ^= 1U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_SEQUENCE);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_REPLAY), 1U);
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();

    /* writer died inside a write: lock stays odd, reader must not hang */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_VEHICLE_STATE);
    saved = s[SHM_SLOT_W_SEQLOCK];
    s[SHM_SLOT_W_SEQLOCK] = saved | 1U;
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_BUSY);
    CHECK(all_bytes(buffer, BUF_SIZE, CANARY));
    s[SHM_SLOT_W_SEQLOCK] = saved;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
}

/* --- deterministic interleaving: the hook plays the writer core ----------- */
#define LOADS_PER_ATTEMPT   (4U)    /* index, lock, index again, lock again */

static uint32_t g_hookCalls;
static uint32_t g_hookFireAt;       /* 0: in every attempt */
static uint32_t g_hookWrites;
static uint8_t g_hookSeed;

static void hook_concurrent_write(const volatile uint32_t *address)
{
    (void)address;
    g_hookCalls++;

    /* fire after the reader has copied the slot, before it re-checks */
    if (((g_hookCalls % LOADS_PER_ATTEMPT) == 3U) &&
        ((g_hookFireAt == 0U) || (g_hookCalls == g_hookFireAt)))
    {
        uint8_t data[SHM_LEN_VEHICLE_STATE];
        const ShM_PartitionIdType reader = ShM_Port_GetCallerPartition();
        uint32_t n;

        ShM_PortPosix_SetLoadHook(NULL);
        for (n = 0U; n < g_hookWrites; n++)
        {
            g_hookSeed++;
            fill(data, sizeof(data), g_hookSeed);
            (void)write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data));
        }
        as(reader);
        ShM_PortPosix_SetLoadHook(hook_concurrent_write);
    }
}

static void test_state_interleaving(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t expected[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;

    setup();
    fill(data, sizeof(data), 0x01U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    g_hookSeed = 0x50U;

    /* one write completes while the reader copies: the copied slot is no
     * longer the published one -> retry returns the new value */
    g_hookCalls = 0U;
    g_hookFireAt = 3U;
    g_hookWrites = 1U;
    ShM_PortPosix_SetLoadHook(hook_concurrent_write);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    ShM_PortPosix_SetLoadHook(NULL);
    fill(expected, sizeof(expected), 0x51U);
    CHECK(memcmp(buffer, expected, sizeof(expected)) == 0);
    CHECK_EQ(g_hookCalls, 2U * LOADS_PER_ATTEMPT);

    /* two writes complete: the index points to the same slot again (ABA),
     * but that slot was overwritten -> caught by the sequence lock */
    g_hookCalls = 0U;
    g_hookWrites = 2U;
    ShM_PortPosix_SetLoadHook(hook_concurrent_write);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    ShM_PortPosix_SetLoadHook(NULL);
    fill(expected, sizeof(expected), 0x53U);
    CHECK(memcmp(buffer, expected, sizeof(expected)) == 0);
    CHECK_EQ(g_hookCalls, 2U * LOADS_PER_ATTEMPT);

    /* the writer interferes with every attempt: bounded number of retries,
     * then SHM_E_BUSY and no torn data in the buffer */
    g_hookCalls = 0U;
    g_hookFireAt = 0U;
    (void)memset(buffer, CANARY, sizeof(buffer));
    ShM_PortPosix_SetLoadHook(hook_concurrent_write);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_BUSY);
    ShM_PortPosix_SetLoadHook(NULL);
    CHECK_EQ(g_hookCalls, LOADS_PER_ATTEMPT * cfg(SHM_CH_VEHICLE_STATE)->maxReadRetries);
    CHECK_EQ(length, 0U);
    CHECK(all_bytes(buffer, SHM_LEN_VEHICLE_STATE, 0U));
    CHECK(all_bytes(&buffer[SHM_LEN_VEHICLE_STATE], BUF_SIZE - SHM_LEN_VEHICLE_STATE, CANARY));

    /* afterwards the channel works normally and nothing was reported */
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    fill(expected, sizeof(expected), g_hookSeed);
    CHECK(memcmp(buffer, expected, sizeof(expected)) == 0);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-14 .. TC-16: sequence and timeout supervision                          */
/* ------------------------------------------------------------------------- */
static void test_replay_and_sequence(void)
{
    const ShM_AreaType *area = &cfg(SHM_CH_TORQUE_REQUEST)->writerArea;
    uint32_t snapshot[SHM_STATE_AREA_WORDS(SHM_LEN_TORQUE_REQUEST)];
    uint8_t data[SHM_LEN_TORQUE_REQUEST];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    uint32_t i;

    setup();
    fill(data, sizeof(data), 0x01U);

    /* an attacker records the complete area with message #1 ... */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);
    for (i = 0U; i < area->words; i++)
    {
        snapshot[i] = area->base[i];
    }

    fill(data, sizeof(data), 0x02U);
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);

    /* ... and plays it back: authentic and intact, but old */
    for (i = 0U; i < area->words; i++)
    {
        area->base[i] = snapshot[i];
    }
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_SEQUENCE);
    CHECK(all_bytes(buffer, SHM_LEN_TORQUE_REQUEST, 0U));
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_REPLAY), 1U);
    CHECK_EQ(state_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST), SHM_CH_ERROR);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();

    /* the legitimate stream continues */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);

    /* gap within the tolerance (maxDeltaCounter = 3) */
    for (i = 0U; i < 3U; i++)
    {
        CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    }
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);

    /* gap beyond the tolerance: rejected once, then re-synchronised */
    for (i = 0U; i < 4U; i++)
    {
        CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    }
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_SEQUENCE);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_SEQUENCE), 1U);
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);

    /* replay across a reset: the attacker stores the newest authentic message
     * (highest counter so far) and writes it back after the ECU restarted */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    for (i = 0U; i < area->words; i++)
    {
        snapshot[i] = area->base[i];
    }
    setup();                                            /* reset + new epoch */
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length),
             SHM_E_NO_NEW_DATA);
    for (i = 0U; i < area->words; i++)
    {
        area->base[i] = snapshot[i];
    }
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_SEQUENCE);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_REPLAY), 1U);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);

    /* a counter from a future epoch is no valid message either */
    setup();
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_CTR_HI] += (1U << (SHM_EPOCH_SHIFT - 32U));
    recompute_crc(SHM_CH_VEHICLE_STATE, active_slot(SHM_CH_VEHICLE_STATE));
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_SEQUENCE);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_REPLAY), 1U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);

    /* first reception after start-up has no reference: any counter is taken */
    setup();
    for (i = 0U; i < 9U; i++)
    {
        CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    }
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

static void test_timeout(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;

    /* start close to the wrap of the tick counter */
    ShM_PortPosix_Reset();
    ShM_PortPosix_SetTick(0xFFFFFFE0UL);
    CHECK_EQ(trusted_init(), SHM_E_OK);
    fill(data, sizeof(data), 0x01U);

    /* exactly at the limit: not yet timed out */
    ShM_PortPosix_AdvanceTick(50U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_NO_NEW_DATA);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_NO_DATA);

    /* one tick later: timeout, reported exactly once */
    ShM_PortPosix_AdvanceTick(1U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_TIMEOUT);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_TIMEOUT);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 1U);
    CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CH_VEHICLE_STATE);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);

    /* the second reader learns it from the cyclic supervision alone */
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 2U);
    CHECK_EQ(state_as(SHM_PARTITION_COM, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);

    /* recovery with the next valid reception */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_VALID);

    /* the timeout restarts from the last valid reception */
    ShM_PortPosix_AdvanceTick(50U);
    ShM_MainFunction();
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_VALID);
    ShM_PortPosix_AdvanceTick(1U);
    ShM_MainFunction();
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 3U);

    /* corrupted values do not refresh the timeout */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_CRC] ^= 1U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_ERROR);
    ShM_MainFunction();
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);

    /* A timeout lasts until the next accepted reception. It does not end
     * when the tick counter has gone round since the last reception: here
     * the age of the last reception is back at 1 tick. */
    ShM_PortPosix_Reset();
    ShM_PortPosix_SetTick(1000U);
    CHECK_EQ(trusted_init(), SHM_E_OK);
    ShM_PortPosix_AdvanceTick(51U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_TIMEOUT);
    ShM_PortPosix_AdvanceTick(0U - 50U);                /* 2^32 - 50 ticks */
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_TIMEOUT);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 1U);

    /* ... nor when a rejected message changes the reception state in this
     * situation: the supervision finds the timeout again */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    active_slot(SHM_CH_VEHICLE_STATE)[SHM_SLOT_W_CRC] ^= 1U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_INTEGRITY);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_ERROR);
    ShM_MainFunction();
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_TIMEOUT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 2U);

    /* the next accepted reception ends it and restarts the supervision */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    CHECK_EQ(state_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE), SHM_CH_VALID);
    ShM_PortPosix_AdvanceTick(50U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_NO_NEW_DATA);
    ShM_PortPosix_AdvanceTick(1U);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_TIMEOUT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_TIMEOUT), 3U);

    /* queues of the example have no timeout */
    ShM_PortPosix_AdvanceTick(100000U);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_NO_NEW_DATA);
}

/* ------------------------------------------------------------------------- */
/* TC-17 .. TC-19: authentication                                            */
/* ------------------------------------------------------------------------- */
static void test_authentication(void)
{
    uint8_t data[SHM_LEN_TORQUE_REQUEST];
    uint8_t buffer[BUF_SIZE];
    uint8_t mac[SHM_MAC_LEN];
    uint32_t length;
    volatile uint32_t *s;
    uint32_t bit;

    setup();
    fill(data, sizeof(data), 0x71U);

    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_OK);
    CHECK_EQ(length, sizeof(data));
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);

    /* attacker with write access but without the key: changes the payload
     * and fixes the CRC. The CRC passes, the MAC does not. */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_TORQUE_REQUEST);
    ((volatile uint8_t *)&s[SHM_SLOT_W_PAYLOAD])[0] ^= 0xFFU;
    recompute_crc(SHM_CH_TORQUE_REQUEST, s);
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_AUTH);
    CHECK_EQ(length, 0U);
    CHECK(all_bytes(buffer, SHM_LEN_TORQUE_REQUEST, 0U));
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_AUTH_FAIL), 1U);
    CHECK_EQ(state_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST), SHM_CH_ERROR);

    /* forged counter (to defeat the replay check) breaks the MAC as well */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    s = active_slot(SHM_CH_TORQUE_REQUEST);
    s[SHM_SLOT_W_CTR_LO] += 1U;
    recompute_crc(SHM_CH_TORQUE_REQUEST, s);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_AUTH);

    /* every single bit of the tag is significant */
    for (bit = 0U; bit < (SHM_MAC_LEN * 8U); bit++)
    {
        CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
        s = active_slot(SHM_CH_TORQUE_REQUEST);
        ((volatile uint8_t *)&s[SHM_SLOT_W_MAC])[bit / 8U] ^= (uint8_t)(1U << (bit % 8U));
        CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_AUTH);
    }
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_AUTH_FAIL), 2U + (SHM_MAC_LEN * 8U));

    /* key-usage policy: the reader and third parties cannot generate tags */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, data, 4U, data, 4U, mac), SHM_E_CRYPTO);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, data, 4U, data, 4U, mac), SHM_E_CRYPTO);

    /* a tag made with the key of another channel does not verify */
    ShM_PortPosix_SetKey(SHM_KEY_TORQUE_REQUEST, KEY_COMCMD, SHM_PARTITION_CTRL);
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    ShM_PortPosix_SetKey(SHM_KEY_TORQUE_REQUEST, KEY_TORQUE, SHM_PARTITION_CTRL);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_AUTH);

    /* authenticated queue from the untrusted domain */
    fill(data, sizeof(data), 0x09U);
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_OK);
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);
}

static void test_crypto_failure(void)
{
    uint8_t data[SHM_LEN_TORQUE_REQUEST];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;

    setup();
    fill(data, sizeof(data), 0x44U);

    /* generation fails: nothing is published, counter not consumed */
    ShM_PortPosix_FailCrypto(true);
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_CRYPTO);
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_CRYPTO);
    ShM_PortPosix_FailCrypto(false);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CRYPTO), 2U);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length),
             SHM_E_NO_NEW_DATA);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_NO_NEW_DATA);

    /* verification fails: unauthenticated data is not delivered */
    CHECK_EQ(write_as(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, data, sizeof(data)), SHM_E_OK);
    ShM_PortPosix_FailCrypto(true);
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST, buffer, &length), SHM_E_CRYPTO);
    ShM_PortPosix_FailCrypto(false);
    CHECK(all_bytes(buffer, SHM_LEN_TORQUE_REQUEST, 0U));
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CRYPTO), 3U);

    /* CRC channels do not depend on the crypto service */
    ShM_PortPosix_FailCrypto(true);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);
    ShM_PortPosix_FailCrypto(false);
}

/* ------------------------------------------------------------------------- */
/* TC-20 .. TC-23: queue channel                                             */
/* ------------------------------------------------------------------------- */
static void test_queue_fifo(void)
{
    uint8_t data[SHM_LEN_DIAG_EVENT];
    uint8_t expected[SHM_LEN_DIAG_EVENT];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    uint32_t n;
    uint32_t sent = 0U;
    uint32_t received = 0U;

    setup();
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_NO_NEW_DATA);
    CHECK(all_bytes(buffer, BUF_SIZE, CANARY));

    /* fill up to the capacity, one more is refused and not lost silently */
    for (n = 0U; n < SHM_DEPTH_DIAG_EVENT; n++)
    {
        fill(data, sizeof(data), (uint8_t)sent);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 1U + (sent % 24U)),
                 SHM_E_OK);
        sent++;
    }
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 8U), SHM_E_FULL);

    /* order and content are preserved across many wrap-arounds */
    for (n = 0U; n < 50U; n++)
    {
        fill(expected, sizeof(expected), (uint8_t)received);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK_EQ(length, 1U + (received % 24U));
        CHECK(memcmp(buffer, expected, length) == 0);
        received++;

        fill(data, sizeof(data), (uint8_t)sent);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 1U + (sent % 24U)),
                 SHM_E_OK);
        sent++;
    }

    while (received < sent)
    {
        fill(expected, sizeof(expected), (uint8_t)received);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK(memcmp(buffer, expected, length) == 0);
        received++;
    }

    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_NO_NEW_DATA);
    CHECK_EQ(state_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT), SHM_CH_VALID);

    for (n = 0U; n < SHM_NUM_PARTITIONS; n++)
    {
        as((ShM_PartitionIdType)n);
        ShM_MainFunction();
    }
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);

    /* The free running ring position passes 2^32 (after 2^32 messages):
     * order and content are kept, nothing is overwritten. Both endpoints are
     * placed three messages before the wrap. */
    setup();
    {
        const ShM_ChannelCfgType *ch = cfg(SHM_CH_DIAG_EVENT);
        ShM_ReaderCtxType *rctx = ch->readers[0].ctx;
        const uint32_t position = 0xFFFFFFFDUL;

        ShM_Red64_Set(&ch->writerCtx->counter, ch->writerCtx->counter.v + position);
        ShM_Red32_Set(&ch->writerCtx->index, position);
        ch->writerArea.base[SHM_AREA_W_INDEX] = position;
        ShM_Red64_Set(&rctx->counter, rctx->counter.v + position);
        ShM_Red32_Set(&rctx->index, position);
        ch->readerArea.base[SHM_AREA_W_INDEX] = position;

        sent = 0U;
        received = 0U;
        for (n = 0U; n < SHM_DEPTH_DIAG_EVENT; n++)     /* positions 2^32 - 3 .. 0 */
        {
            fill(data, sizeof(data), (uint8_t)sent);
            CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 8U), SHM_E_OK);
            sent++;
        }
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 8U), SHM_E_FULL);
        CHECK_EQ(ch->writerArea.base[SHM_AREA_W_INDEX], 1U);
        for (n = 0U; n < 20U; n++)
        {
            fill(expected, sizeof(expected), (uint8_t)received);
            CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
            CHECK_EQ(length, 8U);
            CHECK(memcmp(buffer, expected, 8U) == 0);
            received++;
            fill(data, sizeof(data), (uint8_t)sent);
            CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, 8U), SHM_E_OK);
            sent++;
        }
        while (received < sent)
        {
            fill(expected, sizeof(expected), (uint8_t)received);
            CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
            CHECK(memcmp(buffer, expected, 8U) == 0);
            received++;
        }
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length),
                 SHM_E_NO_NEW_DATA);
        CHECK_EQ(ch->readerArea.base[SHM_AREA_W_INDEX], 21U);
    }
    for (n = 0U; n < SHM_NUM_PARTITIONS; n++)
    {
        as((ShM_PartitionIdType)n);
        ShM_MainFunction();
    }
    CHECK_EQ(ShM_PortPosix_EventTotal(), 0U);
}

static void test_queue_corruption(void)
{
    uint8_t data[SHM_LEN_DIAG_EVENT];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    uint32_t i;
    uint32_t w;

    setup();

    /* message 2 of 3 is corrupted: it is consumed and reported, the stream
     * continues without a follow-up sequence error */
    for (i = 1U; i <= 3U; i++)
    {
        fill(data, sizeof(data), (uint8_t)i);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, sizeof(data)), SHM_E_OK);
    }
    ((volatile uint8_t *)&slot(SHM_CH_DIAG_EVENT, 1U)[SHM_SLOT_W_PAYLOAD])[3] ^= 0x01U;

    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_INTEGRITY);
    CHECK(all_bytes(buffer, SHM_LEN_DIAG_EVENT, 0U));
    CHECK_EQ(state_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT), SHM_CH_ERROR);
    fill(data, sizeof(data), 3U);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTEGRITY), 1U);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);

    /* message #5 lost: its slot (0) is overwritten with a copy of #6 (slot 1).
     * Exactly one error, then the stream continues with the genuine #6. */
    for (i = 4U; i <= 7U; i++)
    {
        fill(data, sizeof(data), (uint8_t)i);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, sizeof(data)), SHM_E_OK);
    }
    for (w = 0U; w < SHM_SLOT_WORDS(SHM_LEN_DIAG_EVENT); w++)
    {
        slot(SHM_CH_DIAG_EVENT, 0U)[w] = slot(SHM_CH_DIAG_EVENT, 1U)[w];
    }
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);       /* #4 */
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_SEQUENCE);
    CHECK(all_bytes(buffer, SHM_LEN_DIAG_EVENT, 0U));
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_SEQUENCE), 1U);
    fill(data, sizeof(data), 6U);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);       /* #6 */
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);
    fill(data, sizeof(data), 7U);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);       /* #7 */
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);

    /* replay: slot of #8 (3) is overwritten with the old message #7 (slot 2) */
    for (i = 8U; i <= 9U; i++)
    {
        fill(data, sizeof(data), (uint8_t)i);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, sizeof(data)), SHM_E_OK);
    }
    for (w = 0U; w < SHM_SLOT_WORDS(SHM_LEN_DIAG_EVENT); w++)
    {
        slot(SHM_CH_DIAG_EVENT, 3U)[w] = slot(SHM_CH_DIAG_EVENT, 2U)[w];
    }
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_SEQUENCE);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_REPLAY), 1U);
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);       /* #9 */
    CHECK(memcmp(buffer, data, sizeof(data)) == 0);

    /* oversized length in a queue slot does not overrun the buffer */
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, data, sizeof(data)), SHM_E_OK);
    slot(SHM_CH_DIAG_EVENT, 1U)[SHM_SLOT_W_LENGTH] = 4000U;                /* #10 */
    (void)memset(buffer, CANARY, sizeof(buffer));
    CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_INTEGRITY);
    CHECK(all_bytes(&buffer[SHM_LEN_DIAG_EVENT], BUF_SIZE - SHM_LEN_DIAG_EVENT, CANARY));

    /* forged message in the authenticated queue */
    fill(data, sizeof(data), 0x66U);
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_OK);
    ((volatile uint8_t *)&slot(SHM_CH_COM_COMMAND, 0U)[SHM_SLOT_W_PAYLOAD])[0] = 0x00U;
    recompute_crc(SHM_CH_COM_COMMAND, slot(SHM_CH_COM_COMMAND, 0U));
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_AUTH);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_OK);
}

static void test_queue_index_attacks(void)
{
    const ShM_ChannelCfgType *ch = cfg(SHM_CH_COM_COMMAND);
    volatile uint32_t *head = &ch->writerArea.base[SHM_AREA_W_INDEX];
    volatile uint32_t *tail = &ch->readerArea.base[SHM_AREA_W_INDEX];
    uint8_t data[SHM_LEN_COM_COMMAND];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    uint32_t i;

    setup();
    fill(data, sizeof(data), 0x10U);

    /* --- the untrusted writer (COM) manipulates the head ------------------ */
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_OK);

    *head = SHM_DEPTH_COM_COMMAND + 1U;                 /* more than the ring holds */
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_PROTOCOL);
    *head = 0xFFFFFFFFUL;                               /* behind the tail */
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_PROTOCOL);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_PROTOCOL), 2U);
    CHECK_EQ(state_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND), SHM_CH_ERROR);

    /* head claims messages that were never written: empty slots are rejected */
    *head = 3U;
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_INTEGRITY);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_INTEGRITY);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_NO_NEW_DATA);

    /* --- a manipulated tail cannot make the writer leave its area ---------- */
    setup();
    *tail = 1U;                                         /* ahead of the head */
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_PROTOCOL);
    *tail = 0x80000000UL;
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_PROTOCOL);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_PROTOCOL), 2U);
    *tail = 0U - SHM_DEPTH_COM_COMMAND;                 /* pretends "full" */
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_FULL);

    /* the owner of the tail repairs it */
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 1U);
    CHECK_EQ(*tail, 0U);

    /* the writer survives every possible value in the low index bits and
     * never touches memory outside its slots (guards intact) */
    for (i = 0U; i < 64U; i++)
    {
        *tail = i * 0x04000001UL;
        (void)write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data));
    }
    *tail = 0U;
    as(SHM_PARTITION_COM);
    ShM_PortPosix_ClearEvents();
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_GUARD), 0U);

    /* --- head repaired by the writer's supervision -------------------------- */
    setup();
    CHECK_EQ(write_as(SHM_PARTITION_COM, SHM_CH_COM_COMMAND, data, sizeof(data)), SHM_E_OK);
    *head = 100U;
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 1U);
    CHECK_EQ(read_as(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND, buffer, &length), SHM_E_OK);
}

/* ------------------------------------------------------------------------- */
/* TC-24 .. TC-28: internal faults and supervision                           */
/* ------------------------------------------------------------------------- */
static void test_private_context_faults(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length;
    ShM_ChannelStateType chState;
    ShM_WriterCtxType *wctx = cfg(SHM_CH_VEHICLE_STATE)->writerCtx;
    ShM_ReaderCtxType *rctx = cfg(SHM_CH_VEHICLE_STATE)->readers[0].ctx;

    fill(data, sizeof(data), 0x01U);

    /* bit flip in the writer counter: latched FAULT, fail-silent */
    setup();
    wctx->counter.v ^= 0x100U;
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    wctx->counter.v ^= 0x100U;                          /* fault disappears */
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);
    CHECK_EQ(ShM_Write(SHM_CH_DIAG_EVENT, data, 8U), SHM_E_FAULT);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_FAULT);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_TORQUE_REQUEST, &chState), SHM_E_FAULT);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);

    /* the other partitions keep running (no fault propagation) */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, data, 8U), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);

    /* only a privileged re-initialisation leaves FAULT */
    CHECK_EQ(trusted_init(), SHM_E_OK);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);

    /* writer index: inverse copy and range */
    setup();
    wctx->index.n ^= 1U;
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);
    setup();
    ShM_Red32_Set(&wctx->index, 2U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);

    /* message numbers of the epoch exhausted (2^40 - 1 messages) */
    setup();
    ShM_Red64_Set(&wctx->counter, wctx->counter.v | SHM_COUNT_MASK);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);
    setup();
    ShM_Red64_Set(&wctx->counter, (wctx->counter.v | SHM_COUNT_MASK) - 1U);
    CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_OK);

    /* reader context: each member */
    setup();
    rctx->counter.n ^= 1U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_FAULT);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    setup();
    rctx->index.v ^= 0x8000U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_FAULT);
    setup();
    rctx->lastRxTick.v ^= 1U;
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &chState), SHM_E_FAULT);
    setup();
    rctx->state.v ^= 4U;
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_FAULT);
    setup();
    ShM_Red32_Set(&rctx->state, 0x12345678UL);          /* consistent but no valid code */
    CHECK_EQ(read_as(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE, buffer, &length), SHM_E_FAULT);

    /* found by the cyclic supervision without any traffic */
    setup();
    wctx->counter.n ^= 1U;
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    setup();
    rctx->counter.v ^= 1U;
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CH_VEHICLE_STATE);

    /* module state variable itself */
    setup();
    ShM_Config.partitions[SHM_PARTITION_COM].state->state.v ^= 0x10U;
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_FAULT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);
    setup();
    ShM_Red32_Set(&ShM_Config.partitions[SHM_PARTITION_COM].state->state, 0x0BADC0DEUL);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_FAULT);

    /* configuration signature */
    setup();
    ShM_Config.partitions[SHM_PARTITION_CTRL].state->cfgSignature.v ^= 1U;
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    setup();
    ShM_Red32_Set(&ShM_Config.partitions[SHM_PARTITION_CTRL].state->cfgSignature, 0x1UL);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);

    /* --- queue: message number and ring position are committed one after
     * the other. A service that is terminated in between (e.g. by the timing
     * protection of the OS) leaves them one step apart; the next service of
     * the endpoint brings them in line again. ---------------------------- */
    {
        const ShM_ChannelCfgType *qch = cfg(SHM_CH_DIAG_EVENT);
        ShM_WriterCtxType *qw = qch->writerCtx;
        ShM_ReaderCtxType *qr = qch->readers[0].ctx;
        volatile uint32_t *head = &qch->writerArea.base[SHM_AREA_W_INDEX];
        uint8_t first[8];
        uint8_t second[8];

        fill(first, sizeof(first), 0x11U);
        fill(second, sizeof(second), 0x22U);

        /* writer stopped after it numbered the message, before it advanced
         * and published the position: the message is not lost and the
         * stream stays in sequence */
        setup();
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        ShM_Red32_Set(&qw->index, 0U);
        *head = 0U;
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, second, 8U), SHM_E_OK);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 1U);
        CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CH_DIAG_EVENT);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK(memcmp(buffer, first, 8U) == 0);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK(memcmp(buffer, second, 8U) == 0);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length),
                 SHM_E_NO_NEW_DATA);
        CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);

        /* the same, found by the cyclic supervision: position repaired and
         * published, the reader gets the message */
        setup();
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        ShM_Red32_Set(&qw->index, 0U);
        *head = 0U;
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length),
                 SHM_E_NO_NEW_DATA);
        as(SHM_PARTITION_SAFETY);
        ShM_MainFunction();
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 2U);
        CHECK_EQ(*head, 1U);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK(memcmp(buffer, first, 8U) == 0);
        CHECK_EQ(ShM_PortPosix_EventTotal(), 2U);

        /* reader stopped after it consumed a slot, before it counted it: the
         * following messages are accepted, not rejected as out of sequence */
        setup();
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, second, 8U), SHM_E_OK);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        ShM_Red64_Set(&qr->counter, qr->counter.v - 1U);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK(memcmp(buffer, second, 8U) == 0);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 1U);
        CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_OK);
        CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);

        /* differences that one interrupted service cannot explain: FAULT */
        setup();                                        /* writer position ahead */
        ShM_Red32_Set(&qw->index, 1U);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_FAULT);
        CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 0U);
        setup();                                        /* writer position far behind */
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_OK);
        ShM_Red32_Set(&qw->index, 0U);
        ShM_MainFunction();
        CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
        setup();                                        /* reader counted too much */
        ShM_Red64_Set(&qr->counter, qr->counter.v + 1U);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_FAULT);
        CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
        setup();                                        /* reader position far ahead */
        ShM_Red32_Set(&qr->index, 2U);
        as(SHM_PARTITION_COM);
        CHECK_EQ(ShM_GetChannelState(SHM_CH_DIAG_EVENT, &chState), SHM_E_FAULT);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);

        /* the other checks of a queue endpoint come first: message numbers
         * exhausted, reception state without a valid code */
        setup();
        ShM_Red64_Set(&qw->counter, qw->counter.v | SHM_COUNT_MASK);
        CHECK_EQ(write_as(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT, first, 8U), SHM_E_FAULT);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 0U);
        setup();
        ShM_Red32_Set(&qr->state, 0x12345678UL);
        CHECK_EQ(read_as(SHM_PARTITION_COM, SHM_CH_DIAG_EVENT, buffer, &length), SHM_E_FAULT);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_CTRL_SCRUB), 0U);
    }

    setup();
}

static void test_guards_and_memprot(void)
{
    const ShM_AreaType *wArea = &cfg(SHM_CH_DIAG_EVENT)->writerArea;
    const ShM_AreaType *rArea = &cfg(SHM_CH_DIAG_EVENT)->readerArea;
    uint32_t grants;
    uint32_t i;

    /* neighbour overflow into an area destroys a guard word */
    setup();
    wArea->base[0] ^= 1U;
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_GUARD), 1U);
    CHECK_EQ(ShM_PortPosix_LastEventChannel(), SHM_CH_DIAG_EVENT);

    setup();
    wArea->base[wArea->words - 1U] = 0U;
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_GUARD), 1U);

    setup();
    rArea->base[rArea->words - 1U] ^= 0x80000000UL;
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_GUARD), 1U);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);

    /* every guard word of every area: found by the cyclic supervision, with
     * the channel, and nothing else is reported */
    {
        uint32_t c;
        uint32_t g;
        uint32_t p;

        for (c = 0U; c < SHM_NUM_CHANNELS; c++)
        {
            for (g = 0U; g < 4U; g++)
            {
                const ShM_ChannelCfgType *ch = cfg((ShM_ChannelIdType)c);
                const ShM_AreaType *area = (g < 2U) ? &ch->writerArea : &ch->readerArea;

                if (area->base != NULL)
                {
                    setup();
                    area->base[((g % 2U) == 0U) ? 0U : (area->words - 1U)] ^= (1UL << (c + g));
                    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
                    {
                        as((ShM_PartitionIdType)p);
                        ShM_MainFunction();
                    }
                    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_GUARD), 1U);
                    CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);
                    CHECK_EQ(ShM_PortPosix_LastEventChannel(), c);
                }
            }
        }
    }

    /* every single MPU grant is supervised by the partition it belongs to,
     * which reacts as configured; the other partitions are not affected */
    setup();
    grants = ShM_PortPosix_GrantCount();
    for (i = 0U; i < grants; i++)
    {
        const ShM_PartitionIdType owner = ShM_PortPosix_GrantPartition(i);
        const bool silent = (ShM_Config.partitions[owner].memProtReaction == SHM_REACTION_FAIL_SILENT);
        uint32_t p;

        setup();
        ShM_PortPosix_CorruptGrant(i);

        for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
        {
            as((ShM_PartitionIdType)p);
            ShM_MainFunction();
        }

        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_MEMPROT), 1U);
        CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), silent ? 1U : 0U);
        CHECK_EQ(ShM_PortPosix_EventTotal(), silent ? 2U : 1U);

        for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
        {
            as((ShM_PartitionIdType)p);
            CHECK_EQ(ShM_GetState(), (silent && (p == (uint32_t)owner)) ? SHM_STATE_FAULT
                                                                         : SHM_STATE_RUN);
        }
    }

    /* the protection cannot be established: the stack does not start */
    ShM_PortPosix_Reset();
    ShM_PortPosix_FailMemProtApply(true);
    CHECK_EQ(trusted_init(), SHM_E_FAULT);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_MEMPROT), SHM_NUM_CHANNELS);
    for (i = 0U; i < SHM_NUM_PARTITIONS; i++)
    {
        uint8_t data[4] = { 0 };

        as((ShM_PartitionIdType)i);
        CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
        CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, 4U), SHM_E_FAULT);
    }

    setup();
}

/* ------------------------------------------------------------------------- */
/* ------------------------------------------------------------------------- */
/* TC-41: safe state of a partition                                          */
/* ------------------------------------------------------------------------- */
/* first memory protection grant that belongs to @p partition */
static uint32_t grant_of(ShM_PartitionIdType partition)
{
    uint32_t index = 0U;

    while ((index < ShM_PortPosix_GrantCount()) &&
           (ShM_PortPosix_GrantPartition(index) != partition))
    {
        index++;
    }

    return index;
}

static void test_safe_state(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    ShM_ChannelStateType state = 0U;
    uint32_t length = 0U;
    uint32_t i;

    for (i = 0U; i < sizeof(data); i++)
    {
        data[i] = (uint8_t)(0x40U + i);
    }

    /* --- the memory protection of an ASIL partition deviates --------------- */
    setup();
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_OK);

    CHECK(grant_of(SHM_PARTITION_SAFETY) < ShM_PortPosix_GrantCount());
    ShM_PortPosix_CorruptGrant(grant_of(SHM_PARTITION_SAFETY));
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();

    /* it is reported and the partition is silent: nothing out, nothing in */
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_MEMPROT), 1U);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);
    (void)memset(buffer, 0xEE, BUF_SIZE);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_FAULT);
    CHECK_EQ(length, 0U);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_TORQUE_REQUEST, &state), SHM_E_FAULT);

    /* the state is kept: the main function does not leave it */
    ShM_PortPosix_CorruptGrant(grant_of(SHM_PARTITION_SAFETY));
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_FAULT);

    /* its reader keeps running and sees the timeout after the configured time */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    ShM_PortPosix_AdvanceTick(cfg(SHM_CH_VEHICLE_STATE)->timeoutTicks);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &state), SHM_E_OK);
    CHECK_EQ(state, SHM_CH_VALID);
    ShM_PortPosix_AdvanceTick(1U);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &state), SHM_E_OK);
    CHECK_EQ(state, SHM_CH_TIMEOUT);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_TIMEOUT);

    /* only a new initialisation ends the state */
    CHECK_EQ(trusted_init(), SHM_E_OK);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);

    /* --- a partition configured to report only ------------------------------ */
    setup();
    CHECK(grant_of(SHM_PARTITION_COM) < ShM_PortPosix_GrantCount());
    ShM_PortPosix_CorruptGrant(grant_of(SHM_PARTITION_COM));
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_MEMPROT), 1U);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_OK);
    CHECK_EQ(memcmp(buffer, data, sizeof(data)), 0);

    /* --- safe state requested by a supervision outside the stack ------------ */
    setup();
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_EnterSafeState(), SHM_E_OK);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_INTERNAL_FAULT), 1U);
    CHECK_EQ(ShM_PortPosix_EventTotal(), 1U);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_FAULT);
    ShM_MainFunction();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);

    /* asking again changes nothing */
    CHECK_EQ(ShM_EnterSafeState(), SHM_E_OK);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);

    /* the other partitions go on */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_OK);

    /* a caller that is no partition has no state to change */
    ShM_PortPosix_ClearEvents();
    as(SHM_PARTITION_INVALID);
    CHECK_EQ(ShM_EnterSafeState(), SHM_E_ACCESS);
    CHECK_EQ(ShM_PortPosix_EventCount(SHM_EVT_ACCESS_VIOLATION), 1U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);

    /* requested before the stack is started: the start-up decides */
    ShM_PortPosix_SetTrusted(true);
    CHECK_EQ(ShM_DeInit(), SHM_E_OK);
    ShM_PortPosix_SetTrusted(false);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);
    CHECK_EQ(ShM_EnterSafeState(), SHM_E_OK);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(trusted_init(), SHM_E_OK);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
}

int main(void)
{
    RUN("TC-01", "SSR-002", test_crc);
    RUN("TC-02", "SSR-012 CSR-011", test_code_distance);
    RUN("TC-03", "CSR-003", test_cmac_rfc4493);
    RUN("TC-04", "SSR-001 SSR-014 SSR-017 CSR-004 CSR-008 CSR-010", test_lifecycle);
    RUN("TC-05", "SSR-010 SSR-011 CSR-013", test_config_validation);
    RUN("TC-06", "FR-001 FR-005 SSR-007 SSR-017", test_state_roundtrip);
    RUN("TC-07", "SSR-001 SSR-016 CSR-001 CSR-012", test_access_control);
    RUN("TC-08", "SSR-009 CSR-005", test_parameters);
    RUN("TC-09", "SSR-002 SSR-007 CSR-008", test_single_bit_faults);
    RUN("TC-10", "SSR-003 SSR-009 CSR-005", test_masquerade_and_length);
    RUN("TC-11", "SSR-008 SSR-009 SSR-013", test_state_index_and_lock);
    RUN("TC-12", "FR-004 SSR-006 SSR-008 CSR-006 CSR-007", test_state_interleaving);
    RUN("TC-13", "SSR-004 CSR-004", test_replay_and_sequence);
    RUN("TC-14", "SSR-005 SSR-016", test_timeout);
    RUN("TC-15", "CSR-003 CSR-004 CSR-009 CSR-012", test_authentication);
    RUN("TC-16", "SSR-007 CSR-003", test_crypto_failure);
    RUN("TC-17", "FR-002 FR-005", test_queue_fifo);
    RUN("TC-18", "SSR-002 SSR-004 CSR-003", test_queue_corruption);
    RUN("TC-19", "SSR-009 SSR-013 CSR-005 CSR-007 CSR-012", test_queue_index_attacks);
    RUN("TC-20", "SSR-011 SSR-012 SSR-014 SSR-018", test_private_context_faults);
    RUN("TC-21", "SSR-001 SSR-013 SSR-019 CSR-002", test_guards_and_memprot);
    RUN("TC-41", "SSR-013 SSR-019", test_safe_state);

    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
