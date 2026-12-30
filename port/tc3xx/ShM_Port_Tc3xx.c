/**
 * @file    ShM_Port_Tc3xx.c
 * @brief   Implementation of ShM_Port.h for AURIX TC3xx, AUTOSAR Classic OS
 *          and the HSM behind the AUTOSAR crypto stack.
 *
 * The file has no data of its own. Everything it writes is either a shared
 * area (through the atomic store), a private event latch or a local variable.
 */
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_Port.h"
#include "ShM.h"
#include "ShM_CfgTypes.h"
#include "ShM_FvM.h"
#include "Csm.h"

/** MAC length in bits as expected by Csm_MacVerify. */
#define SHM_TC3XX_MAC_BITS      (SHM_MAC_LEN * 8U)
/** Bytes per word of a shared area. */
#define SHM_TC3XX_WORD_BYTES    (4U)

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */

static bool ShM_Tc3xx_IsSupervisor(void)
{
    return ((SHM_TC3XX_READ_PSW() & SHM_TC3XX_PSW_IO_MASK) == SHM_TC3XX_PSW_IO_SUPERVISOR);
}

/* Partition of the OS-Application the running task / ISR is configured for.
 * GetApplicationID() does not change inside a trusted function, so a
 * partition cannot borrow the identity of another one [SWS_Os_00261]. */
static ShM_PartitionIdType ShM_Tc3xx_CallerPartition(void)
{
    const ShM_Tc3xx_ConfigType *cfg = &ShM_Tc3xx_Config;
    const ApplicationType application = GetApplicationID();
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;

    if (application != INVALID_OSAPPLICATION)
    {
        uint32_t i;

        for (i = 0U; i < cfg->numPartitions; i++)
        {
            if (cfg->partitions[i].application == application)
            {
                partition = (ShM_PartitionIdType)i;
            }
        }
    }

    return partition;
}

/* Stores an event in @p latch (if there is one) and asks the integrator for
 * the safe state if the event is configured for that. */
static void ShM_Tc3xx_Raise(ShM_Tc3xx_EventLatchType *latch, ShM_PartitionIdType partition,
                            ShM_ChannelIdType channel, ShM_EventType event)
{
    if ((uint32_t)event < SHM_EVT_COUNT)
    {
        if (latch != NULL)
        {
            /* single word stores: an interruption between them cannot produce
             * an inconsistent latch, at worst a statistics count is lost */
            if (latch->count[event] < 0xFFFFFFFFU)
            {
                latch->count[event]++;
            }

            latch->pending[event] = SHM_TC3XX_EVT_PENDING | (uint32_t)channel;
        }

        if ((ShM_Tc3xx_Config.safeStateEvents & SHM_TC3XX_EVENT_BIT(event)) != 0U)
        {
            ShM_Tc3xx_Cbk_SafeState(partition, channel, event);
        }
    }
}

/* Trap test state: a value and its complement. Anything else reads as 0,
 * which is none of the states. */
static void ShM_Tc3xx_TrapSet(ShM_Tc3xx_TrapTestType *test, uint32_t state)
{
    test->state = state;
    test->stateInv = ~state;
}

static uint32_t ShM_Tc3xx_TrapGet(const ShM_Tc3xx_TrapTestType *test)
{
    return (test->state == ~test->stateInv) ? test->state : 0U;
}

static void ShM_Tc3xx_Dispatch(ShM_Tc3xx_EventLatchType *latch, ShM_PartitionIdType partition)
{
    uint32_t event;

    for (event = 1U; event < SHM_EVT_COUNT; event++)
    {
        ShM_ChannelIdType channel = SHM_CHANNEL_NONE;

        if (ShM_Tc3xx_TakeEvent(latch, (ShM_EventType)event, &channel))
        {
            ShM_Tc3xx_Cbk_Event(partition, channel, (ShM_EventType)event);
        }
    }
}

/* Csm job of the calling partition for the given key and usage. */
static bool ShM_Tc3xx_FindJob(uint32_t keyId, uint8_t usage, uint32 *jobId)
{
    const ShM_Tc3xx_ConfigType *cfg = &ShM_Tc3xx_Config;
    const ShM_PartitionIdType caller = ShM_Tc3xx_CallerPartition();
    bool found = false;
    uint32_t i;

    for (i = 0U; i < cfg->numJobs; i++)
    {
        const ShM_Tc3xx_JobCfgType *job = &cfg->jobs[i];

        if ((caller != SHM_PARTITION_INVALID) && (job->keyId == keyId) &&
            (job->partition == caller) && (job->usage == usage))
        {
            *jobId = job->csmJobId;
            found = true;
        }
    }

    return found;
}

/* Starts a streaming MAC job and feeds header and data into it. All pointer
 * arguments are valid in every call, although the service uses @p mac only
 * when the stream is finished. */
