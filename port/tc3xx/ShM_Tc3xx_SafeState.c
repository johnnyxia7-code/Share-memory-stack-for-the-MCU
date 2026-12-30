/**
 * @file    ShM_Tc3xx_SafeState.c
 * @brief   ECU reaction to a safe state request of ShM on AURIX TC3xx
 *          (see ShM_Tc3xx_SafeState.h).
 */
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_CfgTypes.h"
#include "ShM_Port.h"
#include "ShM_Crc.h"

/* Patterns with a Hamming distance of at least 16 within each group. */
#define SHM_SS_IDLE             (0x3C5AA5C3U)
#define SHM_SS_REQUESTED        (0xC3A55A3CU)
#define SHM_SS_HELD             (0x5A3C3CA5U)   /* locked start: no request is taken */
#define SHM_SS_ARMED            (0x69965AA5U)
#define SHM_SS_REACTING         (0x9669A55AU)
#define SHM_SS_LOCKED           (0xA55A6996U)

/* ShM_Tc3xx_SafeStateMonitorType::flags */
#define SHM_SS_FLAG_COUNTED     (0x1U)          /* this run is in the count          */
#define SHM_SS_FLAG_ENDED       (0x2U)          /* the previous run ended reacting   */
#define SHM_SS_FLAG_TAKEN       (0x4U)          /* the history was handed out        */

#define SHM_SS_HISTORY_MAGIC    (0x5348A5C3U)
#define SHM_SS_HISTORY_COPIES   (2U)
#define SHM_SS_RECORD_BYTES     (16U)
#define SHM_SS_MAX              (0xFFFFFFFFU)

/* ShM_Tc3xx_SafeStateNvType::state. Anything else is taken as WAIT. */
#define SHM_SS_NV_IDLE          (0x1EE1B44BU)
#define SHM_SS_NV_WRITING       (0xE11E4BB4U)   /* the write job of the image runs   */
#define SHM_SS_NV_WAIT          (0x4BB41EE1U)   /* another job of the block may run  */
#define SHM_SS_NV_ATTEMPTS      (3U)            /* for one content                   */
#define SHM_SS_NV_MAC_BITS      (128U)          /* SHM_TC3XX_SAFESTATE_NV_MAC_LEN * 8 */

/* SMU_core command interface: SMU_CMD.CMD [3:0], SMU_CMD.ARG [7:4]; the SMU
 * mirrors both in SMU_STS and adds the result RES [8], 0 = accepted. */
#define SHM_SS_CMD_ACTIVATE_FSP (0x1U)
#define SHM_SS_CMD_ALARM        (0x6U)
#define SHM_SS_ARG_SHIFT        (4U)
#define SHM_SS_STS_MASK         (0x1FFU)

/* SMU_DBG.SSM [1:0]: state of the SMU_core state machine. A software alarm
 * can be raised by command in the RUN and in the FAULT state. */
#define SHM_SS_SSM_MASK         (0x3U)
#define SHM_SS_SSM_RUN          (0x1U)
#define SHM_SS_SSM_FAULT        (0x2U)

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static void ShM_Tc3xx_SafeState_Store(ShM_Tc3xx_SafeStateRequestType *request,
                                      ShM_PartitionIdType partition,
                                      ShM_ChannelIdType channel, ShM_EventType event)
{
    if (request->state != SHM_SS_HELD)
    {
        /* the first cause is kept */
        if (request->state == SHM_SS_IDLE)
        {
            request->cause = ((uint32_t)event << 24U) | ((uint32_t)partition << 16U)
                           | (uint32_t)channel;
        }
        request->state = SHM_SS_REQUESTED;
    }
}

static void ShM_Tc3xx_SafeState_Clear(ShM_Tc3xx_SafeStateRequestType *request)
{
    request->cause = 0U;
    request->state = SHM_SS_IDLE;
}

static bool ShM_Tc3xx_SafeState_Intact(const ShM_Tc3xx_SafeStateMonitorType *monitor)
{
    return (monitor->state == ~monitor->stateInv)
        && ((monitor->state == SHM_SS_ARMED) || (monitor->state == SHM_SS_REACTING)
         || (monitor->state == SHM_SS_LOCKED));
}

/* The four words the CRC and the MAC cover, least significant byte first. */
static void ShM_Tc3xx_SafeState_RecordBytes(const ShM_Tc3xx_SafeStateRecordType *record,
                                            uint8_t bytes[SHM_SS_RECORD_BYTES])
{
    const uint32_t words[SHM_SS_RECORD_BYTES / 4U] =
        { record->magic, record->count, record->cause, record->status };
    uint32_t i;

    for (i = 0U; i < SHM_SS_RECORD_BYTES; i++)
    {
        bytes[i] = (uint8_t)(words[i / 4U] >> ((i % 4U) * 8U));
    }
}

