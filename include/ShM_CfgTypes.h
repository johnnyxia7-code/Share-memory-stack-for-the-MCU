/**
 * @file    ShM_CfgTypes.h
 * @brief   Configuration data model of the Shared Memory Manager (link-time).
 *
 * The configuration is a single constant object `ShM_Config` located in ROM.
 * There is no post-build pointer in RAM that could be corrupted or redirected
 * (SSR-011, CSR-013).
 */
#ifndef SHM_CFGTYPES_H
#define SHM_CFGTYPES_H

#include "ShM_Types.h"

/* ------------------------------------------------------------------------- */
/* Implementation limits (checked by ShM_Init)                               */
/* ------------------------------------------------------------------------- */
#define SHM_MAX_PARTITIONS      (16U)
#define SHM_MAX_CHANNELS        (64U)
#define SHM_MAX_READERS         (8U)
/** Keeps protected header + payload inside the HD=6 range of CRC-32/P4. */
#define SHM_MAX_PAYLOAD_LEN     (4000U)
#define SHM_MAX_QUEUE_DEPTH     (1024U)
#define SHM_MAX_READ_RETRIES    (16U)

/* ------------------------------------------------------------------------- */
/* Shared memory layout (unit: 32-bit words), see docs/02_Architecture.md    */
/* ------------------------------------------------------------------------- */
/** Slot header: seqlock, magic, dataId, length, ctrLo, ctrHi, crc, rsvd, mac[4]. */
#define SHM_SLOT_HDR_WORDS      (12U)
/** Guard word (low), index word, guard word (high). */
#define SHM_AREA_OVERHEAD_WORDS (3U)
/** Slots of a state channel (double buffer). */
#define SHM_STATE_SLOTS         (2U)

#define SHM_SLOT_WORDS(maxLen)  (SHM_SLOT_HDR_WORDS + (((uint32_t)(maxLen) + 3U) / 4U))

/** Size of the writer-owned area of a state channel. */
#define SHM_STATE_AREA_WORDS(maxLen) \
    (SHM_AREA_OVERHEAD_WORDS + (SHM_STATE_SLOTS * SHM_SLOT_WORDS(maxLen)))

/** Size of the writer-owned area of a queue channel. */
#define SHM_QUEUE_WAREA_WORDS(maxLen, depth) \
    (SHM_AREA_OVERHEAD_WORDS + ((uint32_t)(depth) * SHM_SLOT_WORDS(maxLen)))

/** Size of the reader-owned area of a queue channel. */
#define SHM_QUEUE_RAREA_WORDS   (SHM_AREA_OVERHEAD_WORDS)

/* ------------------------------------------------------------------------- */
/* Private endpoint contexts.                                                */
/* Each object must be linked into the private RAM of the owning partition.  */
/* ------------------------------------------------------------------------- */
typedef struct
{
    ShM_Red64Type counter;      /**< last transmitted sequence counter            */
    ShM_Red32Type index;        /**< state: active slot, queue: head (free run)   */
} ShM_WriterCtxType;

typedef struct
{
    ShM_Red64Type counter;      /**< last accepted sequence counter               */
    ShM_Red32Type index;        /**< queue: tail (free running), state: unused    */
    ShM_Red32Type lastRxTick;   /**< tick of last accepted reception              */
    ShM_Red32Type state;        /**< ShM_ChannelStateType                         */
} ShM_ReaderCtxType;

typedef struct
{
    ShM_Red32Type state;        /**< ShM_StateType                                */
    ShM_Red32Type cfgSignature; /**< CRC over the configuration taken at init     */
} ShM_PartitionStateType;

/* ------------------------------------------------------------------------- */
/* Configuration structures                                                  */
/* ------------------------------------------------------------------------- */
/** A contiguous, word aligned piece of shared RAM with a single owner. */
typedef struct
{
    volatile uint32_t *base;
    uint32_t           words;
} ShM_AreaType;

typedef struct
{
    ShM_PartitionIdType  partition;
    ShM_ReaderCtxType   *ctx;
} ShM_ReaderCfgType;

typedef struct
{
    uint32_t                 dataId;          /**< unique, non-zero, part of CRC and MAC  */
    ShM_ChannelKindType      kind;
    ShM_SecLevelType         sec;
    uint32_t                 maxLen;          /**< payload capacity in bytes              */
    uint32_t                 depth;           /**< state: 2, queue: slots, a power of two */
    uint32_t                 timeoutTicks;    /**< 0: timeout supervision disabled        */
    uint32_t                 maxDeltaCounter; /**< state: tolerated gap, 0: unlimited     */
    uint32_t                 maxReadRetries;  /**< state: snapshot attempts (>= 1)        */
    uint32_t                 keyId;           /**< key slot in the crypto service         */
    ShM_PartitionIdType      writer;
    ShM_WriterCtxType       *writerCtx;
    const ShM_ReaderCfgType *readers;
    uint32_t                 numReaders;
    ShM_AreaType             writerArea;      /**< writer: RW, readers: RO                */
    ShM_AreaType             readerArea;      /**< queue only. reader: RW, writer: RO     */
} ShM_ChannelCfgType;

typedef struct
{
    ShM_PartitionStateType *state;
    ShM_ReactionType        memProtReaction;  /**< SHM_REACTION_REPORT / _FAIL_SILENT */
} ShM_PartitionCfgType;

typedef struct
{
    const ShM_ChannelCfgType   *channels;
    uint32_t                    numChannels;
    const ShM_PartitionCfgType *partitions;
    uint32_t                    numPartitions;
} ShM_ConfigType;

/** The one and only configuration object (provided by ShM_Lcfg.c). */
extern const ShM_ConfigType ShM_Config;

#endif /* SHM_CFGTYPES_H */