static bool ShM_Tc3xx_MacGenerateUpdate(uint32 jobId,
                                        const uint8_t *header, uint32_t headerLen,
                                        const uint8_t *data, uint32_t dataLen, uint8_t *mac)
{
    uint32 macLength = SHM_MAC_LEN;
    Std_ReturnType result = Csm_MacGenerate(jobId, CRYPTO_OPERATIONMODE_STREAMSTART, header,
                                            (uint32)headerLen, mac, &macLength);

    if (result == E_OK)
    {
        result = Csm_MacGenerate(jobId, CRYPTO_OPERATIONMODE_UPDATE, data, (uint32)dataLen,
                                 mac, &macLength);
    }

    return (result == E_OK);
}

static bool ShM_Tc3xx_MacVerifyUpdate(uint32 jobId,
                                      const uint8_t *header, uint32_t headerLen,
                                      const uint8_t *data, uint32_t dataLen, const uint8_t *mac)
{
    Crypto_VerifyResultType unused = CRYPTO_E_VER_NOT_OK;
    Std_ReturnType result = Csm_MacVerify(jobId, CRYPTO_OPERATIONMODE_STREAMSTART, header,
                                          (uint32)headerLen, mac, SHM_TC3XX_MAC_BITS, &unused);

    if (result == E_OK)
    {
        result = Csm_MacVerify(jobId, CRYPTO_OPERATIONMODE_UPDATE, data, (uint32)dataLen, mac,
                               SHM_TC3XX_MAC_BITS, &unused);
    }

    return (result == E_OK);
}

/* true if @p ptr may hold a shared area: word aligned and located in a
 * segment every core sees at the same address without a data cache. */
static bool ShM_Tc3xx_AddressOk(const volatile uint32_t *base)
{
    const uint32_t segment = SHM_TC3XX_SEGMENT(base);

    return ((base != NULL) && (((uintptr_t)base % SHM_TC3XX_WORD_BYTES) == 0U) &&
            (segment < 16U) && (((ShM_Tc3xx_Config.segmentMask >> segment) & 1U) == 1U));
}

static bool ShM_Tc3xx_RegistersOk(void)
{
    const ShM_Tc3xx_ConfigType *cfg = &ShM_Tc3xx_Config;
    bool ok = true;
    uint32_t i;

    for (i = 0U; i < cfg->numRegChecks; i++)
    {
        const ShM_Tc3xx_RegCheckType *check = &cfg->regChecks[i];

        if ((*check->reg & check->mask) != (check->expected & check->mask))
        {
            ok = false;
        }
    }

    return ok;
}

/* Expectations in addition to SHM_ACCESS_RO / SHM_ACCESS_RW. */
#define SHM_TC3XX_ACCESS_NONE       ((ShM_AccessType)0x00U) /**< no relation to the area  */
#define SHM_TC3XX_ACCESS_NO_WRITE   ((ShM_AccessType)0x3CU) /**< foreign private object   */

/* Compares the rights the OS grants to one task / ISR with the expectation. */
static bool ShM_Tc3xx_RightsOk(AccessType rights, ShM_AccessType expected)
{
    const bool readable = (OSMEMORY_IS_READABLE(rights) != 0U);
    const bool writeable = (OSMEMORY_IS_WRITEABLE(rights) != 0U);
    bool ok;

    if (expected == SHM_ACCESS_RW)
    {
        ok = readable && writeable;
    }
    else if (expected == SHM_ACCESS_RO)
    {
        ok = readable && (!writeable);
    }
    else if (expected == SHM_TC3XX_ACCESS_NO_WRITE)
    {
        ok = !writeable;
    }
    else
    {
        ok = (!writeable) && ((!readable) || (!ShM_Tc3xx_Config.readIsolation));
    }

    return ok;
}

/* All tasks and ISRs of @p partition must have exactly @p expected access to
 * the @p size bytes at @p address. */
static bool ShM_Tc3xx_RangeAccessOk(ShM_PartitionIdType partition,
                                    MemoryStartAddressType address, MemorySizeType size,
                                    ShM_AccessType expected)
{
    const ShM_Tc3xx_PartitionCfgType *pc = &ShM_Tc3xx_Config.partitions[partition];
    bool ok = ((pc->numTasks + pc->numIsrs) > 0U);
    uint32_t i;

    for (i = 0U; i < pc->numTasks; i++)
    {
        if (!ShM_Tc3xx_RightsOk(CheckTaskMemoryAccess(pc->tasks[i], address, size), expected))
        {
            ok = false;
        }
    }

    for (i = 0U; i < pc->numIsrs; i++)
    {
        if (!ShM_Tc3xx_RightsOk(CheckISRMemoryAccess(pc->isrs[i], address, size), expected))
        {
            ok = false;
        }
    }

    return ok;
}

/* All tasks and ISRs of @p partition must have exactly @p expected access to
 * a shared area. */
static bool ShM_Tc3xx_PartitionAccessOk(ShM_PartitionIdType partition,
                                        const volatile uint32_t *base, uint32_t words,
                                        ShM_AccessType expected)
{
    /* cast: the OS interface takes an unqualified address, nothing is accessed */
    return ShM_Tc3xx_RangeAccessOk(partition, (MemoryStartAddressType)(uintptr_t)base,
                                   (MemorySizeType)(words * SHM_TC3XX_WORD_BYTES), expected);
}

