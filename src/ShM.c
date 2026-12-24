/**
 * @file    ShM.c
 * @brief   Shared Memory Manager - API, access control, module state and
 *          cyclic supervision.
 *
 * Design rules applied in every unit (ISO 26262-6 Table 1, 3 and 6):
 *   - no dynamic memory, no recursion, no function pointers
 *   - one entry and one exit point per function
 *   - all loops statically bounded by validated configuration limits
 *   - every input from shared memory or from the caller is range checked
 *   - fail-silent: unverified data is never handed to the application
 */
#include "ShM.h"
#include "ShM_Prv.h"

/* ------------------------------------------------------------------------- */
/* Local helpers                                                             */
/* ------------------------------------------------------------------------- */
static uint32_t ShM_Prv_GuardLo(const ShM_ChannelCfgType *ch)
{
    return SHM_GUARD_PATTERN ^ ch->dataId;
}

static bool ShM_Prv_GuardsOk(const ShM_ChannelCfgType *ch, const ShM_AreaType *area)
{
    const uint32_t guardLo = ShM_Prv_GuardLo(ch);

    return ((ShM_Port_AtomicLoad32(&area->base[SHM_AREA_W_GUARD_LO]) == guardLo) &&
            (ShM_Port_AtomicLoad32(&area->base[area->words - 1U]) == (uint32_t)(~guardLo)));
}

/* Zeroises an area and installs guard words and the initial index 0. */
static void ShM_Prv_ResetArea(const ShM_ChannelCfgType *ch, const ShM_AreaType *area,
                              bool withGuards)
{
    uint32_t i;

    for (i = 0U; i < area->words; i++)
    {
        area->base[i] = 0U;
    }

    if (withGuards)
    {
        const uint32_t guardLo = ShM_Prv_GuardLo(ch);

        area->base[SHM_AREA_W_GUARD_LO] = guardLo;
        area->base[area->words - 1U] = ~guardLo;
    }

    /* full barrier: everything above is visible before the index */
    ShM_Port_AtomicStore32(&area->base[SHM_AREA_W_INDEX], 0U);
}

static void ShM_Prv_ResetChannel(const ShM_ChannelCfgType *ch, uint32_t now, uint64_t base,
                                 bool run)
{
    const ShM_ChannelStateType state = run ? SHM_CH_NO_DATA : 0U;
    uint32_t i;

    ShM_Prv_ResetArea(ch, &ch->writerArea, run);

    if (ch->kind == SHM_KIND_QUEUE)
    {
        ShM_Prv_ResetArea(ch, &ch->readerArea, run);
    }

    ShM_Red64_Set(&ch->writerCtx->counter, base);
    ShM_Red32_Set(&ch->writerCtx->index, 0U);

    for (i = 0U; i < ch->numReaders; i++)
    {
        ShM_ReaderCtxType *ctx = ch->readers[i].ctx;

        ShM_Red64_Set(&ctx->counter, base);
        ShM_Red32_Set(&ctx->index, 0U);
        ShM_Red32_Set(&ctx->lastRxTick, now);
        ShM_Red32_Set(&ctx->state, state);
    }
}

static ShM_ReturnType ShM_Prv_Grant(bool apply, ShM_PartitionIdType partition,
                                    const ShM_AreaType *area, ShM_AccessType access)
{
    return apply ? ShM_Port_MemProtApply(partition, area->base, area->words, access)
                 : ShM_Port_MemProtVerify(partition, area->base, area->words, access);
}

/* Grants of one endpoint. The owner of an area gets read/write access, its
 * peer read-only access; every other partition gets no grant (SM-01). */
static ShM_ReturnType ShM_Prv_MemProtEndpoint(const ShM_ChannelCfgType *ch,
                                              ShM_PartitionIdType partition, bool isWriter,
                                              bool apply)
{
    ShM_ReturnType ret = ShM_Prv_Grant(apply, partition, &ch->writerArea,
                                       isWriter ? SHM_ACCESS_RW : SHM_ACCESS_RO);

    if (ch->kind == SHM_KIND_QUEUE)
    {
        const ShM_ReturnType second = ShM_Prv_Grant(apply, partition, &ch->readerArea,
                                                    isWriter ? SHM_ACCESS_RO : SHM_ACCESS_RW);

        if (second != SHM_E_OK)
        {
            ret = second;
        }
    }

    return (ret == SHM_E_OK) ? SHM_E_OK : SHM_E_FAULT;
}

