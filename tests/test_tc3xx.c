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
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Diag.h"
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

/* key of the HSM for the copy of the history of the ECU reaction */
static const uint8_t KEY_HISTORY[16] =
{
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F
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
    Stub_Os_SetTaskApplication(Task_Safety_MpuProbe, OsApp_Safety);
    Stub_Os_SetTaskApplication(Task_Ctrl_MpuProbe, OsApp_Ctrl);
    Stub_Os_SetTaskApplication(Task_Com_MpuProbe, OsApp_Com);
    Stub_Os_SetTaskBody(Task_Safety_MpuProbe, ShM_Integration_Task_MpuProbe);
    Stub_Os_SetTaskBody(Task_Ctrl_MpuProbe, ShM_Integration_Task_MpuProbe);
    Stub_Os_SetTaskBody(Task_Com_MpuProbe, ShM_Integration_Task_MpuProbe);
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

static void nv_provision(void);

/* Everything the environment of ShM provides, without starting ShM: an ECU
 * after the end of line, in its first start after a power-on. */
static void environment(void)
{
    Stub_Reset();
    os_config();
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_TorqueRequest_Generate, KEY_TORQUE);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_TorqueRequest_Verify, KEY_TORQUE);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_ComCommand_Generate, KEY_COMCMD);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_ComCommand_Verify, KEY_COMCMD);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_History_Generate, KEY_HISTORY);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_History_Verify, KEY_HISTORY);
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE;
    *Stub_Hw_Sfr(STM0_TIM4) = 1000U;
    fee_set(0U, 0U);
    fee_set(1U, 0U);
    /* the erase routine ran at the end of line: a signed record without
     * reaction is in the non-volatile memory */
    nv_provision();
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

/* A partition whose memory protection failed reacts as configured: it is
 * silent and reports that, or it goes on. Takes the event of the reaction
 * and starts the stack again, as only that ends the safe state. */
static bool reacted(ShM_PartitionIdType partition)
{
    const bool silent = (ShM_Config.partitions[partition].memProtReaction == SHM_REACTION_FAIL_SILENT);
    bool ok;

    as(partition);
    ok = (ShM_GetState() == (silent ? SHM_STATE_FAULT : SHM_STATE_RUN));

    if (silent)
    {
        ok = took_any(latch(partition), SHM_EVT_INTERNAL_FAULT) && ok;
    }

    as_startup();
    ok = (ShM_Integration_InitPreOs() == SHM_E_OK) && ok;
    as(partition);

    return ok;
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
    CHECK(reacted(SHM_PARTITION_SAFETY));
    clear_latches();

    /* a reader can write the area of the writer */
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, ACCESS_RW);
    as(SHM_PARTITION_CTRL);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, false, 0U);
    CHECK(reacted(SHM_PARTITION_CTRL));
    CHECK_EQ(pending_all(), 0U);
    clear_latches();

    /* a reader cannot read, a writer can only write */
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, 0U);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_TORQUE_REQUEST));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, false, 0U);
    CHECK(reacted(SHM_PARTITION_CTRL));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, true, ACCESS_W);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_TORQUE_REQUEST));
    Stub_Os_OverrideTask(Task_Ctrl_1ms, false, 0U);
    CHECK(reacted(SHM_PARTITION_CTRL));
    clear_latches();

    /* an ISR of the partition with too many rights */
    Stub_Os_OverrideIsr(Isr_Com_Gateway, true, ACCESS_RW);
    as(SHM_PARTITION_COM);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    Stub_Os_OverrideIsr(Isr_Com_Gateway, false, 0U);
    /* the QM partition is configured to report and to go on */
    CHECK(reacted(SHM_PARTITION_COM));
    clear_latches();

    /* a protection register changes at run time */
    *Stub_Hw_Sfr(DLMU_ACCEN) = 0U;
    as(SHM_PARTITION_SAFETY);
    ShM_MainFunction();
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CH_COM_COMMAND));
    *Stub_Hw_Sfr(DLMU_ACCEN) = DLMU_ACCEN_VALUE;
    CHECK(reacted(SHM_PARTITION_SAFETY));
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
    CHECK_EQ(Stub_Os_MemoryCheckCount() - checks, 180U);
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
            took(latch(partition), SHM_EVT_MEMPROT, channel);
    os_config();
    found = reacted(partition) && found && (pending_all() == 0U);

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
    CHECK(reacted(SHM_PARTITION_CTRL));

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
    CHECK(reacted(SHM_PARTITION_SAFETY));

    /* a protection set that does not exist */
    Stub_Hw_SetProtectionSet(6U);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(took_any(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT));
    CHECK(reacted(SHM_PARTITION_SAFETY));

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
    CHECK(reacted(SHM_PARTITION_CTRL));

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
    CHECK(reacted(SHM_PARTITION_SAFETY));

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

    /* CTRL is configured to become silent: it exchanges nothing any more */
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_GetChannelState(SHM_CH_VEHICLE_STATE, &state), SHM_E_FAULT);
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));

    /* the other partitions are not affected */
    as(SHM_PARTITION_SAFETY);
    ShM_Integration_Task_Safety_1ms();
    ShM_Integration_Task_Safety_Background();
    as(SHM_PARTITION_COM);
    ShM_Integration_Task_Com_5ms();
    ShM_Integration_Task_Com_Background();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), memprot + 1U);
}

/* ------------------------------------------------------------------------- */
/* TC-42 .. TC-45 safe state reaction, MPU trap test, ProtectionHook          */
/* ------------------------------------------------------------------------- */
static ShM_Tc3xx_TrapTestType *trap(ShM_PartitionIdType partition)
{
    return ShM_Tc3xx_Config.partitions[partition].trapTest;
}

static volatile uint32_t *probe_target(void)
{
    return ShM_Tc3xx_Config.partitions[SHM_PARTITION_SAFETY].probeTarget;
}

static bool trap_is(ShM_PartitionIdType partition, uint32_t state)
{
    return (trap(partition)->state == state) && (trap(partition)->stateInv == ~state);
}

static void trap_set(ShM_PartitionIdType partition, uint32_t state)
{
    trap(partition)->state = state;
    trap(partition)->stateInv = ~state;
}

/* A new start of an ECU without history: the reset drops a pending job of
 * the memory stack, and the count of the reactions is not the subject here
 * (TC-50 ... TC-57). */
static void restart(void)
{
    Stub_NvM_Reset();
    nv_provision();
    as_startup();
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_OK);
    clear_latches();
}

static bool no_request(void)
{
    return (!ShM_Integration_EcuSafeStateRequested()) &&
           (!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY)) &&
           (!ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL)) &&
           (!ShM_Integration_SafeStateRequested(SHM_PARTITION_COM));
}

static void test_safe_state_reaction(void)
{
    const ShM_ChannelCfgType *vehicle = cfg(SHM_CH_VEHICLE_STATE);
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[64];
    uint32_t length = 0U;
    uint32_t dem;

    setup();
    fill(data, sizeof(data), 7U);
    CHECK(no_request());
    /* a partition that does not exist is never "not requested" */
    CHECK(ShM_Integration_SafeStateRequested((ShM_PartitionIdType)SHM_NUM_PARTITIONS));

    /* --- the callout ---------------------------------------------------------- */
    /* an event that is not configured for it is reported only */
    as(SHM_PARTITION_COM);
    ShM_Port_ReportEvent(SHM_CH_COM_COMMAND, SHM_EVT_TIMEOUT);
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_TIMEOUT, SHM_CH_COM_COMMAND));
    CHECK(no_request());

    /* a configured event: requested where it is detected, not when the
     * events are forwarded, and without a call into Dem */
    dem = Stub_Dem_Total();
    as(SHM_PARTITION_CTRL);
    ShM_Port_ReportEvent(SHM_CH_VEHICLE_STATE, SHM_EVT_MEMPROT);
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_COM));
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK_EQ(Stub_Dem_Total(), dem);
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));

    /* the task of the basic software sees it; the start-up withdraws it */
    as_bsw();
    ShM_Integration_Task_Bsw_10ms();
    CHECK(ShM_Integration_EcuSafeStateRequested());
    restart();
    CHECK(no_request());

    /* trusted code without partition: the request has no partition */
    as_startup();
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_INTERNAL_FAULT, SHM_CHANNEL_NONE));
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));
    restart();

    /* untrusted code that is no partition cannot ask for the safe state */
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    CHECK(no_request());
    CHECK_EQ(pending_all(), 0U);

    /* an event number that does not exist */
    as(SHM_PARTITION_CTRL);
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, (ShM_EventType)SHM_EVT_COUNT);
    CHECK(no_request());
    CHECK_EQ(pending_all(), 0U);

    /* --- the register check of an ASIL partition fails ------------------------ */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, sizeof(buffer), &length), SHM_E_OK);

    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL),
                    csfr(dpwe(SHM_PARTITION_CTRL)) | bit_of(vehicle->writerArea.base));
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);

    /* silent at once, in the same call, and the ECU is asked for its safe state */
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, sizeof(buffer), &length), SHM_E_FAULT);
    CHECK_EQ(ShM_Write(SHM_CH_TORQUE_REQUEST, data, SHM_LEN_TORQUE_REQUEST), SHM_E_FAULT);
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    CHECK(took(latch(SHM_PARTITION_CTRL), SHM_EVT_INTERNAL_FAULT, SHM_CHANNEL_NONE));
    CHECK_EQ(pending_all(), 0U);

    /* the repaired register does not bring it back */
    os_config();
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    ShM_Integration_Task_Ctrl_1ms();
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);

    /* the others go on; SAFETY loses TORQUE_REQUEST by timeout */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));
    restart();
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);

    /* --- the QM partition is configured to report only ------------------------- */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_COM),
                    csfr(dpwe(SHM_PARTITION_COM)) | bit_of(vehicle->writerArea.base));
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    CHECK(took(latch(SHM_PARTITION_COM), SHM_EVT_MEMPROT, SHM_CH_VEHICLE_STATE));
    CHECK_EQ(pending_all(), 0U);
    /* the request to the ECU is made all the same */
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_COM));
}

static void test_mpu_trap_test(void)
{
    uint32_t traps;
    uint32_t activations;
    uint32_t passes;
    uint32_t p;

    setup();
    CHECK_EQ(ShM_Integration_CheckAfterStartOs(), SHM_E_OK);
    *probe_target() = 0U;

    /* every partition: the write and the read access end in the hook, the
     * probe task is terminated, nothing is written, nothing is reported */
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        as((ShM_PartitionIdType)p);
        traps = Stub_Os_TrapCount();
        activations = Stub_Os_ActivationCount();
        passes = trap((ShM_PartitionIdType)p)->passes;
        CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
        CHECK_EQ(Stub_Os_TrapCount() - traps, 2U);
        CHECK_EQ(Stub_Os_ActivationCount() - activations, 2U);
        CHECK_EQ(Stub_Os_LastProtectionReturn(), PRO_TERMINATETASKISR);
        CHECK(trap_is((ShM_PartitionIdType)p, SHM_TC3XX_TRAP_IDLE));
        CHECK_EQ(trap((ShM_PartitionIdType)p)->passes, passes + 1U);
        CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    }

    CHECK_EQ(*probe_target(), 0U);
    CHECK_EQ(pending_all(), 0U);
    CHECK(no_request());

    /* the counter of passed tests saturates */
    as(SHM_PARTITION_CTRL);
    trap(SHM_PARTITION_CTRL)->passes = 0xFFFFFFFEU;
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    CHECK_EQ(trap(SHM_PARTITION_CTRL)->passes, 0xFFFFFFFFU);

    /* in the task schedule of the example: every background task runs it */
    traps = Stub_Os_TrapCount();
    as(SHM_PARTITION_SAFETY);
    ShM_Integration_Task_Safety_Background();
    as(SHM_PARTITION_CTRL);
    ShM_Integration_Task_Ctrl_Background();
    as(SHM_PARTITION_COM);
    ShM_Integration_Task_Com_Background();
    CHECK_EQ(Stub_Os_TrapCount() - traps, 6U);
    CHECK_EQ(Stub_Dem_Total() + Stub_IdsM_Total(), 0U);

    /* the probe task without a request does not access anything */
    traps = Stub_Os_TrapCount();
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ActivateTask(Task_Ctrl_MpuProbe), E_OK);
    ShM_Tc3xx_MpuTrapProbe();
    /* nor from a context that has no test */
    trap_set(SHM_PARTITION_CTRL, SHM_TC3XX_TRAP_REQ_WRITE);
    Stub_Os_SetContext(OsApp_Ctrl, true);
    ShM_Tc3xx_MpuTrapProbe();
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Tc3xx_MpuTrapProbe();
    CHECK(trap_is(SHM_PARTITION_CTRL, SHM_TC3XX_TRAP_REQ_WRITE));
    trap_set(SHM_PARTITION_CTRL, SHM_TC3XX_TRAP_IDLE);
    CHECK_EQ(Stub_Os_TrapCount(), traps);
    CHECK_EQ(*probe_target(), 0U);

    /* --- callers that cannot run the test ----------------------------------- */
    /* supervisor mode: nothing confines the caller, that is the finding */
    as(SHM_PARTITION_SAFETY);
    Stub_Os_SetContext(OsApp_Safety, true);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    CHECK(ShM_Integration_EcuSafeStateRequested());
    restart();

    /* no partition */
    Stub_Os_SetContext(OsApp_Bsw, false);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_ACCESS);
    CHECK_EQ(Stub_Os_TrapCount(), traps);
    CHECK_EQ(pending_all(), 0U);
    CHECK(no_request());
}

/* probe task bodies that do not behave like the real one */
static void probe_does_nothing(void)
{
}

static void probe_claims_trap(void)
{
    /* writes the result without the redundant copy */
    trap(SHM_PARTITION_CTRL)->state = SHM_TC3XX_TRAP_TRAPPED;
}

/* The trap test of @p partition fails, is reported and the partition reacts
 * as configured. Repairs the environment afterwards. */
static bool trap_fault(ShM_PartitionIdType partition)
{
    bool found;

    as(partition);
    found = (ShM_Tc3xx_MpuTrapTest() == SHM_E_FAULT) &&
            took(latch(partition), SHM_EVT_MEMPROT, SHM_CHANNEL_NONE) &&
            trap_is(partition, SHM_TC3XX_TRAP_IDLE) &&
            ShM_Integration_SafeStateRequested(partition);

    Stub_Hw_DisableTraps(false);
    Stub_Os_DeferActivation(false);
    Stub_Os_SetActivateResult(E_OK);
    Stub_Os_FailGetTaskId(false);
    os_config();
    *probe_target() = 0U;
    found = reacted(partition) && found;

    return found;
}

static void test_mpu_trap_faults(void)
{
    uint32_t traps;
    uint32_t passes;

    setup();
    *probe_target() = 0U;
    passes = trap(SHM_PARTITION_SAFETY)->passes;

    /* the MPU lets the accesses pass although its registers are correct:
     * the fault a comparison of register contents cannot find */
    Stub_Hw_DisableTraps(true);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    traps = Stub_Os_TrapCount();
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK_EQ(Stub_Os_TrapCount(), traps);
    CHECK_EQ(*probe_target(), SHM_TC3XX_TRAP_ESCAPED);
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    /* SAFETY is silent and the ECU is asked for its safe state */
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK(took(latch(SHM_PARTITION_SAFETY), SHM_EVT_INTERNAL_FAULT, SHM_CHANNEL_NONE));
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(trap(SHM_PARTITION_SAFETY)->passes, passes);
    CHECK(trap_fault(SHM_PARTITION_SAFETY));
    CHECK_EQ(pending_all(), 0U);

    /* the partition may write the target */
    Stub_Hw_SetCsfr(dpwe(SHM_PARTITION_CTRL),
                    csfr(dpwe(SHM_PARTITION_CTRL)) | bit_of(probe_target()));
    CHECK(trap_fault(SHM_PARTITION_CTRL));

    /* it may only read it: the write access traps, the read access does not */
    Stub_Hw_SetCsfr(dpre(SHM_PARTITION_COM),
                    csfr(dpre(SHM_PARTITION_COM)) | bit_of(probe_target()));
    traps = Stub_Os_TrapCount();
    CHECK(trap_fault(SHM_PARTITION_COM));
    CHECK_EQ(Stub_Os_TrapCount() - traps, 1U);
    CHECK_EQ(pending_all(), 0U);

    /* memory protection switched off */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_SYSCON, 0U);
    CHECK(trap_fault(SHM_PARTITION_CTRL));

    /* the probe task cannot be activated */
    Stub_Os_SetActivateResult(E_OS_LIMIT);
    CHECK(trap_fault(SHM_PARTITION_SAFETY));

    /* it does not run before the result is looked at: wrong priority */
    Stub_Os_DeferActivation(true);
    CHECK(trap_fault(SHM_PARTITION_CTRL));

    /* a task with another content is configured as probe task */
    Stub_Os_SetTaskBody(Task_Ctrl_MpuProbe, probe_does_nothing);
    CHECK(trap_fault(SHM_PARTITION_CTRL));

    /* the result is in memory only once: not accepted */
    Stub_Os_SetTaskBody(Task_Ctrl_MpuProbe, probe_claims_trap);
    CHECK(trap_fault(SHM_PARTITION_CTRL));

    /* The hook cannot tell which task trapped: it treats the access as a
     * real violation, and the test does not pass. */
    Stub_Os_FailGetTaskId(true);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK_EQ(Stub_Os_LastProtectionReturn(), PRO_SHUTDOWN);
    CHECK(took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CHANNEL_NONE));
    CHECK(trap_fault(SHM_PARTITION_SAFETY));
    clear_latches();

    /* after every repair the test passes again */
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    CHECK_EQ(pending_all(), 0U);
    CHECK_EQ(*probe_target(), 0U);

    /* reported like every event: Dem and IdsM from the background task */
    Stub_Hw_DisableTraps(true);
    as(SHM_PARTITION_COM);
    traps = Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection);
    ShM_Integration_Task_Com_Background();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), traps + 1U);
    /* the QM partition goes on */
    CHECK_EQ(ShM_GetState(), SHM_STATE_RUN);
    Stub_Hw_DisableTraps(false);
}

