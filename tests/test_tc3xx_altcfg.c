/**
 * @file    test_tc3xx_altcfg.c
 * @brief   The AURIX TC3xx / AUTOSAR port with other port configurations.
 *
 * Variant 1 (default): read isolation switched off, no protection register,
 *   no Csm job, one partition without event latch, one served by an ISR only,
 *   no event asks for the safe state, a trap test without read access, one
 *   without target, a partition without trap test.
 * Variant 2 (ALTCFG_UNVERIFIABLE): as variant 1, but for partition CTRL no
 *   task and no ISR is configured.
 * Variant 3 (ALTCFG_FAILCLOSED): the port of variant 1; the ECU reaction
 *   with a reset limit, a copy of the history in the non-volatile memory
 *   and the rule that a start without an authentic copy is locked.
 * Variant 4 (ALTCFG_FAILCLOSED and ALTCFG_NO_LIMIT): as variant 3, but
 *   without reset limit.
 * Variant 5 (ALTCFG_FAILCLOSED and ALTCFG_NO_NV): as variant 3, but without
 *   block of the NVRAM Manager.
 * Variant 6 (ALTCFG_FAILCLOSED and ALTCFG_BAD_RETRIES): as variant 3, but
 *   with more repetitions of the read at the start than the unit allows.
 *
 * Variant 7 (ALTCFG_FAILCLOSED and ALTCFG_BAD_WAIT): as variant 3, but with
 *   a longer wait before the repetition of the read than the unit allows.
 * Variant 8 (ALTCFG_FAILCLOSED and ALTCFG_NO_WAIT): as variant 3, but with
 *   two repetitions of the read and no wait before them.
 *
 * The read of the copy at the start is not repeated in variant 3, which
 * configures a wait all the same, and repeated as often as allowed, each
 * time after the longest wait allowed, in variant 4.
 */
#include <string.h>
#include "ShM.h"
#include "ShM_Port.h"
#include "ShM_Lcfg.h"
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Diag.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_FvM.h"
#include "ShM_Crc.h"
#include "ShM_Cmac.h"
#include "ShM_Integration.h"
#include "Stubs.h"
#include "tc3xx_mpu_model.h"
#include "test_util.h"

#define ACCESS_R    ((AccessType)0x01U)
#define ACCESS_RW   ((AccessType)0x03U)
#define ACCESS_W    ((AccessType)0x02U)

static ShM_Tc3xx_EventLatchType Latch_Safety;
static ShM_Tc3xx_EventLatchType Latch_Com;
static ShM_Tc3xx_EventLatchType Latch_Privileged;
static ShM_Tc3xx_TrapTestType TrapTest_Ctrl;
static volatile uint32_t ProbeTarget;

static const TaskType Tasks_Safety[] = { Task_Safety_10ms };
static const ISRType Isrs_Com[] = { Isr_Com_Gateway };

#if defined(ALTCFG_UNVERIFIABLE)
#define CTRL_TASKS      NULL
#define CTRL_NUM_TASKS  (0U)
/* confined, but no trap test */
#define COM_TRAP_TEST   NULL
#else
/* a trap test without target */
static ShM_Tc3xx_TrapTestType TrapTest_Com;
#define COM_TRAP_TEST   (&TrapTest_Com)
static const TaskType Tasks_Ctrl[] = { Task_Ctrl_1ms, Task_Ctrl_MpuProbe };
#define CTRL_TASKS      Tasks_Ctrl
#define CTRL_NUM_TASKS  (2U)
#endif

static const ShM_Tc3xx_PartitionCfgType Partitions[SHM_NUM_PARTITIONS] =
{
    /* trusted, no trap test */
    { OsApp_Safety, Tasks_Safety, 1U, NULL, 0U, &Latch_Safety, false, NULL, INVALID_TASK, NULL,
      false, PRO_TERMINATETASKISR },
    /* no event latch */
    { OsApp_Ctrl, CTRL_TASKS, CTRL_NUM_TASKS, NULL, 0U, NULL, true, &TrapTest_Ctrl,
      Task_Ctrl_MpuProbe, &ProbeTarget, false, PRO_TERMINATEAPPL_RESTART },
    /* served by an ISR only */
    { OsApp_Com, NULL, 0U, Isrs_Com, 1U, &Latch_Com, true, COM_TRAP_TEST, Task_Com_MpuProbe, NULL,
      false, PRO_TERMINATEAPPL }
};

const ShM_Tc3xx_ConfigType ShM_Tc3xx_Config =
{
    .partitions = Partitions,
    .numPartitions = SHM_NUM_PARTITIONS,
    .jobs = NULL,
    .numJobs = 0U,
    .regChecks = NULL,
    .numRegChecks = 0U,
    .tickRegister = SHM_TC3XX_SFR(0xF0001020U),
    .segmentMask = SHM_TC3XX_SEGMENTS_DEFAULT,
    .readIsolation = false,
    .privilegedLatch = &Latch_Privileged,
    /* no event asks for the safe state */
    .safeStateEvents = 0U,
    .otherReaction = PRO_SHUTDOWN
};

/* --- ECU reaction ---------------------------------------------------------- */
static ShM_Tc3xx_SafeStateRequestType Request_Safety;
static ShM_Tc3xx_SafeStateRequestType Request_Ctrl;
static ShM_Tc3xx_SafeStateRequestType Request_Com;
static ShM_Tc3xx_SafeStateMonitorType Monitor;
static ShM_Tc3xx_SafeStateHistoryType History;
#if defined(ALTCFG_UNVERIFIABLE) || defined(ALTCFG_FAILCLOSED)
static ShM_Tc3xx_SafeStateNvType Nv;
#endif

#if defined(ALTCFG_NO_LIMIT)
#define FC_LIMIT    SHM_TC3XX_SAFESTATE_NO_LIMIT
#else
#define FC_LIMIT    (3U)
#endif
#define FC_READ_POLLS   (10U)

#define ENTITY_CTRL     ((WdgM_SupervisedEntityIdType)2U)
#define ENTITY_MONITOR  ((WdgM_SupervisedEntityIdType)4U)

static const ShM_Tc3xx_SafeStatePartitionCfgType Reactions[SHM_NUM_PARTITIONS] =
{
    /* leads to the ECU reaction, no checkpoint of its own */
    { &Request_Safety, true, false, (WdgM_SupervisedEntityIdType)0U, (WdgM_CheckpointIdType)0U },
    /* checkpoint, but its requests are stored only */
    { &Request_Ctrl, false, true, ENTITY_CTRL, (WdgM_CheckpointIdType)7U },
    /* neither */
    { &Request_Com, false, false, (WdgM_SupervisedEntityIdType)0U, (WdgM_CheckpointIdType)0U }
};