static uint32_t ShM_Tc3xx_SafeState_RecordCrc(const ShM_Tc3xx_SafeStateRecordType *record)
{
    uint8_t bytes[SHM_SS_RECORD_BYTES];

    ShM_Tc3xx_SafeState_RecordBytes(record, bytes);
    return ShM_Crc_Finish(ShM_Crc_Update(ShM_Crc_Start(), bytes, SHM_SS_RECORD_BYTES));
}

static bool ShM_Tc3xx_SafeState_RecordOk(const ShM_Tc3xx_SafeStateRecordType *record)
{
    return (record->magic == SHM_SS_HISTORY_MAGIC)
        && (record->crc == ShM_Tc3xx_SafeState_RecordCrc(record));
}

/* Both copies, one after the other: a reset in between leaves one complete. */
static void ShM_Tc3xx_SafeState_HistoryWrite(uint32_t count, uint32_t cause, uint32_t status)
{
    ShM_Tc3xx_SafeStateHistoryType *history = ShM_Tc3xx_SafeStateConfig.history;
    uint32_t i;

    for (i = 0U; i < SHM_SS_HISTORY_COPIES; i++)
    {
        ShM_Tc3xx_SafeStateRecordType *record = &history->record[i];

        record->magic = SHM_SS_HISTORY_MAGIC;
        record->count = count;
        record->cause = cause;
        record->status = status;
        record->crc = ShM_Tc3xx_SafeState_RecordCrc(record);
    }
}

/* The first complete copy: that is the newer one after an interrupted update. */
static bool ShM_Tc3xx_SafeState_HistoryRead(ShM_Tc3xx_SafeStateRecordType *out)
{
    const ShM_Tc3xx_SafeStateHistoryType *history = ShM_Tc3xx_SafeStateConfig.history;
    bool found = false;
    uint32_t i;

    for (i = 0U; i < SHM_SS_HISTORY_COPIES; i++)
    {
        const ShM_Tc3xx_SafeStateRecordType *record = &history->record[i];

        if ((!found) && ShM_Tc3xx_SafeState_RecordOk(record))
        {
            *out = *record;
            found = true;
        }
    }
    return found;
}

/* Puts this run into the count, once, and stores that before anything else is
 * done: the alarm that follows may reset the ECU at once. */
static void ShM_Tc3xx_SafeState_Count(uint32_t cause)
{
    ShM_Tc3xx_SafeStateMonitorType *monitor = ShM_Tc3xx_SafeStateConfig.monitor;
    const bool intact = ShM_Tc3xx_SafeState_Intact(monitor);

    if (!intact)
    {
        /* nothing of the monitor can be relied on: back to what was stored */
        ShM_Tc3xx_SafeStateRecordType stored;

        monitor->count = ShM_Tc3xx_SafeState_HistoryRead(&stored) ? stored.count : 0U;
        monitor->status = 0U;
        monitor->flags = 0U;
    }
    /* a locked start is not counted: it does not end in a reset */
    if (((!intact) || (monitor->state != SHM_SS_LOCKED))
     && ((monitor->flags & SHM_SS_FLAG_COUNTED) == 0U))
    {
        monitor->flags |= SHM_SS_FLAG_COUNTED;
        if (monitor->count < SHM_SS_MAX)
        {
            monitor->count++;
        }
        monitor->cause = cause;
        ShM_Tc3xx_SafeState_HistoryWrite(monitor->count, monitor->cause,
                                         monitor->status | SHM_TC3XX_SAFESTATE_REACTING);
    }
}

/* Raises the software alarm and, if configured, commands the fault
 * signalling protocol. Supervisor mode only. Both commands may be repeated:
 * an alarm that is already set stays set. */
static bool ShM_Tc3xx_SafeState_Alarm(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
    const uint32_t smuState = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_DBG) & SHM_SS_SSM_MASK;
    bool confirmed = false;

    if ((cfg->smuAlarm <= SHM_TC3XX_SAFESTATE_MAX_ALARM)
     && ((smuState == SHM_SS_SSM_RUN) || (smuState == SHM_SS_SSM_FAULT)))
    {
        const uint32_t command = SHM_SS_CMD_ALARM
                               | ((uint32_t)cfg->smuAlarm << SHM_SS_ARG_SHIFT);
        uint32_t result;
        uint32_t alarms;

        SHM_TC3XX_SMU_WRITE(SHM_TC3XX_SMU_CMD, command);
        result = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_STS) & SHM_SS_STS_MASK;
        alarms = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_AG10);

        /* accepted, and the alarm is visible in the alarm status */
        confirmed = (result == command) && (((alarms >> cfg->smuAlarm) & 1U) != 0U);

        if (cfg->activateFsp)
        {
            SHM_TC3XX_SMU_WRITE(SHM_TC3XX_SMU_CMD, SHM_SS_CMD_ACTIVATE_FSP);
            result = SHM_TC3XX_SMU_READ(SHM_TC3XX_SMU_STS) & SHM_SS_STS_MASK;

            if (result != SHM_SS_CMD_ACTIVATE_FSP)
            {
                confirmed = false;
            }
        }
    }

    monitor->status &= ~(SHM_TC3XX_SAFESTATE_ALARM | SHM_TC3XX_SAFESTATE_ALARM_FAILED);
    monitor->status |= confirmed ? SHM_TC3XX_SAFESTATE_ALARM : SHM_TC3XX_SAFESTATE_ALARM_FAILED;
    return confirmed;
}