/* Withdraws the requests as only the start-up code can. */
static bool clear_requests(void)
{
    const bool supervisor = Stub_Os_SetSupervisor(true);
    const bool ok = (ShM_Tc3xx_SafeState_Init() == SHM_E_OK);

    (void)Stub_Os_SetSupervisor(supervisor);
    return ok;
}

/* A memory protection error that is no trap test: reported for the trusted
 * context, the safe state is requested for @p partition (or without
 * partition), the hook answers @p reaction. */
static bool violation(ProtectionReturnType answer, ProtectionReturnType reaction,
                      ShM_PartitionIdType partition)
{
    uint32_t p;
    bool ok = (answer == reaction) &&
              took(ShM_Tc3xx_Config.privilegedLatch, SHM_EVT_MEMPROT, SHM_CHANNEL_NONE) &&
              (pending_all() == 0U) && ShM_Integration_EcuSafeStateRequested();

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        if (ShM_Integration_SafeStateRequested((ShM_PartitionIdType)p) != (p == (uint32_t)partition))
        {
            ok = false;
        }
    }

    ok = clear_requests() && ok;

    return ok;
}

static void test_protection_hook(void)
{
    setup();

    /* an error that is no memory protection error: not a matter of ShM */
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_TIME, Task_Ctrl_1ms), PRO_SHUTDOWN);
    CHECK_EQ(pending_all(), 0U);
    CHECK(no_request());

    /* a task of an ASIL partition violates the memory protection */
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms),
                    PRO_SHUTDOWN, SHM_PARTITION_CTRL));
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Safety_Background),
                    PRO_SHUTDOWN, SHM_PARTITION_SAFETY));

    /* a task of the QM partition: only its OS-Application ends */
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_5ms),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));

    /* an ISR of COM that interrupted a task of SAFETY: the ISR is the cause */
    CHECK(violation(Stub_Os_RaiseProtectionIsr(E_OS_PROTECTION_MEMORY, Isr_Com_Gateway,
                                               Task_Safety_1ms),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));

    /* an ISR, a task or a context that belongs to no partition */
    CHECK(violation(Stub_Os_RaiseProtectionIsr(E_OS_PROTECTION_MEMORY, (ISRType)9U,
                                               Task_Safety_1ms),
                    PRO_SHUTDOWN, SHM_PARTITION_INVALID));
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Bsw_10ms),
                    PRO_SHUTDOWN, SHM_PARTITION_INVALID));
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, INVALID_TASK),
                    PRO_SHUTDOWN, SHM_PARTITION_INVALID));
    Stub_Os_FailGetTaskId(true);
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms),
                    PRO_SHUTDOWN, SHM_PARTITION_INVALID));
    Stub_Os_FailGetTaskId(false);

    /* --- the trap test must not hide a real violation ------------------------- */
    /* the probe task, but no test is running */
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));
    CHECK(trap_is(SHM_PARTITION_COM, SHM_TC3XX_TRAP_IDLE));

    /* a test is requested, the access is not announced yet */
    trap_set(SHM_PARTITION_COM, SHM_TC3XX_TRAP_REQ_WRITE);
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));

    /* the access is announced, but another task of the partition traps */
    trap_set(SHM_PARTITION_COM, SHM_TC3XX_TRAP_ARMED);
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_5ms),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));
    /* ... or an ISR that interrupted the probe task */
    CHECK(violation(Stub_Os_RaiseProtectionIsr(E_OS_PROTECTION_MEMORY, Isr_Com_Gateway,
                                               Task_Com_MpuProbe),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));
    /* ... or the probe task of another partition, which is not armed */
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_MpuProbe),
                    PRO_SHUTDOWN, SHM_PARTITION_CTRL));
    CHECK(trap_is(SHM_PARTITION_COM, SHM_TC3XX_TRAP_ARMED));

    /* the announcement is damaged */
    trap(SHM_PARTITION_COM)->stateInv ^= 1U;
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));

    /* another error of the armed probe task */
    trap_set(SHM_PARTITION_COM, SHM_TC3XX_TRAP_ARMED);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_TIME, Task_Com_MpuProbe), PRO_SHUTDOWN);
    CHECK(trap_is(SHM_PARTITION_COM, SHM_TC3XX_TRAP_ARMED));

    /* only this is the trap test: the probe task ends, nothing is reported */
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe),
             PRO_TERMINATETASKISR);
    CHECK(trap_is(SHM_PARTITION_COM, SHM_TC3XX_TRAP_TRAPPED));
    CHECK_EQ(pending_all(), 0U);
    CHECK(no_request());

    /* a second trap in the same test is not expected any more */
    CHECK(violation(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe),
                    PRO_TERMINATEAPPL, SHM_PARTITION_COM));
    trap_set(SHM_PARTITION_COM, SHM_TC3XX_TRAP_IDLE);

    /* reported by the trusted background function */
    (void)Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms);
    as_bsw();
    ShM_Integration_Task_Bsw_10ms();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_MemoryProtection), 1U);
    CHECK_EQ(pending_all(), 0U);
}

/* ------------------------------------------------------------------------- */
/* ECU reaction: SMU alarm, fault signalling protocol, watchdog              */
/* ------------------------------------------------------------------------- */

#define REQUEST_IDLE        (0x3C5AA5C3U)
#define ENTITY_MONITOR      WdgMConf_WdgMSupervisedEntity_ShM_Monitor
#define SMU_ALARM_BIT       (0x00000008U)       /* ALM10[3] of the example */
#define RESET_DELAY         (5U)                /* cycles of the example   */
#define ST_REACTING         SHM_TC3XX_SAFESTATE_REACTING
#define ST_ALARM            SHM_TC3XX_SAFESTATE_ALARM
#define ST_ALARM_FAILED     SHM_TC3XX_SAFESTATE_ALARM_FAILED
#define ST_RESET            SHM_TC3XX_SAFESTATE_RESET

static const WdgM_SupervisedEntityIdType ENTITY_OF[SHM_NUM_PARTITIONS] =
{
    WdgMConf_WdgMSupervisedEntity_ShM_Safety,
    WdgMConf_WdgMSupervisedEntity_ShM_Ctrl,
    WdgMConf_WdgMSupervisedEntity_ShM_Com
};

static ShM_Tc3xx_SafeStateMonitorType *monitor(void)
{
    return ShM_Tc3xx_SafeStateConfig.monitor;
}

static ShM_Tc3xx_SafeStateRequestType *request_of(ShM_PartitionIdType partition)
{
    return ShM_Tc3xx_SafeStateConfig.partitions[partition].request;
}

static uint32_t cause(ShM_EventType event, ShM_PartitionIdType partition, ShM_ChannelIdType channel)
{
    return ((uint32_t)event << 24U) | ((uint32_t)partition << 16U) | (uint32_t)channel;
}

/* one activation of the cyclic task of every partition */
static void partitions_cycle(void)
{
    as(SHM_PARTITION_SAFETY);
    ShM_Integration_Task_Safety_1ms();
    as(SHM_PARTITION_CTRL);
    ShM_Integration_Task_Ctrl_1ms();
    as(SHM_PARTITION_COM);
    ShM_Integration_Task_Com_5ms();
}

/* one activation of the trusted task that holds the monitor, and one step of
 * the NVRAM Manager in the BSW schedule */
static void monitor_cycle(void)
{
    as_bsw();
    ShM_Integration_Task_Bsw_10ms();
    NvM_MainFunction();
}

static uint32_t status(void)
{
    as_bsw();
    return ShM_Tc3xx_SafeState_GetStatus();
}

static uint32_t smu_commands(void)
{
    return Stub_Smu_Commands(STUB_SMU_CMD_ALARM) + Stub_Smu_Commands(STUB_SMU_CMD_FSP);
}

/* A partition asks for the safe state in user mode. */
static void request_by(ShM_PartitionIdType partition)
{
    as(partition);
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
}

/* The cycle of the monitor that sees a request and cannot confirm the
 * alarm: the watchdog reset is requested in that same cycle. */
static bool resets_at_once(void)
{
    monitor_cycle();
    return (Stub_WdgM_Resets() == 1U) &&
           (status() == (ST_REACTING | ST_ALARM_FAILED | ST_RESET)) &&
           (Stub_WdgM_Indications(ENTITY_MONITOR) == 0U) &&
           (Stub_Smu_IllegalWrites() == 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-46 ECU reaction to a request of a partition                            */
/* ------------------------------------------------------------------------- */
static void test_ecu_reaction(void)
{
    uint32_t i;
    uint32_t p;

    setup();
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        Stub_WdgM_Supervise(ENTITY_OF[p]);
    }
    Stub_WdgM_Supervise(ENTITY_MONITOR);

    /* --- no request: every entity reports, nothing else happens --------------- */
    for (i = 0U; i < 3U; i++)
    {
        partitions_cycle();
        monitor_cycle();
        CHECK(Stub_WdgM_SupervisionCycle());
    }
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[p]), 3U);
    }
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 3U);
    CHECK_EQ(smu_commands(), 0U);
    CHECK_EQ(Stub_Smu_State(), STUB_SMU_RUN);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(status(), 0U);
    CHECK(no_request());

    /* --- a partition asks in user mode: stored, nothing else ------------------ */
    as(SHM_PARTITION_CTRL);
    ShM_Port_ReportEvent(SHM_CH_VEHICLE_STATE, SHM_EVT_MEMPROT);
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    CHECK_EQ(request_of(SHM_PARTITION_CTRL)->cause,
             cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE));
    CHECK_EQ(smu_commands(), 0U);
    CHECK_EQ(Stub_Smu_IllegalWrites(), 0U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(status(), 0U);

    /* the first cause is kept */
    as(SHM_PARTITION_CTRL);
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK_EQ(request_of(SHM_PARTITION_CTRL)->cause,
             cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE));

    /* --- the next cycle of the monitor: alarm and fault signalling protocol --- */
    monitor_cycle();
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_FSP), 1U);
    CHECK(Stub_Smu_FspActive());
    CHECK_EQ(Stub_Smu_State(), STUB_SMU_FAULT);
    CHECK_EQ(status(), ST_REACTING | ST_ALARM);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    /* its own checkpoint is withheld from this cycle on */
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 3U);

    /* --- repeated every cycle, also with the SMU in the FAULT state; the
     *     watchdog reset follows after the configured number of cycles -------- */
    for (i = 1U; i < RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), RESET_DELAY);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_FSP), RESET_DELAY);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(status(), ST_REACTING | ST_ALARM | ST_RESET);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 2U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);

    /* --- latched: neither the partition nor untrusted code can end it --------- */
    as(SHM_PARTITION_CTRL);
    request_of(SHM_PARTITION_CTRL)->state = REQUEST_IDLE;
    CHECK(!ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_ACCESS);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 3U);
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK(!Stub_WdgM_SupervisionCycle());

    /* --- only the start-up arms the monitor again ----------------------------- */
    restart();
    CHECK(no_request());
    CHECK_EQ(status(), 0U);
    CHECK_EQ(monitor()->cycles, 0U);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 4U);
    CHECK_EQ(Stub_WdgM_Resets(), 3U);
    CHECK_EQ(Stub_Smu_IllegalWrites(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-47 Faults of the reaction path                                         */
/* ------------------------------------------------------------------------- */
static void test_ecu_reaction_faults(void)
{
    uint32_t i;

    /* --- the SMU is not in a state that takes the command --------------------- */
    setup();
    Stub_Smu_SetState(STUB_SMU_START);
    request_by(SHM_PARTITION_SAFETY);
    CHECK(resets_at_once());
    CHECK_EQ(smu_commands(), 0U);

    setup();
    Stub_Smu_SetState(3U);
    request_by(SHM_PARTITION_SAFETY);
    CHECK(resets_at_once());
    CHECK_EQ(smu_commands(), 0U);

    /* --- the SMU refuses the alarm command ------------------------------------ */
    setup();
    Stub_Smu_FailCommand(STUB_SMU_CMD_ALARM, true);
    request_by(SHM_PARTITION_CTRL);
    CHECK(resets_at_once());
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), 0U);
    /* the fault signalling protocol is commanded all the same */
    CHECK(Stub_Smu_FspActive());

    /* --- the command is accepted, the alarm does not appear ------------------- */
    setup();
    Stub_Smu_LoseAlarm(true);
    request_by(SHM_PARTITION_CTRL);
    CHECK(resets_at_once());
    CHECK_EQ(Stub_Smu_Alarms(), 0U);

    /* --- the alarm is there, the fault signalling protocol is refused --------- */
    setup();
    Stub_Smu_AlarmLeadsToFault(false);
    Stub_Smu_FailCommand(STUB_SMU_CMD_FSP, true);
    request_by(SHM_PARTITION_COM);
    CHECK(resets_at_once());
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK(!Stub_Smu_FspActive());

    /* --- the fault disappears: no reset before the configured time ------------ */
    Stub_Smu_FailCommand(STUB_SMU_CMD_FSP, false);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK((status() & ST_ALARM) != 0U);

    /* --- the state of the monitor is damaged: reaction and reset at once ------ */
    setup();
    monitor()->state ^= 0x00000100U;
    CHECK(ShM_Integration_EcuSafeStateRequested());
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK_EQ(status(), ST_REACTING | ST_ALARM | ST_RESET);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 0U);

    setup();
    monitor()->stateInv ^= 0x80000000U;
    CHECK(ShM_Integration_EcuSafeStateRequested());
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);

    /* a value that is no state, stored without contradiction */
    setup();
    monitor()->state = 0x12345678U;
    monitor()->stateInv = ~0x12345678U;
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(status(), ST_REACTING | ST_ALARM | ST_RESET);
    /* afterwards the monitor is in a defined state and stays in the reaction */
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(monitor()->cycles, 2U);
    CHECK(ShM_Integration_EcuSafeStateRequested());

    /* --- the cycle counter does not wrap --------------------------------------- */
    setup();
    request_by(SHM_PARTITION_SAFETY);
    monitor_cycle();
    monitor()->cycles = 0xFFFFFFFFU;
    for (i = 0U; i < 3U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(monitor()->cycles, 0xFFFFFFFFU);
    CHECK_EQ(Stub_WdgM_Resets(), 3U);

    /* --- the monitor runs without supervisor mode: it does nothing, and its
     *     missing checkpoint stops the watchdog ------------------------------- */
    setup();
    Stub_WdgM_Supervise(ENTITY_MONITOR);
    request_by(SHM_PARTITION_SAFETY);
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(smu_commands(), 0U);
    CHECK_EQ(Stub_Smu_IllegalWrites(), 0U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 0U);
    CHECK(!Stub_WdgM_SupervisionCycle());

    /* --- the Watchdog Manager refuses the checkpoint: no reaction of ShM ------ */
    setup();
    Stub_WdgM_SetResult(E_NOT_OK);
    partitions_cycle();
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 1U);
    CHECK_EQ(status(), 0U);
    CHECK(no_request());
    CHECK_EQ(smu_commands(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-48 Watchdog path: alive indications                                    */
/* ------------------------------------------------------------------------- */
static void test_watchdog_path(void)
{
    uint32_t p;

    /* --- the monitor never runs in this part: the watchdog path alone --------- */
    setup();
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        Stub_WdgM_Supervise(ENTITY_OF[p]);
    }
    partitions_cycle();
    CHECK(Stub_WdgM_SupervisionCycle());
    partitions_cycle();
    CHECK(Stub_WdgM_SupervisionCycle());

    as(SHM_PARTITION_SAFETY);
    ShM_Port_ReportEvent(SHM_CH_VEHICLE_STATE, SHM_EVT_INTERNAL_FAULT);
    partitions_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_SAFETY]), 2U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_CTRL]), 3U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_COM]), 3U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(smu_commands(), 0U);
    CHECK(!Stub_WdgM_SupervisionCycle());

    /* --- a request word that holds neither pattern is a request --------------- */
    setup();
    as(SHM_PARTITION_COM);
    request_of(SHM_PARTITION_COM)->state = REQUEST_IDLE ^ 0x00010000U;
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_COM));
    partitions_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_COM]), 0U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_CTRL]), 1U);
    monitor_cycle();
    CHECK_EQ(status(), ST_REACTING | ST_ALARM);

    /* RAM that was never initialised as well */
    setup();
    request_of(SHM_PARTITION_CTRL)->state = 0U;
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    CHECK(ShM_Integration_EcuSafeStateRequested());
    partitions_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_CTRL]), 0U);

    /* --- a caller that is no partition has no checkpoint ---------------------- */
    setup();
    as_bsw();
    ShM_Tc3xx_SafeState_Alive();
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Tc3xx_SafeState_Alive();
    for (p = 0U; p < 8U; p++)
    {
        CHECK_EQ(Stub_WdgM_Indications((WdgM_SupervisedEntityIdType)p), 0U);
    }

    /* --- the checkpoint of the monitor: withheld in the cycle that sees the
     *     request, before any reset is requested ------------------------------ */
    setup();
    Stub_WdgM_Supervise(ENTITY_MONITOR);
    monitor_cycle();
    CHECK(Stub_WdgM_SupervisionCycle());
    request_by(SHM_PARTITION_CTRL);
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 1U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK(!Stub_WdgM_SupervisionCycle());
}