/* A private object (partition state, endpoint context) holds the redundant
 * variables, the counters of the replay protection and the ring positions:
 * its owner must be able to write it and no other partition may. */
static bool ShM_Tc3xx_PrivateIsolated(ShM_PartitionIdType owner, MemoryStartAddressType address,
                                      MemorySizeType size)
{
    bool ok = true;
    uint32_t p;

    for (p = 0U; p < ShM_Tc3xx_Config.numPartitions; p++)
    {
        const ShM_PartitionIdType partition = (ShM_PartitionIdType)p;

        if (!ShM_Tc3xx_RangeAccessOk(partition, address, size,
                                     (partition == owner) ? SHM_ACCESS_RW
                                                          : SHM_TC3XX_ACCESS_NO_WRITE))
        {
            ok = false;
        }
    }

    return ok;
}

/* Private objects of the endpoints of one channel. */
static bool ShM_Tc3xx_ContextsIsolated(const ShM_ChannelCfgType *ch)
{
    bool ok = ShM_Tc3xx_PrivateIsolated(ch->writer, ch->writerCtx,
                                        (MemorySizeType)sizeof(*ch->writerCtx));
    uint32_t i;

    for (i = 0U; i < ch->numReaders; i++)
    {
        if (!ShM_Tc3xx_PrivateIsolated(ch->readers[i].partition, ch->readers[i].ctx,
                                       (MemorySizeType)sizeof(*ch->readers[i].ctx)))
        {
            ok = false;
        }
    }

    return ok;
}

/* Access to @p area the configuration foresees for @p partition. */
static ShM_AccessType ShM_Tc3xx_ExpectedAccess(const ShM_ChannelCfgType *ch, bool writerArea,
                                               ShM_PartitionIdType partition)
{
    ShM_AccessType access = SHM_TC3XX_ACCESS_NONE;
    bool isReader = false;
    uint32_t i;

    for (i = 0U; i < ch->numReaders; i++)
    {
        if (ch->readers[i].partition == partition)
        {
            isReader = true;
        }
    }

    if (ch->writer == partition)
    {
        access = writerArea ? SHM_ACCESS_RW : SHM_ACCESS_RO;
    }
    else if (isReader)
    {
        access = writerArea ? SHM_ACCESS_RO : SHM_ACCESS_RW;
    }
    else
    {
        /* no relation to the channel: no access */
    }

    return access;
}

static bool ShM_Tc3xx_AreaIsolated(const ShM_ChannelCfgType *ch, bool writerArea)
{
    const ShM_AreaType *area = writerArea ? &ch->writerArea : &ch->readerArea;
    bool ok = ShM_Tc3xx_AddressOk(area->base);
    uint32_t p;

    for (p = 0U; p < ShM_Tc3xx_Config.numPartitions; p++)
    {
        const ShM_PartitionIdType partition = (ShM_PartitionIdType)p;

        if (!ShM_Tc3xx_PartitionAccessOk(partition, area->base, area->words,
                                         ShM_Tc3xx_ExpectedAccess(ch, writerArea, partition)))
        {
            ok = false;
        }
    }

    return ok;
}

/* ------------------------------------------------------------------------- */
/* Memory protection registers of the calling context                        */
/* ------------------------------------------------------------------------- */

/* What the MPU of the core allows the running task / ISR: the data
 * protection ranges that the active protection set enables. Read from the
 * core registers, not from a table of the OS. */
typedef struct
{
    uint32_t lower[SHM_TC3XX_DPR_COUNT];    /**< first address of the range        */
    uint32_t upper[SHM_TC3XX_DPR_COUNT];    /**< first address behind the range    */
    uint32_t readEnable;                    /**< bit n: range n may be read        */
    uint32_t writeEnable;                   /**< bit n: range n may be written     */
} ShM_Tc3xx_MpuViewType;

#define SHM_TC3XX_MPU_READ_ALL      (0x1U)  /**< every byte readable               */
#define SHM_TC3XX_MPU_WRITE_ALL     (0x2U)  /**< every byte writable               */
#define SHM_TC3XX_MPU_READ_ANY      (0x4U)  /**< at least one byte readable        */
#define SHM_TC3XX_MPU_WRITE_ANY     (0x8U)  /**< at least one byte writable        */

/* Reads the protection registers of the running context. False if the memory
 * protection is switched off or the protection set does not exist. */