/* @return true if a request is stored; *cause is then the cause of the first
 *         one found, otherwise unchanged. */
static bool ShM_Tc3xx_SafeState_Requests(uint32_t *cause)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    bool pending = false;
    uint32_t i;

    if (cfg->monitor->request.state != SHM_SS_IDLE)
    {
        *cause = cfg->monitor->request.cause;
        pending = true;
    }
    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        const ShM_Tc3xx_SafeStatePartitionCfgType *pc = &cfg->partitions[i];

        if (pc->ecuReaction && (pc->request->state != SHM_SS_IDLE) && (!pending))
        {
            *cause = pc->request->cause;
            pending = true;
        }
    }
    return pending;
}

/* One cycle of the reaction. Its own checkpoint is not reported any more. */
static void ShM_Tc3xx_SafeState_React(bool intact)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
    uint32_t cause = SHM_TC3XX_SAFESTATE_CAUSE_MONITOR;
    /* a monitor that lost its state does not wait */
    bool reset = !intact;

    if (intact)
    {
        (void)ShM_Tc3xx_SafeState_Requests(&cause);
    }
    ShM_Tc3xx_SafeState_Count(cause);

    if ((!intact) || (monitor->state == SHM_SS_ARMED))
    {
        monitor->cycles = 0U;
        monitor->stateInv = ~SHM_SS_REACTING;
        monitor->state = SHM_SS_REACTING;
    }
    monitor->status |= SHM_TC3XX_SAFESTATE_REACTING;

    if (!ShM_Tc3xx_SafeState_Alarm())
    {
        reset = true;
    }
    if ((cfg->resetDelay != SHM_TC3XX_SAFESTATE_NO_RESET) && (monitor->cycles >= cfg->resetDelay))
    {
        reset = true;
    }
    if (monitor->cycles < SHM_SS_MAX)
    {
        monitor->cycles++;
    }
    if (reset)
    {
        monitor->status |= SHM_TC3XX_SAFESTATE_RESET;
    }
    /* how far the reaction came, for the next start */
    ShM_Tc3xx_SafeState_HistoryWrite(monitor->count, monitor->cause, monitor->status);

    if (reset)
    {
        /* [SWS_WdgM_00232]: the trigger condition becomes 0, the watchdog
         * resets the ECU. Repeated every cycle on purpose. */
        WdgM_PerformReset();
    }
}

/* A run without request: after the configured time the count starts again. */
static void ShM_Tc3xx_SafeState_Heal(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;

    if (monitor->cycles < SHM_SS_MAX)
    {
        monitor->cycles++;
    }
    if ((cfg->healCycles != SHM_TC3XX_SAFESTATE_NO_HEALING)
     && (monitor->cycles >= cfg->healCycles) && (monitor->count != 0U))
    {
        monitor->count = 0U;
        monitor->cause = SHM_TC3XX_SAFESTATE_CAUSE_NONE;
        ShM_Tc3xx_SafeState_HistoryWrite(0U, SHM_TC3XX_SAFESTATE_CAUSE_NONE, 0U);
    }
}

/* ------------------------------------------------------------------------- */
/* Copy of the history in the non-volatile memory                            */
/* ------------------------------------------------------------------------- */

/* Result of the last job of the block. If the NVRAM Manager does not tell,
 * a job may be pending: the image is then left alone. */
static NvM_RequestResultType ShM_Tc3xx_SafeState_NvResult(void)
{
    NvM_RequestResultType result = NVM_REQ_PENDING;

    if (NvM_GetErrorStatus(ShM_Tc3xx_SafeStateConfig.nvBlock, &result) != E_OK)
    {
        result = NVM_REQ_PENDING;
    }

    return result;
}

/* @return true if a memory that holds @p held is not up to date with
 *         @p wanted. Of the status only "has reacted" counts: the bits change
 *         with every cycle of the reaction. */
static bool ShM_Tc3xx_SafeState_NvDiffers(const ShM_Tc3xx_SafeStateRecordType *held,
                                          const ShM_Tc3xx_SafeStateRecordType *wanted)
{
    return (!ShM_Tc3xx_SafeState_RecordOk(held))
        || (held->count != wanted->count) || (held->cause != wanted->cause)
        || ((held->status != 0U) != (wanted->status != 0U));
}