/* ------------------------------------------------------------------------- */
/* TC-49 Requests made in supervisor mode, arming                            */
/* ------------------------------------------------------------------------- */
static void test_ecu_reaction_supervisor(void)
{
    uint32_t dem;
    uint32_t i;

    /* --- a real violation: the alarm is raised inside the ProtectionHook ------ */
    setup();
    dem = Stub_Dem_Total();
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms), PRO_SHUTDOWN);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK(Stub_Smu_FspActive());
    CHECK_EQ(Stub_Smu_IllegalWrites(), 0U);
    /* neither Dem nor the Watchdog Manager is called in the hook */
    CHECK_EQ(Stub_Dem_Total(), dem);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    CHECK_EQ(request_of(SHM_PARTITION_CTRL)->cause,
             cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE));
    CHECK_EQ(status(), ST_ALARM);

    /* the monitor takes over */
    monitor_cycle();
    CHECK_EQ(status(), ST_REACTING | ST_ALARM);
    for (i = 0U; i < RESET_DELAY; i++)
    {
        CHECK_EQ(Stub_WdgM_Resets(), 0U);
        monitor_cycle();
    }
    CHECK_EQ(Stub_WdgM_Resets(), 1U);

    /* --- trusted code without partition ---------------------------------------- */
    setup();
    as_startup();
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK_EQ(monitor()->request.cause,
             cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_INVALID, SHM_CHANNEL_NONE));
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_SAFETY));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK(!ShM_Integration_SafeStateRequested(SHM_PARTITION_COM));
    monitor_cycle();
    CHECK_EQ(status(), ST_REACTING | ST_ALARM);

    /* --- before the SMU runs: nothing is commanded, the first cycle of the
     *     monitor requests the reset ------------------------------------------ */
    setup();
    Stub_Smu_SetState(STUB_SMU_START);
    as_startup();
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    CHECK_EQ(smu_commands(), 0U);
    CHECK_EQ(status(), ST_ALARM_FAILED);
    CHECK(resets_at_once());

    /* --- the announced access of the trap test is no request ------------------ */
    setup();
    CHECK_EQ(ShM_Integration_CheckAfterStartOs(), SHM_E_OK);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    CHECK_EQ(smu_commands(), 0U);
    CHECK(no_request());

    /* --- arming is reserved for supervisor mode -------------------------------- */
    request_by(SHM_PARTITION_CTRL);
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_ACCESS);
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    as_startup();
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_OK);
    CHECK(no_request());
}

/* ------------------------------------------------------------------------- */
/* ECU reaction: history over a reset, limit of the reset loop               */
/* ------------------------------------------------------------------------- */

#define ST_LOCKED           SHM_TC3XX_SAFESTATE_LOCKED
#define RESET_LIMIT         (3U)                /* starts of the example   */
#define HEAL_CYCLES         (6000U)             /* cycles of the example   */
#define HISTORY_MAGIC       (0x5348A5C3U)
#define REQUEST_REQUESTED   (0xC3A55A3CU)

static ShM_Tc3xx_SafeStateRecordType *record(uint32_t copy)
{
    return &ShM_Tc3xx_SafeStateConfig.history->record[copy];
}

static void record_bytes(const ShM_Tc3xx_SafeStateRecordType *r, uint8_t bytes[16])
{
    const uint32_t words[4] = { r->magic, r->count, r->cause, r->status };
    uint32_t i;

    for (i = 0U; i < 16U; i++)
    {
        bytes[i] = (uint8_t)(words[i / 4U] >> (8U * (i % 4U)));
    }
}

static uint32_t record_crc(const ShM_Tc3xx_SafeStateRecordType *r)
{
    uint8_t bytes[16];

    record_bytes(r, bytes);
    return ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), bytes, 16U));
}

/* The MAC the HSM gives a record, computed here without the Csm mock. */
static void record_mac(const ShM_Tc3xx_SafeStateRecordType *r, const uint8_t *key, uint8_t mac[16])
{
    ShM_CmacCtxType ctx;
    uint8_t bytes[16];

    record_bytes(r, bytes);
    ShM_Cmac_Start(&ctx, key);
    ShM_Cmac_Update(&ctx, bytes, 16U);
    ShM_Cmac_Finish(&ctx, mac);
}

/* A record as the monitor stores it: CRC and MAC fit. */
static void nv_make(ShM_Tc3xx_SafeStateNvRecordType *n, uint32_t magic, uint32_t count,
                    uint32_t why, uint32_t state)
{
    n->record.magic = magic;
    n->record.count = count;
    n->record.cause = why;
    n->record.status = state;
    n->record.crc = record_crc(&n->record);
    record_mac(&n->record, KEY_HISTORY, n->mac);
}

static bool nv_record_is(const void *block, uint32_t count, uint32_t why, uint32_t state)
{
    const ShM_Tc3xx_SafeStateNvRecordType *n = (const ShM_Tc3xx_SafeStateNvRecordType *)block;
    ShM_Tc3xx_SafeStateNvRecordType want;

    nv_make(&want, HISTORY_MAGIC, count, why, state);
    return (n != NULL) && (memcmp(n, &want, sizeof(want)) == 0);
}

static void record_set(uint32_t copy, uint32_t magic, uint32_t count, uint32_t why,
                       uint32_t state)
{
    ShM_Tc3xx_SafeStateRecordType *r = record(copy);

    r->magic = magic;
    r->count = count;
    r->cause = why;
    r->status = state;
    r->crc = record_crc(r);
}

/* both copies complete, equal, and with this content */
static bool history_is(uint32_t count, uint32_t why, uint32_t state)
{
    bool ok = true;
    uint32_t copy;

    for (copy = 0U; copy < 2U; copy++)
    {
        const ShM_Tc3xx_SafeStateRecordType *r = record(copy);

        ok = ok && (r->magic == HISTORY_MAGIC) && (r->crc == record_crc(r)) &&
             (r->count == count) && (r->cause == why) && (r->status == state);
    }
    return ok;
}

/* A reset with the supply present: the models start again, the start-up code
 * clears the RAM it initialises (the monitor lies there) and runs the
 * start-up of the example. The history and the requests keep their content. */
static ShM_ReturnType start_after(Mcu_ResetType reason)
{
    Stub_Mcu_Reset(reason);
    (void)memset(monitor(), 0, sizeof(ShM_Tc3xx_SafeStateMonitorType));
    clear_latches();
    as_startup();
    return ShM_Integration_InitPreOs();
}

/* The supply was lost: on top of what a reset does, the RAM that is not
 * initialised holds anything. Only the non-volatile memory is left. */
static ShM_ReturnType power_cycle(void)
{
    uint32_t p;

    (void)memset(record(0U), 0xA5, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));

    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        (void)memset(request_of((ShM_PartitionIdType)p), 0x5A,
                     sizeof(ShM_Tc3xx_SafeStateRequestType));
    }

    return start_after(MCU_POWER_ON_RESET);
}

static uint32_t nv_status(void)
{
    as_bsw();
    return ShM_Tc3xx_SafeState_GetNvStatus();
}

/* monitor cycles until the non-volatile memory holds the history, or 10 */
static uint32_t settle(void)
{
    uint32_t cycles = 0U;

    do
    {
        monitor_cycle();
        cycles++;
    } while (((nv_status() & SHM_TC3XX_SAFESTATE_NV_PENDING) != 0U) && (cycles < 10U));

    return cycles;
}

/* the block in the non-volatile memory holds a complete record with this content */
/* what a read delivers is this record, with its CRC and the MAC of the HSM */
static bool nv_is(uint32_t count, uint32_t why, uint32_t state)
{
    return nv_record_is(Stub_NvM_Block(), count, why, state);
}

static void nv_set(uint32_t magic, uint32_t count, uint32_t why, uint32_t state)
{
    ShM_Tc3xx_SafeStateNvRecordType n;

    nv_make(&n, magic, count, why, state);
    Stub_NvM_SetBlock(&n);
}

static void nv_provision(void)
{
    nv_set(HISTORY_MAGIC, 0U, 0U, 0U);
}

static void run_into_reaction(ShM_PartitionIdType partition)
{
    uint32_t i;

    request_by(partition);
    for (i = 0U; i <= RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    CHECK(Stub_WdgM_Resets() >= 1U);
}

/* what the start-up of the example found, as its BSW task reports it */
static bool found(uint32_t count, uint32_t why, uint32_t state, bool locked)
{
    ShM_Tc3xx_SafeStateHistoryInfoType info = { 0U, 0U, 0U, false };
    bool ok;

    as_bsw();
    ok = ShM_Integration_GetHistory(&info);
    return ok && (info.count == count) && (info.cause == why) && (info.status == state) &&
           (info.locked == locked);
}

static bool found_nothing(void)
{
    ShM_Tc3xx_SafeStateHistoryInfoType info;

    as_bsw();
    return !ShM_Integration_GetHistory(&info);
}

/* A start that has to rely on the copy of the history and finds no authentic
 * one. The example decides with nvFailClosed: the lock, with a cause of its
 * own. Built with the other decision (test_tc3xx_failopen): no history. */
#define FAIL_CLOSED         (ShM_Tc3xx_SafeStateConfig.nvFailClosed)
#define CAUSE_NV            SHM_TC3XX_SAFESTATE_CAUSE_NV

/* The first start of an ECU whose block was never written. */
static ShM_ReturnType first_start(void)
{
    environment();
    Stub_NvM_SetBlock(NULL);
    clear_latches();
    return ShM_Integration_InitPreOs();
}

static bool lost_start(ShM_ReturnType result)
{
    return result == (FAIL_CLOSED ? SHM_E_FAULT : SHM_E_OK);
}

static bool lost_history(void)
{
    return FAIL_CLOSED ? history_is(RESET_LIMIT, CAUSE_NV, 0U) : history_is(0U, 0U, 0U);
}

static bool lost_nv(void)
{
    return FAIL_CLOSED ? nv_is(RESET_LIMIT, CAUSE_NV, 0U) : nv_is(0U, 0U, 0U);
}

static bool lost_found(void)
{
    return FAIL_CLOSED ? found(RESET_LIMIT, CAUSE_NV, 0U, true) : found_nothing();
}

static bool lost_copy(uint32_t copy)
{
    return FAIL_CLOSED ? nv_record_is(Stub_NvM_Copy(copy), RESET_LIMIT, CAUSE_NV, 0U)
                       : nv_record_is(Stub_NvM_Copy(copy), 0U, 0U, 0U);
}

/* status of the reaction after such a start */
static uint32_t lost_status(void)
{
    return FAIL_CLOSED ? (ST_LOCKED | ST_ALARM) : 0U;
}

/* A partition asks for the safe state and the monitor reacts until the
 * watchdog reset is requested. */

static uint32_t g_countAtAlarm;
static uint32_t g_alarmsSeen;

/* the history as it is when the alarm command reaches the SMU */
static void at_alarm(void)
{
    if (g_alarmsSeen == 0U)
    {
        const ShM_Tc3xx_SafeStateRecordType *r = record(0U);

        g_countAtAlarm = ((r->magic == HISTORY_MAGIC) && (r->crc == record_crc(r)) &&
                          (r->status != 0U)) ? r->count : 0xDEADU;
    }
    g_alarmsSeen++;
}

/* ------------------------------------------------------------------------- */
/* TC-50 limit of the reset loop                                             */
/* ------------------------------------------------------------------------- */
static void test_reset_limit(void)
{
    const uint32_t first = cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CH_VEHICLE_STATE);
    const uint32_t second = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    const uint32_t third = cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint32_t writes;
    uint32_t i;
    uint32_t p;

    fill(data, sizeof(data), 7U);

    /* --- cold start: nothing on record ---------------------------------------- */
    setup();
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 0U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 0U);
    CHECK(history_is(0U, 0U, 0U));

    /* --- first run that ends in the reaction ---------------------------------- */
    as(SHM_PARTITION_CTRL);
    ShM_Port_ReportEvent(SHM_CH_VEHICLE_STATE, SHM_EVT_MEMPROT);
    /* a request in user mode is on record with the first cycle of the monitor,
     * and at the moment the alarm command is written */
    CHECK(history_is(0U, 0U, 0U));
    g_alarmsSeen = 0U;
    Stub_Smu_OnAlarm(at_alarm);
    monitor_cycle();
    CHECK_EQ(g_alarmsSeen, 1U);
    CHECK_EQ(g_countAtAlarm, 1U);
    CHECK(history_is(1U, first, ST_REACTING | ST_ALARM));
    for (i = 0U; i < RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    /* counted once, however long the reaction lasts */
    CHECK(history_is(1U, first, ST_REACTING | ST_ALARM | ST_RESET));

    /* --- second start: runs, and knows why it was reset ----------------------- */
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(no_request());
    CHECK_EQ(status(), 0U);
    CHECK_EQ(smu_commands(), 0U);
    CHECK(history_is(1U, first, 0U));
    monitor_cycle();
    CHECK(found(1U, first, ST_REACTING | ST_ALARM | ST_RESET, false));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 1U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 0U);
    /* reported once */
    monitor_cycle();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 1U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 2U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);

    run_into_reaction(SHM_PARTITION_SAFETY);
    CHECK(history_is(2U, second, ST_REACTING | ST_ALARM | ST_RESET));

    /* --- third start, ended by a violation the OS reports --------------------- */
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    monitor_cycle();
    CHECK(found(2U, second, ST_REACTING | ST_ALARM | ST_RESET, false));
    /* in supervisor mode the count is stored inside the hook, before the alarm */
    g_alarmsSeen = 0U;
    Stub_Smu_OnAlarm(at_alarm);
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms), PRO_SHUTDOWN);
    CHECK_EQ(g_alarmsSeen, 1U);
    CHECK_EQ(g_countAtAlarm, RESET_LIMIT);
    CHECK(history_is(RESET_LIMIT, third, ST_REACTING));
    for (i = 0U; i <= RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK(history_is(RESET_LIMIT, third, ST_REACTING | ST_ALARM | ST_RESET));

    /* --- fourth start: locked ---------------------------------------------- */
    writes = Stub_Fee_WriteCount();
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    /* the fault is signalled before the OS runs */
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_FSP), 1U);
    CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
    CHECK(Stub_Smu_FspActive());
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK(ShM_Integration_EcuSafeStateRequested());
    /* no data exchange, no trip counter spent */
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        as((ShM_PartitionIdType)p);
        CHECK(ShM_Integration_SafeStateRequested((ShM_PartitionIdType)p));
        CHECK_EQ(ShM_GetState(), SHM_STATE_UNINIT);
        Stub_WdgM_Supervise(ENTITY_OF[p]);
    }
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_UNINIT);
    CHECK_EQ(Stub_Fee_WriteCount(), writes);
    Stub_WdgM_Supervise(ENTITY_MONITOR);

    /* the watchdog is served, the fault stays signalled, no reset is requested */
    for (i = 0U; i < 10U; i++)
    {
        partitions_cycle();
        monitor_cycle();
        CHECK(Stub_WdgM_SupervisionCycle());
    }
    for (p = 0U; p < SHM_NUM_PARTITIONS; p++)
    {
        CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[p]), 10U);
    }
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 10U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 11U);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK(found(RESET_LIMIT, third, ST_REACTING | ST_ALARM | ST_RESET, true));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 1U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 1U);
    /* a locked start is not counted */
    CHECK(history_is(RESET_LIMIT, third, 0U));

    /* requests in a locked start change nothing: in user mode ... */
    request_by(SHM_PARTITION_CTRL);
    partitions_cycle();
    monitor_cycle();
    CHECK(Stub_WdgM_SupervisionCycle());
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_OF[SHM_PARTITION_CTRL]), 11U);
    /* ... and in supervisor mode, where only the alarm is raised again */
    as(SHM_PARTITION_COM);
    (void)Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_5ms);
    as_startup();
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_INVALID, SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 14U);
    partitions_cycle();
    monitor_cycle();
    CHECK(Stub_WdgM_SupervisionCycle());
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK(history_is(RESET_LIMIT, third, 0U));

    /* an SMU that no longer confirms: reported, still no reset */
    Stub_Smu_FailCommand(STUB_SMU_CMD_ALARM, true);
    monitor_cycle();
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM_FAILED);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 13U);
    Stub_Smu_FailCommand(STUB_SMU_CMD_ALARM, false);

    /* the lock cannot be ended in user mode */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_ACCESS);
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_ACCESS);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM_FAILED);
    CHECK(history_is(RESET_LIMIT, third, 0U));

    /* a monitor that loses its state in a locked start asks for the reset; ... */
    monitor()->state ^= 0x00000100U;
    monitor_cycle();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK((status() & ST_RESET) != 0U);

    /* --- ... the start after it, and every warm start, is locked again -------- */
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    monitor_cycle();
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 1U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);

    /* --- the lock outlasts the supply: the non-volatile memory holds the count,
     *     with the reaction of the monitor that lost its state on top ----------- */
    (void)settle();
    CHECK(nv_is(RESET_LIMIT + 1U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, 0U));
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    monitor_cycle();
    CHECK(found(RESET_LIMIT + 1U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, 0U, true));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 1U);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);

    /* --- it ends when the history is erased (TC-55) and the ECU starts again --- */
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_OK);
    (void)settle();
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(no_request());
    CHECK_EQ(status(), 0U);
    CHECK_EQ(smu_commands(), 0U);
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Total(), 0U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
    Stub_Smu_OnAlarm(NULL);
}