const ShM_Tc3xx_SafeStateConfigType ShM_Tc3xx_SafeStateConfig =
{
    .partitions = Reactions,
    .monitor = &Monitor,
    .monitorEntity = ENTITY_MONITOR,
    .monitorCheckpoint = (WdgM_CheckpointIdType)1U,
#if defined(ALTCFG_UNVERIFIABLE)
    /* an alarm that does not exist */
    .smuAlarm = (uint8_t)(SHM_TC3XX_SAFESTATE_MAX_ALARM + 1U),
    .activateFsp = true,
    .resetDelay = 0U,
    .history = &History,
    .resetLimit = 1U,
    .healCycles = 0U,
    /* a copy in the non-volatile memory, with no time for its jobs */
    .nvBlock = NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory,
    .nv = &Nv,
    .nvReadPolls = 0U,
    .nvWriteCycles = 0U,
    .nvMacGenerateJob = CsmConf_CsmJob_ShM_History_Generate,
    .nvMacVerifyJob = CsmConf_CsmJob_ShM_History_Verify,
    .nvFailClosed = false
#elif defined(ALTCFG_FAILCLOSED)
    .smuAlarm = (uint8_t)3U,
    .activateFsp = true,
    .resetDelay = 2U,
    .history = &History,
    .resetLimit = FC_LIMIT,
    .healCycles = SHM_TC3XX_SAFESTATE_NO_HEALING,
    /* a start that needs the copy and finds no authentic one is locked */
#if defined(ALTCFG_NO_NV)
    .nvBlock = SHM_TC3XX_SAFESTATE_NO_NV,
#else
    .nvBlock = NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory,
#endif
    .nv = &Nv,
    .nvReadPolls = FC_READ_POLLS,
#if defined(ALTCFG_BAD_RETRIES)
    .nvReadRetries = SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES + 1U,
    .nvRetryWaitMs = 0U,
#elif defined(ALTCFG_BAD_WAIT)
    .nvReadRetries = 1U,
    .nvRetryWaitMs = SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT + 1U,
#elif defined(ALTCFG_NO_WAIT)
    .nvReadRetries = 2U,
    .nvRetryWaitMs = 0U,
#elif defined(ALTCFG_NO_LIMIT)
    .nvReadRetries = SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES,
    .nvRetryWaitMs = SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT,
#else
    /* a wait that is never used: nothing is repeated */
    .nvReadRetries = 0U,
    .nvRetryWaitMs = 5U,
#endif
    .nvWriteCycles = 50U,
    .nvMacGenerateJob = CsmConf_CsmJob_ShM_History_Generate,
    .nvMacVerifyJob = CsmConf_CsmJob_ShM_History_Verify,
    .nvFailClosed = true
#else
    /* the last software alarm, no direct command of the fault signalling
     * protocol, no reset while the SMU confirms the alarm */
    .smuAlarm = (uint8_t)SHM_TC3XX_SAFESTATE_MAX_ALARM,
    .activateFsp = false,
    .resetDelay = SHM_TC3XX_SAFESTATE_NO_RESET,
    .history = &History,
    /* starts are counted, but never locked and never forgotten */
    .resetLimit = SHM_TC3XX_SAFESTATE_NO_LIMIT,
    .healCycles = SHM_TC3XX_SAFESTATE_NO_HEALING,
    /* the history is kept in RAM only */
    .nvBlock = SHM_TC3XX_SAFESTATE_NO_NV
#endif
};

static const ApplicationType APP_OF[SHM_NUM_PARTITIONS] = { OsApp_Safety, OsApp_Ctrl, OsApp_Com };

static const ShM_AreaType *warea(ShM_ChannelIdType channel)
{
    return &ShM_Config.channels[channel].writerArea;
}

static void os_config(void)
{
    uint32_t i;
    uint32_t r;

    Stub_Os_SetTaskApplication(Task_Safety_10ms, OsApp_Safety);
    Stub_Os_SetTaskApplication(Task_Ctrl_1ms, OsApp_Ctrl);
    Stub_Os_SetTaskApplication(Task_Ctrl_MpuProbe, OsApp_Ctrl);
    Stub_Os_SetTaskApplication(Task_Com_MpuProbe, OsApp_Com);
    Stub_Os_SetTaskBody(Task_Ctrl_MpuProbe, ShM_Tc3xx_MpuTrapProbe);
    Stub_Os_SetTaskBody(Task_Com_MpuProbe, ShM_Tc3xx_MpuTrapProbe);
    Stub_Os_SetIsrApplication(Isr_Com_Gateway, OsApp_Com);
    Stub_Os_ClearGrants();

    for (i = 0U; i < ShM_Config.numChannels; i++)
    {
        const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];

        Stub_Os_Grant(APP_OF[ch->writer], ch->writerArea.base, ch->writerArea.words * 4U,
                      ACCESS_RW);

        for (r = 0U; r < ch->numReaders; r++)
        {
            const ApplicationType reader = APP_OF[ch->readers[r].partition];

            Stub_Os_Grant(reader, ch->writerArea.base, ch->writerArea.words * 4U, ACCESS_R);

            if (ch->kind == SHM_KIND_QUEUE)
            {
                Stub_Os_Grant(reader, ch->readerArea.base, ch->readerArea.words * 4U, ACCESS_RW);
                Stub_Os_Grant(APP_OF[ch->writer], ch->readerArea.base,
                              ch->readerArea.words * 4U, ACCESS_R);
            }

            /* private objects: writable for their owner only */
            Stub_Os_Grant(reader, ch->readers[r].ctx, (uint32_t)sizeof(ShM_ReaderCtxType),
                          ACCESS_RW);
        }

        Stub_Os_Grant(APP_OF[ch->writer], ch->writerCtx, (uint32_t)sizeof(ShM_WriterCtxType),
                      ACCESS_RW);
    }

    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        Stub_Os_Grant(APP_OF[i], ShM_Config.partitions[i].state,
                      (uint32_t)sizeof(ShM_PartitionStateType), ACCESS_RW);
    }
}

/* --- history of the ECU reaction ------------------------------------------- */
#define HISTORY_MAGIC   (0x5348A5C3U)
#define REQUESTED       (0xC3A55A3CU)

static uint32_t record_crc(const ShM_Tc3xx_SafeStateRecordType *r)
{
    const uint32_t words[4] = { r->magic, r->count, r->cause, r->status };
    uint8_t bytes[16];
    uint32_t i;

    for (i = 0U; i < 16U; i++)
    {
        bytes[i] = (uint8_t)(words[i / 4U] >> (8U * (i % 4U)));
    }
    return ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), bytes, 16U));
}

static void history_set(uint32_t count, uint32_t cause, uint32_t status)
{
    uint32_t copy;

    for (copy = 0U; copy < 2U; copy++)
    {
        ShM_Tc3xx_SafeStateRecordType *r = &History.record[copy];

        r->magic = HISTORY_MAGIC;
        r->count = count;
        r->cause = cause;
        r->status = status;
        r->crc = record_crc(r);
    }
}

static bool history_is(uint32_t count, uint32_t cause, uint32_t status)
{
    bool ok = true;
    uint32_t copy;

    for (copy = 0U; copy < 2U; copy++)
    {
        const ShM_Tc3xx_SafeStateRecordType *r = &History.record[copy];

        ok = ok && (r->magic == HISTORY_MAGIC) && (r->crc == record_crc(r)) &&
             (r->count == count) && (r->cause == cause) && (r->status == status);
    }
    return ok;
}

