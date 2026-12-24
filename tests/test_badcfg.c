/**
 * @file    test_badcfg.c
 * @brief   Start-up with a configuration that violates a rule (SSR-010).
 *
 * The stack must refuse to start, must not touch the shared memory and must
 * stay in SHM_STATE_UNINIT so that every service is refused.
 */
#include "ShM.h"
#include "ShM_Port_Posix.h"
#include "test_util.h"

#define LEN     (8U)

static volatile uint32_t g_area[SHM_STATE_AREA_WORDS(LEN)];
static ShM_WriterCtxType g_writerCtx;
static ShM_ReaderCtxType g_readerCtx;
static ShM_PartitionStateType g_state0 = { { SHM_STATE_UNINIT, ~SHM_STATE_UNINIT }, { 0U, ~0U } };
static ShM_PartitionStateType g_state1 = { { SHM_STATE_UNINIT, ~SHM_STATE_UNINIT }, { 0U, ~0U } };

static const ShM_ReaderCfgType g_readers[] = { { 1U, &g_readerCtx } };

static const ShM_ChannelCfgType g_channels[] =
{
    {
        .dataId = 0x1UL,
        .kind = SHM_KIND_STATE,
        .sec = SHM_SEC_CRC,
        .maxLen = LEN,
        .depth = SHM_STATE_SLOTS,
        .maxReadRetries = 3U,
        .writer = 0U,
        .writerCtx = &g_writerCtx,
        .readers = g_readers,
        .numReaders = 1U,
        /* rule violated: the area is one word too small for the channel */
        .writerArea = { g_area, SHM_STATE_AREA_WORDS(LEN) - 1U },
        .readerArea = { NULL, 0U }
    }
};

static const ShM_PartitionCfgType g_partitions[] = { { &g_state0, SHM_REACTION_REPORT }, { &g_state1, SHM_REACTION_REPORT } };

const ShM_ConfigType ShM_Config = { g_channels, 1U, g_partitions, 2U };

static void test_invalid_configuration(void)
{
    uint8_t data[LEN] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    uint8_t buffer[LEN];
    uint32_t length;
    uint32_t i;

    ShM_PortPosix_Reset();
    ShM_PortPosix_SetCaller(0U);
    ShM_PortPosix_SetTrusted(true);

    for (i = 0U; i < SHM_STATE_AREA_WORDS(LEN); i++)
    {
        g_area[i] = 0xA5A5A5A5UL;
    }

    CHECK_EQ(ShM_Init(), SHM_E_CONFIG);
    CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);
    CHECK_EQ(ShM_Write(0U, data, LEN), SHM_E_UNINIT);
    ShM_PortPosix_SetCaller(1U);
    CHECK_EQ(ShM_Read(0U, buffer, LEN, &length), SHM_E_UNINIT);
    ShM_MainFunction();
    CHECK_EQ(ShM_DeInit(), SHM_E_CONFIG);

    for (i = 0U; i < SHM_STATE_AREA_WORDS(LEN); i++)
    {
        CHECK_EQ(g_area[i], 0xA5A5A5A5UL);
    }
}

int main(void)
{
    RUN("TC-22", "SSR-010 SSR-014", test_invalid_configuration);
    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