/* ------------------------------------------------------------------------- */
/* TC-51 history: read-out, healing, erasing                                 */
/* ------------------------------------------------------------------------- */
static void test_reset_history(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t safety = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    ShM_Tc3xx_SafeStateHistoryInfoType info = { 9U, 9U, 9U, true };
    uint32_t i;

    /* --- read-out ----------------------------------------------------------- */
    setup();
    /* nothing to hand out after a cold start */
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    CHECK_EQ(info.count, 9U);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    /* trusted callers only, once per start */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_ACCESS);
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(NULL), SHM_E_PARAM);
    CHECK_EQ(info.count, 9U);
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_OK);
    CHECK_EQ(info.count, 1U);
    CHECK_EQ(info.cause, ctrl);
    CHECK_EQ(info.status, ST_REACTING | ST_ALARM | ST_RESET);
    CHECK(!info.locked);
    info.count = 9U;
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    CHECK_EQ(info.count, 9U);
    /* the task of the example comes too late then, and reports nothing */
    monitor_cycle();
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Total(), 0U);

    /* --- healing: the count is kept until the run was long enough ------------- */
    for (i = 1U; i < (HEAL_CYCLES - 1U); i++)
    {
        monitor_cycle();
    }
    CHECK(history_is(1U, ctrl, 0U));
    monitor_cycle();
    CHECK(history_is(0U, 0U, 0U));
    /* written once: a history that is damaged afterwards stays as it is */
    record(1U)->count = 5U;
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(record(1U)->count, 5U);
    record(1U)->count = 0U;
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), HEAL_CYCLES + 2U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(smu_commands(), 0U);
    /* the reaction after it is the first again */
    run_into_reaction(SHM_PARTITION_SAFETY);
    CHECK(history_is(1U, safety, ST_REACTING | ST_ALARM | ST_RESET));

    /* --- a short run without reaction neither counts nor heals ---------------- */
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    for (i = 0U; i < 10U; i++)
    {
        monitor_cycle();
    }
    CHECK(found(1U, safety, ST_REACTING | ST_ALARM | ST_RESET, false));
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    CHECK(history_is(1U, safety, 0U));
    monitor_cycle();
    /* that run did not end in the reaction: nothing to report */
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Total(), 0U);
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    /* the cycles without request are counted from the start of each run */
    monitor()->cycles = 0xFFFFFFFFU;
    monitor_cycle();
    CHECK_EQ(monitor()->cycles, 0xFFFFFFFFU);
    CHECK(history_is(0U, 0U, 0U));

    /* --- erasing -------------------------------------------------------------- */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    /* a reaction that is running is the first one after the history was erased */
    request_by(SHM_PARTITION_SAFETY);
    monitor_cycle();
    CHECK(history_is(RESET_LIMIT, safety, ST_REACTING | ST_ALARM));
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_ACCESS);
    CHECK(history_is(RESET_LIMIT, safety, ST_REACTING | ST_ALARM));
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK(history_is(1U, safety, ST_REACTING | ST_ALARM));
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);

    /* erased in a locked start: the lock stays until the next start */
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK(found(RESET_LIMIT, ctrl, ST_REACTING | ST_ALARM | ST_RESET, true));
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(no_request());
    monitor_cycle();
    CHECK(found_nothing());
}