/* Reads the copy before the OS runs. Bounded. *out is written only if a
 * valid record was read. */
/* What a record read from the non-volatile memory is: 0 for one this ECU
 * wrote, otherwise the bits the start is told. The CRC is checked first: a
 * damaged record is a fault of the memory, a complete record with a wrong
 * MAC was written by someone else. A MAC that cannot be verified makes no
 * record authentic; that the Csm gave no answer is told apart from its
 * answer, because only the first is worth another attempt. */
static uint32_t ShM_Tc3xx_SafeState_NvCheck(const ShM_Tc3xx_SafeStateNvRecordType *image,
                                            bool *noAnswer)
{
    uint32_t result = SHM_TC3XX_SAFESTATE_NV_NO_DATA;

    *noAnswer = false;

    if (ShM_Tc3xx_SafeState_RecordOk(&image->record))
    {
        Crypto_VerifyResultType verify = CRYPTO_E_VER_NOT_OK;
        uint8_t bytes[SHM_SS_RECORD_BYTES];

        ShM_Tc3xx_SafeState_RecordBytes(&image->record, bytes);

        if (Csm_MacVerify(ShM_Tc3xx_SafeStateConfig.nvMacVerifyJob,
                          CRYPTO_OPERATIONMODE_SINGLECALL, bytes, SHM_SS_RECORD_BYTES,
                          image->mac, SHM_SS_NV_MAC_BITS, &verify) == E_OK)
        {
            if (verify == CRYPTO_E_VER_OK)
            {
                result = 0U;
            }
            else
            {
                result |= SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC;
            }
        }
        else
        {
            *noAnswer = true;
        }
    }
    return result;
}

/* The MAC of the record in the image, from the HSM. */
static bool ShM_Tc3xx_SafeState_NvSign(ShM_Tc3xx_SafeStateNvRecordType *image)
{
    uint32 length = SHM_TC3XX_SAFESTATE_NV_MAC_LEN;
    uint8_t bytes[SHM_SS_RECORD_BYTES];

    ShM_Tc3xx_SafeState_RecordBytes(&image->record, bytes);

    return (Csm_MacGenerate(ShM_Tc3xx_SafeStateConfig.nvMacGenerateJob,
                            CRYPTO_OPERATIONMODE_SINGLECALL, bytes, SHM_SS_RECORD_BYTES,
                            image->mac, &length) == E_OK)
        && (length == SHM_TC3XX_SAFESTATE_NV_MAC_LEN);
}

/* Waits for the read job of the block: at most nvReadPolls steps of the
 * memory stack.
 * @return the result of the job; NVM_REQ_PENDING if it has not ended */
static NvM_RequestResultType ShM_Tc3xx_SafeState_NvPoll(void)
{
    NvM_RequestResultType result = ShM_Tc3xx_SafeState_NvResult();
    uint32_t polls = 0U;

    while ((result == NVM_REQ_PENDING) && (polls < ShM_Tc3xx_SafeStateConfig.nvReadPolls))
    {
        ShM_Tc3xx_Cbk_NvMainFunction();
        result = ShM_Tc3xx_SafeState_NvResult();
        polls++;
    }

    return result;
}

/* One attempt to read the copy and to have its MAC verified.
 * @param  pending  in: the read job of the attempt before has not ended.
 *                  This attempt waits for that job; it requests nothing and
 *                  leaves the image to the NVRAM Manager. out: the read job
 *                  has not ended in this attempt either.
 * @return true if @p out is the authentic record of the non-volatile memory;
 *         otherwise @p again tells whether the cause may be gone at the next
 *         attempt: the read request was not accepted, the read job ended
 *         with a failure or has not ended, or the Csm returned an error. A
 *         job that was found pending before the request, and a NVRAM Manager
 *         that does not tell its state then, are not asked again. A block
 *         that is reported as holding no data (invalidated, never written),
 *         and a record that was read and is damaged or not authentic, stay
 *         what they are. */