/* Applies (apply == true) or verifies the memory protection grants of one
 * channel. With a valid @p only, just the grants of that partition are
 * handled. */
static ShM_ReturnType ShM_Prv_MemProt(const ShM_ChannelCfgType *ch, ShM_PartitionIdType only,
                                      bool apply)
{
    ShM_ReturnType ret = SHM_E_OK;
    uint32_t i;

    if ((only == SHM_PARTITION_INVALID) || (only == ch->writer))
    {
        ret = ShM_Prv_MemProtEndpoint(ch, ch->writer, true, apply);
    }

    for (i = 0U; i < ch->numReaders; i++)
    {
        const ShM_PartitionIdType reader = ch->readers[i].partition;

        if (((only == SHM_PARTITION_INVALID) || (only == reader)) &&
            (ShM_Prv_MemProtEndpoint(ch, reader, false, apply) != SHM_E_OK))
        {
            ret = SHM_E_FAULT;
        }
    }

    return ret;
}

/* Latches the FAULT state of a partition (fail-silent until re-initialised). */
static void ShM_Prv_EnterFault(ShM_PartitionIdType partition, ShM_ChannelIdType channel)
{
    ShM_Red32_Set(&ShM_Config.partitions[partition].state->state, SHM_STATE_FAULT);
    ShM_Port_ReportEvent(channel, SHM_EVT_INTERNAL_FAULT);
}

/* Identifies the caller and checks that its module instance is running. */
static ShM_ReturnType ShM_Prv_Enter(ShM_PartitionIdType *partition)
{
    ShM_ReturnType ret;
    const ShM_PartitionIdType caller = ShM_Port_GetCallerPartition();

    *partition = caller;

    if ((uint32_t)caller >= ShM_Config.numPartitions)
    {
        ret = SHM_E_ACCESS;
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_ACCESS_VIOLATION);
    }
    else
    {
        const ShM_PartitionStateType *ps = ShM_Config.partitions[caller].state;

        if (!ShM_Red32_Ok(&ps->state))
        {
            ShM_Prv_EnterFault(caller, SHM_CHANNEL_NONE);
            ret = SHM_E_FAULT;
        }
        else if (ps->state.v == SHM_STATE_RUN)
        {
            ret = SHM_E_OK;
        }
        else if (ps->state.v == SHM_STATE_UNINIT)
        {
            ret = SHM_E_UNINIT;
        }
        else
        {
            ret = SHM_E_FAULT;
        }
    }

    return ret;
}

/* Queue channel: message number and ring position advance in lock step, the
 * ring position is the message number modulo 2^32. They are committed one
 * after the other, so a service that is terminated in between (e.g. by the
 * timing protection of the OS) leaves them exactly one step apart. The value
 * that is committed first is authoritative and the other one is brought in
 * line with it:
 *   writer (counter first): the slot is stored and numbered, so the position
 *                           is advanced and the message is not lost;
 *   reader (index first):   the slot is consumed, so its number is counted.
 * Any other difference cannot result from one interrupted service.
 * @pre    redundancy of both variables verified by the caller
 * @return false if the pair is inconsistent beyond repair */
static bool ShM_Prv_QueueSync(ShM_ChannelIdType channel, ShM_Red64Type *counter,
                              ShM_Red32Type *index, bool counterFirst)
{
    const uint32_t number = (uint32_t)(counter->v & 0xFFFFFFFFULL);
    bool ok = true;

    if (index->v != number)
    {
        if (counterFirst && ((index->v + 1U) == number))
        {
            ShM_Red32_Set(index, number);
            ShM_Port_ReportEvent(channel, SHM_EVT_CTRL_SCRUB);
        }
        else if ((!counterFirst) && ((number + 1U) == index->v))
        {
            ShM_Red64_Set(counter, counter->v + 1U);
            ShM_Port_ReportEvent(channel, SHM_EVT_CTRL_SCRUB);
        }
        else
        {
            ok = false;
        }
    }

    return ok;
}

/* Verifies the private variables of the writer endpoint (SM-12) and, for a
 * queue, re-synchronises ring position and message number. */