/* ------------------------------------------------------------------------- */
/* TC-52 history: faults                                                     */
/* ------------------------------------------------------------------------- */
static void test_reset_history_faults(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t safety = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    const uint32_t done = ST_REACTING | ST_ALARM | ST_RESET;
    uint32_t word;
    uint32_t bit;
    uint32_t i;

    /* --- one copy damaged, any word: the other one is used and both are
     *     written again -------------------------------------------------------- */
    for (word = 0U; word < 5U; word++)
    {
        for (i = 0U; i < 2U; i++)
        {
            uint32_t *words;

            bit = ((word * 7U) + (i * 13U)) % 32U;
            setup();
            run_into_reaction(SHM_PARTITION_CTRL);
            words = (uint32_t *)record(i);
            words[word] ^= ((uint32_t)1U << bit);
            CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
            CHECK(history_is(1U, ctrl, 0U));
            monitor_cycle();
            CHECK(found(1U, ctrl, done, false));
        }
    }

    /* --- reset in the middle of an update -------------------------------------- */
    /* first copy written, second one still old: the new one counts */
    setup();
    record_set(0U, HISTORY_MAGIC, 2U, safety, ST_REACTING);
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, 0U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    monitor_cycle();
    CHECK(found(2U, safety, ST_REACTING, false));
    /* first copy half written: the old one counts, the run is not lost
     * because its request is still stored (see below) */
    setup();
    record_set(0U, HISTORY_MAGIC, 2U, safety, ST_REACTING);
    record(0U)->crc = 0U;
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, ST_REACTING | ST_ALARM);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    monitor_cycle();
    CHECK(found(1U, ctrl, ST_REACTING | ST_ALARM, false));

    /* --- both copies damaged after a warm reset: one reaction is assumed ------- */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    record(0U)->count ^= 0x00010000U;
    record(1U)->cause ^= 0x00000001U;
    /* on top of the one reaction the non-volatile memory has on record */
    CHECK(nv_is(1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(2U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    monitor_cycle();
    CHECK(found(2U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U, false));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 1U);
    /* a complete record with another identification is no history either */
    record_set(0U, HISTORY_MAGIC ^ 0x00000010U, 2U, ctrl, ST_REACTING);
    record_set(1U, 0U, 2U, ctrl, ST_REACTING);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(2U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    /* RAM that was cleared; with a record without reaction in the
     * non-volatile memory the assumed reaction is the first */
    (void)memset(record(0U), 0, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    nv_provision();
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    CHECK(history_is(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    /* without any record there the start has nothing to count on: the first
     * reaction, or with nvFailClosed the lock */
    (void)memset(record(0U), 0, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    Stub_NvM_SetBlock(NULL);
    CHECK(lost_start(start_after(MCU_SW_RESET)));
    CHECK(FAIL_CLOSED ? history_is(RESET_LIMIT, CAUSE_NV, 0U)
                      : history_is(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));

    /* --- not after a warm reset: the content of the RAM is not looked at
     *     (a record without reaction in the non-volatile memory here; with
     *     another record: TC-53) ------------------------------------------------- */
    nv_provision();
    record_set(0U, HISTORY_MAGIC, 2U, ctrl, ST_REACTING);
    record_set(1U, HISTORY_MAGIC, 2U, ctrl, ST_REACTING);
    request_of(SHM_PARTITION_CTRL)->state = REQUEST_REQUESTED;
    CHECK_EQ(start_after(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    CHECK(no_request());
    record_set(0U, HISTORY_MAGIC, RESET_LIMIT, ctrl, ST_REACTING);
    record_set(1U, HISTORY_MAGIC, RESET_LIMIT, ctrl, ST_REACTING);
    CHECK_EQ(start_after(MCU_RESET_UNDEFINED), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    (void)memset(record(0U), 0xA5, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    CHECK_EQ(start_after(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK(found_nothing());

    /* --- the watchdog path alone: counted at the next start -------------------- */
    setup();
    for (i = 1U; i <= RESET_LIMIT; i++)
    {
        /* the monitor never runs; the partition withholds its checkpoint */
        Stub_WdgM_Supervise(ENTITY_OF[SHM_PARTITION_SAFETY]);
        request_by(SHM_PARTITION_SAFETY);
        partitions_cycle();
        CHECK(!Stub_WdgM_SupervisionCycle());
        CHECK(history_is(i - 1U, (i == 1U) ? 0U : safety, 0U));
        CHECK_EQ(start_after(MCU_WATCHDOG_RESET), (i < RESET_LIMIT) ? SHM_E_OK : SHM_E_FAULT);
        CHECK(history_is(i, safety, 0U));
        monitor_cycle();
        /* status 0: the monitor did not react in that run */
        CHECK(found(i, safety, 0U, i == RESET_LIMIT));
    }
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);

    /* two partitions asked: one run, counted once, the first one found is
     * the cause on record */
    setup();
    request_by(SHM_PARTITION_COM);
    request_by(SHM_PARTITION_SAFETY);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, safety, 0U));
    CHECK(no_request());

    /* the same when the monitor reacts */
    setup();
    request_by(SHM_PARTITION_COM);
    request_by(SHM_PARTITION_SAFETY);
    monitor_cycle();
    CHECK(history_is(1U, safety, ST_REACTING | ST_ALARM));

    /* a request that is stored is counted once: not again when the monitor
     * has counted that run */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK(ShM_Integration_SafeStateRequested(SHM_PARTITION_CTRL));
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));

    /* a request word that is not the pattern of a request is not counted:
     * cleared RAM, and a word with one bit changed */
    request_of(SHM_PARTITION_CTRL)->state = 0U;
    request_of(SHM_PARTITION_COM)->state = REQUEST_REQUESTED ^ 0x00000001U;
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK(no_request());
    monitor_cycle();
    CHECK(found_nothing());

    /* --- a monitor that lost its state takes the count from the history -------- */
    monitor()->state ^= 0x00000001U;
    monitor()->count = 77U;
    monitor()->flags = 0xFFFFFFFFU;
    monitor()->status = 0xFFFFFFE0U;
    monitor_cycle();
    CHECK(history_is(2U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, done));
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    /* counted once */
    monitor_cycle();
    CHECK(history_is(2U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, done));

    /* a monitor that was never armed, without usable history: first reaction */
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    (void)memset(monitor(), 0, sizeof(ShM_Tc3xx_SafeStateMonitorType));
    (void)memset(record(0U), 0xFF, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    /* whatever its memory holds: it is not used, and nothing is handed out */
    monitor()->count = 77U;
    monitor()->flags = 0x00000002U;
    monitor()->lastCount = 5U;
    as_bsw();
    {
        ShM_Tc3xx_SafeStateHistoryInfoType info;

        CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    }
    monitor_cycle();
    CHECK(history_is(1U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, done));
    /* the start after it sees a history again */
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    monitor_cycle();
    CHECK(found(1U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, done, false));

    /* --- the start-up code asks for the safe state: counted in that call ------- */
    as_startup();
    ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
    CHECK(history_is(2U, cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_INVALID, SHM_CHANNEL_NONE),
                     ST_REACTING));
    /* the partition that asks afterwards is not the cause on record */
    request_by(SHM_PARTITION_COM);
    monitor_cycle();
    CHECK(history_is(2U, cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_INVALID, SHM_CHANNEL_NONE),
                     ST_REACTING | ST_ALARM));
    /* nor after the history was erased and the monitor counts the run again */
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_OK);
    monitor_cycle();
    CHECK(history_is(1U, cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_INVALID, SHM_CHANNEL_NONE),
                     ST_REACTING | ST_ALARM));
}

/* ------------------------------------------------------------------------- */
/* TC-53 history in the non-volatile memory                                  */
/* ------------------------------------------------------------------------- */

#define NV_NO_DATA          SHM_TC3XX_SAFESTATE_NV_NO_DATA
#define NV_PENDING          SHM_TC3XX_SAFESTATE_NV_PENDING
#define NV_FAILED           SHM_TC3XX_SAFESTATE_NV_FAILED
#define NV_READ_POLLS       (20000U)            /* steps of the example    */
#define NV_READ_RETRIES     (2U)                /* of the example          */
#define NV_READ_ATTEMPTS    (1U + NV_READ_RETRIES)
#define NV_RETRY_WAIT_MS    (10U)               /* of the example          */
#define WAIT_TICKS          (NV_RETRY_WAIT_MS * STUB_GPT_TICKS_PER_MS)
#define GPT_STEP            (250U)              /* of the timer model      */
/* reads of the timer in one wait, and steps of the memory stack run
 * meanwhile: the read that finds the time over runs none */
#define WAIT_READS          (WAIT_TICKS / GPT_STEP)
#define WAIT_POLLS          (WAIT_READS - 1U)
#define WAIT_POLL_LIMIT     (NV_RETRY_WAIT_MS * 10000U) /* of the example callout */
/* steps of the memory stack in a start whose read job does not end: every
 * attempt waits its steps for it, every wait runs it */
#define STALLED_STEPS       ((NV_READ_ATTEMPTS * NV_READ_POLLS) + (NV_READ_RETRIES * WAIT_POLLS))
#define NV_RETRIED          SHM_TC3XX_SAFESTATE_NV_RETRIED
#define READ_RETRY          Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryRead)
#define NV_WRITE_CYCLES     (50U)               /* cycles of the example   */
#define NV_WRITES           Stub_NvM_Requests(STUB_NVM_OP_WRITE)

static uint32_t g_writesAtAlarm;

/* requests to the NVRAM Manager when the alarm command reaches the SMU */
static void at_alarm_nv(void)
{
    if (g_alarmsSeen == 0U)
    {
        g_writesAtAlarm = NV_WRITES;
    }

    g_alarmsSeen++;
}

static ShM_Tc3xx_SafeStateNvType *nv_work(void)
{
    return ShM_Tc3xx_SafeStateConfig.nv;
}

static void test_history_nv(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t safety = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    const uint32_t com = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_COM, SHM_CHANNEL_NONE);
    const uint32_t hook = cause(SHM_EVT_MEMPROT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t done = ST_REACTING | ST_ALARM | ST_RESET;
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint32_t writes;
    uint32_t i;

    fill(data, sizeof(data), 3U);

    /* --- first start of an ECU: the block was never written. What that start
     *     is, the configuration decides: the lock (the example; TC-61 for the
     *     way out of it) or a start without history. In both cases the start
     *     is told and the monitor stores what the start decided. ----------------- */
    CHECK(lost_start(first_start()));
    /* read before the OS runs, with the two steps of the memory stack it takes */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_MainCount(), 2U);
    CHECK(Stub_NvM_Block() == NULL);
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    /* only trusted code is told, and only the monitor of trusted code stores */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(), 0U);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(NV_WRITES, 0U);
    /* the monitor stores it: request, job, result */
    CHECK_EQ(settle(), 3U);
    CHECK(lost_nv());
    CHECK_EQ(nv_status(), NV_NO_DATA);
    for (i = 0U; i < 20U; i++)
    {
        monitor_cycle();
    }
    /* once */
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(lost_found());
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
    CHECK_EQ(Stub_IdsM_Total(), 0U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);

    /* --- an ECU after the end of line: a signed record without reaction.
     *     Nothing to tell and nothing to store. ----------------------------------- */
    setup();
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), 0U);
    for (i = 0U; i < 20U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 0U);
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Total(), 0U);

    /* --- a reaction: the RAM first, then the alarm, then the copy -------------- */
    request_by(SHM_PARTITION_CTRL);
    g_alarmsSeen = 0U;
    Stub_Smu_OnAlarm(at_alarm_nv);
    monitor_cycle();
    CHECK_EQ(g_alarmsSeen, 1U);
    CHECK_EQ(g_writesAtAlarm, 0U);
    Stub_Smu_OnAlarm(NULL);
    /* requested in the cycle of the alarm, after it */
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(history_is(1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), NV_PENDING);
    monitor_cycle();
    CHECK(nv_is(1U, ctrl, ST_REACTING | ST_ALARM));
    for (i = 1U; i < RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    /* the reaction took its course, as without the copy */
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK(history_is(1U, ctrl, done));
    /* the status bits that change with every cycle are not stored again */
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(nv_is(1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK_EQ(nv_status(), 0U);

    /* --- the supply is lost: the next start takes the history from the copy ---- */
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK(no_request());
    CHECK_EQ(status(), 0U);
    monitor_cycle();
    /* with the status the copy holds: that of the first cycle of the reaction */
    CHECK(found(1U, ctrl, ST_REACTING | ST_ALARM, false));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_SafeStateReset), 1U);
    /* that this run has not reacted is stored as well */
    (void)settle();
    CHECK(nv_is(1U, ctrl, 0U));
    CHECK_EQ(NV_WRITES, 1U);
    CHECK_EQ(nv_status(), 0U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);

    /* --- a short run and the supply lost again: the count is kept, nothing is
     *     reported twice, nothing is written ------------------------------------ */
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), 0U);
    for (i = 0U; i < 10U; i++)
    {
        monitor_cycle();
    }
    CHECK(found_nothing());
    CHECK_EQ(Stub_Dem_Total(), 0U);
    CHECK_EQ(NV_WRITES, 0U);

    /* --- second reaction; the reset overtakes the write job --------------------- */
    Stub_NvM_SetJobCycles(100U);
    run_into_reaction(SHM_PARTITION_SAFETY);
    CHECK(history_is(2U, safety, done));
    CHECK(Stub_NvM_Pending());
    CHECK(nv_is(1U, ctrl, 0U));
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    /* the RAM is the newer one; the copy follows in this start */
    CHECK(history_is(2U, safety, 0U));
    CHECK_EQ(nv_status(), NV_PENDING);
    CHECK_EQ(settle(), 3U);
    CHECK(nv_is(2U, safety, 0U));
    CHECK(found(2U, safety, done, false));

    /* --- third reaction, then the supply is lost: locked from the copy ---------- */
    run_into_reaction(SHM_PARTITION_COM);
    CHECK(nv_is(RESET_LIMIT, com, ST_REACTING | ST_ALARM));
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    CHECK(Stub_Smu_FspActive());
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_UNINIT);
    monitor_cycle();
    CHECK(found(RESET_LIMIT, com, ST_REACTING | ST_ALARM, true));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_ResetLimit), 1U);
    /* and again, however often the supply is switched */
    (void)settle();
    CHECK(nv_is(RESET_LIMIT, com, 0U));
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    monitor_cycle();
    CHECK(found(RESET_LIMIT, com, 0U, true));
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);

    /* --- healing reaches the copy ------------------------------------------------ */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    for (i = 0U; i < HEAL_CYCLES; i++)
    {
        monitor_cycle();
    }
    CHECK(history_is(0U, 0U, 0U));
    (void)settle();
    CHECK(nv_is(0U, 0U, 0U));
    /* two writes in that run: "has not reacted" and the healed count */
    CHECK_EQ(NV_WRITES, 2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));

    /* --- a reaction raised in supervisor mode: the hook does not call the
     *     NVRAM Manager, the monitor stores it ----------------------------------- */
    (void)settle();
    writes = NV_WRITES;
    as(SHM_PARTITION_CTRL);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms), PRO_SHUTDOWN);
    CHECK(history_is(1U, hook, ST_REACTING));
    CHECK_EQ(NV_WRITES, writes);
    monitor_cycle();
    CHECK_EQ(NV_WRITES, writes + 1U);
    monitor_cycle();
    CHECK(nv_is(1U, hook, ST_REACTING | ST_ALARM));

    /* never a second job, never the data of a job changed */
    CHECK_EQ(Stub_NvM_Violations(), 0U);
    CHECK_EQ(Stub_NvM_Refused(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-54 history in the non-volatile memory: faults                          */
/* ------------------------------------------------------------------------- */

static void test_history_nv_faults(void)
{
    static const NvM_RequestResultType failures[4] =
        { NVM_REQ_NOT_OK, NVM_REQ_INTEGRITY_FAILED, NVM_REQ_NV_INVALIDATED, NVM_REQ_BLOCK_SKIPPED };
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t safety = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    const uint32_t done = ST_REACTING | ST_ALARM | ST_RESET;
    uint32_t word;
    uint32_t i;

    /* --- the copy cannot be read after a loss of the supply: what it held is
     *     not counted, the start is told, the block is written again. The start
     *     is one without an authentic copy: with nvFailClosed locked with the
     *     cause of the missing copy, otherwise without history. That also holds
     *     if the NVRAM Manager hands out the content it reports as failed. ------- */
    for (i = 0U; i < 8U; i++)
    {
        /* a block reported as holding no data is not read again (TC-62) */
        const bool empty = (failures[i % 4U] == NVM_REQ_NV_INVALIDATED);
        const uint32_t retried = empty ? 0U : NV_RETRIED;

        setup();
        nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
        Stub_NvM_FailedReadCopies(i >= 4U);
        Stub_NvM_FailJobs(STUB_NVM_OP_READ, NV_READ_ATTEMPTS, failures[i % 4U]);
        CHECK(lost_start(power_cycle()));
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), empty ? 1U : NV_READ_ATTEMPTS);
        CHECK(lost_history());
        CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | retried);
        CHECK_EQ(settle(), 3U);
        CHECK(lost_nv());
        CHECK_EQ(nv_status(), NV_NO_DATA | retried);
        monitor_cycle();
        CHECK(lost_found());
    }

    /* the request is not accepted, in any attempt: no step of the memory
     * stack is run for it */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    Stub_NvM_RejectRequests(STUB_NVM_OP_READ, NV_READ_ATTEMPTS);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Rejected(), NV_READ_ATTEMPTS);
    /* none for a read; the wait before each repetition runs it (TC-64) */
    CHECK_EQ(Stub_NvM_MainCount(), NV_READ_RETRIES * WAIT_POLLS);
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);

    /* the job does not end: the start-up gives up after the configured steps
     * of every attempt (TC-67 for the attempts); the monitor asks for nothing
     * while that job may still use the image */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    Stub_NvM_Stall(true);
    CHECK(lost_start(power_cycle()));
    /* a job that may still be running is not asked for again */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_MainCount(), STALLED_STEPS);
    CHECK(lost_history());
    CHECK(Stub_NvM_Pending());
    for (i = 0U; i < 10U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 0U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    /* when it ends after all, the history of this start is stored over it */
    Stub_NvM_Stall(false);
    CHECK_EQ(settle(), 6U);
    CHECK(lost_nv());
    CHECK_EQ(NV_WRITES, 1U);

    /* the NVRAM Manager does not tell the result: a job may be pending, so
     * nothing is asked for at all; reported once when that lasts too long */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    Stub_NvM_FailStatus(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 0U);
    CHECK_EQ(Stub_NvM_MainCount(), 0U);
    CHECK(lost_history());
    for (i = 0U; i < (NV_WRITE_CYCLES - 1U); i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
    monitor_cycle();
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_FAILED);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    for (i = 0U; i < 20U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 0U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    Stub_NvM_FailStatus(false);
    (void)settle();
    CHECK(lost_nv());
    CHECK_EQ(nv_status(), NV_NO_DATA);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);

    /* what was read is no record: one bit changed in any word, another
     * identification */
    for (word = 0U; word < 6U; word++)
    {
        ShM_Tc3xx_SafeStateNvRecordType r;

        nv_make(&r, HISTORY_MAGIC, RESET_LIMIT, ctrl, ST_REACTING);

        if (word < 5U)
        {
            ((uint32_t *)&r.record)[word] ^= ((uint32_t)1U << ((word * 7U) + 3U));
        }
        else
        {
            /* CRC and MAC fit: only the identification is another one */
            nv_make(&r, HISTORY_MAGIC ^ 0x00000100U, RESET_LIMIT, ctrl, ST_REACTING);
        }

        setup();
        Stub_NvM_SetBlock(&r);
        CHECK(lost_start(power_cycle()));
        CHECK(lost_history());
        CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    }

    /* --- after a warm reset the RAM is used, whatever the copy says: another
     *     count, unreadable ------------------------------------------------------- */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    nv_set(HISTORY_MAGIC, 7U, safety, 0U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_PENDING);
    (void)settle();
    CHECK(nv_is(1U, ctrl, 0U));
    CHECK(found(1U, ctrl, done, false));

    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, NV_READ_ATTEMPTS, NVM_REQ_NOT_OK);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    (void)settle();
    CHECK(nv_is(1U, ctrl, 0U));

    /* --- the RAM kept its content and both copies in it are damaged: one
     *     reaction on top of what the non-volatile copy holds --------------------- */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT - 1U, ctrl, 0U);
    (void)memset(record(0U), 0, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    CHECK(history_is(RESET_LIMIT, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    monitor_cycle();
    CHECK(found(RESET_LIMIT, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U, true));

    /* a RAM that is destroyed at every reset does not defeat the limit */
    setup();
    for (i = 1U; i <= RESET_LIMIT; i++)
    {
        (void)memset(record(0U), 0, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
        CHECK_EQ(start_after(MCU_WATCHDOG_RESET), (i < RESET_LIMIT) ? SHM_E_OK : SHM_E_FAULT);
        CHECK(history_is(i, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
        (void)settle();
        CHECK(nv_is(i, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    }

    /* the count does not wrap */
    setup();
    nv_set(HISTORY_MAGIC, 0xFFFFFFFFU, ctrl, 0U);
    (void)memset(record(0U), 0, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_FAULT);
    CHECK(history_is(0xFFFFFFFFU, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));

    /* --- the write request is not accepted: three attempts for one content,
     *     reported once, and the reaction is not held up -------------------------- */
    setup();
    (void)settle();
    Stub_NvM_RejectRequests(STUB_NVM_OP_WRITE, 100U);
    request_by(SHM_PARTITION_CTRL);
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(nv_status(), NV_PENDING);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
    monitor_cycle();
    CHECK_EQ(Stub_NvM_Rejected(), 3U);
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    for (i = 3U; i <= RESET_DELAY; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(Stub_NvM_Rejected(), 3U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK(history_is(1U, ctrl, done));
    CHECK(nv_is(0U, 0U, 0U));
    /* the start after the reset stores what that run could not */
    Stub_NvM_RejectRequests(STUB_NVM_OP_WRITE, 0U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK_EQ(settle(), 3U);
    CHECK(nv_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), 0U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);

    /* --- the write job fails: twice, and the third attempt stores it ------------ */
    setup();
    record_set(0U, HISTORY_MAGIC, 1U, ctrl, 0U);
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_WRITE, 2U, NVM_REQ_NOT_OK);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    CHECK_EQ(settle(), 9U);
    CHECK_EQ(NV_WRITES, 3U);
    CHECK(nv_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), 0U);
    CHECK_EQ(Stub_Dem_Total(), 0U);

    /* three times: given up for this content, reported once, no further wear */
    setup();
    record_set(0U, HISTORY_MAGIC, 1U, ctrl, 0U);
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_WRITE, 3U, NVM_REQ_INTEGRITY_FAILED);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    for (i = 0U; i < 8U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(nv_status(), NV_PENDING);
    monitor_cycle();
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    for (i = 0U; i < 30U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 3U);
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    /* a new start tries again, also if the RAM of the copy kept its content
     * and the image could not be touched at that start */
    Stub_NvM_FailStatus(true);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    Stub_NvM_FailStatus(false);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    CHECK_EQ(settle(), 4U);
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(nv_is(1U, ctrl, 0U));

    setup();
    record_set(0U, HISTORY_MAGIC, 1U, ctrl, 0U);
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_WRITE, 3U, NVM_REQ_INTEGRITY_FAILED);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    for (i = 0U; i < 9U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    /* another content is not failed before it was tried */
    record_set(0U, HISTORY_MAGIC, 2U, safety, 0U);
    record_set(1U, HISTORY_MAGIC, 2U, safety, 0U);
    CHECK_EQ(nv_status(), NV_PENDING);
    /* the empty history is what the memory still holds: nothing to store */
    as_bsw();
    CHECK_EQ(ShM_Tc3xx_SafeState_ClearHistory(), SHM_E_OK);
    CHECK_EQ(nv_status(), 0U);
    /* and the next content has its own attempts */
    request_by(SHM_PARTITION_SAFETY);
    monitor_cycle();
    CHECK_EQ(NV_WRITES, 4U);
    CHECK_EQ(nv_status(), NV_PENDING);
    monitor_cycle();
    monitor_cycle();
    CHECK(nv_is(1U, safety, ST_REACTING | ST_ALARM));
    CHECK_EQ(nv_status(), 0U);

    /* --- the write job does not end: nothing else is asked for, reported
     *     when it is overdue, stored when it ends after all ----------------------- */
    setup();
    record_set(0U, HISTORY_MAGIC, 1U, ctrl, 0U);
    record_set(1U, HISTORY_MAGIC, 1U, ctrl, 0U);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    Stub_NvM_Stall(true);
    for (i = 0U; i < NV_WRITE_CYCLES; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(nv_status(), NV_PENDING);
    CHECK_EQ(Stub_Dem_Total(), 0U);
    monitor_cycle();
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    /* a history that changes meanwhile waits for the job as well */
    request_by(SHM_PARTITION_SAFETY);
    nv_work()->cycles = 0xFFFFFFFFU;
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(nv_work()->cycles, 0xFFFFFFFFU);
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(nv_is(0U, 0U, 0U));
    Stub_NvM_Stall(false);
    monitor_cycle();
    monitor_cycle();
    CHECK(nv_is(1U, ctrl, 0U));
    (void)settle();
    CHECK(nv_is(2U, safety, ST_REACTING | ST_ALARM | ST_RESET));
    CHECK_EQ(NV_WRITES, 2U);
    CHECK_EQ(nv_status(), 0U);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);

    /* --- a reset in the middle of a write job --------------------------------- */
    /* before anything was written: the older count after a loss of the supply */
    setup();
    nv_set(HISTORY_MAGIC, 1U, safety, 0U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    Stub_NvM_SetJobCycles(100U);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK(history_is(2U, ctrl, done));
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, safety, 0U));
    /* while one of the two NV blocks was written (TC-57): the same */
    Stub_NvM_SetJobCycles(100U);
    Stub_NvM_TearOnReset(true);
    run_into_reaction(SHM_PARTITION_CTRL);
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, safety, 0U));
    CHECK_EQ(nv_status(), 0U);
    /* with the supply present the RAM has it in both cases */
    Stub_NvM_SetJobCycles(100U);
    run_into_reaction(SHM_PARTITION_CTRL);
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    Stub_NvM_TearOnReset(false);
    CHECK(history_is(2U, ctrl, 0U));
    CHECK((nv_status() & NV_PENDING) != 0U);
    (void)settle();
    CHECK(nv_is(2U, ctrl, 0U));

    /* --- no history in RAM to follow: nothing is written, and it is told ------- */
    setup();
    (void)settle();
    (void)memset(record(0U), 0xFF, 2U * sizeof(ShM_Tc3xx_SafeStateRecordType));
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(NV_WRITES, 0U);
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    CHECK(nv_is(0U, 0U, 0U));

    /* --- work data of the copy damaged ------------------------------------------ */
    setup();
    (void)settle();
    /* a state that is none: the NVRAM Manager is asked whether a job is
     * pending, and as it is not known what the memory holds then, the history
     * is stored again */
    nv_work()->state ^= 0x00000010U;
    CHECK_EQ(settle(), 4U);
    CHECK_EQ(NV_WRITES, 1U);
    CHECK_EQ(nv_status(), 0U);
    /* what the memory is believed to hold: stored again */
    nv_work()->stored.count ^= 0x00000001U;
    CHECK_EQ(nv_status(), NV_PENDING);
    CHECK_EQ(settle(), 3U);
    nv_work()->stored.crc ^= 0x80000000U;
    CHECK_EQ(settle(), 3U);
    CHECK_EQ(NV_WRITES, 3U);
    for (i = 0U; i < 5U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 3U);
    /* attempts used up for the content of the image: no write, and told */
    nv_work()->stored.cause ^= 0x00000100U;
    nv_work()->attempts = 0xFFFFFFFFU;
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(NV_WRITES, 3U);
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    /* the flag of the start: one bit only */
    nv_work()->stored.cause ^= 0x00000100U;
    nv_work()->noData = 0xFFFFFFF0U;
    CHECK_EQ(nv_status(), NV_NO_DATA);
    nv_work()->noData = 0U;
    CHECK_EQ(nv_status(), 0U);

    CHECK_EQ(Stub_NvM_Violations(), 0U);
    CHECK_EQ(Stub_NvM_Refused(), 0U);
}

/* ------------------------------------------------------------------------- */
/* TC-55 diagnostic routine: erase the history                               */
/* ------------------------------------------------------------------------- */

#define ERASED      Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_HistoryErased)

/* the Dcm of the example lives in the trusted OS-Application */
static Std_ReturnType erase(Dcm_OpStatusType op, Dcm_NegativeResponseCodeType *nrc)
{
    as_bsw();
    return ShM_Tc3xx_Diag_EraseHistory_Start(op, nrc);
}

static void test_diag_erase(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    Dcm_NegativeResponseCodeType nrc = 0xEEU;
    Std_ReturnType result;
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint32_t calls;
    uint32_t i;

    fill(data, sizeof(data), 5U);

    /* --- an ECU that is locked, the lock in the non-volatile memory ------------- */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    monitor_cycle();

    /* not in user mode */
    as(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_Diag_EraseHistory_Start(DCM_INITIAL, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_CONDITIONSNOTCORRECT);
    nrc = 0xEEU;
    CHECK_EQ(ShM_Tc3xx_Diag_EraseHistory_Start(DCM_PENDING, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_CONDITIONSNOTCORRECT);
    /* not without a place for the response code, not with an operation
     * status that does not exist */
    CHECK_EQ(erase(DCM_INITIAL, NULL), E_NOT_OK);
    nrc = 0xEEU;
    CHECK_EQ(erase((Dcm_OpStatusType)0x04U, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_GENERALREJECT);
    CHECK(history_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(ERASED, 0U);

    /* --- start: erased in RAM at once, on record for the intrusion detection,
     *     pending until the non-volatile memory holds it -------------------------- */
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
    CHECK_EQ(nrc, DCM_POS_RESP);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(ERASED, 1U);
    CHECK(nv_is(RESET_LIMIT, ctrl, 0U));
    monitor_cycle();
    CHECK_EQ(erase(DCM_PENDING, &nrc), DCM_E_PENDING);
    monitor_cycle();
    CHECK(nv_is(0U, 0U, 0U));
    /* the monitor has not seen the result of the job yet */
    CHECK_EQ(erase(DCM_FORCE_RCRRP_OK, &nrc), DCM_E_PENDING);
    monitor_cycle();
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_PENDING, &nrc), E_OK);
    CHECK_EQ(nrc, DCM_POS_RESP);
    CHECK_EQ(ERASED, 1U);
    CHECK_EQ(NV_WRITES, 1U);
    /* the lock of this start stays: fault signalled, no data exchange, no reset */
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_UNINIT);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    /* the start after it runs, also after a loss of the supply */
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    monitor_cycle();
    CHECK(found_nothing());
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);

    /* --- the same after three reactions, ended by the reset the tester asks for -- */
    setup();
    for (i = 1U; i <= RESET_LIMIT; i++)
    {
        run_into_reaction(SHM_PARTITION_CTRL);
        CHECK_EQ(start_after(MCU_WATCHDOG_RESET), (i < RESET_LIMIT) ? SHM_E_OK : SHM_E_FAULT);
    }
    CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
    (void)settle();
    CHECK_EQ(erase(DCM_PENDING, &nrc), E_OK);
    CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_OK);
    CHECK(no_request());
    CHECK(nv_is(0U, 0U, 0U));

    /* --- nothing to erase: finished with the first call, on record all the same -- */
    (void)settle();
    calls = NV_WRITES;
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_INITIAL, &nrc), E_OK);
    CHECK_EQ(nrc, DCM_POS_RESP);
    CHECK_EQ(ERASED, 1U);
    monitor_cycle();
    monitor_cycle();
    CHECK_EQ(NV_WRITES, calls);

    /* --- refused while the monitor reacts: the reaction would be on record
     *     again at once ------------------------------------------------------------ */
    request_by(SHM_PARTITION_CTRL);
    monitor_cycle();
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_INITIAL, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_CONDITIONSNOTCORRECT);
    CHECK(history_is(1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK_EQ(ERASED, 1U);

    /* --- the non-volatile memory cannot be written: negative response, and
     *     the lock is still there after a loss of the supply ----------------------- */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    Stub_NvM_FailJobs(STUB_NVM_OP_WRITE, 3U, NVM_REQ_NOT_OK);
    nrc = 0xEEU;
    result = erase(DCM_INITIAL, &nrc);
    calls = 0U;
    while ((result == DCM_E_PENDING) && (calls < 20U))
    {
        CHECK_EQ(nrc, DCM_POS_RESP);
        monitor_cycle();
        result = erase(DCM_PENDING, &nrc);
        calls++;
    }
    CHECK_EQ(result, E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_GENERALPROGRAMMINGFAILURE);
    CHECK_EQ(calls, 9U);
    CHECK(nv_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    /* the tester repeats the routine with a memory that works */
    CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
    (void)settle();
    CHECK_EQ(erase(DCM_PENDING, &nrc), E_OK);
    CHECK_EQ(ERASED, 1U);
    CHECK_EQ(power_cycle(), SHM_E_OK);

    /* --- a write job that does not end: negative response when it is overdue ---- */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    Stub_NvM_Stall(true);
    CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
    for (i = 0U; i < NV_WRITE_CYCLES; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(erase(DCM_PENDING, &nrc), DCM_E_PENDING);
    monitor_cycle();
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_PENDING, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_GENERALPROGRAMMINGFAILURE);

    /* --- the Dcm cancels the routine: nothing is undone, the monitor goes on ---- */
    Stub_NvM_Stall(false);
    nrc = 0xEEU;
    CHECK_EQ(erase(DCM_CANCEL, &nrc), E_OK);
    CHECK_EQ(nrc, DCM_POS_RESP);
    CHECK(history_is(0U, 0U, 0U));
    (void)settle();
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(ERASED, 1U);

    CHECK_EQ(Stub_NvM_Violations(), 0U);
    CHECK_EQ(Stub_NvM_Refused(), 0U);
}

/* ========================================================================= */
/* TC-56: the copy of the history carries a MAC of the HSM                   */
/* ========================================================================= */
#define NV_NOT_AUTHENTIC    SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC
#define FORGED              Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_HistoryForged)

static void test_history_mac(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t done = ST_REACTING | ST_ALARM | ST_RESET;
    Dcm_NegativeResponseCodeType nrc = 0xEEU;
    ShM_Tc3xx_SafeStateNvRecordType n;
    ShM_Tc3xx_SafeStateNvRecordType other;
    uint32_t variant;
    uint32_t i;

    /* --- what the monitor stores is signed by the HSM -------------------------- */
    setup();
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_History_Verify);
    run_into_reaction(SHM_PARTITION_CTRL);
    /* nv_is() computes the MAC itself, with the key of the history */
    CHECK(nv_is(1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK(nv_record_is(Stub_NvM_Copy(0U), 1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK(nv_record_is(Stub_NvM_Copy(1U), 1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_History_Generate);
    /* a record of another content has another MAC */
    nv_make(&n, HISTORY_MAGIC, 1U, ctrl, ST_REACTING | ST_ALARM);
    nv_make(&other, HISTORY_MAGIC, 0U, 0U, 0U);
    CHECK(memcmp(n.mac, other.mac, sizeof(n.mac)) != 0);
    /* the next start verifies all 128 bits with the job of the start-up code */
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_History_Verify);
    CHECK_EQ(Stub_Csm_LastVerifyBits(), 128U);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status() & (NV_NO_DATA | NV_NOT_AUTHENTIC), 0U);
    monitor_cycle();
    CHECK(found(1U, ctrl, ST_REACTING | ST_ALARM, false));
    CHECK_EQ(FORGED, 0U);

    /* --- a record this ECU did not write is not used: its count and its cause
     *     decide nothing. The start is one without an authentic copy, which the
     *     configuration makes a start without history or a locked one, with the
     *     cause of the missing copy and not that of the record. --------------------- */
    /* complete and with the right CRC, and it says that the limit is reached */
    for (variant = 0U; variant < 5U; variant++)
    {
        setup();
        nv_make(&n, HISTORY_MAGIC, RESET_LIMIT, ctrl, done);

        switch (variant)
        {
            case 0U:    /* no MAC */
                (void)memset(n.mac, 0, sizeof(n.mac));
                break;
            case 1U:    /* the MAC of another key of the same HSM */
                record_mac(&n.record, KEY_COMCMD, n.mac);
                break;
            case 2U:    /* one bit of the MAC, first byte */
                n.mac[0] ^= 0x01U;
                break;
            case 3U:    /* one bit of the MAC, last byte */
                n.mac[15] ^= 0x80U;
                break;
            default:    /* the MAC of a record this ECU did write */
                nv_make(&other, HISTORY_MAGIC, 0U, 0U, 0U);
                (void)memcpy(n.mac, other.mac, sizeof(n.mac));
                break;
        }

        Stub_NvM_SetBlock(&n);
        i = Stub_Csm_CallCount();
        CHECK(lost_start(power_cycle()));
        CHECK(lost_history());
        CHECK_EQ(status(), lost_status());
        /* the answer of the HSM is final: read once, verified once */
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
        CHECK_EQ(Stub_Csm_CallCount(), i + 1U);
        /* told apart from a record that is damaged or missing */
        CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
        CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
        monitor_cycle();
        CHECK(lost_found());
        /* reported as a security event, once per start */
        CHECK_EQ(FORGED, 1U);
        (void)settle();
        /* replaced by a record of this ECU; the finding stays for this start */
        CHECK(lost_nv());
        CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC);
        for (i = 0U; i < 5U; i++)
        {
            monitor_cycle();
        }
        CHECK_EQ(FORGED, 1U);
        CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
        /* no reset from it */
        CHECK_EQ(Stub_WdgM_Resets(), 0U);
        /* only trusted code is told */
        as(SHM_PARTITION_COM);
        CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(), 0U);
    }

    /* --- a record of this ECU is taken, also the one that locks ---------------- */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, done);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK_EQ(nv_status() & (NV_NO_DATA | NV_NOT_AUTHENTIC), 0U);
    monitor_cycle();
    CHECK(found(RESET_LIMIT, ctrl, done, true));
    CHECK_EQ(FORGED, 0U);
    (void)settle();

    /* --- a forged record does not end a lock while the RAM has the history ----- */
    nv_make(&n, HISTORY_MAGIC, 0U, 0U, 0U);
    (void)memset(n.mac, 0x5A, sizeof(n.mac));
    Stub_NvM_SetBlock(&n);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    CHECK(history_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    (void)settle();
    /* and is replaced by the record of the lock */
    CHECK(nv_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(FORGED, 1U);
    /* After a loss of the supply only the copy is left. With nvFailClosed
     * the ECU stays locked; without it the forged record ends the lock, as
     * a destroyed block does. It is reported in both cases. */
    Stub_NvM_SetBlock(&n);
    CHECK(lost_start(power_cycle()));
    CHECK(lost_history());
    CHECK_EQ(status(), lost_status());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    monitor_cycle();
    CHECK_EQ(FORGED, 1U);

    /* --- the HSM cannot verify, in any attempt of the start (TC-62 for the
     *     attempts): no record is authentic, none is called forged ---------------- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Csm_FailCalls(NV_READ_ATTEMPTS, E_NOT_OK);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_History_Verify);
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    monitor_cycle();
    CHECK_EQ(FORGED, 0U);
    /* a Csm that reports success without a result: not authentic */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, done);
    Stub_Csm_NoVerifyResult(true);
    CHECK(lost_start(power_cycle()));
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    /* a record with a damaged CRC is not handed to the HSM at all */
    setup();
    nv_make(&n, HISTORY_MAGIC, 1U, ctrl, 0U);
    n.record.count = 2U;
    Stub_NvM_SetBlock(&n);
    i = Stub_Csm_CallCount();
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Csm_CallCount(), i);
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);

    /* --- the HSM does not sign: nothing is stored without MAC ------------------ */
    setup();
    (void)settle();
    CHECK_EQ(NV_WRITES, 0U);
    Stub_Csm_FailCall(1U, E_NOT_OK);
    request_by(SHM_PARTITION_CTRL);
    monitor_cycle();
    /* the reaction did not wait for it */
    CHECK_EQ(status() & (ST_REACTING | ST_ALARM), ST_REACTING | ST_ALARM);
    CHECK_EQ(NV_WRITES, 0U);
    CHECK_EQ(nv_work()->attempts, 1U);
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), NV_PENDING);
    /* tried again in the next cycle */
    monitor_cycle();
    CHECK_EQ(NV_WRITES, 1U);
    monitor_cycle();
    CHECK(nv_is(1U, ctrl, ST_REACTING | ST_ALARM));
    monitor_cycle();
    CHECK_EQ(nv_work()->attempts, 0U);
    CHECK_EQ(NV_WRITES, 1U);

    /* a MAC of another length is no MAC: three attempts, then it is reported,
     * and the diagnostic routine does not claim that the history is erased */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(2U, ctrl, 0U));
    Stub_Csm_SetMacLength(8U);
    CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
    CHECK(history_is(0U, 0U, 0U));
    for (i = 0U; i < 10U; i++)
    {
        monitor_cycle();
    }
    CHECK_EQ(NV_WRITES, 0U);
    CHECK_EQ(nv_work()->attempts, 3U);
    CHECK_EQ(nv_status(), NV_PENDING | NV_FAILED);
    CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 1U);
    CHECK_EQ(erase(DCM_PENDING, &nrc), E_NOT_OK);
    CHECK_EQ(nrc, DCM_E_GENERALPROGRAMMINGFAILURE);
    /* the memory still holds the authentic record of before */
    CHECK(nv_is(2U, ctrl, 0U));
    CHECK_EQ(Stub_NvM_Violations(), 0U);
    /* the next start stores what the RAM kept */
    Stub_Csm_SetMacLength(16U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    (void)settle();
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), 0U);
}