#if defined(ALTCFG_UNVERIFIABLE) || defined(ALTCFG_FAILCLOSED)
/* key of the HSM for the copy of the history */
static const uint8_t KEY_HISTORY[16] =
{
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F
};

static void history_keys(void)
{
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_History_Generate, KEY_HISTORY);
    Stub_Csm_SetJobKey(CsmConf_CsmJob_ShM_History_Verify, KEY_HISTORY);
}
#endif

#if defined(ALTCFG_FAILCLOSED)
/* ========================================================================= */
/* TC-58, TC-59: a start without an authentic copy of the history is locked  */
/* ========================================================================= */
#define NV_NO_DATA          SHM_TC3XX_SAFESTATE_NV_NO_DATA
#define NV_PENDING          SHM_TC3XX_SAFESTATE_NV_PENDING
#define NV_NOT_AUTHENTIC    SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC
#define NV_RETRIED          SHM_TC3XX_SAFESTATE_NV_RETRIED
#define CAUSE_NV            SHM_TC3XX_SAFESTATE_CAUSE_NV
#define LOCKED              (SHM_TC3XX_SAFESTATE_LOCKED | SHM_TC3XX_SAFESTATE_ALARM)

/* A record as the monitor stores it: CRC and MAC fit. The MAC is computed
 * here, without the Csm mock. */
static void nv_make(ShM_Tc3xx_SafeStateNvRecordType *n, uint32_t count, uint32_t cause,
                    uint32_t status)
{
    const uint32_t words[4] = { HISTORY_MAGIC, count, cause, status };
    ShM_CmacCtxType ctx;
    uint8_t bytes[16];
    uint32_t i;

    for (i = 0U; i < 16U; i++)
    {
        bytes[i] = (uint8_t)(words[i / 4U] >> (8U * (i % 4U)));
    }
    n->record.magic = HISTORY_MAGIC;
    n->record.count = count;
    n->record.cause = cause;
    n->record.status = status;
    n->record.crc = record_crc(&n->record);
    ShM_Cmac_Start(&ctx, KEY_HISTORY);
    ShM_Cmac_Update(&ctx, bytes, 16U);
    ShM_Cmac_Finish(&ctx, n->mac);
}

static void nv_set(uint32_t count, uint32_t cause, uint32_t status)
{
    ShM_Tc3xx_SafeStateNvRecordType n;

    nv_make(&n, count, cause, status);
    Stub_NvM_SetBlock(&n);
}

static bool nv_is(uint32_t count, uint32_t cause, uint32_t status)
{
    const void *block = Stub_NvM_Block();
    ShM_Tc3xx_SafeStateNvRecordType want;

    nv_make(&want, count, cause, status);
    return (block != NULL) && (memcmp(block, &want, sizeof(want)) == 0);
}

static void fresh(void)
{
    Stub_Reset();
    os_config();
    history_keys();
}

/* The start-up code after a reset. The RAM keeps its content over a warm
 * reset and loses it with the supply. */
static ShM_ReturnType start(Mcu_ResetType reason)
{
    Stub_Mcu_Reset(reason);
    (void)memset(&Monitor, 0, sizeof(Monitor));
    if (reason == MCU_POWER_ON_RESET)
    {
        (void)memset(&History, 0xA5, sizeof(History));
    }
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    return ShM_Tc3xx_SafeState_Init();
}

static uint32_t nv_status(void)
{
    Stub_Os_SetContext(OsApp_Bsw, true);
    return ShM_Tc3xx_SafeState_GetNvStatus();
}

static void monitor_cycles(uint32_t cycles)
{
    uint32_t i;

    Stub_Os_SetContext(OsApp_Bsw, true);
    for (i = 0U; i < cycles; i++)
    {
        ShM_Tc3xx_SafeState_MainFunction();
        NvM_MainFunction();
    }
}

static bool taken(uint32_t count, uint32_t cause, bool locked)
{
    ShM_Tc3xx_SafeStateHistoryInfoType info = { 0U, 0U, 0U, false };

    Stub_Os_SetContext(OsApp_Bsw, true);
    return (ShM_Tc3xx_SafeState_TakeHistory(&info) == SHM_E_OK) && (info.count == count)
        && (info.cause == cause) && (info.locked == locked);
}

static Std_ReturnType erase(Dcm_OpStatusType op)
{
    Dcm_NegativeResponseCodeType nrc = 0xEEU;

    Stub_Os_SetContext(OsApp_Bsw, true);
    return ShM_Tc3xx_Diag_EraseHistory_Start(op, &nrc);
}

#if defined(ALTCFG_BAD_RETRIES) || defined(ALTCFG_BAD_WAIT)
/* ========================================================================= */
/* TC-63: more repetitions of the read than the unit allows                  */
/* TC-65: a longer wait before a repetition than the unit allows             */
/* ========================================================================= */
static void read_config_out_of_range(void)
{
    ShM_Tc3xx_SafeStateHistoryInfoType info;

    /* Both numbers bound the time of the start-up: a value above its limit is
     * a configuration error, found before anything is read, verified, waited
     * for or armed. */
    fresh();
    nv_set(1U, 0x00000077U, 0U);
    history_set(2U, 0x00000055U, 0U);
    Stub_Mcu_Reset(MCU_WATCHDOG_RESET);
    (void)memset(&Monitor, 0, sizeof(Monitor));
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_CONFIG);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Rejected(), 0U);
    CHECK_EQ(Stub_NvM_MainCount(), 0U);
    CHECK_EQ(Stub_Csm_CallCount(), 0U);
    /* the history is not touched and nothing is handed out */
    CHECK(history_is(2U, 0x00000055U, 0U));
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    /* the start-up of the example does not start the data exchange */
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_CONFIG);
    CHECK(ShM_Tc3xx_SafeState_IsPending());
    /* also after a loss of the supply */
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_CONFIG);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 0U);
    /* the monitor that was never armed asks for the safe state */
    monitor_cycles(1U);
    CHECK(Stub_WdgM_Resets() >= 1U);
    CHECK(nv_is(1U, 0x00000077U, 0U));
    /* and nothing was waited for */
    CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);
}