static bool ShM_Prv_WriterCtxOk(ShM_ChannelIdType channel, const ShM_ChannelCfgType *ch)
{
    ShM_WriterCtxType *ctx = ch->writerCtx;
    bool ok = (ShM_Red64_Ok(&ctx->counter) && ShM_Red32_Ok(&ctx->index));

    if (ok)
    {
        /* message numbers of this epoch exhausted */
        ok = ((ctx->counter.v & SHM_COUNT_MASK) != SHM_COUNT_MASK);

        if (ch->kind == SHM_KIND_STATE)
        {
            ok = ok && (ctx->index.v < SHM_STATE_SLOTS);
        }
        else
        {
            ok = ok && ShM_Prv_QueueSync(channel, &ctx->counter, &ctx->index, true);
        }
    }

    return ok;
}

/* Verifies the private variables of a reader endpoint (SM-12) and, for a
 * queue, re-synchronises ring position and message number. */
static bool ShM_Prv_ReaderCtxOk(ShM_ChannelIdType channel, const ShM_ChannelCfgType *ch,
                                ShM_ReaderCtxType *ctx)
{
    bool ok = (ShM_Red64_Ok(&ctx->counter) && ShM_Red32_Ok(&ctx->index) &&
               ShM_Red32_Ok(&ctx->lastRxTick) && ShM_Red32_Ok(&ctx->state));

    if (ok)
    {
        ok = ((ctx->state.v == SHM_CH_NO_DATA) || (ctx->state.v == SHM_CH_VALID) ||
              (ctx->state.v == SHM_CH_TIMEOUT) || (ctx->state.v == SHM_CH_ERROR));

        if (ch->kind == SHM_KIND_QUEUE)
        {
            ok = ok && ShM_Prv_QueueSync(channel, &ctx->counter, &ctx->index, false);
        }
    }

    return ok;
}

/* @return reader configuration of @p partition on @p ch or NULL */
static const ShM_ReaderCfgType *ShM_Prv_FindReader(const ShM_ChannelCfgType *ch,
                                                   ShM_PartitionIdType partition)
{
    const ShM_ReaderCfgType *reader = NULL;
    uint32_t i;

    for (i = 0U; i < ch->numReaders; i++)
    {
        if (ch->readers[i].partition == partition)
        {
            reader = &ch->readers[i];
        }
    }

    return reader;
}

/* Timeout supervision of one reader endpoint (SM-07).
 * @return true if the endpoint is timed out */
static bool ShM_Prv_Supervise(ShM_ChannelIdType channel, const ShM_ChannelCfgType *ch,
                              ShM_ReaderCtxType *ctx)
{
    bool timedOut = false;

    if (ch->timeoutTicks != 0U)
    {
        /* modular arithmetic: correct across the wrap of the tick counter */
        const uint32_t now = ShM_Port_GetTick();
        const uint32_t age = now - ctx->lastRxTick.v;

        /* A timeout lasts until the next accepted reception. The age of a
         * silent channel would otherwise wrap after 2^32 ticks and fall below
         * the limit again. */
        if ((ctx->state.v == SHM_CH_TIMEOUT) || (age > ch->timeoutTicks))
        {
            timedOut = true;
            /* keep the reference just beyond the limit, so that the age cannot
             * wrap either while the state is changed by rejected messages */
            ShM_Red32_Set(&ctx->lastRxTick, (now - ch->timeoutTicks) - 1U);

            if (ctx->state.v != SHM_CH_TIMEOUT)
            {
                ShM_Red32_Set(&ctx->state, SHM_CH_TIMEOUT);
                ShM_Port_ReportEvent(channel, SHM_EVT_TIMEOUT);
            }
        }
    }

    return timedOut;
}

/* Sequence supervision (SM-05 / SC-04).
 *
 * State channel: the counter must increase. A reader may skip values, the
 * tolerated gap is configurable. An implausible jump is rejected once and the
 * reader re-synchronises on it.
 *
 * Queue channel: writer counter and ring position advance in lock step, so
 * the slot at the tail must carry exactly "last + 1". Every consumed slot
 * advances the expectation by one, whatever it contained; a lost, repeated or
 * replayed message therefore costs exactly that one slot. */