/* ========================================================================= */
/* TC-57: the copy of the history is a redundant block of the NVRAM Manager  */
/* ========================================================================= */
static void test_history_redundant(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    const uint32_t safety = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_SAFETY, SHM_CHANNEL_NONE);
    const uint32_t done = ST_REACTING | ST_ALARM | ST_RESET;
    ShM_Tc3xx_SafeStateNvRecordType n;
    uint32_t copy;

    /* --- both NV blocks are written -------------------------------------------- */
    setup();
    (void)settle();
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK(nv_record_is(Stub_NvM_Copy(0U), 1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK(nv_record_is(Stub_NvM_Copy(1U), 1U, ctrl, ST_REACTING | ST_ALARM));
    CHECK_EQ(NV_WRITES, 1U);

    /* --- one NV block is lost: the other one has the history ------------------- */
    for (copy = 0U; copy < 2U; copy++)
    {
        setup();
        nv_set(HISTORY_MAGIC, RESET_LIMIT - 1U, ctrl, done);
        Stub_NvM_DamageCopy(copy);
        CHECK_EQ(power_cycle(), SHM_E_OK);
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
        CHECK(history_is(RESET_LIMIT - 1U, ctrl, 0U));
        CHECK_EQ(nv_status() & (NV_NO_DATA | NV_NOT_AUTHENTIC | NV_RETRIED), 0U);
        monitor_cycle();
        CHECK(found(RESET_LIMIT - 1U, ctrl, done, false));
        /* the NVRAM Manager restores the first one from the second */
        CHECK_EQ(Stub_NvM_Recoveries(), (copy == 0U) ? 1U : 0U);
        /* and the write of this start brings both up to date */
        (void)settle();
        CHECK(nv_record_is(Stub_NvM_Copy(0U), RESET_LIMIT - 1U, ctrl, 0U));
        CHECK(nv_record_is(Stub_NvM_Copy(1U), RESET_LIMIT - 1U, ctrl, 0U));
        CHECK_EQ(Stub_Dem_Count(DemConf_DemEventParameter_ShM_HistoryStorage), 0U);
        CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_HistoryForged), 0U);
        /* the lock is kept as well */
        setup();
        nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, done);
        Stub_NvM_DamageCopy(copy);
        CHECK_EQ(power_cycle(), SHM_E_FAULT);
        CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
    }

    /* A NVRAM Manager that does not restore: this unit does not repair either
     * while it has nothing to store. The lost redundancy is a matter of the
     * NVRAM Manager (NVM_E_LOSS_OF_REDUNDANCY). */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_DamageCopy(0U);
    Stub_NvM_Recover(false);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(settle(), 1U);
    CHECK_EQ(NV_WRITES, 0U);
    CHECK(Stub_NvM_Copy(0U) == NULL);
    /* the next record goes to the lost block first: a reset at that time
     * leaves the good one as it is */
    Stub_NvM_SetJobCycles(100U);
    Stub_NvM_TearOnReset(true);
    run_into_reaction(SHM_PARTITION_SAFETY);
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    Stub_NvM_TearOnReset(false);
    /* and a write that is not interrupted restores the redundancy */
    run_into_reaction(SHM_PARTITION_SAFETY);
    CHECK(nv_record_is(Stub_NvM_Copy(0U), 2U, safety, ST_REACTING | ST_ALARM));
    CHECK(nv_record_is(Stub_NvM_Copy(1U), 2U, safety, ST_REACTING | ST_ALARM));

    /* --- both NV blocks are lost: a start without an authentic copy ------------ */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, done);
    Stub_NvM_DamageCopy(0U);
    Stub_NvM_DamageCopy(1U);
    CHECK(lost_start(power_cycle()));
    CHECK(lost_history());
    /* a fault of the memory, not a manipulation; read again in vain */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    (void)settle();
    /* both are written again with what the start decided */
    CHECK(lost_copy(0U));
    CHECK(lost_copy(1U));
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_HistoryForged), 0U);

    /* --- the supply is lost while the record of a reaction is written ---------- */
    /* during the first NV block: the other one still has the older count */
    setup();
    nv_set(HISTORY_MAGIC, 1U, safety, 0U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    Stub_NvM_SetJobCycles(100U);
    Stub_NvM_TearOnReset(true);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK(history_is(2U, ctrl, done));
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(Stub_NvM_Copy(1U) == NULL);
    CHECK(history_is(1U, safety, 0U));
    CHECK_EQ(nv_status(), 0U);
    monitor_cycle();
    CHECK(found_nothing());
    /* during the second NV block: the first one has the new count already */
    setup();
    nv_set(HISTORY_MAGIC, 1U, safety, 0U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    Stub_NvM_SetJobCycles(8U);
    Stub_NvM_TearOnReset(true);
    run_into_reaction(SHM_PARTITION_CTRL);
    CHECK(Stub_NvM_Pending());
    CHECK(nv_record_is(Stub_NvM_Copy(1U), 2U, ctrl, ST_REACTING | ST_ALARM));
    CHECK(nv_record_is(Stub_NvM_Copy(0U), 1U, safety, 0U));
    Stub_NvM_SetJobCycles(2U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    Stub_NvM_TearOnReset(false);
    CHECK(history_is(2U, ctrl, 0U));
    monitor_cycle();
    CHECK(found(2U, ctrl, ST_REACTING | ST_ALARM, false));
    (void)settle();
    CHECK(nv_record_is(Stub_NvM_Copy(0U), 2U, ctrl, 0U));
    CHECK(nv_record_is(Stub_NvM_Copy(1U), 2U, ctrl, 0U));
    /* in no case was the block left without a complete record */
    CHECK_EQ(Stub_NvM_Violations(), 0U);

    /* --- the redundancy is against faults, not against manipulation ------------ */
    /* A first NV block that was replaced together with the CRC of the NVRAM
     * Manager is what the NVRAM Manager delivers; the authentic second one is
     * not looked at. The MAC keeps the record from being used. */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    nv_make(&n, HISTORY_MAGIC, RESET_LIMIT, safety, done);
    (void)memset(n.mac, 0, sizeof(n.mac));
    Stub_NvM_SetCopy(0U, &n);
    CHECK(lost_start(power_cycle()));
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    CHECK_EQ(Stub_NvM_Recoveries(), 0U);
}

/* ========================================================================= */
/* TC-61: first start of an ECU and the step at the end of line              */
/* ========================================================================= */
static void test_end_of_line(void)
{
    Dcm_NegativeResponseCodeType nrc = 0xEEU;
    uint8_t data[SHM_LEN_VEHICLE_STATE];
    uint8_t buffer[SHM_LEN_VEHICLE_STATE];
    uint32_t length = 0U;
    uint32_t i;

    fill(data, sizeof(data), 7U);

    /* --- the ECU as it is built: nothing in the non-volatile memory. The
     *     example fails closed: this start is locked, with the cause of the
     *     missing copy. Without nvFailClosed it is a start without history. ----- */
    CHECK(lost_start(first_start()));
    CHECK_EQ(status(), lost_status());
    CHECK(lost_history());
    for (i = 0U; i < 20U; i++)
    {
        monitor_cycle();
    }
    CHECK(lost_found());
    CHECK(lost_nv());
    CHECK_EQ(NV_WRITES, 1U);
    /* not a reaction: no reset, and nothing was forged */
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(FORGED, 0U);
    as(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)),
             FAIL_CLOSED ? SHM_E_UNINIT : SHM_E_OK);

    if (FAIL_CLOSED)
    {
        /* the fault is signalled while the lock lasts */
        CHECK_EQ(Stub_Smu_Alarms(), SMU_ALARM_BIT);
        /* neither a reset nor a loss of the supply ends it: the record of
         * the lock is stored, signed, with its cause */
        CHECK_EQ(start_after(MCU_SW_RESET), SHM_E_FAULT);
        CHECK(history_is(RESET_LIMIT, CAUSE_NV, 0U));
        CHECK_EQ(power_cycle(), SHM_E_FAULT);
        CHECK(history_is(RESET_LIMIT, CAUSE_NV, 0U));
        CHECK_EQ(nv_status(), 0U);
        monitor_cycle();
        CHECK(found(RESET_LIMIT, CAUSE_NV, 0U, true));
        CHECK_EQ(Stub_WdgM_Resets(), 0U);

        /* the step at the end of line: the erase routine ... */
        CHECK_EQ(erase(DCM_INITIAL, &nrc), DCM_E_PENDING);
        CHECK_EQ(nrc, DCM_POS_RESP);
        for (i = 0U; i < 3U; i++)
        {
            monitor_cycle();
        }
        nrc = 0xEEU;
        CHECK_EQ(erase(DCM_PENDING, &nrc), E_OK);
        CHECK_EQ(nrc, DCM_POS_RESP);
        CHECK_EQ(ERASED, 1U);
        CHECK(nv_is(0U, 0U, 0U));
        /* ... and a reset: until then this start stays locked */
        CHECK_EQ(status(), ST_LOCKED | ST_ALARM);
        as(SHM_PARTITION_SAFETY);
        CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_UNINIT);
    }

    /* --- the ECU as it leaves the line: every start from now on ---------------- */
    for (i = 0U; i < 3U; i++)
    {
        CHECK_EQ(power_cycle(), SHM_E_OK);
        CHECK_EQ(status(), 0U);
        CHECK(history_is(0U, 0U, 0U));
        CHECK_EQ(nv_status(), 0U);
        as(SHM_PARTITION_SAFETY);
        CHECK_EQ(ShM_Write(SHM_CH_VEHICLE_STATE, data, sizeof(data)), SHM_E_OK);
        as(SHM_PARTITION_CTRL);
        CHECK_EQ(ShM_Read(SHM_CH_VEHICLE_STATE, buffer, sizeof(buffer), &length), SHM_E_OK);
        monitor_cycle();
        monitor_cycle();
        CHECK(found_nothing());
        CHECK_EQ(NV_WRITES, 0U);
        CHECK_EQ(Stub_Smu_Alarms(), 0U);
        CHECK_EQ(Stub_Dem_Total(), 0U);
        CHECK_EQ(Stub_IdsM_Total(), 0U);
    }

    /* --- repair: the data flash was erased or its content replaced by that of
     *     another ECU (signed with another key). The same step is needed again. -- */
    for (i = 0U; i < 2U; i++)
    {
        if (i == 0U)
        {
            Stub_NvM_SetBlock(NULL);
        }
        else
        {
            ShM_Tc3xx_SafeStateNvRecordType n;

            nv_make(&n, HISTORY_MAGIC, 0U, 0U, 0U);
            record_mac(&n.record, KEY_TORQUE, n.mac);
            Stub_NvM_SetBlock(&n);
        }

        CHECK(lost_start(power_cycle()));
        CHECK(lost_history());
        CHECK_EQ(nv_status(), (i == 0U) ? (NV_NO_DATA | NV_PENDING)
                                        : (NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING));
        monitor_cycle();
        CHECK_EQ(FORGED, i);

        if (FAIL_CLOSED)
        {
            /* the routine is started while the record of the lock is still
             * being written: it waits for that job and for its own */
            Std_ReturnType result = erase(DCM_INITIAL, &nrc);
            uint32_t polls = 0U;

            CHECK(Stub_NvM_Pending());

            while ((result == DCM_E_PENDING) && (polls < 10U))
            {
                monitor_cycle();
                result = erase(DCM_PENDING, &nrc);
                polls++;
            }

            CHECK_EQ(result, E_OK);
            CHECK_EQ(nrc, DCM_POS_RESP);
        }
        else
        {
            (void)settle();
        }

        CHECK(nv_is(0U, 0U, 0U));
        CHECK_EQ(power_cycle(), SHM_E_OK);
        CHECK(history_is(0U, 0U, 0U));
    }

    CHECK_EQ(Stub_NvM_Violations(), 0U);
}

