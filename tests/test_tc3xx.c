/**
 * @file    test_tc3xx.c
 * @brief   Requirement based tests and fault injection for the AURIX TC3xx /
 *          AUTOSAR port, the freshness value manager (Fee) and the PduR
 *          adapter. Runs on the host against mocks of Os, Csm, Fee, PduR,
 *          Dem, IdsM and of the hardware accesses (tests/autosar_stubs).
 */
#include <string.h>
#include "ShM.h"
#include "ShM_Prv.h"
#include "ShM_Crc.h"
#include "ShM_Port.h"
#include "ShM_Lcfg.h"
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_FvM.h"
#include "ShM_FvM_Prv.h"
#include "ShM_PduR.h"
#include "ShM_PduR_Cfg.h"
#include "ShM_Integration.h"
#include "ShM_Cmac.h"
#include "PduR_ShM.h"
#include "Stubs.h"
#include "tc3xx_mpu_model.h"
#include "test_util.h"

#define BUF_SIZE            (128U)
#define STM0_TIM4           (0xF0001020U)
#define DLMU_ACCEN          (0xF880E208U)
#define DLMU_ACCEN_VALUE    (0x0000003FU)
#define ACCESS_R            ((AccessType)0x01U)
#define ACCESS_RW           ((AccessType)0x03U)
#define ACCESS_W            ((AccessType)0x02U)

static const uint8_t KEY_TORQUE[16] =
{
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F
};
static const uint8_t KEY_COMCMD[16] =
{
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F
};

static const ApplicationType APP_OF[SHM_NUM_PARTITIONS] = { OsApp_Safety, OsApp_Ctrl, OsApp_Com };

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */
static const ShM_ChannelCfgType *cfg(ShM_ChannelIdType channel)
{
    return &ShM_Config.channels[channel];
}

static ShM_Tc3xx_EventLatchType *latch(ShM_PartitionIdType partition)
{
    return ShM_Tc3xx_Config.partitions[partition].latch;
}

/* running task of a non-trusted OS-Application */
static void as(ShM_PartitionIdType partition)
{
    Stub_Os_SetContext(APP_OF[partition], false);
    MpuModel_Enter(partition);
}

/* start-up code before StartOS */
static void as_startup(void)
{
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    Stub_Hw_SetProtectionSet(0U);
}

/* task of the trusted OS-Application of the basic software */
static void as_bsw(void)
{
    Stub_Os_SetContext(OsApp_Bsw, true);
    Stub_Hw_SetProtectionSet(0U);
}

static void fill(uint8_t *data, uint32_t length, uint8_t seed)
{
    uint32_t i;

    for (i = 0U; i < length; i++)
    {
        data[i] = (uint8_t)(seed + i);
    }
}

static void grant_area(const ShM_AreaType *area, ShM_PartitionIdType owner,
                       ShM_PartitionIdType peer, bool peerOnly)
{
    const uint32_t size = area->words * 4U;

    if (!peerOnly)
    {
        Stub_Os_Grant(APP_OF[owner], area->base, size, ACCESS_RW);
    }

    Stub_Os_Grant(APP_OF[peer], area->base, size, ACCESS_R);
}

/* A private object the OS configuration "forgets": its owner cannot write it. */
static const void *g_notGranted;

static void grant_private(ShM_PartitionIdType owner, const void *object, uint32_t size)
{
    if (object != g_notGranted)
    {
        Stub_Os_Grant(APP_OF[owner], object, size, ACCESS_RW);
    }
}

/* The MPU configuration a correct OS configuration provides: the owner of an
 * area may read and write it, its peers may read it, nobody else anything.
 * Every partition may write its own private objects and nobody else's. */
static void os_config(void)
{
    uint32_t i;
    uint32_t r;

    Stub_Os_SetTaskApplication(Task_Safety_1ms, OsApp_Safety);
    Stub_Os_SetTaskApplication(Task_Safety_Background, OsApp_Safety);
    Stub_Os_SetTaskApplication(Task_Ctrl_1ms, OsApp_Ctrl);
    Stub_Os_SetTaskApplication(Task_Ctrl_Background, OsApp_Ctrl);
    Stub_Os_SetTaskApplication(Task_Com_5ms, OsApp_Com);
    Stub_Os_SetTaskApplication(Task_Com_Background, OsApp_Com);
    Stub_Os_SetTaskApplication(Task_Bsw_10ms, OsApp_Bsw);
    Stub_Os_SetIsrApplication(Isr_Com_Gateway, OsApp_Com);
    Stub_Os_ClearGrants();

    for (i = 0U; i < ShM_Config.numChannels; i++)
    {
        const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];

        for (r = 0U; r < ch->numReaders; r++)
        {
            grant_area(&ch->writerArea, ch->writer, ch->readers[r].partition, r != 0U);

            if (ch->kind == SHM_KIND_QUEUE)
            {
                grant_area(&ch->readerArea, ch->readers[r].partition, ch->writer, false);
            }

            grant_private(ch->readers[r].partition, ch->readers[r].ctx,
                          (uint32_t)sizeof(ShM_ReaderCtxType));
        }

        grant_private(ch->writer, ch->writerCtx, (uint32_t)sizeof(ShM_WriterCtxType));
    }

    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        grant_private((ShM_PartitionIdType)i, ShM_Config.partitions[i].state,
                      (uint32_t)sizeof(ShM_PartitionStateType));
    }

    /* and the memory protection registers of the core to match */
    MpuModel_Program();
}

static void fee_record(uint8_t *record, uint32_t trip)
{
    const uint32_t words[3] = { SHM_FVM_MAGIC, trip, ~trip };
    uint32_t crc;
    uint32_t i;

    for (i = 0U; i < 12U; i++)
    {
        record[i] = (uint8_t)(words[i / 4U] >> (8U * (i % 4U)));
    }

    crc = ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), record, 12U));

    for (i = 0U; i < 4U; i++)
    {
        record[12U + i] = (uint8_t)(crc >> (8U * i));
    }
}

static void fee_set(uint32_t block, uint32_t trip)
{
    uint8_t record[STUB_FEE_BLOCK_LEN];

    fee_record(record, trip);
    Stub_Fee_SetBlock(block, record, MEMIF_JOB_OK);
}

static uint32_t fee_trip(uint32_t block)
{
    const uint8_t *record = Stub_Fee_Block(block);

    return (uint32_t)record[4] | ((uint32_t)record[5] << 8U) | ((uint32_t)record[6] << 16U) |
           ((uint32_t)record[7] << 24U);
}

static uint32_t trip_counter(void)
{
    uint32 trip = 0U;

    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_OK);

    return (uint32_t)trip;
}

/* Everything the environment of ShM provides, without starting ShM. */
static void environment(void)
{
    Stub_Reset();
    os_config();
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_TorqueRequest_Generate, KEY_TORQUE);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_TorqueRequest_Verify, KEY_TORQUE);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_ComCommand_Generate, KEY_COMCMD);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_ComCommand_Verify, KEY_COMCMD);
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE;
    *Stub_Hw_Sfr(STM0_TIM4) = 1000U;
    fee_set(0U, 0U);
    fee_set(1U, 0U);
    as_startup();
}

static void clear_latches(void)
{
    uint32_t p;

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        (void)memset(latch((ShM_PartitionIdType)p), 0, sizeof(ShM_Tc3xx_EventLatchType));
    }

    (void)memset(ShM_Tc3xx_Config.privilegedLatch, 0, sizeof(ShM_Tc3xx_EventLatchType));
}

/* Start-up as in config/example_tc3xx/ShM_Integration.h. */
static void setup(void)
{
    environment();
    clear_latches();
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    as(SHM_PARTITION_SAFETY);
}

static bool took(ShM_Tc3xx_EventLatchType *from, ShM_EventType event, ShM_ChannelIdType expected)
{
    ShM_ChannelIdType channel = 0x1234U;
    const bool occurred = ShM_Tc3xx_TakeEvent(from, event, &channel);

    return occurred && (channel == expected);
}

/* The event occurred, for whatever channel; nothing else is left over. */
static bool took_any(ShM_Tc3xx_EventLatchType *from, ShM_EventType event)
{
    ShM_ChannelIdType channel = 0U;

    return ShM_Tc3xx_TakeEvent(from, event, &channel);
}

static uint32_t pending_total(const ShM_Tc3xx_EventLatchType *from)
{
    uint32_t total = 0U;
    uint32_t e;

    for (e = 0U; e < SHM_EVT_COUNT; e++)
    {
        total += (from->pending[e] != 0U) ? 1U : 0U;
    }

    return total;
}