static bool ShM_Tc3xx_MpuCapture(ShM_Tc3xx_MpuViewType *view)
{
    const uint32_t psw = SHM_TC3XX_READ_PSW();
    const uint32_t set = ((psw >> SHM_TC3XX_PSW_PRS_SHIFT) & SHM_TC3XX_PSW_PRS_MASK) |
                         ((psw >> SHM_TC3XX_PSW_PRS2_SHIFT) & SHM_TC3XX_PSW_PRS2_MASK);
    const bool ok = (((SHM_TC3XX_READ_CSFR(SHM_TC3XX_CSFR_SYSCON) & SHM_TC3XX_SYSCON_PROTEN) != 0U) &&
                     (set < SHM_TC3XX_PRS_COUNT));
    uint32_t i;

    view->readEnable = 0U;
    view->writeEnable = 0U;

    if (ok)
    {
        view->readEnable = SHM_TC3XX_READ_CSFR(SHM_TC3XX_CSFR_DPRE(set)) & SHM_TC3XX_DPR_ENABLE_MASK;
        view->writeEnable = SHM_TC3XX_READ_CSFR(SHM_TC3XX_CSFR_DPWE(set)) & SHM_TC3XX_DPR_ENABLE_MASK;
    }

    for (i = 0U; i < SHM_TC3XX_DPR_COUNT; i++)
    {
        view->lower[i] = 0U;
        view->upper[i] = 0U;

        if ((((view->readEnable | view->writeEnable) >> i) & 1U) != 0U)
        {
            view->lower[i] = SHM_TC3XX_READ_CSFR(SHM_TC3XX_CSFR_DPR_L(i)) & SHM_TC3XX_DPR_BOUND_MASK;
            view->upper[i] = SHM_TC3XX_READ_CSFR(SHM_TC3XX_CSFR_DPR_U(i)) & SHM_TC3XX_DPR_BOUND_MASK;
        }
    }

    return ok;
}

/* True if every address of start .. end - 1 lies in a range of @p enable.
 * Each pass moves the position behind one range, so 18 passes are enough. */
static bool ShM_Tc3xx_MpuCovers(const ShM_Tc3xx_MpuViewType *view, uint32_t enable,
                                uint32_t start, uint32_t end)
{
    uint32_t position = start;
    uint32_t pass;
    uint32_t i;

    for (pass = 0U; pass < SHM_TC3XX_DPR_COUNT; pass++)
    {
        for (i = 0U; i < SHM_TC3XX_DPR_COUNT; i++)
        {
            if ((((enable >> i) & 1U) != 0U) && (view->lower[i] <= position) &&
                (position < view->upper[i]))
            {
                position = view->upper[i];
            }
        }
    }

    return (position >= end);
}

/* True if at least one address of start .. end - 1 lies in a range of
 * @p enable. */
static bool ShM_Tc3xx_MpuTouches(const ShM_Tc3xx_MpuViewType *view, uint32_t enable,
                                 uint32_t start, uint32_t end)
{
    bool touches = false;
    uint32_t i;

    for (i = 0U; i < SHM_TC3XX_DPR_COUNT; i++)
    {
        if ((((enable >> i) & 1U) != 0U) && (view->lower[i] < view->upper[i]) &&
            (view->lower[i] < end) && (start < view->upper[i]))
        {
            touches = true;
        }
    }

    return touches;
}

/* Compares what the MPU allows on @p size bytes at @p start with the
 * expectation. An object the MPU allows more than expected fails just like
 * one it allows less. */
static bool ShM_Tc3xx_MpuAccessOk(const ShM_Tc3xx_MpuViewType *view, uint32_t start,
                                  uint32_t size, ShM_AccessType expected)
{
    bool ok = false;

    if ((start != 0U) && (size > 0U) && (size <= (UINT32_MAX - start)))
    {
        const uint32_t end = start + size;
        uint32_t required = 0U;
        uint32_t forbidden = SHM_TC3XX_MPU_WRITE_ANY;
        uint32_t actual = 0U;

        if (ShM_Tc3xx_MpuCovers(view, view->readEnable, start, end))
        {
            actual |= SHM_TC3XX_MPU_READ_ALL;
        }

        if (ShM_Tc3xx_MpuCovers(view, view->writeEnable, start, end))
        {
            actual |= SHM_TC3XX_MPU_WRITE_ALL;
        }

        if (ShM_Tc3xx_MpuTouches(view, view->readEnable, start, end))
        {
            actual |= SHM_TC3XX_MPU_READ_ANY;
        }

        if (ShM_Tc3xx_MpuTouches(view, view->writeEnable, start, end))
        {
            actual |= SHM_TC3XX_MPU_WRITE_ANY;
        }

        if (expected == SHM_ACCESS_RW)
        {
            required = SHM_TC3XX_MPU_READ_ALL | SHM_TC3XX_MPU_WRITE_ALL;
            forbidden = 0U;
        }
        else if (expected == SHM_ACCESS_RO)
        {
            required = SHM_TC3XX_MPU_READ_ALL;
        }
        else if ((expected != SHM_TC3XX_ACCESS_NO_WRITE) && ShM_Tc3xx_Config.readIsolation)
        {
            /* an area the caller has no relation to */
            forbidden |= SHM_TC3XX_MPU_READ_ANY;
        }
        else
        {
            /* a foreign private object, or an unrelated area without read
             * isolation: must not be written, reading it is tolerated */
        }

        ok = (((actual & required) == required) && ((actual & forbidden) == 0U));
    }

    return ok;
}

/* The MPU registers show the setting of the running context only. They are
 * compared when a partition that is confined by the MPU checks its own
 * grants from user mode; every other case relies on the tables of the OS. */
