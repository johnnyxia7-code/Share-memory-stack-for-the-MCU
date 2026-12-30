/**
 * @file    ShM_CfgChk.c
 * @brief   Configuration validation and configuration signature.
 *
 * The configuration is safety and security relevant data: a wrong area size
 * or two overlapping areas would defeat the freedom-from-interference
 * argument. Every rule that the implementation relies on is therefore checked
 * at start-up before the first byte of shared memory is touched (SM-08), and
 * a CRC signature over all parameters is re-computed cyclically (SM-09).
 *
 * Deviation MISRA C:2012 Rule 11.4 (advisory): pointers are converted to
 * uintptr_t for the address range comparison and for the signature. The
 * integer values are never converted back to pointers.
 */
#include "ShM_Prv.h"
#include "ShM_Crc.h"

#define SHM_WORD_BYTES      (4U)

static bool ShM_CfgChk_AreaOk(const ShM_AreaType *area, uint32_t expectedWords)
{
    bool ok = false;

    if ((area->base != NULL) && (area->words == expectedWords))
    {
        const uintptr_t start = (uintptr_t)area->base;
        const uintptr_t bytes = (uintptr_t)area->words * SHM_WORD_BYTES;

        /* word aligned and no wrap-around of the address space */
        ok = (((start % SHM_WORD_BYTES) == 0U) && ((start + bytes) > start));
    }

    return ok;
}

static bool ShM_CfgChk_Disjoint(const ShM_AreaType *first, const ShM_AreaType *second)
{
    bool disjoint = true;

    if ((first->base != NULL) && (second->base != NULL))
    {
        const uintptr_t firstStart = (uintptr_t)first->base;
        const uintptr_t firstEnd = firstStart + ((uintptr_t)first->words * SHM_WORD_BYTES);
        const uintptr_t secondStart = (uintptr_t)second->base;
        const uintptr_t secondEnd = secondStart + ((uintptr_t)second->words * SHM_WORD_BYTES);

        disjoint = ((firstEnd <= secondStart) || (secondEnd <= firstStart));
    }

    return disjoint;
}

static bool ShM_CfgChk_ReadersOk(const ShM_ConfigType *cfg, const ShM_ChannelCfgType *ch)
{
    bool ok = ((ch->readers != NULL) && (ch->numReaders >= 1U) &&
               (ch->numReaders <= SHM_MAX_READERS));
    uint32_t i;
    uint32_t k;

    if (ok && (ch->kind == SHM_KIND_QUEUE))
    {
        ok = (ch->numReaders == 1U);
    }

    for (i = 0U; ok && (i < ch->numReaders); i++)
    {
        const ShM_ReaderCfgType *reader = &ch->readers[i];

        ok = (((uint32_t)reader->partition < cfg->numPartitions) &&
              (reader->partition != ch->writer) && (reader->ctx != NULL));

        for (k = 0U; ok && (k < i); k++)
        {
            ok = ((ch->readers[k].partition != reader->partition) &&
                  (ch->readers[k].ctx != reader->ctx));
        }
    }

    return ok;
}

static bool ShM_CfgChk_CommonOk(const ShM_ConfigType *cfg, const ShM_ChannelCfgType *ch)
{
    return ((ch->dataId != 0U) &&
            ((ch->kind == SHM_KIND_STATE) || (ch->kind == SHM_KIND_QUEUE)) &&
            ((ch->sec == SHM_SEC_CRC) || (ch->sec == SHM_SEC_MAC)) &&
            (ch->maxLen >= 1U) && (ch->maxLen <= SHM_MAX_PAYLOAD_LEN) &&
            ((uint32_t)ch->writer < cfg->numPartitions) && (ch->writerCtx != NULL));
}

static bool ShM_CfgChk_StateOk(const ShM_ChannelCfgType *ch)
{
    return ((ch->depth == SHM_STATE_SLOTS) &&
            (ch->maxReadRetries >= 1U) && (ch->maxReadRetries <= SHM_MAX_READ_RETRIES) &&
            ShM_CfgChk_AreaOk(&ch->writerArea, SHM_STATE_AREA_WORDS(ch->maxLen)) &&
            (ch->readerArea.base == NULL) && (ch->readerArea.words == 0U));
}

/* The ring position is a free running 32-bit number, the slot is its value
 * modulo the depth. Only with a power of two the slots stay in sequence when
 * the number wraps from 2^32 - 1 to 0. */
static bool ShM_CfgChk_QueueOk(const ShM_ChannelCfgType *ch)
{
    return ((ch->depth >= 1U) && (ch->depth <= SHM_MAX_QUEUE_DEPTH) &&
            ((ch->depth & (ch->depth - 1U)) == 0U) &&
            ShM_CfgChk_AreaOk(&ch->writerArea, SHM_QUEUE_WAREA_WORDS(ch->maxLen, ch->depth)) &&
            ShM_CfgChk_AreaOk(&ch->readerArea, SHM_QUEUE_RAREA_WORDS) &&
            ShM_CfgChk_Disjoint(&ch->writerArea, &ch->readerArea));
}