static uint32_t pending_all(void)
{
    uint32_t total = pending_total(ShM_Tc3xx_Config.privilegedLatch);
    uint32_t p;

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        total += pending_total(latch((ShM_PartitionIdType)p));
    }

    return total;
}

/* ------------------------------------------------------------------------- */
/* TC-24 caller identity and trusted context                                 */
/* ------------------------------------------------------------------------- */
static void test_port_identity(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];

    setup();
    fill(data, sizeof(data), 1U);

    /* the partition is the OS-Application of the running task */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Port_GetCallerPartition(), SHM_PARTITION_SAFETY);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Port_GetCallerPartition(), SHM_PARTITION_CTRL);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Port_GetCallerPartition(), SHM_PARTITION_COM);

    /* an OS-Application that is not a ShM partition, and no application */
    as_bsw();
    CHECK_EQ(ShM_Port_GetCallerPartition(), SHM_PARTITION_INVALID);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_ACCESS);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    as_startup();
    CHECK_EQ(ShM_Port_GetCallerPartition(), SHM_PARTITION_INVALID);

    /* trusted = supervisor mode (PSW.IO == 2), nothing else */
    Stub_Os_SetContext(OsApp_Safety, true);
    CHECK(ShM_Port_IsTrustedContext());
    Stub_Os_SetContext(OsApp_Safety, false);
    CHECK(!ShM_Port_IsTrustedContext());
    Stub_Hw_SetPswRaw(true, 0x00000400U);       /* user-1 */
    CHECK(!ShM_Port_IsTrustedContext());
    Stub_Hw_SetPswRaw(true, 0x00000C00U);       /* reserved encoding */
    CHECK(!ShM_Port_IsTrustedContext());
    Stub_Hw_SetPswRaw(true, 0xFFFFF3FFU);       /* user-0, all other bits set */
    CHECK(!ShM_Port_IsTrustedContext());
    Stub_Hw_SetPswRaw(true, 0xFFFFFBFFU);       /* supervisor, all other bits set */
    CHECK(ShM_Port_IsTrustedContext());
    Stub_Hw_SetPswRaw(false, 0U);

    /* a partition cannot re-initialise or stop the module */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Init(), SHM_E_ACCESS);
    CHECK_EQ(ShM_DeInit(), SHM_E_ACCESS);
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_ACCESS_VIOLATION, SHM_CHANNEL_NONE));
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
}

/* ------------------------------------------------------------------------- */
/* TC-25 tick and atomic access                                              */
/* ------------------------------------------------------------------------- */
static void test_port_tick_atomic(void)
{
    volatile uint32_t word = 0U;
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    uint32_t before;

    setup();
    fill(data, sizeof(data), 3U);

    /* the tick is the content of the configured timer register */
    *Stub_Hw_Sfr(STM0_TIM4) = 0x12345678U;
    CHECK_EQ(ShM_Port_GetTick(), 0x12345678U);
    *Stub_Hw_Sfr(STM0_TIM4) = 0xFFFFFFFFU;
    CHECK_EQ(ShM_Port_GetTick(), 0xFFFFFFFFU);

    /* store and load are synchronised with DSYNC */
    before = Stub_Hw_DsyncCount();
    ShM_Port_AtomicStore32(&word, 0xCAFE0001U);
    CHECK_EQ(word, 0xCAFE0001U);
    CHECK_EQ(Stub_Hw_DsyncCount(), before + 1U);
    CHECK_EQ(ShM_Port_AtomicLoad32(&word), 0xCAFE0001U);
    CHECK_EQ(Stub_Hw_DsyncCount(), before + 2U);

    /* timeout supervision runs on the timer, also across its wrap */
    *Stub_Hw_Sfr(STM0_TIM4) = 0xFFFFFFF0U;
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_OK);
    *Stub_Hw_Sfr(STM0_TIM4) = 0xFFFFFFF0U + cfg(SHM_CH_VEHICLE_STATE)->timeoutTicks;
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_NO_NEW_DATA);
    *Stub_Hw_Sfr(STM0_TIM4) = 0xFFFFFFF1U + cfg(SHM_CH_VEHICLE_STATE)->timeoutTicks;
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_TIMEOUT);
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_TIMEOUT, SHM_CH_VEHICLE_STATE));

    /* 30 ms at 655.36 us per tick, rounded up */
    CHECK_EQ(cfg(SHM_CH_VEHICLE_STATE)->timeoutTicks, 46U);
}

/* ------------------------------------------------------------------------- */
/* TC-26 message authentication through Csm                                  */
/* ------------------------------------------------------------------------- */
static void test_port_mac(void)
{
    static const uint8_t header[20] = { 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U, 9U, 10U,
                                        11U, 12U, 13U, 14U, 15U, 16U, 17U, 18U, 19U, 20U };
    uint8_t data[40];
    uint8_t mac[SHM_MAC_LEN];
    uint8_t reference[SHM_MAC_LEN];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    uint32_t calls;
    uint32_t nth;
    ShM_CmacCtxType ctx;

    setup();
    fill(data, sizeof(data), 0x40U);

    /* generate with the job of the writer: CMAC over header || data */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_OK);
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_TorqueRequest_Generate);
    ShM_Cmac_Start(&ctx, KEY_TORQUE);
    ShM_Cmac_Update(&ctx, header, sizeof(header));
    ShM_Cmac_Update(&ctx, data, sizeof(data));
    ShM_Cmac_Finish(&ctx, reference);
    CHECK(memcmp(mac, reference, SHM_MAC_LEN) == 0);

    /* verify with the job of the reader, full tag length */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_OK);
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_TorqueRequest_Verify);
    CHECK_EQ(Stub_Csm_LastVerifyBits(), 128U);

    /* any modification is an authentication failure */
    mac[5] ^= 0x01U;
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_AUTH);
    mac[5] ^= 0x01U;
    data[7] ^= 0x80U;
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_AUTH);
    data[7] ^= 0x80U;
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header) - 1U, data,
                                sizeof(data), mac), SHM_E_AUTH);
    /* tag of another key */
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_COM_COMMAND, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_AUTH);

    /* a partition has only the jobs configured for it: no service call at all */
    calls = Stub_Csm_CallCount();
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_CRYPTO);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_CRYPTO);
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_CRYPTO);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_CRYPTO);
    CHECK_EQ(ShM_Port_MacGenerate(0x99U, header, sizeof(header), data, sizeof(data), mac),
             SHM_E_CRYPTO);
    as_bsw();
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_CRYPTO);
    CHECK_EQ(Stub_Csm_CallCount(), calls);

    /* failure of the crypto service in every step of the stream */
    for (nth = 1U; nth <= 3U; nth++)
    {
        as(SHM_PARTITION_CTRL);
        Stub_Csm_FailCall(nth, (nth == 2U) ? CRYPTO_E_BUSY : E_NOT_OK);
        CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                      sizeof(data), mac), SHM_E_CRYPTO);
        CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                      sizeof(data), mac), SHM_E_OK);
        as(SHM_PARTITION_SAFETY);
        Stub_Csm_FailCall(nth, (nth == 2U) ? CRYPTO_E_BUSY : E_NOT_OK);
        CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                    sizeof(data), mac), SHM_E_CRYPTO);
        CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                    sizeof(data), mac), SHM_E_OK);
    }

    /* a truncated tag from the service is not accepted */
    as(SHM_PARTITION_CTRL);
    Stub_Csm_SetMacLength(8U);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_CRYPTO);
    Stub_Csm_SetMacLength(16U);

    /* through the stack: authenticated channel CTRL -> SAFETY */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, data, SHM_LEN_TORQUE_REQUEST), SHM_E_OK);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_OK);
    CHECK_EQ(length, SHM_LEN_TORQUE_REQUEST);
    CHECK(memcmp(buffer, data, SHM_LEN_TORQUE_REQUEST) == 0);

    /* service failure while writing: nothing is published */
    as(SHM_PARTITION_CTRL);
    Stub_Csm_FailCall(1U, E_NOT_OK);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, data, SHM_LEN_TORQUE_REQUEST), SHM_E_CRYPTO);
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_CRYPTO, SHM_CH_TORQUE_REQUEST));
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_NO_NEW_DATA);

    /* writer and reader with different keys in the HSM */
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_TorqueRequest_Verify, KEY_COMCMD);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, data, SHM_LEN_TORQUE_REQUEST), SHM_E_OK);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_AUTH);
    CHECK_EQ(length, 0U);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_AUTH_FAIL, SHM_CH_TORQUE_REQUEST));
}