/* ========================================================================= */
/* TC-62: the read of the copy at the start is repeated before it is given up */
/* ========================================================================= */
static void test_history_read_retry(void)
{
    static const NvM_RequestResultType failures[3] =
        { NVM_REQ_NOT_OK, NVM_REQ_INTEGRITY_FAILED, NVM_REQ_BLOCK_SKIPPED };
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    ShM_Tc3xx_SafeStateNvRecordType n;
    uint32_t failing;
    uint32_t calls;
    uint32_t i;

    /* --- no fault: one read, one verification, nothing to tell ----------------- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    calls = Stub_Csm_CallCount();
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_Csm_CallCount(), calls + 1U);
    CHECK_EQ(nv_status(), 0U);
    monitor_cycle();
    CHECK_EQ(READ_RETRY, 0U);

    /* --- the read job fails and works when it is asked for again: the start
     *     has the history, and with it the lock. Told, and reported once. --------- */
    for (i = 0U; i < 3U; i++)
    {
        for (failing = 1U; failing <= NV_READ_RETRIES; failing++)
        {
            setup();
            nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
            Stub_NvM_FailJobs(STUB_NVM_OP_READ, failing, failures[i]);
            CHECK_EQ(power_cycle(), SHM_E_OK);
            CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), failing + 1U);
            CHECK(history_is(1U, ctrl, 0U));
            CHECK_EQ(status(), 0U);
            CHECK_EQ(nv_status(), NV_RETRIED);
            monitor_cycle();
            /* the record holds no reaction of the previous run */
            CHECK(found_nothing());
            CHECK_EQ(READ_RETRY, 1U);
            monitor_cycle();
            monitor_cycle();
            CHECK_EQ(READ_RETRY, 1U);
            CHECK_EQ(Stub_Dem_Total(), 1U);
            CHECK_EQ(NV_WRITES, 0U);
            /* only trusted code is told */
            as(SHM_PARTITION_COM);
            CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(), 0U);
        }
    }

    /* an authentic lock is found in the last attempt, with its own cause */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, NV_READ_RETRIES, NVM_REQ_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);
    CHECK(history_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);

    /* one failure more than there are attempts: a start without the copy */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, NV_READ_ATTEMPTS, NVM_REQ_NOT_OK);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);
    CHECK(lost_history());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    monitor_cycle();
    CHECK_EQ(READ_RETRY, 1U);
    /* the job that would have worked was not asked for */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);

    /* --- the read request is not accepted, then accepted ----------------------- */
    for (failing = 1U; failing <= NV_READ_RETRIES; failing++)
    {
        setup();
        nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
        Stub_NvM_RejectRequests(STUB_NVM_OP_READ, failing);
        CHECK_EQ(power_cycle(), SHM_E_OK);
        CHECK_EQ(Stub_NvM_Rejected(), failing);
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
        CHECK(history_is(2U, ctrl, 0U));
        CHECK_EQ(nv_status(), NV_RETRIED);
    }

    /* --- the HSM gives no answer, then verifies: the record is read again and
     *     handed to it again; nothing is called forged ---------------------------- */
    for (failing = 1U; failing <= NV_READ_RETRIES; failing++)
    {
        setup();
        nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
        calls = Stub_Csm_CallCount();
        Stub_Csm_FailCalls(failing, E_NOT_OK);
        CHECK_EQ(power_cycle(), SHM_E_OK);
        CHECK_EQ(Stub_Csm_CallCount(), calls + failing + 1U);
        CHECK_EQ(Stub_Csm_LastJob(), CsmConf_CsmJob_ShM_History_Verify);
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), failing + 1U);
        CHECK(history_is(2U, ctrl, 0U));
        CHECK_EQ(nv_status(), NV_RETRIED);
        monitor_cycle();
        CHECK_EQ(FORGED, 0U);
        CHECK_EQ(READ_RETRY, 1U);
    }
    /* in every attempt: a start without the copy, with as many jobs and no more */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    calls = Stub_Csm_CallCount();
    Stub_Csm_FailCalls(NV_READ_ATTEMPTS + 5U, E_NOT_OK);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Csm_CallCount(), calls + NV_READ_ATTEMPTS);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    Stub_Csm_FailCalls(0U, E_NOT_OK);
    /* a failed job and an HSM without answer in the same start share the attempts */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    Stub_Csm_FailCalls(1U, E_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), NV_READ_ATTEMPTS);
    CHECK(history_is(2U, ctrl, 0U));

    /* --- not repeated: what will not change, and what may still be running ----- */
    /* the block holds no data */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NV_INVALIDATED);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    /* a record that is damaged: not read again, not handed to the HSM */
    setup();
    nv_make(&n, HISTORY_MAGIC, 1U, ctrl, 0U);
    n.record.crc ^= 0x00010000U;
    Stub_NvM_SetBlock(&n);
    calls = Stub_Csm_CallCount();
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_Csm_CallCount(), calls);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    /* a record with a wrong MAC: the answer of the HSM is final. Also after
     * an attempt that failed. */
    setup();
    nv_make(&n, HISTORY_MAGIC, 0U, 0U, 0U);
    n.mac[7] ^= 0x10U;
    Stub_NvM_SetBlock(&n);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    calls = Stub_Csm_CallCount();
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 2U);
    CHECK_EQ(Stub_Csm_CallCount(), calls + 1U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING | NV_RETRIED);
    /* a Csm that reports success without a result */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Csm_NoVerifyResult(true);
    calls = Stub_Csm_CallCount();
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Csm_CallCount(), calls + 1U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    Stub_Csm_NoVerifyResult(false);
    /* a job that does not end: the image may be in use, no second request.
     * The attempts wait for that job (TC-67). */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_Stall(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_MainCount(), STALLED_STEPS);
    CHECK(Stub_NvM_Pending());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    Stub_NvM_Stall(false);
    /* a NVRAM Manager that does not tell its state: nothing is asked for */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailStatus(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Rejected(), 0U);
    CHECK_EQ(nv_status() & NV_RETRIED, 0U);
    Stub_NvM_FailStatus(false);
    monitor_cycle();
    CHECK_EQ(READ_RETRY, 0U);

    /* --- every attempt starts from an empty image: what an earlier read, or an
     *     earlier run, left there is not taken for the result of this one -------- */
    /* a read job that reports success and delivers nothing */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    nv_make(&nv_work()->image, HISTORY_MAGIC, 0U, 0U, 0U);
    Stub_NvM_ReadWithoutData(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    Stub_NvM_ReadWithoutData(false);
    /* the same in a repetition, after an attempt whose failed job handed out
     * the record all the same */
    setup();
    nv_set(HISTORY_MAGIC, 0U, 0U, 0U);
    Stub_NvM_FailedReadCopies(true);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_INTEGRITY_FAILED);
    Stub_NvM_ReadWithoutData(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 2U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    Stub_NvM_ReadWithoutData(false);
    Stub_NvM_FailedReadCopies(false);

    /* --- a warm start reads the copy in the same way; the RAM decides ---------- */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 2U);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status() & (NV_NO_DATA | NV_RETRIED), NV_RETRIED);

    /* --- the count of the repetitions is work data: any value is one bit of
     *     the status, and the next start sets it again ---------------------------- */
    setup();
    CHECK_EQ(nv_work()->retried, 0U);
    nv_work()->retried = 0xFFFFFFFFU;
    CHECK_EQ(nv_status(), NV_RETRIED);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(nv_work()->retried, 0U);
    CHECK_EQ(nv_status(), 0U);

    /* no request while a job was pending, no change of the data of a job */
    CHECK_EQ(Stub_NvM_Violations(), 0U);
    CHECK_EQ(Stub_NvM_Refused(), 0U);
}

