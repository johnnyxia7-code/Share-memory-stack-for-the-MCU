/**
 * @file    ShM_Types.h
 * @brief   Public data types of the Shared Memory Manager (ShM).
 *
 * Safety class : ASIL D (ISO 26262-6)      Security class : CAL 4 (ISO/SAE 21434)
 *
 * All status / state encodings use 32-bit code words with a pair-wise Hamming
 * distance >= 12. A single- or multi-bit upset (random hardware fault) or an
 * instruction-skip / data glitch (fault-injection attack) therefore cannot turn
 * one valid code into another valid code (SSR-012, CSR-011).
 */
#ifndef SHM_TYPES_H
#define SHM_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ------------------------------------------------------------------------- */
/* Return codes                                                              */
/* ------------------------------------------------------------------------- */
typedef uint32_t ShM_ReturnType;

/** Operation completed, data (if any) is verified and may be used. */
#define SHM_E_OK            ((ShM_ReturnType)0xAEF54030U)
/** State channel: no update since last read. Queue channel: queue empty. */
#define SHM_E_NO_NEW_DATA   ((ShM_ReturnType)0x39C83B6EU)
/** Queue channel: no free slot. Nothing was written. */
#define SHM_E_FULL          ((ShM_ReturnType)0xB749AEE1U)
/** No consistent snapshot within the configured number of retries. */
#define SHM_E_BUSY          ((ShM_ReturnType)0xCB75F476U)
/** Invalid parameter (NULL pointer, unknown channel, bad length). */
#define SHM_E_PARAM         ((ShM_ReturnType)0x457BBD2EU)
/** Module not initialised for the calling partition. */
#define SHM_E_UNINIT        ((ShM_ReturnType)0x33A5CF0BU)
/** Caller is not authorised for the requested operation. */
#define SHM_E_ACCESS        ((ShM_ReturnType)0x260AF502U)
/** Corruption / masquerade detected (magic, data id, length or CRC). */
#define SHM_E_INTEGRITY     ((ShM_ReturnType)0x83EA47BEU)
/** Message authentication code did not verify. */
#define SHM_E_AUTH          ((ShM_ReturnType)0x4B950419U)
/** Counter error: repetition / replay, loss or implausible jump. */
#define SHM_E_SEQUENCE      ((ShM_ReturnType)0x961CD9C9U)
/** No valid data received within the configured timeout. */
#define SHM_E_TIMEOUT       ((ShM_ReturnType)0x7426A9B2U)
/** Shared control data (index) is implausible. */
#define SHM_E_PROTOCOL      ((ShM_ReturnType)0xF1BAABDCU)
/** Cryptographic service not available / failed. */
#define SHM_E_CRYPTO        ((ShM_ReturnType)0x10D294ECU)
/** Module is in the latched FAULT state (fail-silent). */
#define SHM_E_FAULT         ((ShM_ReturnType)0x033FD2A1U)
/** Configuration rejected during initialisation. */
#define SHM_E_CONFIG        ((ShM_ReturnType)0xD8D2E10DU)

/* ------------------------------------------------------------------------- */
/* Identifiers                                                               */
/* ------------------------------------------------------------------------- */
typedef uint16_t ShM_ChannelIdType;
typedef uint8_t  ShM_PartitionIdType;

#define SHM_CHANNEL_NONE        ((ShM_ChannelIdType)0xFFFFU)
#define SHM_PARTITION_INVALID   ((ShM_PartitionIdType)0xFFU)

/* ------------------------------------------------------------------------- */
/* Module state (per partition)                                              */
/* ------------------------------------------------------------------------- */
typedef uint32_t ShM_StateType;

#define SHM_STATE_UNINIT    ((ShM_StateType)0x0FC75B67U)
#define SHM_STATE_RUN       ((ShM_StateType)0x6CA6644AU)
#define SHM_STATE_FAULT     ((ShM_StateType)0x869B1E0EU)

/* ------------------------------------------------------------------------- */
/* Reception state of a channel as seen by one reader                        */
/* ------------------------------------------------------------------------- */
typedef uint32_t ShM_ChannelStateType;

