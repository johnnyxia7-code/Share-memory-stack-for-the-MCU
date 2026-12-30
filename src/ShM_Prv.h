/**
 * @file    ShM_Prv.h
 * @brief   Internal interfaces of the Shared Memory Manager.
 *
 * Software units (docs/02_Architecture.md, chapter 2.1):
 *   ShM        API, access control, module state, supervision
 *   ShM_Chan   wait-free state channel and lock-free queue channel protocol
 *   ShM_Proto  slot format, end-to-end protection, authentication
 *   ShM_CfgChk configuration validation and configuration signature
 *   ShM_Crc    CRC-32/P4
 */
#ifndef SHM_PRV_H
#define SHM_PRV_H

#include "ShM_Types.h"
#include "ShM_CfgTypes.h"
#include "ShM_Port.h"

/* ------------------------------------------------------------------------- */
/* Area layout (word offsets)                                                */
/* ------------------------------------------------------------------------- */
#define SHM_AREA_W_GUARD_LO     (0U)
#define SHM_AREA_W_INDEX        (1U)
#define SHM_AREA_W_SLOTS        (2U)

/* ------------------------------------------------------------------------- */
/* Slot layout (word offsets)                                                */
/* ------------------------------------------------------------------------- */
#define SHM_SLOT_W_SEQLOCK      (0U)
#define SHM_SLOT_W_MAGIC        (1U)
#define SHM_SLOT_W_DATAID       (2U)
#define SHM_SLOT_W_LENGTH       (3U)
#define SHM_SLOT_W_CTR_LO       (4U)
#define SHM_SLOT_W_CTR_HI       (5U)
#define SHM_SLOT_W_CRC          (6U)
#define SHM_SLOT_W_RSVD         (7U)
#define SHM_SLOT_W_MAC          (8U)
#define SHM_SLOT_W_PAYLOAD      (SHM_SLOT_HDR_WORDS)

/** "SHM" + layout version 1. */
#define SHM_SLOT_MAGIC          (0x53484D01U)
/** Guard pattern, XOR-ed with the data id of the channel. */
#define SHM_GUARD_PATTERN       (0x6B5A3C96U)

/* 64-bit sequence counter = 24-bit initialisation epoch | 40-bit message
 * number. The message number starts at 1 after every initialisation; 2^40
 * messages last 34 years at one message per millisecond. */
#define SHM_EPOCH_SHIFT         (40U)
#define SHM_EPOCH_MAX           (0x00FFFFFFU)
#define SHM_COUNT_MASK          (0x000000FFFFFFFFFFULL)

/** Serialised protected header: magic, dataId, length, ctrLo, ctrHi. */
#define SHM_PROT_HDR_LEN        (20U)

/* ------------------------------------------------------------------------- */
/* Private (verified) image of a slot header                                 */
/* ------------------------------------------------------------------------- */
typedef struct
{
    uint32_t magic;
    uint32_t dataId;
    uint32_t length;
    uint32_t ctrLo;
    uint32_t ctrHi;
    uint32_t crc;
    uint32_t rsvd;
    uint8_t  mac[SHM_MAC_LEN];
} ShM_SlotHdrType;

/* ------------------------------------------------------------------------- */
/* Redundant variable helpers                                                */
/* ------------------------------------------------------------------------- */
static inline void ShM_Red32_Set(ShM_Red32Type *red, uint32_t value)
{
    red->v = value;
    red->n = ~value;
}

static inline bool ShM_Red32_Ok(const ShM_Red32Type *red)
{
    return (red->v == (uint32_t)(~red->n));
}

static inline void ShM_Red64_Set(ShM_Red64Type *red, uint64_t value)
{
    red->v = value;
    red->n = ~value;
}

static inline bool ShM_Red64_Ok(const ShM_Red64Type *red)
{
    return (red->v == (uint64_t)(~red->n));
}

static inline uint64_t ShM_Prv_HdrCounter(const ShM_SlotHdrType *hdr)
{
    return (((uint64_t)hdr->ctrHi) << 32U) | (uint64_t)hdr->ctrLo;
}

/* ------------------------------------------------------------------------- */
/* ShM_CfgChk                                                                */
/* ------------------------------------------------------------------------- */
/** @return SHM_E_OK if @p cfg satisfies all configuration rules, else SHM_E_CONFIG */
ShM_ReturnType ShM_CfgChk_Validate(const ShM_ConfigType *cfg);

/** @return CRC-32 over every configuration parameter of a validated @p cfg */
uint32_t ShM_CfgChk_Signature(const ShM_ConfigType *cfg);

/* ------------------------------------------------------------------------- */
/* ShM_Proto                                                                 */
/* ------------------------------------------------------------------------- */
/** Builds header, CRC and (if configured) MAC for a new message. */
ShM_ReturnType ShM_Proto_Protect(const ShM_ChannelCfgType *ch, uint64_t counter,
                                 const uint8_t *data, uint32_t length,
                                 ShM_SlotHdrType *hdr);

/** Verifies a private copy of header and payload. */
ShM_ReturnType ShM_Proto_Verify(const ShM_ChannelCfgType *ch, const ShM_SlotHdrType *hdr,
                                const uint8_t *data);

/** Copies header (except seqlock) and payload from private into shared memory. */
void ShM_Proto_StoreSlot(volatile uint32_t *slot, const ShM_SlotHdrType *hdr,
                         const uint8_t *data);

/** Copies the header (except seqlock) from shared into private memory. */
void ShM_Proto_LoadHeader(const volatile uint32_t *slot, ShM_SlotHdrType *hdr);

/** Copies @p length payload bytes from shared into private memory. */
void ShM_Proto_LoadPayload(const volatile uint32_t *slot, uint8_t *buffer, uint32_t length);

/* ------------------------------------------------------------------------- */
/* ShM_Chan                                                                  */
/* ------------------------------------------------------------------------- */
/**
 * Transmits one message. Pre-condition: writer context verified by caller.
 * @return SHM_E_OK, SHM_E_FULL, SHM_E_PROTOCOL, SHM_E_CRYPTO
 */
ShM_ReturnType ShM_Chan_Write(const ShM_ChannelCfgType *ch, const uint8_t *data,
                              uint32_t length);

/**
 * Takes a consistent private snapshot of the next message. The snapshot is
 * NOT yet verified. Pre-condition: reader context verified by caller,
 * buffer capacity >= ch->maxLen.
 * @return SHM_E_OK (snapshot taken), SHM_E_NO_NEW_DATA, SHM_E_BUSY, SHM_E_PROTOCOL
 */
ShM_ReturnType ShM_Chan_Fetch(const ShM_ChannelCfgType *ch, ShM_ReaderCtxType *ctx,
                              uint8_t *buffer, ShM_SlotHdrType *hdr);

#endif /* SHM_PRV_H */