static bool ShM_Tc3xx_OwnMpuAccessOk(ShM_PartitionIdType partition,
                                     const volatile uint32_t *base, uint32_t words,
                                     ShM_AccessType access)
{
    bool ok = true;

    if (ShM_Tc3xx_Config.partitions[partition].userMode && (!ShM_Tc3xx_IsSupervisor()) &&
        (ShM_Tc3xx_CallerPartition() == partition))
    {
        ShM_Tc3xx_MpuViewType view;

        ok = ShM_Tc3xx_MpuCapture(&view);

        if (!ShM_Tc3xx_MpuAccessOk(&view, SHM_TC3XX_ADDRESS(base), words * SHM_TC3XX_WORD_BYTES,
                                   access))
        {
            ok = false;
        }
    }

    return ok;
}

/* The private objects of one channel as the MPU shows them to @p partition. */
static bool ShM_Tc3xx_MpuContextsOk(const ShM_Tc3xx_MpuViewType *view,
                                    const ShM_ChannelCfgType *ch, ShM_PartitionIdType partition)
{
    bool ok = ShM_Tc3xx_MpuAccessOk(view, SHM_TC3XX_ADDRESS(ch->writerCtx),
                                    (uint32_t)sizeof(*ch->writerCtx),
                                    (ch->writer == partition) ? SHM_ACCESS_RW
                                                              : SHM_TC3XX_ACCESS_NO_WRITE);
    uint32_t i;

    for (i = 0U; i < ch->numReaders; i++)
    {
        if (!ShM_Tc3xx_MpuAccessOk(view, SHM_TC3XX_ADDRESS(ch->readers[i].ctx),
                                   (uint32_t)sizeof(*ch->readers[i].ctx),
                                   (ch->readers[i].partition == partition)
                                       ? SHM_ACCESS_RW : SHM_TC3XX_ACCESS_NO_WRITE))
        {
            ok = false;
        }
    }

    return ok;
}

/* The areas and private objects of one channel as the MPU shows them to
 * @p partition. */
static bool ShM_Tc3xx_MpuChannelOk(const ShM_Tc3xx_MpuViewType *view,
                                   const ShM_ChannelCfgType *ch, ShM_PartitionIdType partition)
{
    bool ok = ShM_Tc3xx_MpuAccessOk(view, SHM_TC3XX_ADDRESS(ch->writerArea.base),
                                    ch->writerArea.words * SHM_TC3XX_WORD_BYTES,
                                    ShM_Tc3xx_ExpectedAccess(ch, true, partition));

    if ((ch->kind == SHM_KIND_QUEUE) &&
        (!ShM_Tc3xx_MpuAccessOk(view, SHM_TC3XX_ADDRESS(ch->readerArea.base),
                                ch->readerArea.words * SHM_TC3XX_WORD_BYTES,
                                ShM_Tc3xx_ExpectedAccess(ch, false, partition))))
    {
        ok = false;
    }

    if (!ShM_Tc3xx_MpuContextsOk(view, ch, partition))
    {
        ok = false;
    }

    return ok;
}

/* ------------------------------------------------------------------------- */
/* ShM_Port.h                                                                */
/* ------------------------------------------------------------------------- */

ShM_PartitionIdType ShM_Port_GetCallerPartition(void)
{
    return ShM_Tc3xx_CallerPartition();
}

bool ShM_Port_IsTrustedContext(void)
{
    return ShM_Tc3xx_IsSupervisor();
}

uint32_t ShM_Port_GetTick(void)
{
    /* one register read: coherent without the capture mechanism of the STM */
    return *ShM_Tc3xx_Config.tickRegister;
}

uint32_t ShM_Port_GetEpoch(void)
{
    uint32 trip = 0U;
    uint32_t epoch = 0U;

    /* handed out once per ShM_FvM_Init(): every initialisation of ShM gets a
     * value that is strictly greater than all earlier ones (AoU-17) */
    if (ShM_FvM_TakeTripCounter(&trip) == E_OK)
    {
        epoch = (uint32_t)trip;
    }

    return epoch;
}

uint32_t ShM_Port_AtomicLoad32(const volatile uint32_t *address)
{
    /* stores of this core issued before the load have left the store buffer */
    SHM_TC3XX_DSYNC();

    return *address;
}

void ShM_Port_AtomicStore32(volatile uint32_t *address, uint32_t value)
{
    *address = value;
    /* the value and all earlier stores are in memory before the next access */
    SHM_TC3XX_DSYNC();
}

ShM_ReturnType ShM_Port_MacGenerate(uint32_t keyId,
                                    const uint8_t *header, uint32_t headerLen,
                                    const uint8_t *data, uint32_t dataLen,
                                    uint8_t *mac)
{
    ShM_ReturnType ret = SHM_E_CRYPTO;
    uint32 jobId = 0U;

    /* The job must be processed synchronously. With an asynchronous job the
     * tag would not be valid on return; the receiver then rejects the message. */
    if (ShM_Tc3xx_FindJob(keyId, SHM_TC3XX_JOB_GENERATE, &jobId) &&
        ShM_Tc3xx_MacGenerateUpdate(jobId, header, headerLen, data, dataLen, mac))
    {
        uint32 macLength = SHM_MAC_LEN;

        if ((Csm_MacGenerate(jobId, CRYPTO_OPERATIONMODE_FINISH, data, 0U, mac,
                             &macLength) == E_OK) &&
            (macLength == SHM_MAC_LEN))
        {
            ret = SHM_E_OK;
        }
    }

    return ret;
}