static bool ShM_Tc3xx_SafeState_NvReadOnce(ShM_Tc3xx_SafeStateRecordType *out, bool *again,
                                           bool *pending)
{
    static const ShM_Tc3xx_SafeStateNvRecordType none =
    {
        { 0U, 0U, 0U, 0U, 0U },
        { 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U }
    };
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateNvType *nv = cfg->nv;
    NvM_RequestResultType result = NVM_REQ_NOT_OK;
    bool requested = *pending;
    bool authentic = false;

    *again = false;
    nv->noData = SHM_TC3XX_SAFESTATE_NV_NO_DATA;
    nv->stored = none.record;

    if (requested)
    {
        /* The job of the attempt before is still the job of the block: a
         * job in progress cannot be ended [SWS_NvM_00537], and a second
         * request is not allowed while it runs. */
    }
    else if (ShM_Tc3xx_SafeState_NvResult() == NVM_REQ_PENDING)
    {
        /* Not the state after a reset: a job of the block is running, or
         * the NVRAM Manager does not answer. The image is left to that
         * job and nothing is read. */
        nv->state = SHM_SS_NV_WAIT;
    }
    else
    {
        nv->image = none;
        nv->state = SHM_SS_NV_IDLE;
        requested = (NvM_ReadBlock(cfg->nvBlock, &nv->image) == E_OK);
        *again = !requested;
    }

    *pending = false;

    if (requested)
    {
        result = ShM_Tc3xx_SafeState_NvPoll();

        if (result == NVM_REQ_PENDING)
        {
            /* The NVRAM Manager may still write into the image: it is left
             * alone, by the next attempt and by the monitor, until the job
             * has ended. */
            nv->state = SHM_SS_NV_WAIT;
            *again = true;
            *pending = true;
        }
        else
        {
            nv->state = SHM_SS_NV_IDLE;

            if ((result != NVM_REQ_OK) && (result != NVM_REQ_NV_INVALIDATED))
            {
                *again = true;
            }
        }
    }

    if (result == NVM_REQ_OK)
    {
        bool noAnswer;

        nv->noData = ShM_Tc3xx_SafeState_NvCheck(&nv->image, &noAnswer);

        if (nv->noData == 0U)
        {
            nv->stored = nv->image.record;
            *out = nv->image.record;
            authentic = true;
        }
        else
        {
            *again = noAnswer;
        }
    }
    return authentic;
}

/* The read at the start, repeated as configured before the start decides
 * that there is no authentic copy. The loop is bounded by the configuration
 * check of ShM_Tc3xx_SafeState_Init().
 * @return true if @p out is the authentic record of the non-volatile memory */
static bool ShM_Tc3xx_SafeState_NvRead(ShM_Tc3xx_SafeStateRecordType *out)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    bool authentic = false;

    if (cfg->nvBlock != SHM_TC3XX_SAFESTATE_NO_NV)
    {
        ShM_Tc3xx_SafeStateNvType *nv = cfg->nv;
        uint32_t repeated = 0U;
        bool pending = false;
        bool again;

        nv->cycles = 0U;
        nv->attempts = 0U;

        authentic = ShM_Tc3xx_SafeState_NvReadOnce(out, &again, &pending);

        while (again && (repeated < cfg->nvReadRetries))
        {
            repeated++;

            /* A memory stack or an HSM that is not ready yet gets time. If
             * the read job has not ended it is still pending here: the
             * image is not touched, and the next attempt waits for it. */
            if (cfg->nvRetryWaitMs != 0U)
            {
                ShM_Tc3xx_Cbk_NvRetryWait(cfg->nvRetryWaitMs);
            }

            authentic = ShM_Tc3xx_SafeState_NvReadOnce(out, &again, &pending);
        }

        nv->retried = repeated;
    }
    return authentic;
}

/* One step per monitor cycle: the copy follows the history in RAM. Never
 * more than one job, and the image is not touched while that job runs. */
static void ShM_Tc3xx_SafeState_NvSync(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;

    if (cfg->nvBlock != SHM_TC3XX_SAFESTATE_NO_NV)
    {
        ShM_Tc3xx_SafeStateNvType *nv = cfg->nv;
        ShM_Tc3xx_SafeStateRecordType wanted;

        if (nv->state != SHM_SS_NV_IDLE)
        {
            const NvM_RequestResultType result = ShM_Tc3xx_SafeState_NvResult();

            if (result == NVM_REQ_PENDING)
            {
                if (nv->cycles < SHM_SS_MAX)
                {
                    nv->cycles++;
                }
            }
            else
            {
                if (nv->state != SHM_SS_NV_WRITING)
                {
                    /* not the write job of the image that ended: what the
                     * memory holds is not known, the history is stored again */
                    nv->stored.magic = 0U;
                }
                else if (result == NVM_REQ_OK)
                {
                    nv->stored = nv->image.record;
                    nv->attempts = 0U;
                }
                else
                {
                    nv->attempts++;
                }

                nv->state = SHM_SS_NV_IDLE;
            }
        }
        else if (ShM_Tc3xx_SafeState_HistoryRead(&wanted)
              && ShM_Tc3xx_SafeState_NvDiffers(&nv->stored, &wanted))
        {
            if (ShM_Tc3xx_SafeState_NvDiffers(&nv->image.record, &wanted))
            {
                /* another content than the one that could not be stored */
                nv->attempts = 0U;
            }

            if (nv->attempts < SHM_SS_NV_ATTEMPTS)
            {
                bool requested = false;

                nv->image.record = wanted;

                /* nothing is stored that the HSM did not sign */
                if (ShM_Tc3xx_SafeState_NvSign(&nv->image))
                {
                    requested = (NvM_WriteBlock(cfg->nvBlock, &nv->image) == E_OK);
                }

                if (requested)
                {
                    nv->cycles = 0U;
                    nv->state = SHM_SS_NV_WRITING;
                }
                else
                {
                    nv->attempts++;
                }
            }
        }
        else
        {
            /* up to date, or no history in RAM to follow */
        }
    }
}