/* ------------------------------------------------------------------------- */
/* TC-27 location of the shared areas, protection registers, own rights      */
/* ------------------------------------------------------------------------- */
static void test_port_memprot(void)
{
    static const uint32_t goodSegments[] = { 0x1U, 0x3U, 0x4U, 0x5U, 0x6U, 0x7U, 0xBU };
    static const uint32_t badSegments[] = { 0x0U, 0x2U, 0x8U, 0x9U, 0xAU, 0xCU, 0xDU, 0xEU,
                                            0xFU, 0x10U, 0x1BU };
    const ShM_AreaType *area;
    uint32_t i;

    /* every segment that is global and not cached is accepted */
    for (i = 0U; i < (sizeof(goodSegments) / sizeof(goodSegments[0])); i++)
    {
        environment();
        Stub_Hw_SetSegment(goodSegments[i]);
        CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    }

    /* cached view, core local view, flash, peripherals: start-up is refused */
    for (i = 0U; i < (sizeof(badSegments) / sizeof(badSegments[0])); i++)
    {
        environment();
        clear_latches();
        Stub_Hw_SetSegmentOf(cfg(SHM_CH_DIAG_EVENT)->readerArea.base, badSegments[i]);
        CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_FAULT);
        CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CH_DIAG_EVENT));
        as(SHM_PARTITION_SAFETY);
        CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    }

    /* a protection register that deviates at start-up */
    environment();
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE | 0x40U;
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_FAULT);

    setup();
    area = &cfg(SHM_CH_VEHICLE_STATE)->writerArea;

    /* parameter checks of the port functions */
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY, area->base, area->words,
                                   SHM_ACCESS_RW), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_CTRL, area->base, area->words,
                                   SHM_ACCESS_RO), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtApply((ShM_PartitionIdType)SHM_NUM_PARTITIONS, area->base,
                                   area->words, SHM_ACCESS_RW), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY, area->base, area->words,
                                   (ShM_AccessType)0x00U), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY, area->base, 0U, SHM_ACCESS_RW),
             SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY, NULL, area->words, SHM_ACCESS_RW),
             SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY,
                                   (const volatile uint32_t *)((uintptr_t)area->base + 2U),
                                   area->words, SHM_ACCESS_RW), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtVerify((ShM_PartitionIdType)SHM_NUM_PARTITIONS, area->base,
                                    area->words, SHM_ACCESS_RW), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, area->base, area->words,
                                    (ShM_AccessType)0xFFU), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, NULL, area->words, SHM_ACCESS_RW),
             SHM_E_FAULT);

    /* the rights the OS grants are compared for every task and ISR */
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, area->base, area->words,
                                    SHM_ACCESS_RW), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, area->base, area->words,
                                    SHM_ACCESS_RO), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_COM, area->base, area->words,
                                    SHM_ACCESS_RO), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, area->base, area->words,
                                    SHM_ACCESS_RW), SHM_E_FAULT);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, area->base, area->words,
                                    SHM_ACCESS_RO), SHM_E_FAULT);
    /* one byte beyond the configured MPU range */
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, area->base, area->words + 1U,
                                    SHM_ACCESS_RW), SHM_E_FAULT);

    /* cyclic supervision: no finding with the correct configuration */
    for (i = 0U; i < SHM_NUM_PARTITIONS; i++)
    {
        as((ShM_PartitionIdType)i);
        ShM_MainFunction();
    }
    CHECK_EQ(pending_all(), 0U);

    /* the second task of the owner has lost its write access */
    Stub_Os_OverrideTask(Task_Safety_Background, true, ACCESS_R);
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    Stub_Os_OverrideTask(Task_Safety_Background, false, 0U);
    clear_latches();

    /* a reader can write the area of the writer */
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, ACCESS_RW);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    CHECK_EQ(pending_all(), 0U);
    Stub_Os_OverrideTask(Task_Ctrl_1ms, false, 0U);
    clear_latches();

    /* a reader cannot read, a writer can only write */
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, 0U);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_TORQUE_REQUEST));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, ACCESS_W);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_TORQUE_REQUEST));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, false, 0U);
    clear_latches();

    /* an ISR of the partition with too many rights */
    Stub_Os_OverrideIsr(Isr_Com_Gateway, true, ACCESS_RW);
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    Stub_Os_OverrideIsr(Isr_Com_Gateway, false, 0U);
    clear_latches();

    /* a protection register changes at run time */
    *Stub_Hw_Sfr(DLMU_ACCEN) = 0U;
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE;
    clear_latches();
    ShM_MainFunction();
    CHECK_EQ(pending_all(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-28 complete access matrix                                              */
/* ------------------------------------------------------------------------- */
static void test_port_isolation(void)
{
    const ShM_AreaType *diagW = &cfg(SHM_CH_DIAG_EVENT)->writerArea;
    const ShM_AreaType *diagR = &cfg(SHM_CH_DIAG_EVENT)->readerArea;
    uint32_t checks;

    setup();

    /* (6 areas + 3 partition states + 4 writer contexts + 5 reader contexts)
     * x (2 + 2 + 2 tasks + 1 ISR) */
    as(SHM_PARTITION_SAFETY);
    checks = Stub_Os_MemoryCheckCount();
    CHECK_EQ(ShM_Integration_CheckAfterStartOs(), SHM_E_OK);
    CHECK_EQ(Stub_Os_MemoryCheckCount() - checks, 126U);
    CHECK_EQ(pending_all(), 0U);

    /* --- private objects: counters of the replay protection, ring positions,
     * redundant variables, module state --------------------------------- */

    /* the untrusted writer of COM_COMMAND can write the context of its reader */
    Stub_Os_Grant(OsApp_Com, cfg(SHM_CH_COM_COMMAND)->readers[0].ctx,
                  (uint32_t)sizeof(ShM_ReaderCtxType), ACCESS_RW);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    CHECK_EQ(pending_all(), 0U);

    /* a reader can write the context of the writer */
    os_config();
    Stub_Os_Grant(OsApp_Com, cfg(SHM_CH_VEHICLE_STATE)->writerCtx,
                  (uint32_t)sizeof(ShM_WriterCtxType), ACCESS_W);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    CHECK_EQ(pending_all(), 0U);

    /* the owner cannot write its own context */
    g_notGranted = cfg(SHM_CH_TORQUE_REQUEST)->writerCtx;
    os_config();
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_TORQUE_REQUEST));
    CHECK_EQ(pending_all(), 0U);
    g_notGranted = NULL;

    /* another partition can write the module state of a partition */
    os_config();
    Stub_Os_Grant(OsApp_Ctrl, ShM_Config.partitions[SHM_PARTITION_SAFETY].state,
                  (uint32_t)sizeof(ShM_PartitionStateType), ACCESS_RW);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    CHECK_EQ(pending_all(), 0U);

    /* read access to a foreign private object is no finding: it holds no
     * payload (read isolation concerns the shared areas) */
    os_config();
    Stub_Os_Grant(OsApp_Com, ShM_Config.partitions[SHM_PARTITION_SAFETY].state,
                  (uint32_t)sizeof(ShM_PartitionStateType), ACCESS_R);
    Stub_Os_Grant(OsApp_Ctrl, cfg(SHM_CH_COM_COMMAND)->readers[0].ctx,
                  (uint32_t)sizeof(ShM_ReaderCtxType), ACCESS_R);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);
    CHECK_EQ(pending_all(), 0U);
    os_config();

    /* --- shared areas ------------------------------------------------------ */

    /* a partition without relation to the channel can read the area */
    Stub_Os_Grant(OsApp_Ctrl, diagW->base, diagW->words * 4U, ACCESS_R);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_DIAG_EVENT));
    CHECK_EQ(pending_all(), 0U);

    /* ... or write it */
    os_config();
    Stub_Os_Grant(OsApp_Ctrl, diagW->base, diagW->words * 4U, ACCESS_W);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_DIAG_EVENT));

    /* the writer of a queue can write the area of the reader (tail index) */
    os_config();
    Stub_Os_Grant(OsApp_Safety, diagR->base, diagR->words * 4U, ACCESS_RW);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_DIAG_EVENT));

    /* only one task of a partition deviates */
    os_config();
    Stub_Os_OverrideTask(Task_Com_Background, true, ACCESS_RW);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    Stub_Os_OverrideTask(Task_Com_Background, false, 0U);
    clear_latches();

    /* an area moved into the cached address range after start-up */
    Stub_Hw_SetSegmentOf(diagR->base, 0x9U);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_DIAG_EVENT));
    Stub_Hw_SetSegmentOf(diagR->base, 0xBU);

    /* protection register: module level event; a privileged caller reports
     * into the latch of the privileged callers */
    *Stub_Hw_Sfr(DLMU_ACCEN) = 0x7FU;
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    CHECK_EQ(pending_all(), 0U);
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE;
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);
}