ShM_ReturnType ShM_Port_MacVerify(uint32_t keyId,
                                  const uint8_t *header, uint32_t headerLen,
                                  const uint8_t *data, uint32_t dataLen,
                                  const uint8_t *mac)
{
    ShM_ReturnType ret = SHM_E_CRYPTO;
    uint32 jobId = 0U;

    if (ShM_Tc3xx_FindJob(keyId, SHM_TC3XX_JOB_VERIFY, &jobId) &&
        ShM_Tc3xx_MacVerifyUpdate(jobId, header, headerLen, data, dataLen, mac))
    {
        /* stays "not ok" unless the service positively confirms the tag */
        Crypto_VerifyResultType verify = CRYPTO_E_VER_NOT_OK;

        /* the comparison runs inside the HSM, in constant time (AoU-T06) */
        if (Csm_MacVerify(jobId, CRYPTO_OPERATIONMODE_FINISH, data, 0U, mac,
                          SHM_TC3XX_MAC_BITS, &verify) == E_OK)
        {
            ret = (verify == CRYPTO_E_VER_OK) ? SHM_E_OK : SHM_E_AUTH;
        }
    }

    return ret;
}

/* The MPU belongs to the OS and is configured statically, so there is nothing
 * to program. At initialisation the OS may not run yet: only what can be
 * checked without OS services is checked here, the access rights themselves
 * by ShM_Port_MemProtVerify() and ShM_Tc3xx_CheckIsolation(). */
ShM_ReturnType ShM_Port_MemProtApply(ShM_PartitionIdType partition,
                                     const volatile uint32_t *base, uint32_t words,
                                     ShM_AccessType access)
{
    const bool ok = (((uint32_t)partition < ShM_Tc3xx_Config.numPartitions) &&
                     ((access == SHM_ACCESS_RO) || (access == SHM_ACCESS_RW)) &&
                     (words > 0U) && ShM_Tc3xx_AddressOk(base) && ShM_Tc3xx_RegistersOk());

    return ok ? SHM_E_OK : SHM_E_FAULT;
}

ShM_ReturnType ShM_Port_MemProtVerify(ShM_PartitionIdType partition,
                                      const volatile uint32_t *base, uint32_t words,
                                      ShM_AccessType access)
{
    const bool ok = (((uint32_t)partition < ShM_Tc3xx_Config.numPartitions) &&
                     ((access == SHM_ACCESS_RO) || (access == SHM_ACCESS_RW)) &&
                     ShM_Tc3xx_AddressOk(base) && ShM_Tc3xx_RegistersOk() &&
                     ShM_Tc3xx_PartitionAccessOk(partition, base, words, access) &&
                     ShM_Tc3xx_OwnMpuAccessOk(partition, base, words, access));

    return ok ? SHM_E_OK : SHM_E_FAULT;
}

void ShM_Port_ReportEvent(ShM_ChannelIdType channel, ShM_EventType event)
{
    /* Latched only: no call into Dem / IdsM from a safety function. In
     * supervisor mode no OS service is used, because ShM_Init may run before
     * StartOS. */
    if (ShM_Tc3xx_IsSupervisor())
    {
        ShM_Tc3xx_Raise(ShM_Tc3xx_Config.privilegedLatch, SHM_PARTITION_INVALID, channel, event);
    }
    else
    {
        const ShM_PartitionIdType partition = ShM_Tc3xx_CallerPartition();

        /* A caller that is neither trusted nor a partition has no latch,
         * and it shall not be able to ask for the safe state of the ECU. */
        if (partition != SHM_PARTITION_INVALID)
        {
            ShM_Tc3xx_Raise(ShM_Tc3xx_Config.partitions[partition].latch, partition, channel,
                            event);
        }
    }
}

/* The calling partition found that its own memory protection is not what
 * the configuration requires: it reacts as the main function of ShM does. */
static void ShM_Tc3xx_OwnProtectionLost(ShM_PartitionIdType partition)
{
    if (ShM_Config.partitions[partition].memProtReaction == SHM_REACTION_FAIL_SILENT)
    {
        (void)ShM_EnterSafeState();
    }
}

/* One illegal access of the trap test: asks the probe task for it and looks
 * at what became of it. The probe task has the higher priority, so it has
 * run when ActivateTask returns. */
static bool ShM_Tc3xx_TrapRun(const ShM_Tc3xx_PartitionCfgType *pc, uint32_t request)
{
    bool trapped = false;

    ShM_Tc3xx_TrapSet(pc->trapTest, request);

    if (ActivateTask(pc->probeTask) == E_OK)
    {
        trapped = (ShM_Tc3xx_TrapGet(pc->trapTest) == SHM_TC3XX_TRAP_TRAPPED);
    }

    return trapped;
}