#if defined(ALTCFG_BAD_RETRIES)
static void test_read_retries_out_of_range(void)
{
    CHECK_EQ(ShM_Tc3xx_SafeStateConfig.nvReadRetries, SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES + 1U);
    CHECK_EQ(ShM_Tc3xx_SafeStateConfig.nvRetryWaitMs, 0U);
    read_config_out_of_range();
}
#else
static void test_retry_wait_out_of_range(void)
{
    CHECK(ShM_Tc3xx_SafeStateConfig.nvReadRetries <= SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES);
    CHECK_EQ(ShM_Tc3xx_SafeStateConfig.nvRetryWaitMs, SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT + 1U);
    read_config_out_of_range();
}
#endif
#elif defined(ALTCFG_NO_WAIT)
/* ========================================================================= */
/* TC-66: repetitions of the read without a wait                             */
/* ========================================================================= */
static void test_read_retry_without_wait(void)
{
    const uint32_t why = 0x00000077U;

    /* A fault that is gone at the next request is survived as with a wait. */
    fresh();
    nv_set(1U, why, 0U);
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, 2U, NVM_REQ_NOT_OK);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 3U);
    CHECK(history_is(1U, why, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);
    /* the callout of the wait is not called: the timer was never used */
    CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);

    /* An HSM that needs time is not: the three attempts follow each other at
     * once, and the start has no authentic copy. */
    fresh();
    nv_set(1U, why, 0U);
    Stub_Csm_ReadyAt(1U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(Stub_Csm_CallCount(), 3U);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 3U);
    CHECK(history_is(FC_LIMIT, CAUSE_NV, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);
    CHECK_EQ(Stub_Gpt_Now(), 0U);
    Stub_Csm_ReadyAt(0U);

    /* the same for a memory stack that accepts no read request yet */
    fresh();
    nv_set(1U, why, 0U);
    Stub_NvM_ReadyAt(1U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(Stub_NvM_Rejected(), 3U);
    CHECK_EQ(Stub_NvM_MainCount(), 0U);
    CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);
    Stub_NvM_ReadyAt(0U);

    /* A read job that has not ended is waited for in the next attempt, with
     * the steps of that attempt only: it ends with the last step of the
     * third one. It is requested once. */
    fresh();
    nv_set(1U, why, 0U);
    Stub_NvM_SetJobCycles(3U * FC_READ_POLLS);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_MainCount(), 3U * FC_READ_POLLS);
    CHECK(history_is(1U, why, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);
    CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);
    /* one step more: the start has no authentic copy, the job is left pending */
    fresh();
    nv_set(1U, why, 0U);
    Stub_NvM_SetJobCycles((3U * FC_READ_POLLS) + 1U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
    CHECK_EQ(Stub_NvM_MainCount(), 3U * FC_READ_POLLS);
    CHECK(history_is(FC_LIMIT, CAUSE_NV, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING | NV_RETRIED);
    CHECK_EQ(Stub_NvM_Violations(), 0U);
    Stub_NvM_SetJobCycles(2U);
}
#elif defined(ALTCFG_NO_NV)
static void test_fail_closed_no_block(void)
{
    /* Without a block of the NVRAM Manager there is no copy that could be
     * missing: the option locks nothing, and the history is that of the RAM. */
    fresh();
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), 0U);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), 0U);
    /* both RAM copies lost after a warm reset: one reaction is assumed */
    (void)memset(&History, 0xFF, sizeof(History));
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    CHECK(taken(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, false));
    /* the limit works as without the option */
    history_set(FC_LIMIT, 0x00000077U, 0U);
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    CHECK(taken(FC_LIMIT, 0x00000077U, true));
    /* and a loss of the supply ends the lock */
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    monitor_cycles(3U);
    CHECK_EQ(erase(DCM_INITIAL), E_OK);
    /* neither the NVRAM Manager nor the HSM was called */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Requests(STUB_NVM_OP_WRITE), 0U);
    CHECK_EQ(Stub_Csm_CallCount(), 0U);
    CHECK(Stub_NvM_Block() == NULL);
}
#elif !defined(ALTCFG_NO_LIMIT)
static void test_fail_closed(void)
{
    const uint32_t why = 0x00000077U;
    ShM_Tc3xx_SafeStateNvRecordType n;
    uint32_t variant;

    /* --- a new ECU: the block was never written, and that start is locked ------ */
    fresh();
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), LOCKED);
    CHECK(history_is(FC_LIMIT, CAUSE_NV, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    /* the fault is signalled, no reset is requested, the watchdog is served */
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 1U);
    monitor_cycles(5U);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 5U);
    CHECK(taken(FC_LIMIT, CAUSE_NV, true));
    /* the lock itself is stored, signed */
    CHECK(nv_is(FC_LIMIT, CAUSE_NV, 0U));
    /* and holds in the next starts: now by the authentic record */
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(nv_status(), 0U);
    CHECK(taken(FC_LIMIT, CAUSE_NV, true));
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_FAULT);

    /* --- the erase routine and a reset end it: end of line, or workshop -------- */
    CHECK_EQ(erase(DCM_INITIAL), DCM_E_PENDING);
    monitor_cycles(3U);
    CHECK_EQ(erase(DCM_PENDING), E_OK);
    CHECK(nv_is(0U, 0U, 0U));
    /* this start stays locked */
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), LOCKED);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), 0U);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), 0U);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 0U);
    /* from now on the ECU starts, with and without supply in between */
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_OK);

    /* --- an authentic record is used as it is ---------------------------------- */
    fresh();
    nv_set(1U, why, 0U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK(history_is(1U, why, 0U));
    fresh();
    nv_set(FC_LIMIT, why, 0U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    /* with its own cause */
    CHECK(taken(FC_LIMIT, why, true));

    /* --- whoever removes or replaces the record of a lock does not end it ------ */
    for (variant = 0U; variant < 7U; variant++)
    {
        uint32_t expected = NV_NO_DATA | NV_PENDING;

        fresh();
        nv_set(FC_LIMIT, why, 0U);
        nv_make(&n, 0U, 0U, 0U);

        switch (variant)
        {
            case 0U:    /* a record that says "no reaction so far", without the key */
                (void)memset(n.mac, 0, sizeof(n.mac));
                Stub_NvM_SetBlock(&n);
                expected |= NV_NOT_AUTHENTIC;
                break;
            case 1U:    /* the same in the first NV block only */
                n.mac[7] ^= 0x10U;
                Stub_NvM_SetCopy(0U, &n);
                expected |= NV_NOT_AUTHENTIC;
                break;
            case 2U:    /* both NV blocks destroyed */
                Stub_NvM_DamageCopy(0U);
                Stub_NvM_DamageCopy(1U);
                break;
            case 3U:    /* the block erased */
                Stub_NvM_SetBlock(NULL);
                break;
            case 4U:    /* the read job fails */
                Stub_NvM_FailJobs(STUB_NVM_OP_READ, 1U, NVM_REQ_NOT_OK);
                break;
            case 5U:    /* the read job does not end in time */
                Stub_NvM_Stall(true);
                break;
            default:    /* the HSM does not verify */
                Stub_Csm_FailCall(1U, E_NOT_OK);
                break;
        }

        CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
        CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), LOCKED);
        CHECK(history_is(FC_LIMIT, CAUSE_NV, 0U));
        /* this configuration does not repeat the read: one request, one job
         * of the HSM at most, and one failure is enough for the lock */
        CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U);
        CHECK(Stub_Csm_CallCount() <= 1U);
        /* and the wait that is configured is not used */
        CHECK_EQ(Stub_Gpt_Starts() + Stub_Gpt_Reads(), 0U);
        if (variant == 5U)
        {
            /* the job is still pending: the monitor waits for its end */
            CHECK(Stub_NvM_Pending());
            CHECK_EQ(Stub_NvM_MainCount(), FC_READ_POLLS);
            Stub_NvM_Stall(false);
        }
        CHECK_EQ(nv_status(), expected);
        CHECK(taken(FC_LIMIT, CAUSE_NV, true));
        monitor_cycles(6U);
        CHECK_EQ(Stub_WdgM_Resets(), 0U);
        /* stored: the next start is locked by an authentic record */
        CHECK(nv_is(FC_LIMIT, CAUSE_NV, 0U));
        CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
        CHECK_EQ(nv_status(), 0U);
    }

    /* --- a start that does not need the copy is not locked by its loss --------- */
    fresh();
    nv_set(0U, 0U, 0U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    Stub_NvM_DamageCopy(0U);
    Stub_NvM_DamageCopy(1U);
    /* a warm reset: the RAM kept the history */
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    /* and the monitor stores it again */
    monitor_cycles(3U);
    CHECK(nv_is(0U, 0U, 0U));
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);

    /* --- RAM and copy lost together: locked ------------------------------------ */
    Stub_NvM_DamageCopy(0U);
    Stub_NvM_DamageCopy(1U);
    (void)memset(&History, 0xFF, sizeof(History));
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_FAULT);
    CHECK(history_is(FC_LIMIT, CAUSE_NV, 0U));
    /* the RAM alone lost, with an authentic copy: one reaction is assumed */
    fresh();
    nv_set(1U, why, 0U);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    (void)memset(&History, 0xFF, sizeof(History));
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(2U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));

    /* --- the reactions of this ECU are counted as before ----------------------- */
    fresh();
    nv_set(0U, 0U, 0U);
    for (variant = 1U; variant <= FC_LIMIT; variant++)
    {
        CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
        Stub_Os_SetContext(OsApp_Safety, false);
        ShM_Tc3xx_SafeState_Request(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE, SHM_EVT_MEMPROT);
        monitor_cycles(4U);
        CHECK(Stub_WdgM_Resets() >= 1U);
        CHECK_EQ(((const ShM_Tc3xx_SafeStateNvRecordType *)Stub_NvM_Block())->record.count,
                 variant);
    }
    /* the limit is reached by the count of an authentic record */
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_FAULT);
    CHECK_EQ(nv_status() & (NV_NO_DATA | NV_NOT_AUTHENTIC), 0U);
    CHECK(taken(FC_LIMIT, ((uint32_t)SHM_EVT_MEMPROT << 24U)
                        | ((uint32_t)SHM_PARTITION_SAFETY << 16U)
                        | (uint32_t)SHM_CH_VEHICLE_STATE, true));
}
#else
static void test_fail_closed_no_limit(void)
{
    /* Without a reset limit there is nothing to lock: a start without an
     * authentic copy has no history, as told by the status. */
    fresh();
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), 0U);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_PENDING);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 0U);
    monitor_cycles(3U);
    CHECK(nv_is(0U, 0U, 0U));
    /* a forged record is not used and reported */
    {
        ShM_Tc3xx_SafeStateNvRecordType n;

        nv_make(&n, 5U, 0x00000077U, 0U);
        n.mac[3] ^= 0x04U;
        Stub_NvM_SetBlock(&n);
    }
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(nv_status(), NV_NO_DATA | NV_NOT_AUTHENTIC | NV_PENDING);
    /* RAM and copy lost together: one reaction is assumed, nothing is locked */
    Stub_NvM_DamageCopy(0U);
    Stub_NvM_DamageCopy(1U);
    (void)memset(&History, 0xFF, sizeof(History));
    CHECK_EQ(start(MCU_WATCHDOG_RESET), SHM_E_OK);
    CHECK(history_is(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, 0U));
    CHECK(taken(1U, SHM_TC3XX_SAFESTATE_CAUSE_HISTORY, false));
    /* this configuration repeats the read as often as the unit allows */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U + SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES);
    CHECK_EQ(nv_status() & NV_RETRIED, NV_RETRIED);
    /* each time after the longest wait the unit allows */
    CHECK_EQ(Stub_Gpt_Starts(), SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES);
    CHECK_EQ(Stub_Gpt_Stops(), SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES);
    CHECK_EQ(Stub_Gpt_LastTarget(),
             SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT * STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Now(), SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES
                             * SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT * STUB_GPT_TICKS_PER_MS);
    CHECK_EQ(Stub_Gpt_Violations(), 0U);
    /* and the last of them finds the record */
    fresh();
    {
        ShM_Tc3xx_SafeStateNvRecordType n;

        nv_make(&n, 4U, 0x00000077U, 0U);
        Stub_NvM_SetBlock(&n);
    }
    Stub_NvM_FailJobs(STUB_NVM_OP_READ, SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES, NVM_REQ_NOT_OK);
    CHECK_EQ(start(MCU_POWER_ON_RESET), SHM_E_OK);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ), 1U + SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES);
    CHECK(history_is(4U, 0x00000077U, 0U));
    CHECK_EQ(nv_status(), NV_RETRIED);
}
#endif
#endif