static ShM_ReturnType ShM_Prv_CheckCounter(ShM_ChannelIdType channel,
                                           const ShM_ChannelCfgType *ch,
                                           ShM_ReaderCtxType *ctx, uint64_t counter)
{
    ShM_ReturnType ret = SHM_E_OK;
    const uint64_t last = ctx->counter.v;
    /* newer than the reference and from the current initialisation epoch */
    const bool newer = ((counter > last) &&
                        ((counter >> SHM_EPOCH_SHIFT) == (last >> SHM_EPOCH_SHIFT)));

    if (!newer)
    {
        /* a repetition, or a replay of a recording (possibly made before
         * the last reset) */
        ret = SHM_E_SEQUENCE;
        ShM_Port_ReportEvent(channel, SHM_EVT_REPLAY);
    }
    else
    {
        const uint64_t delta = counter - last;
        bool plausible;

        if (ch->kind == SHM_KIND_QUEUE)
        {
            plausible = (delta == 1U);
        }
        else
        {
            /* the first reception after start-up has no reference */
            plausible = ((ch->maxDeltaCounter == 0U) || ((last & SHM_COUNT_MASK) == 0U) ||
                         (delta <= (uint64_t)ch->maxDeltaCounter));
        }

        if (!plausible)
        {
            ret = SHM_E_SEQUENCE;
            ShM_Port_ReportEvent(channel, SHM_EVT_SEQUENCE);
        }
    }

    if (ch->kind == SHM_KIND_QUEUE)
    {
        ShM_Red64_Set(&ctx->counter, last + 1U);
    }
    else if (newer)
    {
        /* accepted, or implausible jump: re-synchronise on it */
        ShM_Red64_Set(&ctx->counter, counter);
    }
    else
    {
        /* state channel, old value: keep the reference */
    }

    return ret;
}

static void ShM_Prv_ReportRxError(ShM_ChannelIdType channel, ShM_ReturnType error)
{
    if (error == SHM_E_INTEGRITY)
    {
        ShM_Port_ReportEvent(channel, SHM_EVT_INTEGRITY);
    }
    else if (error == SHM_E_AUTH)
    {
        ShM_Port_ReportEvent(channel, SHM_EVT_AUTH_FAIL);
    }
    else
    {
        ShM_Port_ReportEvent(channel, SHM_EVT_CRYPTO);
    }
}

/* Verifies a fetched snapshot and updates the reception state. */
static ShM_ReturnType ShM_Prv_Accept(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                                     const ShM_ChannelCfgType *ch, ShM_ReaderCtxType *ctx,
                                     const ShM_SlotHdrType *hdr, uint8_t *buffer,
                                     uint32_t *length)
{
    ShM_ReturnType ret = ShM_Proto_Verify(ch, hdr, buffer);

    if (ret == SHM_E_OK)
    {
        ret = ShM_Prv_CheckCounter(channel, ch, ctx, ShM_Prv_HdrCounter(hdr));
    }
    else if (ret == SHM_E_FAULT)
    {
        ShM_Prv_EnterFault(partition, channel);
    }
    else
    {
        ShM_Prv_ReportRxError(channel, ret);

        if (ch->kind == SHM_KIND_QUEUE)
        {
            /* the consumed slot stood for exactly one counter value */
            ShM_Red64_Set(&ctx->counter, ctx->counter.v + 1U);
        }
    }

    if (ret == SHM_E_OK)
    {
        ShM_Red32_Set(&ctx->lastRxTick, ShM_Port_GetTick());
        ShM_Red32_Set(&ctx->state, SHM_CH_VALID);
        *length = hdr->length;
    }
    else
    {
        uint32_t i;

        /* fail-silent: rejected data never reaches the application */
        for (i = 0U; i < ch->maxLen; i++)
        {
            buffer[i] = 0U;
        }

        ShM_Red32_Set(&ctx->state, SHM_CH_ERROR);
    }

    return ret;
}