/* What the previous run left behind.
 * @return true if it ended in the reaction. */
/* Fail closed, if configured: a start that had to rely on the copy in the
 * non-volatile memory and found no authentic one counts as one that reached
 * the limit. Whoever destroys or replaces the block then locks the ECU and
 * does not unlock it. Without a limit nothing changes. */
static void ShM_Tc3xx_SafeState_FailClosed(ShM_Tc3xx_SafeStateRecordType *last)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;

    if ((cfg->nvBlock != SHM_TC3XX_SAFESTATE_NO_NV) && cfg->nvFailClosed
     && (last->count < cfg->resetLimit))
    {
        last->count = cfg->resetLimit;
        last->cause = SHM_TC3XX_SAFESTATE_CAUSE_NV;
    }
}

static bool ShM_Tc3xx_SafeState_Recall(ShM_Tc3xx_SafeStateRecordType *last)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_Tc3xx_SafeStateRecordType copy;
    bool authentic;
    bool relied = false;
    bool ended = false;

    last->magic = SHM_SS_HISTORY_MAGIC;
    last->count = 0U;
    last->cause = SHM_TC3XX_SAFESTATE_CAUSE_NONE;
    last->status = 0U;
    last->crc = 0U;
    copy = *last;

    /* Read in every start: the monitor has to know what the memory holds.
     * Without an authentic record the copy stays as it is: nothing counted. */
    authentic = ShM_Tc3xx_SafeState_NvRead(&copy);

    if (!ShM_Tc3xx_Cbk_WarmStart())
    {
        /* The RAM lost its content with the supply: what the non-volatile
         * memory holds is used. */
        last->count = copy.count;
        last->cause = copy.cause;
        last->status = copy.status;
        ended = (copy.status != 0U);
        relied = true;
    }
    else
    {
        if (!ShM_Tc3xx_SafeState_HistoryRead(last))
        {
            /* The RAM kept its content and both copies are damaged: one
             * reaction is assumed, on top of what was stored before. */
            last->count = copy.count;

            if (last->count < SHM_SS_MAX)
            {
                last->count++;
            }

            last->cause = SHM_TC3XX_SAFESTATE_CAUSE_HISTORY;
            ended = true;
            relied = true;
        }
        else if (last->status != 0U)
        {
            ended = true;
        }
        else
        {
            /* The monitor did not react. A request that is still stored was
             * answered by the alive supervision alone. */
            uint32_t i;

            for (i = 0U; i < ShM_Config.numPartitions; i++)
            {
                const ShM_Tc3xx_SafeStatePartitionCfgType *pc = &cfg->partitions[i];

                if (pc->ecuReaction && (pc->request->state == SHM_SS_REQUESTED) && (!ended))
                {
                    if (last->count < SHM_SS_MAX)
                    {
                        last->count++;
                    }
                    last->cause = pc->request->cause;
                    ended = true;
                }
            }
        }
    }

    if (relied && (!authentic))
    {
        ShM_Tc3xx_SafeState_FailClosed(last);
    }
    return ended;
}

/* ------------------------------------------------------------------------- */
/* Services                                                                  */
/* ------------------------------------------------------------------------- */