#if !defined(ALTCFG_UNVERIFIABLE) && !defined(ALTCFG_FAILCLOSED)
/* a start after a watchdog reset: the monitor is cleared, the rest is kept */
static ShM_ReturnType start_again(void)
{
    Stub_Mcu_Reset(MCU_WATCHDOG_RESET);
    Stub_Smu_AlarmLeadsToFault(false);
    (void)memset(&Monitor, 0, sizeof(Monitor));
    return ShM_Tc3xx_SafeState_Init();
}

/* SAFETY asks in user mode and the monitor runs once */
static void react_once(void)
{
    Stub_Os_SetContext(OsApp_Safety, false);
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE,
                                SHM_EVT_INTERNAL_FAULT);
    Stub_Os_SetContext(OsApp_Bsw, true);
    ShM_Tc3xx_SafeState_MainFunction();
}

static void test_alternative_configuration(void)
{
    static const uint8_t header[20] = { 0U };
    const ShM_AreaType *diag = warea(SHM_CH_DIAG_EVENT);
    uint8_t data[SHM_LEN_TORQUE_REQUEST] = { 0U };
    const uint32_t why = ((uint32_t)SHM_EVT_INTERNAL_FAULT << 24U) |
                         ((uint32_t)SHM_PARTITION_SAFETY << 16U) | (uint32_t)SHM_CH_VEHICLE_STATE;
    const uint32_t reacting = SHM_TC3XX_SAFESTATE_REACTING | SHM_TC3XX_SAFESTATE_ALARM;
    ShM_Tc3xx_SafeStateHistoryInfoType info = { 0U, 0U, 0U, true };
    uint8_t mac[SHM_MAC_LEN];
    ShM_ChannelIdType channel = 0U;
    uint32_t traps;
    uint32_t i;

    Stub_Reset();
    os_config();

    /* a monitor that was never armed counts as a request */
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    CHECK(ShM_Integration_EcuSafeStateRequested());
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_OK);
    CHECK(!ShM_Integration_EcuSafeStateRequested());
    Stub_Os_SetContext(OsApp_Safety, false);

    /* correct OS configuration, no protection register to compare */
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtApply(SHM_PARTITION_SAFETY, diag->base, diag->words,
                                   SHM_ACCESS_RW), SHM_E_OK);

    /* read isolation off: a partition without relation to a channel may read
     * its area ... */
    Stub_Os_Grant(OsApp_Ctrl, diag->base, diag->words * 4U, ACCESS_R);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);
    CHECK(!ShM_Tc3xx_TakeEvent(&Latch_Safety, SHM_EVT_MEMPROT, &channel));

    /* the same holds for a private object: reading it is no finding ... */
    Stub_Os_Grant(OsApp_Ctrl, ShM_Config.channels[SHM_CH_DIAG_EVENT].writerCtx,
                  (uint32_t)sizeof(ShM_WriterCtxType), ACCESS_R);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_OK);

    /* ... but never write it */
    Stub_Os_Grant(OsApp_Ctrl, diag->base, diag->words * 4U, ACCESS_W);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Safety, SHM_EVT_MEMPROT, &channel));
    CHECK_EQ(channel, SHM_CH_DIAG_EVENT);

    /* a partition that is served by an ISR only */
    os_config();
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_COM, diag->base, diag->words,
                                    SHM_ACCESS_RO), SHM_E_OK);
    Stub_Os_OverrideIsr(Isr_Com_Gateway, true, ACCESS_RW);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_COM, diag->base, diag->words,
                                    SHM_ACCESS_RO), SHM_E_FAULT);
    Stub_Os_OverrideIsr(Isr_Com_Gateway, false, 0U);

    /* memory protection registers: SAFETY is configured as a trusted
     * OS-Application here, which the MPU does not confine. Nothing to
     * compare, whatever the registers hold. */
    MpuModel_Program();
    MpuModel_Enter(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_ACCESS);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_SYSCON, 0U);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, diag->base, diag->words,
                                    SHM_ACCESS_RW), SHM_E_OK);
    MpuModel_Program();

    /* CTRL is confined. Read isolation off: it may read the area of a channel
     * it has no relation to ... */
    Stub_Os_SetContext(OsApp_Ctrl, false);
    MpuModel_Enter(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf(SHM_PARTITION_CTRL)),
                    Stub_Hw_GetCsfr(SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf(SHM_PARTITION_CTRL))) |
                    (1U << MpuModel_RangeOf(diag->base)));
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_OK);

    /* ... but never write it. CTRL has no latch: the result is the report. */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf(SHM_PARTITION_CTRL)),
                    Stub_Hw_GetCsfr(SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf(SHM_PARTITION_CTRL))) |
                    (1U << MpuModel_RangeOf(diag->base)));
    CHECK(ShM_GetState() != SHM_STATE_FAULT);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    /* CTRL becomes silent as ShM is configured; no event asks the ECU for
     * its safe state here */
    CHECK_EQ(ShM_GetState(), SHM_STATE_FAULT);
    CHECK(!ShM_Integration_EcuSafeStateRequested());
    MpuModel_Program();

    /* --- MPU trap test --------------------------------------------------------- */
    /* CTRL: the write access only */
    ProbeTarget = 0U;
    traps = Stub_Os_TrapCount();
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    CHECK_EQ(Stub_Os_TrapCount() - traps, 1U);
    CHECK_EQ(TrapTest_Ctrl.passes, 1U);
    /* a target the partition may read is no finding then ... */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf(SHM_PARTITION_CTRL)),
                    Stub_Hw_GetCsfr(SHM_TC3XX_CSFR_DPRE(MpuModel_SetOf(SHM_PARTITION_CTRL))) |
                    (1U << MpuModel_RangeOf(&ProbeTarget)));
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_OK);
    /* ... one it may write is: reported by the result, CTRL has no latch */
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf(SHM_PARTITION_CTRL)),
                    Stub_Hw_GetCsfr(SHM_TC3XX_CSFR_DPWE(MpuModel_SetOf(SHM_PARTITION_CTRL))) |
                    (1U << MpuModel_RangeOf(&ProbeTarget)));
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK_EQ(ProbeTarget, SHM_TC3XX_TRAP_ESCAPED);
    CHECK_EQ(TrapTest_Ctrl.passes, 2U);
    CHECK(!ShM_Integration_EcuSafeStateRequested());
    MpuModel_Program();

    /* SAFETY is trusted: no test, no access */
    traps = Stub_Os_TrapCount();
    Stub_Os_SetContext(OsApp_Safety, false);
    MpuModel_Enter(SHM_PARTITION_SAFETY);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_ACCESS);
    ShM_Tc3xx_MpuTrapProbe();
    CHECK_EQ(Stub_Os_TrapCount(), traps);

    /* COM is configured to report only when its register check fails */
    Stub_Os_SetContext(OsApp_Com, false);
    MpuModel_Enter(SHM_PARTITION_COM);
    Stub_Hw_SetCsfr(SHM_TC3XX_CSFR_SYSCON, 0U);
    CHECK_EQ(ShM_Tc3xx_CheckMpu(), SHM_E_FAULT);
    CHECK(ShM_GetState() != SHM_STATE_FAULT);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Com, SHM_EVT_MEMPROT, &channel));
    CHECK(!ShM_Tc3xx_TakeEvent(&Latch_Com, SHM_EVT_INTERNAL_FAULT, &channel));
    CHECK(!ShM_Integration_EcuSafeStateRequested());
    MpuModel_Program();

    /* COM has a trap test without target: nothing is accessed, and the test
     * fails instead of being skipped */
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK_EQ(Stub_Os_TrapCount(), traps);
    CHECK_EQ(TrapTest_Com.passes, 0U);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Com, SHM_EVT_MEMPROT, &channel));
    CHECK_EQ(channel, SHM_CHANNEL_NONE);
    CHECK(ShM_GetState() != SHM_STATE_FAULT);

    /* --- ProtectionHook: the reaction configured for the partition -------------- */
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Safety_10ms),
             PRO_TERMINATETASKISR);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Ctrl_1ms),
             PRO_TERMINATEAPPL_RESTART);
    CHECK_EQ(Stub_Os_RaiseProtectionIsr(E_OS_PROTECTION_MEMORY, Isr_Com_Gateway, INVALID_TASK),
             PRO_TERMINATEAPPL);
    /* the probe task of COM is not in the task list of COM */
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_MEMORY, Task_Com_MpuProbe), PRO_SHUTDOWN);
    CHECK_EQ(Stub_Os_RaiseProtection(E_OS_PROTECTION_TIME, Task_Ctrl_1ms), PRO_SHUTDOWN);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Privileged, SHM_EVT_MEMPROT, &channel));
    CHECK_EQ(Latch_Privileged.count[SHM_EVT_MEMPROT], 4U);
    CHECK(!ShM_Integration_EcuSafeStateRequested());
    Stub_Os_SetContext(OsApp_Safety, false);

    /* --- ECU reaction with another configuration ------------------------------ */
    /* CTRL: its request is stored only, it keeps its checkpoint */
    Stub_Os_SetContext(OsApp_Ctrl, false);
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_CTRL, SHM_CH_TORQUE_REQUEST, SHM_EVT_MEMPROT);
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_CTRL));
    ShM_Tc3xx_SafeState_Alive();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_CTRL), 1U);

    /* the same in supervisor mode for such a partition: no alarm */
    Stub_Os_SetContext(OsApp_Bsw, true);
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_COM, SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    CHECK(ShM_Tc3xx_SafeState_IsRequested(SHM_PARTITION_COM));
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 0U);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 1U);
    CHECK(!ShM_Tc3xx_SafeState_IsPending());
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), 0U);

    /* user mode without a partition: nothing is stored */
    Stub_Os_SetContext(OsApp_Bsw, false);
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_INVALID, SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    CHECK(!ShM_Tc3xx_SafeState_IsPending());

    /* partitions without checkpoint report nothing */
    Stub_Os_SetContext(OsApp_Safety, false);
    ShM_Tc3xx_SafeState_Alive();
    Stub_Os_SetContext(OsApp_Com, false);
    ShM_Tc3xx_SafeState_Alive();
    CHECK_EQ(Stub_WdgM_Indications((WdgM_SupervisedEntityIdType)0U), 0U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_CTRL), 1U);

    /* SAFETY: the last software alarm, no direct command of the fault
     * signalling protocol, no reset while the SMU confirms the alarm */
    Stub_Smu_AlarmLeadsToFault(false);
    Stub_Os_SetContext(OsApp_Safety, false);
    ShM_Tc3xx_SafeState_Request(SHM_PARTITION_SAFETY, SHM_CH_VEHICLE_STATE,
                                SHM_EVT_INTERNAL_FAULT);
    Stub_Os_SetContext(OsApp_Bsw, true);
    for (i = 0U; i < 20U; i++)
    {
        ShM_Tc3xx_SafeState_MainFunction();
    }
    CHECK_EQ(Stub_Smu_Alarms(), 0x00008000U);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM), 20U);
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_FSP), 0U);
    CHECK(!Stub_Smu_FspActive());
    CHECK_EQ(Stub_WdgM_Resets(), 0U);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(),
             SHM_TC3XX_SAFESTATE_REACTING | SHM_TC3XX_SAFESTATE_ALARM);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 1U);

    /* ... however long the reaction lasts */
    Monitor.cycles = 0xFFFFFFFFU;
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Monitor.cycles, 0xFFFFFFFFU);
    CHECK_EQ(Stub_WdgM_Resets(), 0U);

    /* an alarm the SMU no longer confirms: reset also with this setting */
    Stub_Smu_FailCommand(STUB_SMU_CMD_ALARM, true);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), SHM_TC3XX_SAFESTATE_REACTING |
             SHM_TC3XX_SAFESTATE_ALARM_FAILED | SHM_TC3XX_SAFESTATE_RESET);
    CHECK_EQ(Stub_Smu_IllegalWrites(), 0U);

    /* --- history without limit and without healing ----------------------------- */
    CHECK(history_is(1U, why, SHM_TC3XX_SAFESTATE_REACTING | SHM_TC3XX_SAFESTATE_ALARM_FAILED |
                     SHM_TC3XX_SAFESTATE_RESET));
    /* any number of starts in a row may end in the reaction */
    for (i = 2U; i <= 6U; i++)
    {
        CHECK_EQ(start_again(), SHM_E_OK);
        CHECK(history_is(i - 1U, why, 0U));
        react_once();
        CHECK(history_is(i, why, reacting));
    }
    /* and the count is not forgotten, however long a run without request is */
    CHECK_EQ(start_again(), SHM_E_OK);
    ShM_Tc3xx_SafeState_MainFunction();
    Monitor.cycles = 0xFFFFFFFEU;
    ShM_Tc3xx_SafeState_MainFunction();
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Monitor.cycles, 0xFFFFFFFFU);
    CHECK(history_is(6U, why, 0U));
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 3U);
    /* the count does not wrap: in the monitor ... */
    history_set(0xFFFFFFFFU, why, SHM_TC3XX_SAFESTATE_REACTING);
    CHECK_EQ(start_again(), SHM_E_OK);
    react_once();
    CHECK(history_is(0xFFFFFFFFU, why, reacting));
    /* ... and at a start that finds the request of the previous run */
    history_set(0xFFFFFFFFU, why, 0U);
    Request_Safety.state = REQUESTED;
    Request_Safety.cause = 0x00001234U;
    CHECK_EQ(start_again(), SHM_E_OK);
    CHECK(history_is(0xFFFFFFFFU, 0x00001234U, 0U));
    /* requests of partitions that do not lead to the ECU reaction are not
     * counted at the start */
    history_set(2U, why, 0U);
    Request_Ctrl.state = REQUESTED;
    Request_Com.state = REQUESTED;
    CHECK_EQ(start_again(), SHM_E_OK);
    CHECK(history_is(2U, why, 0U));
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_NO_NEW_DATA);
    /* the request of SAFETY is, and of two requests the first one found */
    Request_Safety.state = REQUESTED;
    Request_Safety.cause = 0x00005678U;
    Request_Ctrl.state = REQUESTED;
    Request_Ctrl.cause = 0x00009999U;
    CHECK_EQ(start_again(), SHM_E_OK);
    CHECK(history_is(3U, 0x00005678U, 0U));
    CHECK_EQ(ShM_Tc3xx_SafeState_TakeHistory(&info), SHM_E_OK);
    CHECK_EQ(info.count, 3U);
    CHECK_EQ(info.cause, 0x00005678U);
    CHECK_EQ(info.status, 0U);
    CHECK(!info.locked);
    CHECK(!ShM_Tc3xx_SafeState_IsPending());

    /* no job configured: no MAC, the crypto service is not called */
    Stub_Os_SetContext(OsApp_Ctrl, false);
    CHECK_EQ(ShM_Port_MacGenerate(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                  sizeof(data), mac), SHM_E_CRYPTO);
    CHECK_EQ(ShM_Port_MacVerify(SHM_KEY_TORQUE_REQUEST, header, sizeof(header), data,
                                sizeof(data), mac), SHM_E_CRYPTO);
    CHECK_EQ(Stub_Csm_CallCount(), 0U);

    /* a partition without latch: the event is dropped, nothing is written */
    ShM_Port_ReportEvent(SHM_CH_TORQUE_REQUEST, SHM_EVT_CRYPTO);
    ShM_Tc3xx_DispatchEvents();
    CHECK_EQ(Stub_Dem_Total() + Stub_IdsM_Total(), 0U);

    /* no trip counter without ShM_FvM_Init(): no epoch, ShM does not start */
    CHECK_EQ(ShM_FvM_GetStatus(), SHM_FVM_UNINIT);
    CHECK_EQ(ShM_Port_GetEpoch(), 0U);
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    CHECK_EQ(ShM_Init(), SHM_E_FAULT);
    /* --- no block of the NVRAM Manager: the history is in RAM only ------------- */
    Stub_Os_SetContext(OsApp_Bsw, true);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(), 0U);
    /* a loss of the supply ends the count */
    Stub_Mcu_Reset(MCU_POWER_ON_RESET);
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    (void)memset(&Monitor, 0, sizeof(Monitor));
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_OK);
    CHECK(history_is(0U, 0U, 0U));
    /* the diagnostic routine is finished with its first call */
    history_set(2U, why, 0U);
    {
        Dcm_NegativeResponseCodeType nrc = 0xEEU;

        Stub_Os_SetContext(OsApp_Bsw, true);
        CHECK_EQ(ShM_Tc3xx_Diag_EraseHistory_Start(DCM_INITIAL, &nrc), E_OK);
        CHECK_EQ(nrc, DCM_POS_RESP);
    }
    CHECK(history_is(0U, 0U, 0U));
    CHECK_EQ(Stub_IdsM_Count(IdsMConf_IdsMEvent_ShM_HistoryErased), 1U);
    /* the NVRAM Manager was never called, the memory stack never run */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Requests(STUB_NVM_OP_WRITE), 0U);
    CHECK_EQ(Stub_NvM_Refused() + Stub_NvM_MainCount(), 0U);
}
#elif defined(ALTCFG_UNVERIFIABLE)
static void test_unverifiable_partition(void)
{
    const ShM_AreaType *state = warea(SHM_CH_VEHICLE_STATE);
    ShM_ChannelIdType channel = 0U;

    Stub_Reset();
    os_config();
    Stub_Os_SetContext(OsApp_Safety, false);

    /* A partition for which no task and no ISR is configured cannot be
     * verified. That is a fault, not a pass. */
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_SAFETY, state->base, state->words,
                                    SHM_ACCESS_RW), SHM_E_OK);
    CHECK_EQ(ShM_Port_MemProtVerify(SHM_PARTITION_CTRL, state->base, state->words,
                                    SHM_ACCESS_RO), SHM_E_FAULT);
    CHECK_EQ(ShM_Tc3xx_CheckIsolation(), SHM_E_FAULT);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Safety, SHM_EVT_MEMPROT, &channel));

    /* The probe task is not in the task list of its partition: the hook
     * does not take its trap for the test, and the test does not pass. */
    MpuModel_Program();
    Stub_Os_SetContext(OsApp_Ctrl, false);
    MpuModel_Enter(SHM_PARTITION_CTRL);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_FAULT);
    CHECK_EQ(Stub_Os_TrapCount(), 1U);
    CHECK_EQ(Stub_Os_LastProtectionReturn(), PRO_SHUTDOWN);
    CHECK_EQ(TrapTest_Ctrl.passes, 0U);
    CHECK(ShM_Tc3xx_TakeEvent(&Latch_Privileged, SHM_EVT_MEMPROT, &channel));

    /* COM is confined, but has no trap test: nothing is tested or accessed */
    Stub_Os_SetContext(OsApp_Com, false);
    MpuModel_Enter(SHM_PARTITION_COM);
    CHECK_EQ(ShM_Tc3xx_MpuTrapTest(), SHM_E_ACCESS);
    ShM_Tc3xx_MpuTrapProbe();
    CHECK_EQ(Stub_Os_TrapCount(), 1U);

    /* A software alarm the SMU does not have: the reaction is not armed and
     * the start-up fails. */
    Stub_Os_SetContext(INVALID_OSAPPLICATION, true);
    Stub_Mcu_SetResetReason(MCU_WATCHDOG_RESET);
    history_set(4U, 0x00000077U, 0U);
    CHECK_EQ(ShM_Tc3xx_SafeState_Init(), SHM_E_CONFIG);
    CHECK_EQ(ShM_Integration_InitPreOs(), SHM_E_CONFIG);
    CHECK(ShM_Tc3xx_SafeState_IsPending());
    /* the history is not touched */
    CHECK(history_is(4U, 0x00000077U, 0U));

    /* The monitor that was never armed sends no command with that number
     * and requests the watchdog reset in its first cycle. */
    history_keys();
    Stub_Os_SetContext(OsApp_Bsw, true);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Stub_Smu_Commands(STUB_SMU_CMD_ALARM) + Stub_Smu_Commands(STUB_SMU_CMD_FSP), 0U);
    CHECK_EQ(Stub_WdgM_Resets(), 1U);
    CHECK_EQ(Stub_WdgM_Indications(ENTITY_MONITOR), 0U);
    CHECK_EQ(ShM_Tc3xx_SafeState_GetStatus(), SHM_TC3XX_SAFESTATE_REACTING |
             SHM_TC3XX_SAFESTATE_ALARM_FAILED | SHM_TC3XX_SAFESTATE_RESET);
    /* That start is counted on top of what was stored. */
    CHECK(history_is(5U, SHM_TC3XX_SAFESTATE_CAUSE_MONITOR, SHM_TC3XX_SAFESTATE_REACTING |
                     SHM_TC3XX_SAFESTATE_ALARM_FAILED | SHM_TC3XX_SAFESTATE_RESET));

    /* The copy in the non-volatile memory was not read: the start-up was
     * refused. The monitor knows nothing about the block, so it first asks
     * whether a job is pending, and stores the history in its next cycle. */
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Requests(STUB_NVM_OP_WRITE), 0U);
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_WRITE), 1U);
    /* with no time configured for a write job it is overdue at once */
    CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(),
             SHM_TC3XX_SAFESTATE_NV_PENDING | SHM_TC3XX_SAFESTATE_NV_FAILED);
    NvM_MainFunction();
    NvM_MainFunction();
    ShM_Tc3xx_SafeState_MainFunction();
    CHECK_EQ(ShM_Tc3xx_SafeState_GetNvStatus(), 0U);
    CHECK(Stub_NvM_Block() != NULL);
    CHECK_EQ(((const ShM_Tc3xx_SafeStateNvRecordType *)Stub_NvM_Block())->record.count, 5U);
    CHECK_EQ(Stub_NvM_Requests(STUB_NVM_OP_READ) + Stub_NvM_Violations(), 0U);
}
#endif