/* ------------------------------------------------------------------------- */
/* API                                                                       */
/* ------------------------------------------------------------------------- */
ShM_ReturnType ShM_Init(void)
{
    ShM_ReturnType ret;
    uint32_t i;

    if (!ShM_Port_IsTrustedContext())
    {
        /* Re-initialisation would reset the replay protection (CSR-010). */
        ret = SHM_E_ACCESS;
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_ACCESS_VIOLATION);
    }
    else if (ShM_CfgChk_Validate(&ShM_Config) != SHM_E_OK)
    {
        ret = SHM_E_CONFIG;
    }
    else
    {
        const uint32_t signature = ShM_CfgChk_Signature(&ShM_Config);
        const uint32_t now = ShM_Port_GetTick();
        const uint32_t epoch = ShM_Port_GetEpoch();
        const uint64_t base = ((uint64_t)epoch) << SHM_EPOCH_SHIFT;

        ret = SHM_E_OK;

        /* without a valid epoch the replay protection cannot be guaranteed */
        if ((epoch == 0U) || (epoch > SHM_EPOCH_MAX))
        {
            ret = SHM_E_FAULT;
            ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_INTERNAL_FAULT);
        }

        for (i = 0U; i < ShM_Config.numChannels; i++)
        {
            const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];

            ShM_Prv_ResetChannel(ch, now, base, true);

            if (ShM_Prv_MemProt(ch, SHM_PARTITION_INVALID, true) != SHM_E_OK)
            {
                ret = SHM_E_FAULT;
                ShM_Port_ReportEvent((ShM_ChannelIdType)i, SHM_EVT_MEMPROT);
            }
        }

        for (i = 0U; i < ShM_Config.numPartitions; i++)
        {
            ShM_PartitionStateType *ps = ShM_Config.partitions[i].state;

            ShM_Red32_Set(&ps->cfgSignature, signature);
            ShM_Red32_Set(&ps->state, (ret == SHM_E_OK) ? SHM_STATE_RUN : SHM_STATE_FAULT);
        }
    }

    return ret;
}

ShM_ReturnType ShM_DeInit(void)
{
    ShM_ReturnType ret;
    uint32_t i;

    if (!ShM_Port_IsTrustedContext())
    {
        ret = SHM_E_ACCESS;
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_ACCESS_VIOLATION);
    }
    else if (ShM_CfgChk_Validate(&ShM_Config) != SHM_E_OK)
    {
        ret = SHM_E_CONFIG;
    }
    else
    {
        for (i = 0U; i < ShM_Config.numPartitions; i++)
        {
            ShM_PartitionStateType *ps = ShM_Config.partitions[i].state;

            ShM_Red32_Set(&ps->state, SHM_STATE_UNINIT);
            ShM_Red32_Set(&ps->cfgSignature, 0U);
        }

        /* no residual information in shared memory (CSR-008) */
        for (i = 0U; i < ShM_Config.numChannels; i++)
        {
            ShM_Prv_ResetChannel(&ShM_Config.channels[i], 0U, 0U, false);
        }

        ret = SHM_E_OK;
    }

    return ret;
}

ShM_ReturnType ShM_Write(ShM_ChannelIdType channel, const uint8_t *data, uint32_t length)
{
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;
    ShM_ReturnType ret = ShM_Prv_Enter(&partition);

    if (ret == SHM_E_OK)
    {
        if ((uint32_t)channel >= ShM_Config.numChannels)
        {
            ret = SHM_E_PARAM;
        }
        else
        {
            const ShM_ChannelCfgType *ch = &ShM_Config.channels[channel];

            if (ch->writer != partition)
            {
                ret = SHM_E_ACCESS;
                ShM_Port_ReportEvent(channel, SHM_EVT_ACCESS_VIOLATION);
            }
            else if ((data == NULL) || (length == 0U) || (length > ch->maxLen))
            {
                ret = SHM_E_PARAM;
            }
            else if (!ShM_Prv_WriterCtxOk(channel, ch))
            {
                ShM_Prv_EnterFault(partition, channel);
                ret = SHM_E_FAULT;
            }
            else
            {
                ret = ShM_Chan_Write(ch, data, length);

                if (ret == SHM_E_PROTOCOL)
                {
                    ShM_Port_ReportEvent(channel, SHM_EVT_PROTOCOL);
                }
                else if (ret == SHM_E_CRYPTO)
                {
                    ShM_Port_ReportEvent(channel, SHM_EVT_CRYPTO);
                }
                else
                {
                    /* SHM_E_OK or SHM_E_FULL: nothing to report */
                }
            }
        }
    }

    return ret;
}

