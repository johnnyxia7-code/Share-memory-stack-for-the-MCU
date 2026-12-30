/**
 * @file    ShM_Chan.c
 * @brief   Transport protocols of the Shared Memory Manager.
 *
 * State channel (1 writer, N readers, last-is-best)
 *   Double buffer with a per-slot sequence lock. The writer always fills the
 *   inactive slot and then publishes its index, so it never waits (wait-free)
 *   and a reader that preempts the writer still finds a complete value.
 *   A reader accepts a copy only if, after copying, the slot is still the
 *   published one and its sequence lock is unchanged. This proves that the
 *   copy was the published value at one instant during the read, so values
 *   are never torn and never go backwards. If the writer publishes while the
 *   reader copies, the reader retries; the number of retries is bounded.
 *
 * Queue channel (1 writer, 1 reader, FIFO)
 *   Ring of slots with free running head (owned and published by the writer)
 *   and tail (owned and published by the reader). Each side keeps the
 *   authoritative copy of its own index in private redundant RAM and treats
 *   the index of the peer as untrusted input: it is fetched once and checked
 *   for plausibility. Slot addresses are derived from private data only, so a
 *   corrupted or manipulated peer index can never cause an out-of-bounds
 *   access (SSR-009, CSR-005).
 *
 * No cross-partition lock, no blocking, all loops are statically bounded.
 */
#include "ShM_Prv.h"

static volatile uint32_t *ShM_Chan_Slot(const ShM_ChannelCfgType *ch, uint32_t slotIndex)
{
    return &ch->writerArea.base[SHM_AREA_W_SLOTS + (slotIndex * SHM_SLOT_WORDS(ch->maxLen))];
}

ShM_ReturnType ShM_Chan_Write(const ShM_ChannelCfgType *ch, const uint8_t *data,
                              uint32_t length)
{
    ShM_WriterCtxType *ctx = ch->writerCtx;
    const uint64_t counter = ctx->counter.v + (uint64_t)1U;
    const uint32_t index = ctx->index.v;
    ShM_ReturnType ret = SHM_E_OK;
    ShM_SlotHdrType hdr;
    uint32_t slotIndex;
    uint32_t newIndex;

    if (ch->kind == SHM_KIND_STATE)
    {
        /* the slot that is not published */
        slotIndex = (SHM_STATE_SLOTS - 1U) - index;
        newIndex = slotIndex;
    }
    else
    {
        /* Untrusted peer index: single fetch, modular plausibility check. */
        const uint32_t tail = ShM_Port_AtomicLoad32(&ch->readerArea.base[SHM_AREA_W_INDEX]);
        const uint32_t used = index - tail;

        if (used > ch->depth)
        {
            ret = SHM_E_PROTOCOL;
        }
        else if (used == ch->depth)
        {
            ret = SHM_E_FULL;
        }
        else
        {
            /* slot is free */
        }

        slotIndex = index % ch->depth;
        newIndex = index + 1U;
    }

    if (ret == SHM_E_OK)
    {
        ret = ShM_Proto_Protect(ch, counter, data, length, &hdr);
    }

    if (ret == SHM_E_OK)
    {
        volatile uint32_t *slot = ShM_Chan_Slot(ch, slotIndex);
        /* Even value: slot complete. Odd value: write in progress. */
        const uint32_t seq = (uint32_t)((counter & 0x7FFFFFFFULL) << 1U);

        ShM_Port_AtomicStore32(&slot[SHM_SLOT_W_SEQLOCK], seq | 1U);
        ShM_Proto_StoreSlot(slot, &hdr, data);
        ShM_Port_AtomicStore32(&slot[SHM_SLOT_W_SEQLOCK], seq);

        /* Commit privately first, then publish. A writer that is terminated
         * in between is repaired by the scrubbing in ShM_MainFunction. */
        ShM_Red64_Set(&ctx->counter, counter);
        ShM_Red32_Set(&ctx->index, newIndex);
        ShM_Port_AtomicStore32(&ch->writerArea.base[SHM_AREA_W_INDEX], newIndex);
    }

    return ret;
}

