/**
 * @file    MemIf_Types.h
 * @brief   Memory Abstraction Interface - types shared by NvM, MemIf, Fee and Fls
 *          (SWS_MemoryAbstractionInterface chapter 8.2).
 */
#ifndef MEMIF_TYPES_H
#define MEMIF_TYPES_H

#include "Std_Types.h"

typedef enum {
    MEMIF_UNINIT        = 0x00,   /* module not initialised                      */
    MEMIF_IDLE          = 0x01,   /* no job pending                              */
    MEMIF_BUSY          = 0x02,   /* a job of the upper layer is being processed */
    MEMIF_BUSY_INTERNAL = 0x03    /* internal management (init scan, sector swap)*/
} MemIf_StatusType;

typedef enum {
    MEMIF_JOB_OK             = 0x00,
    MEMIF_JOB_FAILED         = 0x01,
    MEMIF_JOB_PENDING        = 0x02,
    MEMIF_JOB_CANCELED       = 0x03,
    MEMIF_BLOCK_INCONSISTENT = 0x04,   /* block corrupt or never written */
    MEMIF_BLOCK_INVALID      = 0x05    /* block invalidated on request   */
} MemIf_JobResultType;

typedef enum {
    MEMIF_MODE_SLOW = 0x00,
    MEMIF_MODE_FAST = 0x01
} MemIf_ModeType;

/** Device index addressing all configured devices (MemIf_GetStatus only). */
#define MEMIF_BROADCAST_ID            0xFFu

#endif /* MEMIF_TYPES_H */