ShM_ReturnType ShM_Read(ShM_ChannelIdType channel, uint8_t *buffer, uint32_t bufferSize,
                        uint32_t *length)
{
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;
    ShM_ReturnType ret = ShM_Prv_Enter(&partition);

    if (length != NULL)
    {
        *length = 0U;
    }

    if (ret == SHM_E_OK)
    {
        if ((uint32_t)channel >= ShM_Config.numChannels)
        {
            ret = SHM_E_PARAM;
        }
        else
        {
            const ShM_ChannelCfgType *ch = &ShM_Config.channels[channel];
            const ShM_ReaderCfgType *reader = ShM_Prv_FindReader(ch, partition);

            if (reader == NULL)
            {
                ret = SHM_E_ACCESS;
                ShM_Port_ReportEvent(channel, SHM_EVT_ACCESS_VIOLATION);
            }
            else if ((buffer == NULL) || (length == NULL) || (bufferSize < ch->maxLen))
            {
                ret = SHM_E_PARAM;
            }
            else if (!ShM_Prv_ReaderCtxOk(channel, ch, reader->ctx))
            {
                ShM_Prv_EnterFault(partition, channel);
                ret = SHM_E_FAULT;
            }
            else
            {
                ShM_SlotHdrType hdr;

                ret = ShM_Chan_Fetch(ch, reader->ctx, buffer, &hdr);

                if (ret == SHM_E_OK)
                {
                    ret = ShM_Prv_Accept(partition, channel, ch, reader->ctx, &hdr, buffer,
                                         length);
                }
                else if (ret == SHM_E_NO_NEW_DATA)
                {
                    if (ShM_Prv_Supervise(channel, ch, reader->ctx))
                    {
                        ret = SHM_E_TIMEOUT;
                    }
                }
                else if (ret == SHM_E_PROTOCOL)
                {
                    ShM_Red32_Set(&reader->ctx->state, SHM_CH_ERROR);
                    ShM_Port_ReportEvent(channel, SHM_EVT_PROTOCOL);
                }
                else
                {
                    /* SHM_E_BUSY: caller retries in its next cycle; a lasting
                     * condition is caught by the timeout supervision */
                }
            }
        }
    }

    return ret;
}

ShM_ReturnType ShM_GetChannelState(ShM_ChannelIdType channel, ShM_ChannelStateType *state)
{
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;
    ShM_ReturnType ret = ShM_Prv_Enter(&partition);

    if (ret == SHM_E_OK)
    {
        if (((uint32_t)channel >= ShM_Config.numChannels) || (state == NULL))
        {
            ret = SHM_E_PARAM;
        }
        else
        {
            const ShM_ChannelCfgType *ch = &ShM_Config.channels[channel];
            const ShM_ReaderCfgType *reader = ShM_Prv_FindReader(ch, partition);

            if (reader == NULL)
            {
                ret = SHM_E_ACCESS;
                ShM_Port_ReportEvent(channel, SHM_EVT_ACCESS_VIOLATION);
            }
            else if (!ShM_Prv_ReaderCtxOk(channel, ch, reader->ctx))
            {
                ShM_Prv_EnterFault(partition, channel);
                ret = SHM_E_FAULT;
            }
            else
            {
                *state = reader->ctx->state.v;
            }
        }
    }

    return ret;
}

ShM_StateType ShM_GetState(void)
{
    ShM_StateType state = SHM_STATE_FAULT;
    const ShM_PartitionIdType caller = ShM_Port_GetCallerPartition();

    if ((uint32_t)caller < ShM_Config.numPartitions)
    {
        const ShM_PartitionStateType *ps = ShM_Config.partitions[caller].state;

        if (ShM_Red32_Ok(&ps->state) &&
            ((ps->state.v == SHM_STATE_RUN) || (ps->state.v == SHM_STATE_UNINIT)))
        {
            state = ps->state.v;
        }
    }

    return state;
}