/* ------------------------------------------------------------------------- */
/* TC-29 event latch and forwarding to Dem / IdsM                            */
/* ------------------------------------------------------------------------- */
static void test_port_events(void)
{
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    ShM_ChannelIdType channel = 0U;
    uint32_t event;

    setup();
    fill(data, sizeof(data), 9U);

    /* a rejected call latches the event in the partition of the caller and
     * calls neither Dem nor IdsM */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_ACCESS);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_ACCESS);
    CHECK_EQ(latch(SHM_PARTITION_COM)->count[SHM_EVT_ACCESS_VIOLATION], 2U);
    CHECK_EQ(pending_total(latch(SHM_PARTITION_COM)), 1U);
    CHECK_EQ(pending_total(latch(SHM_PARTITION_SAFETY)), 0U);
    CHECK_EQ(Stub_Dem_Total() + Stub_IdsM_Total(), 0U);

    /* corrupted data on the receiver side */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    cfg(SHM_CH_VEHICLE_STATE)->writerArea.base[SHM_AREA_W_SLOTS + SHM_SLOT_W_PAYLOAD +
                                               SHM_SLOT_WORDS(SHM_LEN_VEHICLE_STATE)] ^= 0x4U;
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, BUF_SIZE, &length), SHM_E_INTEGRITY);
    CHECK_EQ(Stub_Dem_Total() + Stub_IdsM_Total(), 0U);

    /* dispatching in the partition forwards and clears */
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_AccessViolation), 1U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_Manipulation), 1U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_DataIntegrity), 1U);
    CHECK_EQ(Stub_Dem_Total(), 1U);
    CHECK_EQ(Stub_IdsM_Total(), 2U);
    /* context data of the last security event: event, partition, channel */
    CHECK_EQ(Stub_IdsM_LastContext()[0], SHM_EVT_INTEGRITY);
    CHECK_EQ(Stub_IdsM_LastContext()[1], SHM_PARTITION_COM);
    CHECK_EQ(Stub_IdsM_LastContext()[2], 0U);
    CHECK_EQ(Stub_IdsM_LastContext()[3], SHM_CH_VEHICLE_STATE);
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(Stub_Dem_Total(), 1U);
    CHECK_EQ(Stub_IdsM_Total(), 2U);

    /* taking an event: once, with its channel */
    ShM_Port_ReportEvent(SHM_CH_DIAG_EVENT, SHM_EVT_GUARD);
    CHECK(!ShM_Tc3xx_TakeEvent(NULL, SHM_EVT_GUARD, &channel));
    CHECK(!ShM_Tc3xx_TakeEvent(latch(SHM_PARTITION_COM), SHM_EVT_GUARD, NULL));
    CHECK(!ShM_Tc3xx_TakeEvent(latch(SHM_PARTITION_COM), (ShM_EventType)SHM_EVT_COUNT,
                               &channel));
    CHECK(!ShM_Tc3xx_TakeEvent(latch(SHM_PARTITION_COM), SHM_EVT_TIMEOUT, &channel));
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_GUARD, SHM_CH_DIAG_EVENT));
    CHECK(!ShM_Tc3xx_TakeEvent(latch(SHM_PARTITION_COM), SHM_EVT_GUARD, &channel));

    /* the statistics counter saturates, an unknown event is ignored */
    latch(SHM_PARTITION_COM)->count[SHM_EVT_GUARD] = 0xFFFFFFFFU;
    ShM_Port_ReportEvent(SHM_CH_DIAG_EVENT, SHM_EVT_GUARD);
    CHECK_EQ(latch(SHM_PARTITION_COM)->count[SHM_EVT_GUARD], 0xFFFFFFFFU);
    clear_latches();
    ShM_Port_ReportEvent(SHM_CH_DIAG_EVENT, (ShM_EventType)SHM_EVT_COUNT);
    CHECK_EQ(pending_all(), 0U);

    /* a caller that is no partition has no latch */
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Port_ReportEvent(SHM_CH_DIAG_EVENT, SHM_EVT_GUARD);
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(Stub_Dem_Total(), 1U);

    /* privileged callers: own latch, no OS service, dispatched by a trusted task */
    as_startup();
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK_EQ(pending_total(ShM_Tc3xx_Config.privilegedLatch), 1U);
    as(SHM_PARTITION_COM);
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(pending_total(ShM_Tc3xx_Config.privilegedLatch), 1U);
    as_bsw();
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_InternalFault), 1U);
    CHECK_EQ(Stub_IdsM_LastContext()[0], SHM_EVT_INTERNAL_FAULT);
    CHECK_EQ(Stub_IdsM_LastContext()[1], SHM_PARTITION_INVALID);
    CHECK_EQ(Stub_IdsM_LastContext()[2], 0xFFU);
    CHECK_EQ(Stub_IdsM_LastContext()[3], 0xFFU);

    /* mapping of all events: 11 of 12 to Dem, 10 of 12 to IdsM */
    environment();
    clear_latches();
    as(SHM_PARTITION_CTRL);
    for (event = 1U; event < SHM_EVT_COUNT; event++)
    {
        ShM_Port_ReportEvent(SHM_CH_TORQUE_REQUEST, (ShM_EventType)event);
    }
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(Stub_Dem_Total(), 11U);
    CHECK_EQ(Stub_IdsM_Total(), 10U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_Communication), 3U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), 3U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_Crypto), 1U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_Replay), 2U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_AuthenticationFailed), 1U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_Isolation), 3U);
    ShM_Tc3xx_Cbk_Event(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, (ShM_EventType)SHM_EVT_COUNT);
    CHECK_EQ(Stub_Dem_Total(), 11U);
    CHECK_EQ(Stub_IdsM_Total(), 10U);
}