/** Nothing valid received since initialisation. */
#define SHM_CH_NO_DATA      ((ShM_ChannelStateType)0xFC3711C8U)
/** Last reception verified successfully and is within its timeout. */
#define SHM_CH_VALID        ((ShM_ChannelStateType)0x805721DBU)
/** Timeout supervision expired. */
#define SHM_CH_TIMEOUT      ((ShM_ChannelStateType)0xAAE4B3A6U)
/** Last reception was rejected (integrity, authenticity, sequence...). */
#define SHM_CH_ERROR        ((ShM_ChannelStateType)0x9A2064E9U)

/* ------------------------------------------------------------------------- */
/* Static channel properties                                                 */
/* ------------------------------------------------------------------------- */
typedef uint8_t ShM_ChannelKindType;
/** 1 writer / N readers, last-is-best, wait-free double buffer. */
#define SHM_KIND_STATE      ((ShM_ChannelKindType)0x53U)
/** 1 writer / 1 reader, FIFO with loss detection, lock-free ring. */
#define SHM_KIND_QUEUE      ((ShM_ChannelKindType)0xA6U)

typedef uint8_t ShM_SecLevelType;
/** Safety protection only: CRC-32 + data id + counter + timeout. */
#define SHM_SEC_CRC         ((ShM_SecLevelType)0xC3U)
/** Safety protection plus AES-128 CMAC authentication and anti-replay. */
#define SHM_SEC_MAC         ((ShM_SecLevelType)0x3CU)

typedef uint8_t ShM_AccessType;
#define SHM_ACCESS_RO       ((ShM_AccessType)0x5AU)
#define SHM_ACCESS_RW       ((ShM_AccessType)0xA5U)

/** Reaction of a partition when the cyclic read-back finds that its memory
 *  protection deviates from the configuration. */
typedef uint8_t ShM_ReactionType;
/** The deviation is reported; the partition keeps exchanging data, which is
 *  still verified end to end. */
#define SHM_REACTION_REPORT         ((ShM_ReactionType)0x69U)
/** The deviation is reported and the partition enters SHM_STATE_FAULT: it
 *  neither sends nor receives until the stack is initialised again. Its
 *  readers see a timeout and use their substitute values. */
#define SHM_REACTION_FAIL_SILENT    ((ShM_ReactionType)0x96U)

/* ------------------------------------------------------------------------- */
/* Events reported through ShM_Port_ReportEvent()                            */
/* The integrator maps them to Dem events and / or IdsM security events,     */
/* see docs/05_Safety_and_Security_Manual.md                                 */
/* ------------------------------------------------------------------------- */
typedef uint8_t ShM_EventType;

#define SHM_EVT_ACCESS_VIOLATION    ((ShM_EventType)1U)  /**< unauthorised caller            */
#define SHM_EVT_INTEGRITY           ((ShM_EventType)2U)  /**< magic / id / length / CRC      */
#define SHM_EVT_AUTH_FAIL           ((ShM_EventType)3U)  /**< MAC verification failed        */
#define SHM_EVT_REPLAY              ((ShM_EventType)4U)  /**< counter not increasing         */
#define SHM_EVT_SEQUENCE            ((ShM_EventType)5U)  /**< loss / implausible jump        */
#define SHM_EVT_TIMEOUT             ((ShM_EventType)6U)  /**< reception timeout              */
#define SHM_EVT_PROTOCOL            ((ShM_EventType)7U)  /**< implausible shared index       */
#define SHM_EVT_GUARD               ((ShM_EventType)8U)  /**< guard word destroyed           */
#define SHM_EVT_CTRL_SCRUB          ((ShM_EventType)9U)  /**< published index repaired       */
#define SHM_EVT_MEMPROT             ((ShM_EventType)10U) /**< MPU configuration deviates     */
#define SHM_EVT_CRYPTO              ((ShM_EventType)11U) /**< crypto service failure         */
#define SHM_EVT_INTERNAL_FAULT      ((ShM_EventType)12U) /**< FAULT state entered            */
#define SHM_EVT_COUNT               (13U)

/* ------------------------------------------------------------------------- */
/* Redundant storage of safety-critical private variables (SSR-012)          */
/* Invariant: n == ~v                                                        */
/* ------------------------------------------------------------------------- */
typedef struct
{
    uint32_t v;
    uint32_t n;
} ShM_Red32Type;

typedef struct
{
    uint64_t v;
    uint64_t n;
} ShM_Red64Type;

#endif /* SHM_TYPES_H */