/* ========================================================================= */
/* TC-64: the wait before the read of the copy is repeated                   */
/* ========================================================================= */
static void test_history_read_wait(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    ShM_Tc3xx_SafeStateNvRecordType n;
    uint32_t failing;
    uint32_t i;

    CHECK_EQ(ShM_Tc3xx_SafeStateConfig.nvRetryWaitMs, NV_RETRY_WAIT_MS);
    CHECK_EQ(ShM_Tc3xx_SafeStateConfig.nvReadRetries, NV_READ_RETRIES);

    /* --- no repetition, no wait ------------------------------------------------ */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Starts(), 0U);
    CHECK_EQ(Stub_Gpt_Reads(), 0U);
    CHECK_EQ(Stub_Gpt_Now(), 0U);

    /* --- one wait of the configured time before each repetition, none after the
     *     last attempt; the memory stack is run meanwhile -------------------------- */
    for (failing = 1U; failing <= (NV_READ_ATTEMPTS + 1U); failing++)
    {
        const uint32_t waits = (failing < NV_READ_ATTEMPTS) ? failing : NV_READ_RETRIES;

        setup();
        nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
        Stub_NvM_RejectRequests(STUB_NVM_OP_READ, failing);
        if (failing < NV_READ_ATTEMPTS)
        {
            CHECK_EQ(power_cycle(), SHM_E_OK);
            CHECK(history_is(1U, ctrl, 0U));
            /* the two steps of the read job that was accepted at last */
            CHECK_EQ(Stub_NvM_MainCount(), (waits * WAIT_POLLS) + 2U);
        }
        else
        {
            CHECK(lost_start(power_cycle()));
            CHECK_EQ(Stub_NvM_MainCount(), waits * WAIT_POLLS);
        }
        CHECK_EQ(Stub_Gpt_Starts(), waits);
        CHECK_EQ(Stub_Gpt_Stops(), waits);
        CHECK(!Stub_Gpt_Running());
        CHECK_EQ(Stub_Gpt_LastTarget(), WAIT_TICKS);
        CHECK_EQ(Stub_Gpt_Reads(), waits * WAIT_READS);
        CHECK_EQ(Stub_Gpt_Now(), waits * WAIT_TICKS);
    }
    /* the same after a failed read job and after an error of the Csm */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    Stub_Csm_FailCalls(1U, E_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Starts(), 2U);
    CHECK_EQ(Stub_Gpt_Now(), 2U * WAIT_TICKS);

    /* --- what is not repeated is not waited for -------------------------------- */
    setup();
    nv_make(&n, HISTORY_MAGIC, 0U, 0U, 0U);
    n.mac[0] ^= 0x01U;
    Stub_NvM_SetBlock(&n);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Gpt_Starts(), 0U);
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NV_INVALIDATED);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Gpt_Starts(), 0U);
    /* a read job that does not end is waited for (TC-67) */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_Stall(true);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_Gpt_Starts(), NV_READ_RETRIES);
    CHECK_EQ(Stub_NvM_MainCount(), STALLED_STEPS);
    Stub_NvM_Stall(false);

    /* --- an HSM that needs time after the reset: ready within the waits of the
     *     start, the copy is used; later, the start has no authentic copy --------- */
    {
        static const struct
        {
            uint32_t readyAt;       /* ticks after the reset */
            uint32_t attempts;      /* 0: none delivers the record */
        } cases[7] =
        {
            { 1U, 2U },
            { WAIT_TICKS / 2U, 2U },
            { WAIT_TICKS, 2U },
            { WAIT_TICKS + 1U, 3U },
            { 2U * WAIT_TICKS, 3U },
            { (2U * WAIT_TICKS) + 1U, 0U },
            { 5U * WAIT_TICKS, 0U }
        };

        for (i = 0U; i < 7U; i++)
        {
            const uint32_t attempts = (cases[i].attempts != 0U) ? cases[i].attempts
                                                                : NV_READ_ATTEMPTS;
            uint32_t calls;

            setup();
            nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
            Stub_Csm_ReadyAt(cases[i].readyAt);
            calls = Stub_Csm_CallCount();
            if (cases[i].attempts != 0U)
            {
                CHECK_EQ(power_cycle(), SHM_E_OK);
                CHECK(history_is(2U, ctrl, 0U));
                CHECK_EQ(nv_status(), NV_RETRIED);
            }
            else
            {
                CHECK(lost_start(power_cycle()));
                CHECK(lost_history());
                CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
            }
            CHECK_EQ(Stub_Csm_CallCount(), calls + attempts);
            CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), attempts);
            CHECK_EQ(Stub_Gpt_Now(), (attempts - 1U) * WAIT_TICKS);
            Stub_Csm_ReadyAt(0U);
            monitor_cycle();
            CHECK_EQ(FORGED, 0U);
            CHECK_EQ(READ_RETRY, 1U);
        }

        /* --- a memory stack that accepts no read request yet: the same ---------- */
        for (i = 0U; i < 7U; i++)
        {
            const uint32_t attempts = (cases[i].attempts != 0U) ? cases[i].attempts
                                                                : NV_READ_ATTEMPTS;

            setup();
            nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
            Stub_NvM_ReadyAt(cases[i].readyAt);
            if (cases[i].attempts != 0U)
            {
                /* the lock of the record, with its cause */
                CHECK_EQ(power_cycle(), SHM_E_FAULT);
                CHECK(history_is(RESET_LIMIT, ctrl, 0U));
                CHECK_EQ(Stub_NvM_Rejected(), attempts - 1U);
                CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
                CHECK_EQ(nv_status(), NV_RETRIED);
            }
            else
            {
                CHECK(lost_start(power_cycle()));
                CHECK_EQ(Stub_NvM_Rejected(), NV_READ_ATTEMPTS);
                CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 0U);
                CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
            }
            CHECK_EQ(Stub_Gpt_Now(), (attempts - 1U) * WAIT_TICKS);
            Stub_NvM_ReadyAt(0U);
        }
    }

    /* --- a warm start waits in the same way; the time starts with the reset ---- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Csm_ReadyAt(WAIT_TICKS);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Now(), WAIT_TICKS);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Now(), WAIT_TICKS);
    CHECK_EQ(Stub_Gpt_Starts(), 2U);
    CHECK(history_is(1U, ctrl, 0U));
    Stub_Csm_ReadyAt(0U);

    /* --- the timer of the example: any step, and one that does not count ------- */
    /* a step that does not divide the time, and one beyond it */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Gpt_SetStep(3000U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Reads(), 4U);
    CHECK_EQ(Stub_Gpt_Now(), WAIT_TICKS);
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Gpt_SetStep(0xFFFFFFFFU);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_Gpt_Reads(), 1U);
    CHECK_EQ(Stub_Gpt_Now(), WAIT_TICKS);
    /* the timer does not count: the wait ends with the limit of its loop, the
     * timer is stopped and the start goes on */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_Gpt_Stuck(true);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(Stub_Gpt_Reads(), WAIT_POLL_LIMIT + 1U);
    CHECK_EQ(Stub_NvM_MainCount(), WAIT_POLL_LIMIT + 4U);
    CHECK_EQ(Stub_Gpt_Now(), 0U);
    CHECK_EQ(Stub_Gpt_Starts(), 1U);
    CHECK_EQ(Stub_Gpt_Stops(), 1U);
    CHECK(!Stub_Gpt_Running());
    Stub_Gpt_Stuck(false);

    /* the callout with the shortest and the longest time the unit hands over */
    setup();
    as_startup();
    ShM_Tc3xx_Cbk_NvRetryWait(1U);
    CHECK_EQ(Stub_Gpt_LastTarget(), STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Now(), STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Reads(), STUB_GPT_TICKS_PER_MS / GPT_STEP);
    Stub_Gpt_SetStep(100000U);
    ShM_Tc3xx_Cbk_NvRetryWait(SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT);
    CHECK_EQ(Stub_Gpt_LastTarget(), SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT * STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Now(), (SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT + 1U) * STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Starts(), 2U);
    CHECK_EQ(Stub_Gpt_Stops(), 2U);

    /* --- no wait at run time: the monitor repeats a write in its next cycle ---- */
    setup();
    Stub_NvM_FailJobs(STUB_NVM_OP_WRITE, 2U, NVM_REQ_NOT_OK);
    run_into_reaction(SHM_PARTITION_CTRL);
    (void)settle();
    CHECK_EQ(Stub_Gpt_Starts(), 0U);
    CHECK_EQ(Stub_Gpt_Reads(), 0U);

    /* a channel is started once, stopped once, and never with a time of 0 */
    CHECK_EQ(Stub_Gpt_Violations(), 0U);
    CHECK_EQ(Stub_NvM_Violations(), 0U);
}

/* ========================================================================= */
/* TC-67: a read job that has not ended is waited for in the next attempt    */
/* ========================================================================= */
static void test_history_read_slow(void)
{
    const uint32_t ctrl = cause(SHM_EVT_INTERNAL_FAULT, SHM_PARTITION_CTRL, SHM_CHANNEL_NONE);
    ShM_Tc3xx_SafeStateNvRecordType n;
    uint32_t calls;
    uint32_t i;
    bool marked = true;

    /* --- a job that takes as many steps as one attempt waits: no repetition ---- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_SetJobCycles(NV_READ_POLLS);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_MainCount(), NV_READ_POLLS);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status(), 0U);
    CHECK_EQ(Stub_Gpt_Starts(), 0U);

    /* --- one step more: the job has not ended. It is not requested again: the
     *     wait runs the memory stack, and the next attempt finds its result ------- */
    {
        static const struct
        {
            uint32_t steps;     /* of the read job */
            uint32_t waits;     /* 0: it does not end within the start */
            uint32_t run;       /* steps of the memory stack in the start */
        } cases[7] =
        {
            /* ends in the first wait: its first step, its last step */
            { NV_READ_POLLS + 1U, 1U, NV_READ_POLLS + WAIT_POLLS },
            { NV_READ_POLLS + WAIT_POLLS, 1U, NV_READ_POLLS + WAIT_POLLS },
            /* in the second attempt: its first step, its last step */
            { NV_READ_POLLS + WAIT_POLLS + 1U, 1U, NV_READ_POLLS + WAIT_POLLS + 1U },
            { (2U * NV_READ_POLLS) + WAIT_POLLS, 1U, (2U * NV_READ_POLLS) + WAIT_POLLS },
            /* in the second wait, and in the last step of the last attempt */
            { (2U * NV_READ_POLLS) + WAIT_POLLS + 1U, 2U, (2U * NV_READ_POLLS) + (2U * WAIT_POLLS) },
            { STALLED_STEPS, 2U, STALLED_STEPS },
            /* one step more than the start has */
            { STALLED_STEPS + 1U, 0U, STALLED_STEPS }
        };

        for (i = 0U; i < 7U; i++)
        {
            setup();
            nv_set(HISTORY_MAGIC, RESET_LIMIT - 1U, ctrl, 0U);
            Stub_NvM_SetJobCycles(cases[i].steps);
            if (cases[i].waits != 0U)
            {
                CHECK_EQ(power_cycle(), SHM_E_OK);
                CHECK(history_is(RESET_LIMIT - 1U, ctrl, 0U));
                CHECK(!Stub_NvM_Pending());
                CHECK_EQ(nv_status(), NV_RETRIED);
                CHECK_EQ(Stub_Gpt_Starts(), cases[i].waits);
            }
            else
            {
                CHECK(lost_start(power_cycle()));
                CHECK(lost_history());
                CHECK(Stub_NvM_Pending());
                CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
                CHECK_EQ(Stub_Gpt_Starts(), NV_READ_RETRIES);
            }
            /* one request, whatever it took; one job of the HSM at most */
            CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
            CHECK_EQ(Stub_NvM_Rejected() + Stub_NvM_Refused(), 0U);
            CHECK_EQ(Stub_NvM_MainCount(), cases[i].run);
            CHECK_EQ(Stub_NvM_Violations(), 0U);
            Stub_NvM_SetJobCycles(2U);
            monitor_cycle();
            CHECK_EQ(READ_RETRY, 1U);
            CHECK_EQ(FORGED, 0U);
            if (cases[i].waits != 0U)
            {
                /* the record that came late is the copy: nothing is written */
                monitor_cycle();
                monitor_cycle();
                CHECK_EQ(NV_WRITES, 0U);
                CHECK_EQ(nv_status(), NV_RETRIED);
            }
        }
    }

    /* an authentic lock record that arrives late locks the start, with its cause */
    setup();
    nv_set(HISTORY_MAGIC, RESET_LIMIT, ctrl, 0U);
    Stub_NvM_SetJobCycles(NV_READ_POLLS + 5U);
    CHECK_EQ(power_cycle(), SHM_E_FAULT);
    CHECK(history_is(RESET_LIMIT, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);
    Stub_NvM_SetJobCycles(2U);

    /* --- the image belongs to the NVRAM Manager while the job runs: it is
     *     cleared once, before the request, and not touched or looked at again ---- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_Stall(true);
    Stub_NvM_MarkBuffer(true);
    calls = Stub_Csm_CallCount();
    CHECK(lost_start(power_cycle()));
    for (i = 0U; i < sizeof(ShM_Tc3xx_SafeStateNvRecordType); i++)
    {
        marked = marked && (((const uint8_t *)&nv_work()->image)[i] == (uint8_t)STUB_NVM_BUFFER_MARK);
    }
    CHECK(marked);
    /* nothing was handed to the HSM */
    CHECK_EQ(Stub_Csm_CallCount(), calls);
    Stub_NvM_MarkBuffer(false);
    Stub_NvM_Stall(false);

    /* --- a job that ends late with a failure: read again, after a wait --------- */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    Stub_NvM_StallFor(NV_READ_POLLS + 3U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 2U);
    CHECK(history_is(2U, ctrl, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);
    CHECK_EQ(Stub_Gpt_Starts(), 2U);
    /* 20000 for the first attempt, the two waits, two steps of the second job */
    CHECK_EQ(Stub_NvM_MainCount(), NV_READ_POLLS + (2U * WAIT_POLLS) + 2U);
    /* the failure comes with the last attempt: no attempt is left for a read */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    Stub_NvM_StallFor((2U * NV_READ_POLLS) + (2U * WAIT_POLLS) + 3U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK(!Stub_NvM_Pending());
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    /* the monitor is not held back: nothing is pending, the start is stored */
    CHECK(settle() <= 4U);
    CHECK(lost_nv());

    /* --- what the late job delivers is judged like any other record ------------ */
    /* wrong MAC: final, no further attempt */
    setup();
    nv_make(&n, HISTORY_MAGIC, 0U, 0U, 0U);
    n.mac[5] ^= 0x20U;
    Stub_NvM_SetBlock(&n);
    Stub_NvM_SetJobCycles(NV_READ_POLLS + 5U);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_Gpt_Starts(), 1U);
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING | NV_RETRIED);
    Stub_NvM_SetJobCycles(2U);
    monitor_cycle();
    CHECK_EQ(FORGED, 1U);
    /* block reported as empty: final */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_SetJobCycles(NV_READ_POLLS + 5U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NV_INVALIDATED);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_Gpt_Starts(), 1U);
    Stub_NvM_SetJobCycles(2U);
    /* the HSM without answer for the late record: read again and verified */
    setup();
    nv_set(HISTORY_MAGIC, 2U, ctrl, 0U);
    Stub_NvM_StallFor(NV_READ_POLLS + 3U);
    Stub_Csm_FailCalls(1U, E_NOT_OK);
    CHECK_EQ(power_cycle(), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 2U);
    CHECK(history_is(2U, ctrl, 0U));

    /* --- the NVRAM Manager stops telling its state while the job runs: taken as
     *     pending, nothing is requested ------------------------------------------- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_Stall(true);
    Stub_NvM_FailStatusAfter(NV_READ_POLLS + 2U);
    CHECK(lost_start(power_cycle()));
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_Violations(), 0U);
    Stub_NvM_FailStatusAfter(0U);
    Stub_NvM_Stall(false);

    /* --- the monitor after a start whose read job is still pending: it waits for
     *     the end of that job, then stores the history of this start --------------- */
    setup();
    nv_set(HISTORY_MAGIC, 1U, ctrl, 0U);
    Stub_NvM_SetJobCycles(STALLED_STEPS + 3U);
    CHECK(lost_start(power_cycle()));
    CHECK(Stub_NvM_Pending());
    monitor_cycle();
    monitor_cycle();
    CHECK(Stub_NvM_Pending());
    CHECK_EQ(NV_WRITES, 0U);
    Stub_NvM_SetJobCycles(2U);
    CHECK(settle() <= 6U);
    CHECK_EQ(NV_WRITES, 1U);
    CHECK(lost_nv());
    CHECK_EQ(Stub_NvM_Violations(), 0U);

    /* --- a warm start waits for its read job in the same way; the RAM decides -- */
    setup();
    run_into_reaction(SHM_PARTITION_CTRL);
    (void)settle();
    Stub_NvM_SetJobCycles(NV_READ_POLLS + 1U);
    CHECK_EQ(start_after(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK(history_is(1U, ctrl, 0U));
    CHECK_EQ(nv_status() & (NV_NO_DATA | NV_RETRIED), NV_RETRIED);
    Stub_NvM_SetJobCycles(2U);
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
    RUN("TC-42", "IR-022 IR-023 SSR-019", test_safe_state_reaction);
    RUN("TC-43", "IR-024", test_mpu_trap_test);
    RUN("TC-44", "IR-022 IR-024", test_mpu_trap_faults);
    RUN("TC-45", "IR-025", test_protection_hook);
    RUN("TC-46", "IR-026 IR-027", test_ecu_reaction);
    RUN("TC-47", "IR-027", test_ecu_reaction_faults);
    RUN("TC-48", "IR-028", test_watchdog_path);
    RUN("TC-49", "IR-026 IR-029", test_ecu_reaction_supervisor);
    RUN("TC-50", "IR-030 IR-031 IR-032 IR-036", test_reset_limit);
    RUN("TC-51", "IR-030 IR-033", test_reset_history);
    RUN("TC-52", "IR-030 IR-031 IR-032 IR-034 IR-036", test_reset_history_faults);
    RUN("TC-53", "IR-035 IR-036", test_history_nv);
    RUN("TC-54", "IR-035 IR-036 IR-037", test_history_nv_faults);
    RUN("TC-55", "IR-038", test_diag_erase);
    RUN("TC-56", "IR-039", test_history_mac);
    RUN("TC-57", "IR-041", test_history_redundant);
    RUN("TC-61", "IR-038 IR-040", test_end_of_line);
    RUN("TC-62", "IR-042", test_history_read_retry);
    RUN("TC-64", "IR-043", test_history_read_wait);
    RUN("TC-67", "IR-044", test_history_read_slow);

    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