/* ------------------------------------------------------------------------- */
/* ShM_Tc3xx.h                                                               */
/* ------------------------------------------------------------------------- */

ShM_ReturnType ShM_Tc3xx_CheckIsolation(void)
{
    bool ok = true;
    uint32_t i;

    if (!ShM_Tc3xx_RegistersOk())
    {
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
        ok = false;
    }

    /* module state of every partition */
    for (i = 0U; i < ShM_Config.numPartitions; i++)
    {
        if (!ShM_Tc3xx_PrivateIsolated((ShM_PartitionIdType)i, ShM_Config.partitions[i].state,
                                       (MemorySizeType)sizeof(*ShM_Config.partitions[i].state)))
        {
            ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
            ok = false;
        }
    }

    for (i = 0U; i < ShM_Config.numChannels; i++)
    {
        const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];
        bool channelOk = ShM_Tc3xx_AreaIsolated(ch, true);

        if ((ch->kind == SHM_KIND_QUEUE) && (!ShM_Tc3xx_AreaIsolated(ch, false)))
        {
            channelOk = false;
        }

        if (!ShM_Tc3xx_ContextsIsolated(ch))
        {
            channelOk = false;
        }

        if (!channelOk)
        {
            ShM_Port_ReportEvent((ShM_ChannelIdType)i, SHM_EVT_MEMPROT);
            ok = false;
        }
    }

    return ok ? SHM_E_OK : SHM_E_FAULT;
}

ShM_ReturnType ShM_Tc3xx_CheckMpu(void)
{
    ShM_ReturnType ret = SHM_E_FAULT;

    if (ShM_Tc3xx_IsSupervisor())
    {
        /* a confined partition never runs in supervisor mode, and nobody
         * else has a setting to check */
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    }
    else
    {
        const ShM_PartitionIdType partition = ShM_Tc3xx_CallerPartition();

        if ((partition == SHM_PARTITION_INVALID) ||
            (!ShM_Tc3xx_Config.partitions[partition].userMode))
        {
            ret = SHM_E_ACCESS;
        }
        else
        {
            ShM_Tc3xx_MpuViewType view;
            bool ok = ShM_Tc3xx_MpuCapture(&view);
            uint32_t i;

            /* module state of every partition */
            for (i = 0U; i < ShM_Config.numPartitions; i++)
            {
                if (!ShM_Tc3xx_MpuAccessOk(&view, SHM_TC3XX_ADDRESS(ShM_Config.partitions[i].state),
                                           (uint32_t)sizeof(*ShM_Config.partitions[i].state),
                                           ((ShM_PartitionIdType)i == partition)
                                               ? SHM_ACCESS_RW : SHM_TC3XX_ACCESS_NO_WRITE))
                {
                    ok = false;
                }
            }

            if (!ok)
            {
                ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
            }

            for (i = 0U; i < ShM_Config.numChannels; i++)
            {
                if (!ShM_Tc3xx_MpuChannelOk(&view, &ShM_Config.channels[i], partition))
                {
                    ShM_Port_ReportEvent((ShM_ChannelIdType)i, SHM_EVT_MEMPROT);
                    ok = false;
                }
            }

            if (ok)
            {
                ret = SHM_E_OK;
            }
            else
            {
                ShM_Tc3xx_OwnProtectionLost(partition);
            }
        }
    }

    return ret;
}

ShM_ReturnType ShM_Tc3xx_MpuTrapTest(void)
{
    ShM_ReturnType ret = SHM_E_FAULT;

    if (ShM_Tc3xx_IsSupervisor())
    {
        /* in supervisor mode there is no confinement to test */
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
    }
    else
    {
        const ShM_PartitionIdType partition = ShM_Tc3xx_CallerPartition();
        const ShM_Tc3xx_PartitionCfgType *pc =
            (partition != SHM_PARTITION_INVALID) ? &ShM_Tc3xx_Config.partitions[partition] : NULL;

        if ((pc == NULL) || (!pc->userMode) || (pc->trapTest == NULL))
        {
            ret = SHM_E_ACCESS;
        }
        else
        {
            bool ok = ShM_Tc3xx_TrapRun(pc, SHM_TC3XX_TRAP_REQ_WRITE);

            if (pc->probeRead && (!ShM_Tc3xx_TrapRun(pc, SHM_TC3XX_TRAP_REQ_READ)))
            {
                ok = false;
            }

            ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_IDLE);

            if (ok)
            {
                if (pc->trapTest->passes < 0xFFFFFFFFU)
                {
                    pc->trapTest->passes++;
                }

                ret = SHM_E_OK;
            }
            else
            {
                ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_MEMPROT);
                ShM_Tc3xx_OwnProtectionLost(partition);
            }
        }
    }

    return ret;
}