static bool ShM_CfgChk_ChannelOk(const ShM_ConfigType *cfg, const ShM_ChannelCfgType *ch)
{
    bool ok = (ShM_CfgChk_CommonOk(cfg, ch) && ShM_CfgChk_ReadersOk(cfg, ch));

    if (ok)
    {
        ok = (ch->kind == SHM_KIND_STATE) ? ShM_CfgChk_StateOk(ch) : ShM_CfgChk_QueueOk(ch);
    }

    return ok;
}

/* Rules between two different channels: unique data id, disjoint shared
 * areas, no shared private context. */
static bool ShM_CfgChk_PairOk(const ShM_ChannelCfgType *first, const ShM_ChannelCfgType *second)
{
    bool ok;
    uint32_t i;
    uint32_t k;

    ok = ((first->dataId != second->dataId) &&
          (first->writerCtx != second->writerCtx) &&
          ShM_CfgChk_Disjoint(&first->writerArea, &second->writerArea) &&
          ShM_CfgChk_Disjoint(&first->writerArea, &second->readerArea) &&
          ShM_CfgChk_Disjoint(&first->readerArea, &second->writerArea) &&
          ShM_CfgChk_Disjoint(&first->readerArea, &second->readerArea));

    for (i = 0U; ok && (i < first->numReaders); i++)
    {
        for (k = 0U; ok && (k < second->numReaders); k++)
        {
            ok = (first->readers[i].ctx != second->readers[k].ctx);
        }
    }

    return ok;
}

static bool ShM_CfgChk_PartitionsOk(const ShM_ConfigType *cfg)
{
    bool ok = ((cfg->partitions != NULL) && (cfg->numPartitions >= 2U) &&
               (cfg->numPartitions <= SHM_MAX_PARTITIONS));
    uint32_t i;
    uint32_t k;

    for (i = 0U; ok && (i < cfg->numPartitions); i++)
    {
        ok = ((cfg->partitions[i].state != NULL) &&
              ((cfg->partitions[i].memProtReaction == SHM_REACTION_REPORT) ||
               (cfg->partitions[i].memProtReaction == SHM_REACTION_FAIL_SILENT)));

        for (k = 0U; ok && (k < i); k++)
        {
            ok = (cfg->partitions[k].state != cfg->partitions[i].state);
        }
    }

    return ok;
}

/* true if the object of @p bytes at @p start and @p area have a byte in common */
static bool ShM_CfgChk_Touches(const ShM_AreaType *area, uintptr_t start, uintptr_t bytes)
{
    bool touches = false;

    if (area->base != NULL)
    {
        const uintptr_t areaStart = (uintptr_t)area->base;
        const uintptr_t areaEnd = areaStart + ((uintptr_t)area->words * SHM_WORD_BYTES);

        touches = (((start + bytes) > areaStart) && (areaEnd > start));
    }

    return touches;
}

/* A private object must not lie in shared memory. */
static bool ShM_CfgChk_OutsideAreas(const ShM_ConfigType *cfg, uintptr_t start, uintptr_t bytes)
{
    bool ok = true;
    uint32_t i;

    for (i = 0U; ok && (i < cfg->numChannels); i++)
    {
        const ShM_ChannelCfgType *ch = &cfg->channels[i];

        ok = ((!ShM_CfgChk_Touches(&ch->writerArea, start, bytes)) &&
              (!ShM_CfgChk_Touches(&ch->readerArea, start, bytes)));
    }

    return ok;
}

/* Rule between the private objects and the shared areas: the partition state
 * and the endpoint contexts hold the redundant variables, the counters of the
 * replay protection and the ring positions. In a shared area the peer
 * partition could write them.
 * @pre every channel and the partition table are valid on their own */
static bool ShM_CfgChk_PrivateOk(const ShM_ConfigType *cfg)
{
    bool ok = true;
    uint32_t i;
    uint32_t k;

    for (i = 0U; ok && (i < cfg->numPartitions); i++)
    {
        ok = ShM_CfgChk_OutsideAreas(cfg, (uintptr_t)cfg->partitions[i].state,
                                     (uintptr_t)sizeof(ShM_PartitionStateType));
    }

    for (i = 0U; ok && (i < cfg->numChannels); i++)
    {
        const ShM_ChannelCfgType *ch = &cfg->channels[i];

        ok = ShM_CfgChk_OutsideAreas(cfg, (uintptr_t)ch->writerCtx,
                                     (uintptr_t)sizeof(ShM_WriterCtxType));

        for (k = 0U; ok && (k < ch->numReaders); k++)
        {
            ok = ShM_CfgChk_OutsideAreas(cfg, (uintptr_t)ch->readers[k].ctx,
                                         (uintptr_t)sizeof(ShM_ReaderCtxType));
        }
    }

    return ok;
}