/* ------------------------------------------------------------------------- */
/* TC-30 trip counter: monotonic over starts, redundant storage              */
/* ------------------------------------------------------------------------- */
static void test_fvm_trip(void)
{
    uint32_t start;
    uint32_t previous = 0U;

    environment();

    /* every start: a higher value, stored before it is handed out */
    for (start = 1U; start <= 6U; start++)
    {
        const uint32_t writes = Stub_Fee_WriteCount();

        CHECK_EQ(ShM_FvM_Init(), E_OK);
        CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_READY);
        CHECK_EQ(trip_counter(), start);
        CHECK(trip_counter() > previous);
        previous = trip_counter();
        CHECK_EQ(Stub_Fee_WriteCount(), writes + 1U);
        /* the blocks alternate, the other one still holds the previous value */
        CHECK_EQ(fee_trip(start % 2U), start);
        CHECK_EQ(fee_trip((start + 1U) % 2U), start - 1U);
        CHECK_EQ(Stub_Fee_BlockState(0U), MEMIF_JOB_OK);
        CHECK_EQ(Stub_Fee_BlockState(1U), MEMIF_JOB_OK);
    }
    /* the memory stack below Fee was driven */
    CHECK(Stub_Fee_FlsMainCount() > 0U);
    CHECK_EQ(Stub_Fee_CancelCount(), 0U);

    /* it is the epoch of ShM, and it is handed out once: a second
     * initialisation in the same power cycle must not get the same value */
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_READY);
    CHECK_EQ(ShM_Port_GetEpoch(), 6U);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_USED);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(trip_counter(), 6U);                       /* still readable */
    {
        uint32 taken = 77U;

        CHECK_EQ(ShM_FvM_TakeTripCounter(&taken), E_NOT_OK);
        CHECK_EQ(taken, 0U);
        CHECK_EQ(ShM_FvM_TakeTripCounter(NULL_PTR), E_NOT_OK);
        /* the next start-up sequence provides a new one */
        CHECK_EQ(ShM_FvM_Init(), E_OK);
        CHECK_EQ(ShM_FvM_TakeTripCounter(&taken), E_OK);
        CHECK_EQ(taken, 7U);
    }

    /* One block lost, e.g. by an interrupted write of an earlier start. The
     * lost record may have been the newer one, i.e. the trip counter that
     * was already used: the counter continues two above the survivor. */
    environment();
    fee_set(0U, 5U);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INCONSISTENT);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 7U);
    CHECK_EQ(fee_trip(0U), 5U);
    CHECK_EQ(fee_trip(1U), 7U);
    /* both records are back: the next start counts by one again */
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 8U);
    CHECK_EQ(fee_trip(0U), 8U);
    CHECK_EQ(fee_trip(1U), 7U);

    environment();
    Stub_Fee_SetBlock(0U, NULL, MEMIF_BLOCK_INVALID);
    fee_set(1U, 7U);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 9U);
    CHECK_EQ(fee_trip(0U), 9U);
    CHECK_EQ(fee_trip(1U), 7U);

    /* The newer block held the trip counter of the last start (41) and its
     * content is corrupted (read job ok): 41 must not be used again. */
    environment();
    fee_set(0U, 40U);
    fee_set(1U, 41U);
    {
        uint8_t record[STUB_FEE_BLOCK_LEN];

        (void)memcpy(record, Stub_Fee_Block(1U), sizeof(record));
        record[4] ^= 0x01U;
        Stub_Fee_SetBlock(1U, record, MEMIF_JOB_OK);
    }
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 42U);
    CHECK_EQ(fee_trip(0U), 40U);
    CHECK_EQ(fee_trip(1U), 42U);

    /* only the CRC of the newer block is wrong */
    environment();
    fee_set(0U, 40U);
    fee_set(1U, 41U);
    {
        uint8_t record[STUB_FEE_BLOCK_LEN];

        (void)memcpy(record, Stub_Fee_Block(1U), sizeof(record));
        record[13] ^= 0x80U;
        Stub_Fee_SetBlock(1U, record, MEMIF_JOB_OK);
    }
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 42U);

    /* wrong magic, wrong inverse value (each with a matching CRC), value
     * beyond 24 bit: not a record */
    environment();
    fee_set(0U, 9U);
    {
        uint8_t record[STUB_FEE_BLOCK_LEN];
        uint32_t crc;
        uint32_t i;

        fee_record(record, 500U);
        record[0] ^= 0x01U;
        crc = ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), record, 12U));
        for (i = 0U; i < 4U; i++)
        {
            record[12U + i] = (uint8_t)(crc >> (8U * i));
        }
        Stub_Fee_SetBlock(1U, record, MEMIF_JOB_OK);
        CHECK_EQ(ShM_FvM_Init(), E_OK);
        CHECK_EQ(trip_counter(), 11U);

        fee_set(0U, 9U);
        fee_record(record, 500U);
        record[8] ^= 0x01U;
        crc = ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), record, 12U));
        for (i = 0U; i < 4U; i++)
        {
            record[12U + i] = (uint8_t)(crc >> (8U * i));
        }
        Stub_Fee_SetBlock(1U, record, MEMIF_JOB_OK);
        CHECK_EQ(ShM_FvM_Init(), E_OK);
        CHECK_EQ(trip_counter(), 11U);

        fee_set(0U, 9U);
        fee_set(1U, 0x01000000U);
        CHECK_EQ(ShM_FvM_Init(), E_OK);
        CHECK_EQ(trip_counter(), 11U);
    }

    /* power fails while the new value is written: the start has no trip
     * counter, the last used value survives, the next start goes on */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_FailJob(STUB_FEE_OP_WRITE, 1U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(Stub_Fee_BlockState(0U), MEMIF_BLOCK_INCONSISTENT);
    CHECK_EQ(fee_trip(1U), 5U);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 7U);
    CHECK_EQ(fee_trip(0U), 7U);

    /* the write is reported as done, but the stored data differs */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_CorruptWrite(1U);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 7U);

    /* the write is reported as done, but the block still holds the old record */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_LoseWrite(1U);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 6U);

    /* the read back of the new value fails */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 3U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);

    /* one block cannot be read at all: it is rewritten */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 1U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 7U);
    CHECK_EQ(fee_trip(0U), 7U);

    /* ... also if it is the one with the newer record: the trip counter of
     * the last start (5) is not used again */
    environment();
    fee_set(0U, 4U);
    fee_set(1U, 5U);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 2U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), 6U);
    CHECK_EQ(fee_trip(0U), 4U);
    CHECK_EQ(fee_trip(1U), 6U);
}

/* ------------------------------------------------------------------------- */
/* TC-31 trip counter: fail closed                                           */
/* ------------------------------------------------------------------------- */
static void test_fvm_failures(void)
{
    uint32 trip = 77U;
    uint32_t writes;

    /* new data flash: no freshness, ShM does not start */
    environment();
    clear_latches();
    Stub_Fee_SetBlock(0U, NULL, MEMIF_BLOCK_INVALID);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INCONSISTENT);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_NOT_PROVISIONED);
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    CHECK_EQ(trip, 0U);
    CHECK_EQ(ShM_FvM_GetTripCounter(NULL_PTR), E_NOT_OK);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(Stub_Fee_WriteCount(), 0U);
    CHECK_EQ(ShM_Init(), SHM_E_FAULT);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_INTERNAL_FAULT, SHM_CHANNEL_NONE));
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_FAULT);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    as_startup();

    /* provisioning writes the first record into both blocks */
    CHECK_EQ(ShM_FvM_Provision(), E_OK);
    CHECK_EQ(Stub_Fee_WriteCount(), 2U);
    CHECK_EQ(fee_trip(0U), 0U);
    CHECK_EQ(fee_trip(1U), 0U);
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    CHECK_EQ(trip_counter(), 1U);

    /* ... and never lowers an existing counter */
    writes = Stub_Fee_WriteCount();
    CHECK_EQ(ShM_FvM_Provision(), E_NOT_OK);
    environment();
    fee_set(0U, 300U);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INVALID);
    CHECK_EQ(ShM_FvM_Provision(), E_NOT_OK);
    CHECK_EQ(fee_trip(0U), 300U);
    CHECK_EQ(Stub_Fee_WriteCount(), 0U);
    CHECK(writes > 0U);

    /* provisioning with a memory stack that fails */
    environment();
    Stub_Fee_SetBlock(0U, NULL, MEMIF_BLOCK_INVALID);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INVALID);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 2U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Provision(), E_NOT_OK);
    Stub_Fee_FailJob(STUB_FEE_OP_WRITE, 1U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Provision(), E_NOT_OK);
    Stub_Fee_SetBlock(0U, NULL, MEMIF_BLOCK_INVALID);
    Stub_Fee_FailJob(STUB_FEE_OP_WRITE, 2U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Provision(), E_NOT_OK);

    /* Fee does not accept the read requests (busy or not initialised) */
    environment();
    Stub_Fee_RejectRequest(STUB_FEE_OP_READ, 1U);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 1U, MEMIF_JOB_FAILED);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);
    CHECK_EQ(Stub_Fee_WriteCount(), 0U);

    /* ... or the write request */
    environment();
    Stub_Fee_RejectRequest(STUB_FEE_OP_WRITE, 1U);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);

    /* a read job that is cancelled by somebody else */
    environment();
    Stub_Fee_SetBlock(0U, NULL, MEMIF_BLOCK_INVALID);
    Stub_Fee_FailJob(STUB_FEE_OP_READ, 2U, MEMIF_JOB_CANCELED);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);

    /* a job that never ends is cancelled after the configured bound */
    environment();
    Stub_Fee_SetJobCycles(SHM_FVM_MAX_POLL_CYCLES + 1U);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_MEM_ERROR);
    CHECK_EQ(Stub_Fee_CancelCount(), 2U);
    CHECK_EQ(Fee_GetStatus(), MEMIF_IDLE);
    /* exactly at the bound the job still completes */
    environment();
    Stub_Fee_SetJobCycles(SHM_FVM_MAX_POLL_CYCLES);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(Stub_Fee_CancelCount(), 0U);

    /* end of life of the counter: no wrap */
    environment();
    fee_set(0U, SHM_FVM_TRIP_MAX - 1U);
    fee_set(1U, SHM_FVM_TRIP_MAX - 2U);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), SHM_FVM_TRIP_MAX);
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_FAULT);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_EXHAUSTED);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    CHECK_EQ(Stub_Fee_WriteCount(), 1U);

    /* with one record left the counter advances by two: the last value that
     * can be reached ... */
    environment();
    fee_set(0U, SHM_FVM_TRIP_MAX - 2U);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INCONSISTENT);
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    CHECK_EQ(trip_counter(), SHM_FVM_TRIP_MAX);
    /* ... and one that cannot */
    environment();
    fee_set(0U, SHM_FVM_TRIP_MAX - 1U);
    Stub_Fee_SetBlock(1U, NULL, MEMIF_BLOCK_INCONSISTENT);
    CHECK_EQ(ShM_FvM_Init(), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_EXHAUSTED);
    CHECK_EQ(Stub_Fee_WriteCount(), 0U);

    /* corruption of the value in RAM is detected */
    environment();
    CHECK_EQ(ShM_FvM_Init(), E_OK);
    ShM_FvM_State.trip.v ^= 0x2U;
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    ShM_FvM_State.trip.v ^= 0x2U;
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_OK);
    ShM_FvM_State.status.n ^= 0x1U;
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_UNINIT);
    ShM_FvM_State.status.n ^= 0x1U;
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_READY);
    ShM_FvM_State.trip.v = 0U;
    ShM_FvM_State.trip.n = 0xFFFFFFFFU;
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    ShM_FvM_State.trip.v = SHM_FVM_TRIP_MAX + 1U;
    ShM_FvM_State.trip.n = ~(SHM_FVM_TRIP_MAX + 1U);
    CHECK_EQ(ShM_FvM_GetTripCounter(&trip), E_NOT_OK);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-32 PduR adapter: transmission                                          */