ShM_ReturnType ShM_Tc3xx_SafeState_Init(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    ShM_ReturnType result = SHM_E_OK;

    if (!ShM_Port_IsTrustedContext())
    {
        result = SHM_E_ACCESS;
    }
    else if ((cfg->smuAlarm > SHM_TC3XX_SAFESTATE_MAX_ALARM)
          || (cfg->nvReadRetries > SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES)
          || (cfg->nvRetryWaitMs > SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT))
    {
        result = SHM_E_CONFIG;
    }
    else
    {
        ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;
        ShM_Tc3xx_SafeStateRecordType last;
        const bool ended = ShM_Tc3xx_SafeState_Recall(&last);
        const bool locked = (cfg->resetLimit != SHM_TC3XX_SAFESTATE_NO_LIMIT)
                         && (last.count >= cfg->resetLimit);
        uint32_t i;

        for (i = 0U; i < ShM_Config.numPartitions; i++)
        {
            ShM_Tc3xx_SafeStateRequestType *request = cfg->partitions[i].request;

            request->cause = 0U;
            request->state = locked ? SHM_SS_HELD : SHM_SS_IDLE;
        }
        ShM_Tc3xx_SafeState_Clear(&monitor->request);
        monitor->cycles = 0U;
        monitor->status = 0U;
        monitor->flags = 0U;
        if (ended)
        {
            monitor->flags = SHM_SS_FLAG_ENDED;
        }
        monitor->count = last.count;
        monitor->cause = last.cause;
        monitor->lastCount = last.count;
        monitor->lastCause = last.cause;
        monitor->lastStatus = last.status;

        /* status 0: this run has not reacted */
        ShM_Tc3xx_SafeState_HistoryWrite(last.count, last.cause, 0U);

        if (locked)
        {
            /* The limit is reached: no further attempt. The fault is
             * signalled again and stays signalled; the watchdog is served. */
            monitor->status = SHM_TC3XX_SAFESTATE_LOCKED;
            monitor->stateInv = ~SHM_SS_LOCKED;
            monitor->state = SHM_SS_LOCKED;
            (void)ShM_Tc3xx_SafeState_Alarm();
            result = SHM_E_FAULT;
        }
        else
        {
            monitor->stateInv = ~SHM_SS_ARMED;
            monitor->state = SHM_SS_ARMED;
        }
    }
    return result;
}

void ShM_Tc3xx_SafeState_Request(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                                 ShM_EventType event)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    const bool trusted = ShM_Port_IsTrustedContext();

    if ((uint32_t)partition < ShM_Config.numPartitions)
    {
        /* user mode: the private RAM of the caller */
        ShM_Tc3xx_SafeStateRequestType *request = cfg->partitions[partition].request;

        ShM_Tc3xx_SafeState_Store(request, partition, channel, event);

        if (trusted && cfg->partitions[partition].ecuReaction)
        {
            ShM_Tc3xx_SafeState_Count(request->cause);
            /* the result is evaluated by the monitor, which repeats the
             * command and requests the reset */
            (void)ShM_Tc3xx_SafeState_Alarm();
        }
    }
    else if (trusted)
    {
        ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;

        ShM_Tc3xx_SafeState_Store(&monitor->request, partition, channel, event);
        ShM_Tc3xx_SafeState_Count(monitor->request.cause);
        (void)ShM_Tc3xx_SafeState_Alarm();
    }
    else
    {
        /* user mode without a partition: nothing this caller may write */
    }
}

void ShM_Tc3xx_SafeState_Alive(void)
{
    const ShM_PartitionIdType partition = ShM_Port_GetCallerPartition();

    if ((uint32_t)partition < ShM_Config.numPartitions)
    {
        const ShM_Tc3xx_SafeStatePartitionCfgType *pc =
            &ShM_Tc3xx_SafeStateConfig.partitions[partition];

        /* In a locked start the watchdog is served: a reset would only
         * repeat what the limit has ended. */
        if (pc->supervised && ((!pc->ecuReaction) || (pc->request->state == SHM_SS_IDLE)
                            || (pc->request->state == SHM_SS_HELD)))
        {
            (void)WdgM_CheckpointReached(pc->entity, pc->checkpoint);
        }
    }
}

void ShM_Tc3xx_SafeState_MainFunction(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    const ShM_Tc3xx_SafeStateMonitorType *monitor = cfg->monitor;

    if (ShM_Port_IsTrustedContext())
    {
        const bool intact = ShM_Tc3xx_SafeState_Intact(monitor);
        uint32_t cause = SHM_TC3XX_SAFESTATE_CAUSE_NONE;

        if (intact && (monitor->state == SHM_SS_LOCKED))
        {
            /* keeps the fault signalled, requests no reset */
            (void)ShM_Tc3xx_SafeState_Alarm();
            (void)WdgM_CheckpointReached(cfg->monitorEntity, cfg->monitorCheckpoint);
        }
        else if (intact && (monitor->state == SHM_SS_ARMED)
              && (!ShM_Tc3xx_SafeState_Requests(&cause)))
        {
            ShM_Tc3xx_SafeState_Heal();
            (void)WdgM_CheckpointReached(cfg->monitorEntity, cfg->monitorCheckpoint);
        }
        else
        {
            ShM_Tc3xx_SafeState_React(intact);
        }

        /* last: the reaction does not wait for the non-volatile memory */
        ShM_Tc3xx_SafeState_NvSync();
    }
}

bool ShM_Tc3xx_SafeState_IsRequested(ShM_PartitionIdType partition)
{
    return (((uint32_t)partition >= ShM_Config.numPartitions)
         || (ShM_Tc3xx_SafeStateConfig.partitions[partition].request->state != SHM_SS_IDLE));
}

