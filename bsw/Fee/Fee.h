/**
 * @file    Fee.h
 * @brief   Flash EEPROM Emulation (SWS_FlashEEPROMEmulation).
 *
 * Stores logical blocks in a log on top of the flash driver.  The flash area
 * is divided into two or more equally sized logical sectors; exactly one of
 * them is active and holds the newest copy of every block.
 *
 *   sector  := info field | active marker | record*
 *   record  := header (start, type, block number, length, data CRC, header CRC)
 *              | data | commit marker
 *
 * A write appends a record to the active sector; the commit marker is written
 * last, so a record without it (power loss) is ignored and the previous copy
 * of the block stays valid.  When the active sector is full, the newest
 * record of every block is copied to the next sector, which becomes active
 * only when its marker has been written.  All fields are padded to the
 * virtual page size and every page is programmed exactly once after an erase,
 * which makes the layout usable on flash devices with ECC.
 *
 * The block index is kept in RAM and rebuilt by Fee_MainFunction() after
 * Fee_Init(); until then the module reports MEMIF_BUSY_INTERNAL and executes
 * accepted jobs as soon as the scan has finished.
 *
 * Behaviour on flash faults:
 *   - A failed or cancelled write leaves the active sector untrusted: the
 *     next write first moves the store to a fresh sector.
 *   - A damaged record header found by the scan costs that record only; the
 *     records behind it are found by searching the sector page by page.  The
 *     block then falls back to an older copy in the same sector, if any.
 *   - If a sector header cannot be read at start-up, all jobs of this power
 *     cycle fail and the flash is not modified.
 *   - A record that cannot be read during a sector swap fails the swap; when
 *     the retry fails on the same record, that block is given up.
 */
#ifndef FEE_H
#define FEE_H

#include "Std_Types.h"
#include "MemIf_Types.h"
#include "Fls.h"

#define FEE_VENDOR_ID                     STD_VENDOR_ID
#define FEE_MODULE_ID                     21u
#define FEE_SW_MAJOR_VERSION              1u
#define FEE_SW_MINOR_VERSION              0u
#define FEE_SW_PATCH_VERSION              0u

/* Service IDs */
#define FEE_SID_INIT                      0x00u
#define FEE_SID_SET_MODE                  0x01u
#define FEE_SID_READ                      0x02u
#define FEE_SID_WRITE                     0x03u
#define FEE_SID_CANCEL                    0x04u
#define FEE_SID_GET_STATUS                0x05u
#define FEE_SID_GET_JOB_RESULT            0x06u
#define FEE_SID_INVALIDATE_BLOCK          0x07u
#define FEE_SID_GET_VERSION_INFO          0x08u
#define FEE_SID_ERASE_IMMEDIATE_BLOCK     0x09u
#define FEE_SID_JOB_END_NOTIFICATION      0x10u
#define FEE_SID_JOB_ERROR_NOTIFICATION    0x11u
#define FEE_SID_MAIN_FUNCTION             0x12u

/* Development errors */
#define FEE_E_UNINIT                      0x01u
#define FEE_E_INVALID_BLOCK_NO            0x02u
#define FEE_E_INVALID_BLOCK_OFS           0x03u
#define FEE_E_PARAM_POINTER               0x04u
#define FEE_E_INVALID_BLOCK_LEN           0x05u
#define FEE_E_INIT_FAILED                 0x09u

/* Runtime errors */
#define FEE_E_BUSY                        0x06u
#define FEE_E_INVALID_CANCEL              0x08u

typedef void (*Fee_NotificationFnType)(void);

/** One logical block (FeeBlockConfiguration). */
typedef struct {
    uint16  BlockNumber;       /* 1 .. 0xFFFE, unique                                   */
    uint16  BlockSize;         /* bytes, > 0                                            */
    boolean ImmediateData;     /* space is reserved so a write never waits for a swap   */
} Fee_BlockConfigType;

/** One logical sector: a range of the flash driver that consists of whole flash sectors. */
typedef struct {
    Fls_AddressType StartAddress;
    Fls_LengthType  Size;
} Fee_SectorConfigType;

typedef struct Fee_ConfigType_s {
    const Fee_BlockConfigType*  Blocks;
    uint16                      NumBlocks;                /* <= FEE_MAX_BLOCKS                    */
    const Fee_SectorConfigType* Sectors;                  /* all of the same size                 */
    uint8                       NumSectors;               /* >= 2                                 */
    uint16                      VirtualPageSize;          /* multiple of the flash page size      */
    Fee_NotificationFnType      NvmJobEndNotification;    /* may be NULL_PTR (polling)            */
    Fee_NotificationFnType      NvmJobErrorNotification;  /* may be NULL_PTR (polling)            */
} Fee_ConfigType;

/**
 * Checks the configuration and starts the scan of the flash content.  One
 * active sector must be able to hold one record of every block, one further
 * record of the largest block and one record of every immediate block;
 * otherwise FEE_E_INIT_FAILED is reported and the module stays uninitialised.
 */
void Fee_Init(const Fee_ConfigType* ConfigPtr);
void Fee_SetMode(MemIf_ModeType Mode);
/**
 * Reads @p Length bytes at @p BlockOffset of the block.  Job result:
 * MEMIF_BLOCK_INVALID if the block was invalidated, MEMIF_BLOCK_INCONSISTENT
 * if it was never written or its checksum does not match.
 */
Std_ReturnType Fee_Read(uint16 BlockNumber, uint16 BlockOffset, uint8* DataBufferPtr, uint16 Length);
/** Writes the whole block; the buffer must stay valid until the job has finished. */
Std_ReturnType Fee_Write(uint16 BlockNumber, const uint8* DataBufferPtr);
void Fee_Cancel(void);
MemIf_StatusType Fee_GetStatus(void);
MemIf_JobResultType Fee_GetJobResult(void);
Std_ReturnType Fee_InvalidateBlock(uint16 BlockNumber);
/** Marks an immediate block as erased; it then reads as MEMIF_BLOCK_INVALID. */
Std_ReturnType Fee_EraseImmediateBlock(uint16 BlockNumber);
void Fee_MainFunction(void);
void Fee_GetVersionInfo(Std_VersionInfoType* VersionInfoPtr);

#endif /* FEE_H */