/* ------------------------------------------------------------------------- */
static void test_pdur_tx(void)
{
    uint8_t command[SHM_LEN_COM_COMMAND];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    uint32_t i;
    PduInfoType info;

    setup();
    fill(command, sizeof(command), 0x60U);
    info.SduDataPtr = command;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength = 12U;

    /* the PDU is written to the channel; the confirmation follows in the
     * main function of the partition, once */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_OK);
    CHECK_EQ(Stub_PduR_TxConfCount(), 0U);
    as(SHM_PARTITION_SAFETY);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 0U);
    as(SHM_PARTITION_COM);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U);
    CHECK_EQ(Stub_PduR_LastTxConfId(), PduRConf_PduRDestPdu_ShM_ComCommand_Tx);
    CHECK_EQ(Stub_PduR_LastTxConfResult(), E_OK);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U);

    /* the receiver gets it authenticated */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_COM_COMMAND, buffer, BUF_SIZE, &length), SHM_E_OK);
    CHECK_EQ(length, 12U);
    CHECK(memcmp(buffer, command, 12U) == 0);

    /* a PDU without confirmation */
    as(SHM_PARTITION_COM);
    info.SduLength = SHM_LEN_COM_COMMAND;
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommandUnconfirmed, &info), E_OK);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_COM_COMMAND, buffer, BUF_SIZE, &length), SHM_E_OK);
    CHECK_EQ(length, SHM_LEN_COM_COMMAND);

    /* rejected requests: E_NOT_OK and no confirmation */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Transmit((PduIdType)SHM_PDUR_NUM_TX_PDUS, &info), E_NOT_OK);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, NULL_PTR), E_NOT_OK);
    info.SduDataPtr = NULL_PTR;
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    info.SduDataPtr = command;
    info.SduLength = 0U;
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    info.SduLength = SHM_LEN_COM_COMMAND + 1U;
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    info.SduLength = 8U;
    /* called in a partition that is not the writer of the channel */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_ACCESS_VIOLATION, SHM_CH_COM_COMMAND));
    /* crypto service fails */
    as(SHM_PARTITION_COM);
    Stub_Csm_FailCall(2U, E_NOT_OK);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U);

    /* several PDUs between two main function calls: one confirmation for
     * each accepted PDU, none for the one the full queue refused */
    for (i = 0U; i < SHM_DEPTH_COM_COMMAND; i++)
    {
        CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_OK);
    }
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_NOT_OK);
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U + SHM_DEPTH_COM_COMMAND);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 1U + SHM_DEPTH_COM_COMMAND);

    /* confirmed and unconfirmed PDUs mixed in the same queue */
    as(SHM_PARTITION_SAFETY);
    for (i = 0U; i < SHM_DEPTH_COM_COMMAND; i++)
    {
        CHECK_EQ(ShM_Read(SHM_CH_COM_COMMAND, buffer, BUF_SIZE, &length), SHM_E_OK);
    }
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_OK);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommandUnconfirmed, &info), E_OK);
    CHECK_EQ(ShM_Transmit(ShMConf_ShMTxPdu_ComCommand, &info), E_OK);
    ShM_PduR_MainFunctionTx();
    CHECK_EQ(Stub_PduR_TxConfCount(), 3U + SHM_DEPTH_COM_COMMAND);
    CHECK_EQ(Stub_PduR_LastTxConfId(), PduRConf_PduRDestPdu_ShM_ComCommand_Tx);
}

/* ------------------------------------------------------------------------- */
/* TC-33 PduR adapter: reception                                             */
/* ------------------------------------------------------------------------- */
static void test_pdur_rx(void)
{
    uint8_t state[SHM_LEN_VEHICLE_STATE];
    uint8_t event[SHM_LEN_DIAG_EVENT];
    ShM_ChannelStateType channelState = 0U;
    uint32_t i;

    setup();
    fill(state, sizeof(state), 0x80U);

    /* nothing written: nothing indicated */
    as(SHM_PARTITION_COM);
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 0U);

    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, state, sizeof(state)), SHM_E_OK);
    for (i = 0U; i < 3U; i++)
    {
        fill(event, sizeof(event), (uint8_t)(0x10U * (i + 1U)));
        CHECK_EQ(ShM_Write(SHM_CH_DIAG_EVENT, event, 8U + i), SHM_E_OK);
    }

    /* only the partition that owns the receive PDUs polls them */
    ShM_PduR_MainFunctionRx();
    as(SHM_PARTITION_CTRL);
    ShM_PduR_MainFunctionRx();
    as_bsw();
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 0U);
    CHECK_EQ(pending_all(), 0U);

    /* first cycle: two queued events (limit per cycle), then the state */
    as(SHM_PARTITION_COM);
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 3U);
    CHECK_EQ(Stub_PduR_Rx(0U)->id, PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx);
    CHECK_EQ(Stub_PduR_Rx(0U)->length, 8U);
    CHECK_EQ(Stub_PduR_Rx(0U)->data[0], 0x10U);
    CHECK(!Stub_PduR_Rx(0U)->hasMetaData);
    CHECK_EQ(Stub_PduR_Rx(1U)->id, PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx);
    CHECK_EQ(Stub_PduR_Rx(1U)->length, 9U);
    CHECK_EQ(Stub_PduR_Rx(1U)->data[0], 0x20U);
    CHECK_EQ(Stub_PduR_Rx(2U)->id, PduRConf_PduRSrcPdu_ShM_VehicleState_Rx);
    CHECK_EQ(Stub_PduR_Rx(2U)->length, SHM_LEN_VEHICLE_STATE);
    CHECK(memcmp(Stub_PduR_Rx(2U)->data, state, sizeof(state)) == 0);

    /* second cycle: the remaining event; the unchanged state is not repeated */
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 4U);
    CHECK_EQ(Stub_PduR_Rx(3U)->id, PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx);
    CHECK_EQ(Stub_PduR_Rx(3U)->length, 10U);
    CHECK_EQ(Stub_PduR_Rx(3U)->data[0], 0x30U);
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 4U);

    /* corrupted data is not indicated */
    Stub_PduR_Clear();
    as(SHM_PARTITION_SAFETY);
    state[0] ^= 0xFFU;
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, state, sizeof(state)), SHM_E_OK);
    CHECK_EQ(ShM_Write(SHM_CH_DIAG_EVENT, event, 8U), SHM_E_OK);
    for (i = 0U; i < cfg(SHM_CH_VEHICLE_STATE)->writerArea.words; i++)
    {
        if ((i != SHM_AREA_W_GUARD_LO) && (i != SHM_AREA_W_INDEX) &&
            (i != (cfg(SHM_CH_VEHICLE_STATE)->writerArea.words - 1U)))
        {
            cfg(SHM_CH_VEHICLE_STATE)->writerArea.base[i] ^= 0x00010000U;
        }
    }
    as(SHM_PARTITION_COM);
    ShM_PduR_MainFunctionRx();
    CHECK_EQ(Stub_PduR_RxCount(), 1U);
    CHECK_EQ(Stub_PduR_Rx(0U)->id, PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &channelState), SHM_E_OK);
    CHECK_EQ(channelState, SHM_CH_ERROR);
    CHECK(pending_total(latch(SHM_PARTITION_COM)) > 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-34 start-up sequence and freshness across a restart                    */
/* ------------------------------------------------------------------------- */
static void test_system_restart_replay(void)
{
    const ShM_AreaType *area = &cfg(SHM_CH_TORQUE_REQUEST)->writerArea;
    uint32_t recorded[SHM_STATE_AREA_WORDS(SHM_LEN_TORQUE_REQUEST)];
    uint8_t torque[SHM_LEN_TORQUE_REQUEST];
    uint8_t buffer[BUF_SIZE];
    uint32_t length = 0U;
    uint32_t slot;
    uint32_t i;

    /* start 1 */
    setup();
    fill(torque, sizeof(torque), 0x55U);
    CHECK_EQ(trip_counter(), 1U);
    CHECK_EQ(ShM_Integration_CheckAfterStartOs(), SHM_E_OK);

    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, torque, sizeof(torque)), SHM_E_OK);
    ShM_Integration_Task_Ctrl_1ms();
    ShM_Integration_Task_Ctrl_Background();
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_OK);
    ShM_Integration_Task_Safety_1ms();
    ShM_Integration_Task_Safety_Background();
    as(SHM_PARTITION_COM);
    ShM_Integration_Task_Com_5ms();
    ShM_Integration_Task_Com_Background();
    as_bsw();
    ShM_Integration_Task_Bsw_10ms();
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(Stub_Dem_Total() + Stub_IdsM_Total(), 0U);

    /* freshness value in the shared memory: trip counter | message counter */
    slot = SHM_AREA_W_SLOTS +
           (area->base[SHM_AREA_W_INDEX] * SHM_SLOT_WORDS(SHM_LEN_TORQUE_REQUEST));
    CHECK_EQ(area->base[slot + SHM_SLOT_W_CTR_HI] >> 8U, 1U);
    CHECK_EQ(area->base[slot + SHM_SLOT_W_CTR_HI] & 0xFFU, 0U);
    CHECK_EQ(area->base[slot + SHM_SLOT_W_CTR_LO], 1U);

    /* an attacker records the authentic message of this trip */
    for (i = 0U; i < area->words; i++)
    {
        recorded[i] = area->base[i];
    }

    /* start 2: new trip counter from the data flash */
    as_startup();
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    CHECK_EQ(trip_counter(), 2U);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, torque, sizeof(torque)), SHM_E_OK);
    slot = SHM_AREA_W_SLOTS +
           (area->base[SHM_AREA_W_INDEX] * SHM_SLOT_WORDS(SHM_LEN_TORQUE_REQUEST));
    CHECK_EQ(area->base[slot + SHM_SLOT_W_CTR_HI] >> 8U, 2U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_OK);

    /* ... and plays the recording of trip 1: MAC is valid, freshness is not */
    for (i = 0U; i < area->words; i++)
    {
        area->base[i] = recorded[i];
    }
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_SEQUENCE);
    CHECK_EQ(length, 0U);
    CHECK_EQ(pending_total(latch(SHM_PARTITION_SAFETY)), 1U);
    /* every partition forwards its own events: SAFETY ... */
    ShM_Integration_Task_Safety_Background();
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_Replay), 1U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_Communication), 1U);
    /* ... and CTRL, which tries to read a channel it has no access to */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_CH_COM_COMMAND, buffer, BUF_SIZE, &length), SHM_E_ACCESS);
    CHECK_EQ(pending_total(latch(SHM_PARTITION_CTRL)), 1U);
    ShM_Integration_Task_Ctrl_Background();
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_AccessViolation), 1U);

    /* a second initialisation without a new trip counter gets no epoch: the
     * counters cannot restart at values that were already used */
    as_startup();
    CHECK_EQ(ShM_Init(), SHM_E_FAULT);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    clear_latches();

    /* the same recording directly after a start, before the writer has sent */
    as_startup();
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    CHECK_EQ(trip_counter(), 3U);
    for (i = 0U; i < area->words; i++)
    {
        area->base[i] = recorded[i];
    }
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_SEQUENCE);

    /* a start without trip counter leaves every partition without service */
    as_startup();
    Stub_Fee_RejectRequest(STUB_FEE_OP_WRITE, 1U);
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_FAULT);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, torque, sizeof(torque)), SHM_E_FAULT);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Read(SHM_CH_TORQUE_REQUEST, buffer, BUF_SIZE, &length), SHM_E_FAULT);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
}