/* Supervision of the writer endpoint of the calling partition. */
static void ShM_Prv_MainWriter(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                               const ShM_ChannelCfgType *ch)
{
    if (!ShM_Prv_WriterCtxOk(channel, ch))
    {
        ShM_Prv_EnterFault(partition, channel);
    }
    else
    {
        volatile uint32_t *published = &ch->writerArea.base[SHM_AREA_W_INDEX];

        if (!ShM_Prv_GuardsOk(ch, &ch->writerArea))
        {
            ShM_Port_ReportEvent(channel, SHM_EVT_GUARD);
        }

        /* scrubbing: the private index is authoritative (SM-11) */
        if (ShM_Port_AtomicLoad32(published) != ch->writerCtx->index.v)
        {
            ShM_Port_AtomicStore32(published, ch->writerCtx->index.v);
            ShM_Port_ReportEvent(channel, SHM_EVT_CTRL_SCRUB);
        }
    }
}

/* Supervision of the reader endpoint of the calling partition. */
static void ShM_Prv_MainReader(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                               const ShM_ChannelCfgType *ch, ShM_ReaderCtxType *ctx)
{
    if (!ShM_Prv_ReaderCtxOk(channel, ch, ctx))
    {
        ShM_Prv_EnterFault(partition, channel);
    }
    else
    {
        if (ch->kind == SHM_KIND_QUEUE)
        {
            volatile uint32_t *published = &ch->readerArea.base[SHM_AREA_W_INDEX];

            if (!ShM_Prv_GuardsOk(ch, &ch->readerArea))
            {
                ShM_Port_ReportEvent(channel, SHM_EVT_GUARD);
            }

            if (ShM_Port_AtomicLoad32(published) != ctx->index.v)
            {
                ShM_Port_AtomicStore32(published, ctx->index.v);
                ShM_Port_ReportEvent(channel, SHM_EVT_CTRL_SCRUB);
            }
        }

        (void)ShM_Prv_Supervise(channel, ch, ctx);
    }
}

void ShM_MainFunction(void)
{
    ShM_PartitionIdType partition = SHM_PARTITION_INVALID;

    if (ShM_Prv_Enter(&partition) == SHM_E_OK)
    {
        const ShM_PartitionStateType *ps = ShM_Config.partitions[partition].state;

        /* configuration and its reference signature (SM-09) */
        if ((!ShM_Red32_Ok(&ps->cfgSignature)) ||
            (ShM_CfgChk_Signature(&ShM_Config) != ps->cfgSignature.v))
        {
            ShM_Prv_EnterFault(partition, SHM_CHANNEL_NONE);
        }
        else
        {
            ShM_ChannelIdType unprotected = SHM_CHANNEL_NONE;
            bool protectionLost = false;
            uint32_t i;

            for (i = 0U; i < ShM_Config.numChannels; i++)
            {
                const ShM_ChannelCfgType *ch = &ShM_Config.channels[i];
                const ShM_ChannelIdType channel = (ShM_ChannelIdType)i;
                const ShM_ReaderCfgType *reader = ShM_Prv_FindReader(ch, partition);

                if (ch->writer == partition)
                {
                    ShM_Prv_MainWriter(partition, channel, ch);
                }

                if (reader != NULL)
                {
                    ShM_Prv_MainReader(partition, channel, ch, reader->ctx);
                }

                /* MPU read-back for the grants of this partition (SM-10) */
                if (((ch->writer == partition) || (reader != NULL)) &&
                    (ShM_Prv_MemProt(ch, partition, false) != SHM_E_OK))
                {
                    ShM_Port_ReportEvent(channel, SHM_EVT_MEMPROT);
                    unprotected = channel;
                    protectionLost = true;
                }
            }

            /* Without the configured memory protection the freedom from
             * interference of this partition is no longer shown: it stops
             * exchanging data if it is configured to (SM-15). */
            if (protectionLost &&
                (ShM_Config.partitions[partition].memProtReaction == SHM_REACTION_FAIL_SILENT))
            {
                ShM_Prv_EnterFault(partition, unprotected);
            }
        }
    }
}

ShM_ReturnType ShM_EnterSafeState(void)
{
    ShM_ReturnType ret = SHM_E_ACCESS;
    const ShM_PartitionIdType caller = ShM_Port_GetCallerPartition();

    if ((uint32_t)caller < ShM_Config.numPartitions)
    {
        ShM_Prv_EnterFault(caller, SHM_CHANNEL_NONE);
        ret = SHM_E_OK;
    }
    else
    {
        ShM_Port_ReportEvent(SHM_CHANNEL_NONE, SHM_EVT_ACCESS_VIOLATION);
    }

    return ret;
}