ShM_ReturnType ShM_CfgChk_Validate(const ShM_ConfigType *cfg)
{
    bool ok = (cfg != NULL);
    uint32_t i;
    uint32_t k;

    if (ok)
    {
        ok = (ShM_CfgChk_PartitionsOk(cfg) && (cfg->channels != NULL) &&
              (cfg->numChannels >= 1U) && (cfg->numChannels <= SHM_MAX_CHANNELS));
    }

    for (i = 0U; ok && (i < cfg->numChannels); i++)
    {
        ok = ShM_CfgChk_ChannelOk(cfg, &cfg->channels[i]);

        for (k = 0U; ok && (k < i); k++)
        {
            ok = ShM_CfgChk_PairOk(&cfg->channels[k], &cfg->channels[i]);
        }
    }

    if (ok)
    {
        ok = ShM_CfgChk_PrivateOk(cfg);
    }

    return ok ? SHM_E_OK : SHM_E_CONFIG;
}

static uint32_t ShM_CfgChk_AddU32(uint32_t crc, uint32_t value)
{
    uint8_t bytes[4];

    bytes[0] = (uint8_t)(value & 0xFFU);
    bytes[1] = (uint8_t)((value >> 8U) & 0xFFU);
    bytes[2] = (uint8_t)((value >> 16U) & 0xFFU);
    bytes[3] = (uint8_t)((value >> 24U) & 0xFFU);

    return ShM_Crc_Update(crc, bytes, 4U);
}

static uint32_t ShM_CfgChk_AddAddr(uint32_t crc, uintptr_t address)
{
    const uint64_t wide = (uint64_t)address;
    uint32_t value = ShM_CfgChk_AddU32(crc, (uint32_t)(wide & 0xFFFFFFFFULL));

    value = ShM_CfgChk_AddU32(value, (uint32_t)(wide >> 32U));

    return value;
}

uint32_t ShM_CfgChk_Signature(const ShM_ConfigType *cfg)
{
    uint32_t crc = ShM_Crc_Start();
    uint32_t i;
    uint32_t k;

    crc = ShM_CfgChk_AddU32(crc, cfg->numChannels);
    crc = ShM_CfgChk_AddU32(crc, cfg->numPartitions);

    for (i = 0U; i < cfg->numPartitions; i++)
    {
        crc = ShM_CfgChk_AddAddr(crc, (uintptr_t)cfg->partitions[i].state);
        crc = ShM_CfgChk_AddU32(crc, (uint32_t)cfg->partitions[i].memProtReaction);
    }

    for (i = 0U; i < cfg->numChannels; i++)
    {
        const ShM_ChannelCfgType *ch = &cfg->channels[i];

        crc = ShM_CfgChk_AddU32(crc, ch->dataId);
        crc = ShM_CfgChk_AddU32(crc, (uint32_t)ch->kind);
        crc = ShM_CfgChk_AddU32(crc, (uint32_t)ch->sec);
        crc = ShM_CfgChk_AddU32(crc, ch->maxLen);
        crc = ShM_CfgChk_AddU32(crc, ch->depth);
        crc = ShM_CfgChk_AddU32(crc, ch->timeoutTicks);
        crc = ShM_CfgChk_AddU32(crc, ch->maxDeltaCounter);
        crc = ShM_CfgChk_AddU32(crc, ch->maxReadRetries);
        crc = ShM_CfgChk_AddU32(crc, ch->keyId);
        crc = ShM_CfgChk_AddU32(crc, (uint32_t)ch->writer);
        crc = ShM_CfgChk_AddAddr(crc, (uintptr_t)ch->writerCtx);
        crc = ShM_CfgChk_AddU32(crc, ch->numReaders);
        crc = ShM_CfgChk_AddAddr(crc, (uintptr_t)ch->writerArea.base);
        crc = ShM_CfgChk_AddU32(crc, ch->writerArea.words);
        crc = ShM_CfgChk_AddAddr(crc, (uintptr_t)ch->readerArea.base);
        crc = ShM_CfgChk_AddU32(crc, ch->readerArea.words);

        for (k = 0U; k < ch->numReaders; k++)
        {
            crc = ShM_CfgChk_AddU32(crc, (uint32_t)ch->readers[k].partition);
            crc = ShM_CfgChk_AddAddr(crc, (uintptr_t)ch->readers[k].ctx);
        }
    }

    return ShM_Crc_Finish(crc);
}