/* ------------------------------------------------------------------------- */
/* Memory protection registers of the core                                   */
/* ------------------------------------------------------------------------- */
static uint32_t csfr(uint32_t offset)
{
    return Stub_Hw_GetCsfr(offset);
}

/* read / write enable of the protection set of a partition */
static uint32_t dpre(ShM_PartitionIdType partition)
{
    return SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf(partition));
}

static uint32_t dpwe(ShM_PartitionIdType partition)
{
    return SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf(partition));
}

static uint32_t bit_of(const volatile void *object)
{
    return 1U << MpuModel_RangeOf(object);
}

/* An additional range over @p size bytes at offset @p offset of @p object. */
static uint32_t spare_range(const volatile void *object, uint32_t offset, uint32_t size)
{
    const uint32_t range = MpuModel_NumRanges();
    const uint32_t start = ShM_HwSim_Address(object) + offset;

    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_L(range), start);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(range), start + size);

    return 1U << range;
}

/* CheckMpu of @p partition reports a deviation for @p channel. */
static bool mpu_fault(ShM_PartitionIdType partition, ShM_ChannelIdType channel)
{
    bool found;

    as(partition);
    found = (ShM_Tc3xx_CheckMpu() == SHM_E_FAULT) &&
            took(latch(partition), SHM_EVT_MEMPROT, channel) && (pending_all() == 0U);
    os_config();

    return found;
}

static void test_mpu_registers(void)
{
    const ShM_AreaType *vehicle = &cfg(SHM_CH_VEHICLE_STATE)->writerArea;
    /* the bounds of a range have steps of 8 bytes */
    const uint32_t size = ((vehicle->words * 4U) + 7U) & ~7U;
    uint32_t osChecks;
    uint32_t reads;
    uint32_t spare;
    uint32_t p;

    setup();

    /* every partition: the registers of its own context match the
     * configuration; the core registers are read, the OS is not asked */
    CHECK(MpuModel_NumRanges() < SHM_TC3XX_DPR_COUNT);

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        as((ShM_PartitionIdType)p);
        osChecks = Stub_Os_MemoryCheckCount();
        reads = Stub_Hw_CsfrReadCount();
        CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
        CHECK_EQ(Stub_Os_MemoryCheckCount(), osChecks);
        CHECK(Stub_Hw_CsfrReadCount() > reads);
    }

    CHECK_EQ(pending_all(), 0U);

    /* only the ranges that the active set enables are read:
     * SYSCON, DPRE, DPWE and two bounds per enabled range */
    as(SHM_PARTITION_CTRL);
    reads = Stub_Hw_CsfrReadCount();
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    CHECK_EQ(Stub_Hw_CsfrReadCount() - reads, 3U + (2U * 3U));

    /* an area that two adjacent ranges cover together is covered */
    spare = spare_range(vehicle->base, 16U, size - 16U);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(MpuModel_RangeOf(vehicle->base)),
                    ShM_HwSim_Address(vehicle->base) + 16U);

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        Stub_Hw_SetCsfr(dpre((ShM_PartitionIdType)p), csfr(dpre((ShM_PartitionIdType)p)) | spare);
    }

    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_SAFETY), csfr(dpwe(SHM_PARTITION_SAFETY)) | spare);

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        as((ShM_PartitionIdType)p);
        CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    }

    /* ... in whatever order the ranges are numbered */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_L(MpuModel_RangeOf(vehicle->base)),
                    ShM_HwSim_Address(vehicle->base) + 16U);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(MpuModel_RangeOf(vehicle->base)),
                    ShM_HwSim_Address(vehicle->base) + size);
    (void)spare_range(vehicle->base, 0U, 16U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    os_config();

    /* a range whose bounds are reversed allows nothing: no finding */
    spare = spare_range(vehicle->base, 16U, 0U);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(MpuModel_NumRanges()),
                    ShM_HwSim_Address(vehicle->base) + 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL), csfr(dpwe(SHM_PARTITION_CTRL)) | spare);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    os_config();

    /* what another protection set allows is not the caller's business */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPWE(5U), SHM_TC3XX_DPR_ENABLE_MASK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);

    /* protection sets 4 and 5 have their enable registers elsewhere */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPRE(4U), csfr(dpre(SHM_PARTITION_CTRL)));
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPWE(4U), csfr(dpwe(SHM_PARTITION_CTRL)));
    Stub_Hw_SetProtectionSet(4U);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    Stub_Hw_SetProtectionSet(5U);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT));
    os_config();

    /* a caller that is no partition has no setting to check */
    Stub_Os_SetContext(OsApp_Bsw, false);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_ACCESS);
    CHECK_EQ(pending_all(), 0U);
}