int main(void)
{
#if defined(ALTCFG_FAILCLOSED) && defined(ALTCFG_BAD_RETRIES)
    RUN("TC-63", "IR-042", test_read_retries_out_of_range);
#elif defined(ALTCFG_FAILCLOSED) && defined(ALTCFG_BAD_WAIT)
    RUN("TC-65", "IR-043", test_retry_wait_out_of_range);
#elif defined(ALTCFG_FAILCLOSED) && defined(ALTCFG_NO_WAIT)
    RUN("TC-66", "IR-042 IR-043 IR-044", test_read_retry_without_wait);
#elif defined(ALTCFG_FAILCLOSED) && defined(ALTCFG_NO_NV)
    RUN("TC-60", "IR-040", test_fail_closed_no_block);
#elif defined(ALTCFG_FAILCLOSED) && defined(ALTCFG_NO_LIMIT)
    RUN("TC-59", "IR-040 IR-042 IR-043", test_fail_closed_no_limit);
#elif defined(ALTCFG_FAILCLOSED)
    RUN("TC-58", "IR-040 IR-042 IR-043", test_fail_closed);
#elif !defined(ALTCFG_UNVERIFIABLE)
    RUN("TC-35", "IR-005 IR-008 IR-009 IR-021 IR-022 IR-023 IR-024 IR-025 IR-026 IR-027 IR-028 IR-029 IR-030 IR-031 IR-032 IR-033 IR-034 IR-035 IR-036 IR-038",
        test_alternative_configuration);
#else
    RUN("TC-36", "IR-007 IR-008 IR-024 IR-029 IR-034 IR-035", test_unverifiable_partition);
#endif

    printf("\n%u checks, %u failures\n", g_checks, g_failures);

    return (g_failures == 0U) ? 0 : 1;
}