static ShM_ReturnType ShM_Chan_FetchState(const ShM_ChannelCfgType *ch,
                                          const ShM_ReaderCtxType *ctx,
                                          uint8_t *buffer, ShM_SlotHdrType *hdr)
{
    ShM_ReturnType ret = SHM_E_BUSY;
    uint32_t attempt = 0U;
    bool done = false;
    bool dirty = false;

    while ((attempt < ch->maxReadRetries) && (!done))
    {
        const uint32_t index = ShM_Port_AtomicLoad32(&ch->writerArea.base[SHM_AREA_W_INDEX]);

        if (index >= SHM_STATE_SLOTS)
        {
            ret = SHM_E_PROTOCOL;
            done = true;
        }
        else
        {
            const volatile uint32_t *slot = ShM_Chan_Slot(ch, index);
            const uint32_t seqBefore = ShM_Port_AtomicLoad32(&slot[SHM_SLOT_W_SEQLOCK]);

            if ((seqBefore & 1U) == 0U)
            {
                bool isNew;
                uint32_t copyLen = 0U;

                ShM_Proto_LoadHeader(slot, hdr);
                /* counter 0 marks a slot that was never written */
                isNew = ((ShM_Prv_HdrCounter(hdr) != ctx->counter.v) &&
                         (ShM_Prv_HdrCounter(hdr) != 0U));

                /* The length is untrusted until verified: bound the copy. */
                if (isNew && (hdr->length <= ch->maxLen))
                {
                    copyLen = hdr->length;
                    dirty = dirty || (copyLen > 0U);
                }

                ShM_Proto_LoadPayload(slot, buffer, copyLen);

                {
                    /* Order matters: index first, sequence lock second. An
                     * unchanged lock at the later point in time proves that
                     * the slot content did not change up to and including
                     * the moment at which the slot was seen as published. */
                    const uint32_t indexAfter =
                        ShM_Port_AtomicLoad32(&ch->writerArea.base[SHM_AREA_W_INDEX]);
                    const uint32_t seqAfter = ShM_Port_AtomicLoad32(&slot[SHM_SLOT_W_SEQLOCK]);

                    if ((indexAfter == index) && (seqAfter == seqBefore))
                    {
                        ret = isNew ? SHM_E_OK : SHM_E_NO_NEW_DATA;
                        done = true;
                    }
                }
            }
        }

        attempt++;
    }

    /* Never leave a torn or unverifiable copy in the caller buffer. */
    if ((ret != SHM_E_OK) && dirty)
    {
        uint32_t i;

        for (i = 0U; i < ch->maxLen; i++)
        {
            buffer[i] = 0U;
        }
    }

    return ret;
}

static ShM_ReturnType ShM_Chan_FetchQueue(const ShM_ChannelCfgType *ch,
                                          ShM_ReaderCtxType *ctx,
                                          uint8_t *buffer, ShM_SlotHdrType *hdr)
{
    ShM_ReturnType ret;
    const uint32_t tail = ctx->index.v;
    /* Untrusted peer index: single fetch, modular plausibility check. */
    const uint32_t head = ShM_Port_AtomicLoad32(&ch->writerArea.base[SHM_AREA_W_INDEX]);
    const uint32_t used = head - tail;

    if (used == 0U)
    {
        ret = SHM_E_NO_NEW_DATA;
    }
    else if (used > ch->depth)
    {
        ret = SHM_E_PROTOCOL;
    }
    else
    {
        const volatile uint32_t *slot = ShM_Chan_Slot(ch, tail % ch->depth);
        uint32_t copyLen = 0U;

        ShM_Proto_LoadHeader(slot, hdr);

        if (hdr->length <= ch->maxLen)
        {
            copyLen = hdr->length;
        }

        ShM_Proto_LoadPayload(slot, buffer, copyLen);

        /* The slot is consumed, whatever the verification will say. */
        ShM_Red32_Set(&ctx->index, tail + 1U);
        ShM_Port_AtomicStore32(&ch->readerArea.base[SHM_AREA_W_INDEX], tail + 1U);

        ret = SHM_E_OK;
    }

    return ret;
}

ShM_ReturnType ShM_Chan_Fetch(const ShM_ChannelCfgType *ch, ShM_ReaderCtxType *ctx,
                              uint8_t *buffer, ShM_SlotHdrType *hdr)
{
    ShM_ReturnType ret;

    if (ch->kind == SHM_KIND_STATE)
    {
        ret = ShM_Chan_FetchState(ch, ctx, buffer, hdr);
    }
    else
    {
        ret = ShM_Chan_FetchQueue(ch, ctx, buffer, hdr);
    }

    return ret;
}