static void test_mpu_register_faults(void)
{
    const ShM_ChannelCfgType *vehicle = cfg(SHM_CH_VEHICLE_STATE);
    const ShM_ChannelCfgType *torque = cfg(SHM_CH_TORQUE_REQUEST);
    const ShM_ChannelCfgType *diag = cfg(SHM_CH_DIAG_EVENT);
    const ShM_ChannelCfgType *command = cfg(SHM_CH_COM_COMMAND);
    uint32_t spare;

    setup();

    /* --- the protection as a whole ------------------------------------------ */
    /* memory protection switched off */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_SYSCON, 0U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT));
    os_config();

    /* a protection set that does not exist */
    Stub_Hw_SetProtectionSet(6U);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT));

    /* the partition runs in supervisor mode: it could reprogram the MPU */
    as(SHM_PARTITION_SAFETY);
    Stub_Os_SetContext(OsApp_Safety, true);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    CHECK_EQ(pending_all(), 0U);

    /* --- shared areas ------------------------------------------------------- */
    /* a reader can write the area it reads */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL),
                    csfr(dpwe(SHM_PARTITION_CTRL)) | bit_of(vehicle->writerArea.base));
    CHECK(mpu_fault(SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE));

    /* ... or only one word of it */
    spare = spare_range(vehicle->writerArea.base, 24U, 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_COM), csfr(dpwe(SHM_PARTITION_COM)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_COM, SHM_CH_VEHICLE_STATE));

    /* a reader cannot read the area */
    Stub_Hw_SetCsfr(dpre(SHM_PARTITION_SAFETY),
                    csfr(dpre(SHM_PARTITION_SAFETY)) & ~bit_of(torque->writerArea.base));
    CHECK(mpu_fault(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST));

    /* the range of an area ends 8 bytes early: its owner cannot write the end */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_U(MpuModel_RangeOf(torque->writerArea.base)),
                    csfr(SHM_TC3XX_CSFR_DPR_U(MpuModel_RangeOf(torque->writerArea.base))) - 8U);
    CHECK(mpu_fault(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST));

    /* ... or begins 8 bytes late */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_L(MpuModel_RangeOf(torque->writerArea.base)),
                    csfr(SHM_TC3XX_CSFR_DPR_L(MpuModel_RangeOf(torque->writerArea.base))) + 8U);
    CHECK(mpu_fault(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST));

    /* the owner of an area cannot write it */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_SAFETY),
                    csfr(dpwe(SHM_PARTITION_SAFETY)) & ~bit_of(diag->writerArea.base));
    CHECK(mpu_fault(SHM_PARTITION_SAFETY, SHM_CH_COM_COMMAND));

    /* the acknowledge area of a queue: its writer must not write it */
    spare = spare_range(command->readerArea.base, 0U, 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_COM), csfr(dpwe(SHM_PARTITION_COM)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_COM, SHM_CH_COM_COMMAND));

    /* a partition without relation to a channel can write its area ... */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL),
                    csfr(dpwe(SHM_PARTITION_CTRL)) | bit_of(command->writerArea.base));
    CHECK(mpu_fault(SHM_PARTITION_CTRL, SHM_CH_COM_COMMAND));

    /* ... or read it (read isolation is configured) */
    spare = spare_range(diag->writerArea.base, 0U, 8U);
    Stub_Hw_SetCsfr(dpre(SHM_PARTITION_CTRL), csfr(dpre(SHM_PARTITION_CTRL)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_CTRL, SHM_CH_DIAG_EVENT));

    /* --- private objects ---------------------------------------------------- */
    /* the module state of another partition can be written */
    spare = spare_range(ShM_Config.partitions[SHM_PARTITION_SAFETY].state, 0U, 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_COM), csfr(dpwe(SHM_PARTITION_COM)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_COM, SHM_CHANNEL_NONE));

    /* the own module state cannot be written */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPR_L(MpuModel_RangeOf(ShM_Config.partitions[SHM_PARTITION_CTRL].state)),
                    ShM_HwSim_Address(ShM_Config.partitions[SHM_PARTITION_CTRL].state) + 8U);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT));
    os_config();

    /* the untrusted writer of COM_COMMAND can write the context of its
     * reader: the counters of the replay protection */
    spare = spare_range(command->readers[0].ctx, 0U, 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_COM), csfr(dpwe(SHM_PARTITION_COM)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_COM, SHM_CH_COM_COMMAND));

    /* a reader can write the context of the writer */
    spare = spare_range(torque->writerCtx, 0U, 8U);
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_SAFETY), csfr(dpwe(SHM_PARTITION_SAFETY)) | spare);
    CHECK(mpu_fault(SHM_PARTITION_SAFETY, SHM_CH_TORQUE_REQUEST));

    /* reading a foreign private object is no finding */
    spare = spare_range(torque->writerCtx, 0U, 8U);
    Stub_Hw_SetCsfr(dpre(SHM_PARTITION_SAFETY), csfr(dpre(SHM_PARTITION_SAFETY)) | spare);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    os_config();

    /* --- objects the check cannot judge ------------------------------------- */
    /* an object at the very end of the address space */
    Stub_Hw_MapObject(diag->writerArea.base, diag->writerArea.words * 4U, 0xFFFFFFF8U);
    CHECK(mpu_fault(SHM_PARTITION_SAFETY, SHM_CH_DIAG_EVENT));

    /* objects without address */
    Stub_Hw_ClearObjects();
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT));
    os_config();

    /* after every repair the check passes again */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    CHECK_EQ(pending_all(), 0U);
}

static void test_mpu_registers_cyclic(void)
{
    const ShM_AreaType *vehicle = &cfg(SHM_CH_VEHICLE_STATE)->writerArea;
    ShM_ChannelStateType state = 0U;
    uint32_t memprot;
    uint32_t reads;

    setup();
    memprot = Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection);
    CHECK_EQ(ShM_Integration_CheckAfterStartOs(), SHM_E_OK);

    /* the main function reads the registers for the areas of its partition */
    as(SHM_PARTITION_CTRL);
    reads = Stub_Hw_CsfrReadCount();
    ShM_Integration_Task_Ctrl_1ms();
    CHECK(Stub_Hw_CsfrReadCount() > reads);
    CHECK_EQ(pending_all(), 0U);

    /* nothing can be said about an area without size */
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, vehicle->base, vehicle->words,
                                    SHM_ACCESS_RO), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, vehicle->base, 0U, SHM_ACCESS_RO),
             SHM_E_FAULT);

    /* A bit of the write enable register of CTRL flips: the tables of the OS
     * are unchanged, only the registers show it. */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL),
                    csfr(dpwe(SHM_PARTITION_CTRL)) | bit_of(vehicle->base));
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, vehicle->base, vehicle->words,
                                    SHM_ACCESS_RO), SHM_E_FAULT);

    /* from another context the registers of CTRL cannot be seen: the port
     * relies on the OS there */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, vehicle->base, vehicle->words,
                                    SHM_ACCESS_RO), SHM_E_OK);
    as_bsw();
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, vehicle->base, vehicle->words,
                                    SHM_ACCESS_RO), SHM_E_OK);

    /* the cyclic functions of CTRL find it and report it */
    as(SHM_PARTITION_CTRL);
    ShM_Integration_Task_Ctrl_1ms();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    ShM_Integration_Task_Ctrl_Background();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), memprot + 1U);
    CHECK_EQ(pending_all(), 0U);

    /* the data path does not depend on it: the end-to-end checks still hold */
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &state), SHM_E_OK);

    /* the other partitions are not affected */
    as(SHM_PARTITION_SAFETY);
    ShM_Integration_Task_Safety_1ms();
    ShM_Integration_Task_Safety_Background();
    as(SHM_PARTITION_COM);
    ShM_Integration_Task_Com_5ms();
    ShM_Integration_Task_Com_Background();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), memprot + 1U);
}

int main(void)
{
    RUN("TC-24", "IR-001 IR-002", test_port_identity);
    RUN("TC-25", "IR-003 IR-004", test_port_tick_atomic);
    RUN("TC-26", "IR-005", test_port_mac);
    RUN("TC-27", "IR-006 IR-007", test_port_memprot);
    RUN("TC-28", "IR-008", test_port_isolation);
    RUN("TC-29", "IR-009", test_port_events);
    RUN("TC-30", "IR-010 IR-011", test_fvm_trip);
    RUN("TC-31", "IR-012 IR-013 IR-014", test_fvm_failures);
    RUN("TC-32", "IR-015 IR-017", test_pdur_tx);
    RUN("TC-33", "IR-016", test_pdur_rx);
    RUN("TC-34", "IR-010 IR-012 IR-018", test_system_restart_replay);
    RUN("TC-38", "IR-019", test_mpu_registers);
    RUN("TC-39", "IR-019 IR-021", test_mpu_register_faults);
    RUN("TC-40", "IR-020 SSR-013", test_mpu_registers_cyclic);

    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