bool ShM_Tc3xx_SafeState_IsPending(void)
{
    const ShM_Tc3xx_SafeStateMonitorType *monitor = ShM_Tc3xx_SafeStateConfig.monitor;

    uint32_t cause = SHM_TC3XX_SAFESTATE_CAUSE_NONE;

    return ((monitor->state != SHM_SS_ARMED) || (monitor->stateInv != ~SHM_SS_ARMED)
         || ShM_Tc3xx_SafeState_Requests(&cause));
}

uint32_t ShM_Tc3xx_SafeState_GetStatus(void)
{
    return ShM_Tc3xx_SafeStateConfig.monitor->status;
}

ShM_ReturnType ShM_Tc3xx_SafeState_TakeHistory(ShM_Tc3xx_SafeStateHistoryInfoType *info)
{
    ShM_Tc3xx_SafeStateMonitorType *monitor = ShM_Tc3xx_SafeStateConfig.monitor;
    ShM_ReturnType result = SHM_E_NO_NEW_DATA;

    if (!ShM_Port_IsTrustedContext())
    {
        result = SHM_E_ACCESS;
    }
    else if (info == NULL)
    {
        result = SHM_E_PARAM;
    }
    else if (ShM_Tc3xx_SafeState_Intact(monitor)
          && ((monitor->flags & SHM_SS_FLAG_TAKEN) == 0U))
    {
        const bool locked = (monitor->state == SHM_SS_LOCKED);

        if (locked || ((monitor->flags & SHM_SS_FLAG_ENDED) != 0U))
        {
            info->count = monitor->lastCount;
            info->cause = monitor->lastCause;
            info->status = monitor->lastStatus;
            info->locked = locked;
            monitor->flags |= SHM_SS_FLAG_TAKEN;
            result = SHM_E_OK;
        }
    }
    else
    {
        /* handed out already, or the monitor was never armed */
    }
    return result;
}

ShM_ReturnType ShM_Tc3xx_SafeState_ClearHistory(void)
{
    ShM_Tc3xx_SafeStateMonitorType *monitor = ShM_Tc3xx_SafeStateConfig.monitor;
    ShM_ReturnType result = SHM_E_ACCESS;

    if (ShM_Port_IsTrustedContext())
    {
        monitor->count = 0U;
        monitor->cause = SHM_TC3XX_SAFESTATE_CAUSE_NONE;
        /* a reaction that is running is counted again, as the first */
        monitor->flags &= ~SHM_SS_FLAG_COUNTED;
        ShM_Tc3xx_SafeState_HistoryWrite(0U, SHM_TC3XX_SAFESTATE_CAUSE_NONE, 0U);
        result = SHM_E_OK;
    }
    return result;
}

uint32_t ShM_Tc3xx_SafeState_GetNvStatus(void)
{
    const ShM_Tc3xx_SafeStateConfigType *cfg = &ShM_Tc3xx_SafeStateConfig;
    uint32_t status = 0U;

    if ((cfg->nvBlock != SHM_TC3XX_SAFESTATE_NO_NV) && ShM_Port_IsTrustedContext())
    {
        const ShM_Tc3xx_SafeStateNvType *nv = cfg->nv;
        ShM_Tc3xx_SafeStateRecordType wanted;

        if (nv->noData == (SHM_TC3XX_SAFESTATE_NV_NO_DATA | SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC))
        {
            status = nv->noData;
        }
        else if (nv->noData != 0U)
        {
            status = SHM_TC3XX_SAFESTATE_NV_NO_DATA;
        }
        else
        {
            /* this start read an authentic record */
        }

        if (nv->retried != 0U)
        {
            status |= SHM_TC3XX_SAFESTATE_NV_RETRIED;
        }

        if (!ShM_Tc3xx_SafeState_HistoryRead(&wanted))
        {
            /* no history in RAM that could be stored */
            status |= SHM_TC3XX_SAFESTATE_NV_PENDING | SHM_TC3XX_SAFESTATE_NV_FAILED;
        }
        else if (ShM_Tc3xx_SafeState_NvDiffers(&nv->stored, &wanted))
        {
            status |= SHM_TC3XX_SAFESTATE_NV_PENDING;

            if (nv->state != SHM_SS_NV_IDLE)
            {
                if (nv->cycles >= cfg->nvWriteCycles)
                {
                    status |= SHM_TC3XX_SAFESTATE_NV_FAILED;
                }
            }
            else if ((nv->attempts >= SHM_SS_NV_ATTEMPTS)
                  && (!ShM_Tc3xx_SafeState_NvDiffers(&nv->image.record, &wanted)))
            {
                status |= SHM_TC3XX_SAFESTATE_NV_FAILED;
            }
            else
            {
                /* the monitor will store it */
            }
        }
        else
        {
            /* the non-volatile memory holds the present history */
        }
    }

    return status;
}