void ShM_Tc3xx_MpuTrapProbe(void)
{
    if (!ShM_Tc3xx_IsSupervisor())
    {
        const ShM_PartitionIdType partition = ShM_Tc3xx_CallerPartition();
        const ShM_Tc3xx_PartitionCfgType *pc =
            (partition != SHM_PARTITION_INVALID) ? &ShM_Tc3xx_Config.partitions[partition] : NULL;

        if ((pc != NULL) && (pc->trapTest != NULL) && (pc->probeTarget != NULL))
        {
            const uint32_t request = ShM_Tc3xx_TrapGet(pc->trapTest);

            /* Without a request nothing is accessed. With a working MPU the
             * statement after the access is not reached. */
            if (request == SHM_TC3XX_TRAP_REQ_WRITE)
            {
                ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_ARMED);
                SHM_TC3XX_PROBE_WRITE(pc->probeTarget, SHM_TC3XX_TRAP_ESCAPED);
                ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_ESCAPED);
            }
            else if (request == SHM_TC3XX_TRAP_REQ_READ)
            {
                ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_ARMED);
                (void)SHM_TC3XX_PROBE_READ(pc->probeTarget);
                ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_ESCAPED);
            }
            else
            {
                /* not requested */
            }
        }
    }
}

/* Partition whose task list holds @p task, or whose ISR list holds @p isr
 * if that is an ISR. */
static ShM_PartitionIdType ShM_Tc3xx_PartitionOf(ISRType isr, TaskType task)
{
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;
    uint32_t i;
    uint32_t k;

    for (i = 0U; i < ShM_Tc3xx_Config.numPartitions; i++)
    {
        const ShM_Tc3xx_PartitionCfgType *pc = &ShM_Tc3xx_Config.partitions[i];

        if (isr != INVALID_ISR)
        {
            for (k = 0U; k < pc->numIsrs; k++)
            {
                if (pc->isrs[k] == isr)
                {
                    partition = (ShM_PartitionIdType)i;
                }
            }
        }
        else
        {
            for (k = 0U; k < pc->numTasks; k++)
            {
                if (pc->tasks[k] == task)
                {
                    partition = (ShM_PartitionIdType)i;
                }
            }
        }
    }

    return partition;
}

ProtectionReturnType ShM_Tc3xx_ProtectionHook(StatusType fatalError)
{
    ProtectionReturnType reaction = ShM_Tc3xx_Config.otherReaction;

    if (fatalError == E_OS_PROTECTION_MEMORY)
    {
        /* Inside the hook the OS names the ISR or the task in which the
         * error occurred. The ISR is asked for first: in an ISR, GetTaskID
         * names the interrupted task. */
        const ISRType isr = GetISRID();
        TaskType task = INVALID_TASK;
        ShM_PartitionIdType partition = SHM_PARTITION_INVALID;
        bool expected = false;

        if ((isr != INVALID_ISR) || ((GetTaskID(&task) == E_OK) && (task != INVALID_TASK)))
        {
            partition = ShM_Tc3xx_PartitionOf(isr, task);
        }

        if (partition != SHM_PARTITION_INVALID)
        {
            const ShM_Tc3xx_PartitionCfgType *pc = &ShM_Tc3xx_Config.partitions[partition];

            reaction = pc->violationReaction;

            if ((isr == INVALID_ISR) && (pc->trapTest != NULL) && (task == pc->probeTask) &&
                (ShM_Tc3xx_TrapGet(pc->trapTest) == SHM_TC3XX_TRAP_ARMED))
            {
                /* the access of the trap test: only the probe task ends */
                ShM_Tc3xx_TrapSet(pc->trapTest, SHM_TC3XX_TRAP_TRAPPED);
                reaction = PRO_TERMINATETASKISR;
                expected = true;
            }
        }

        if (!expected)
        {
            /* a real violation: the MPU did its work, the software did not */
            ShM_Tc3xx_Raise(ShM_Tc3xx_Config.privilegedLatch, partition, SHM_CHANNEL_NONE,
                            SHM_EVT_MEMPROT);
        }
    }

    return reaction;
}

bool ShM_Tc3xx_TakeEvent(ShM_Tc3xx_EventLatchType *latch, ShM_EventType event,
                         ShM_ChannelIdType *channel)
{
    bool occurred = false;

    if ((latch != NULL) && (channel != NULL) && ((uint32_t)event < SHM_EVT_COUNT))
    {
        const uint32_t pending = latch->pending[event];

        if ((pending & SHM_TC3XX_EVT_PENDING) != 0U)
        {
            latch->pending[event] = 0U;
            *channel = (ShM_ChannelIdType)(pending & 0xFFFFU);
            occurred = true;
        }
    }

    return occurred;
}

void ShM_Tc3xx_DispatchEvents(void)
{
    const ShM_PartitionIdType partition = ShM_Tc3xx_CallerPartition();

    if (partition != SHM_PARTITION_INVALID)
    {
        ShM_Tc3xx_Dispatch(ShM_Tc3xx_Config.partitions[partition].latch, partition);
    }

    if (ShM_Tc3xx_IsSupervisor())
    {
        ShM_Tc3xx_Dispatch(ShM_Tc3xx_Config.privilegedLatch, SHM_PARTITION_INVALID);
    }
}
