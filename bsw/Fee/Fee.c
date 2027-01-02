/**
 * @file    Fee.c
 * @brief   Flash EEPROM Emulation implementation.
 *
 * The module is a state machine around asynchronous flash driver jobs.
 * Fee_Step() starts the flash job of the current step, Fee_OnFlsDone()
 * evaluates its result and selects the next step.  Both run from
 * Fee_MainFunction() (polling) and from the flash driver notifications.
 */
#include <string.h>

#include "Fee.h"
#include "Fee_Cbk.h"
#include "Fee_Cfg.h"
#include "SchM_Fee.h"
#include "Det.h"

#if (FEE_DEV_ERROR_DETECT == STD_ON)
#define FEE_DET_REPORT(api, err)    (void)Det_ReportError(FEE_MODULE_ID, 0u, (api), (err))
#else
#define FEE_DET_REPORT(api, err)
#endif
#define FEE_RUNTIME_ERROR(api, err) (void)Det_ReportRuntimeError(FEE_MODULE_ID, 0u, (api), (err))

/* ------------------------------------------------------------------------- */
/* On-flash layout                                                            */
/* ------------------------------------------------------------------------- */

/* Sector info field: magic(4) version(1) reserved(1) page size(2) sequence(4) crc(2) */
#define FEE_INFO_BYTES              14u
#define FEE_LAYOUT_VERSION          0x01u
/* Sector active marker */
#define FEE_ACTIVE_BYTES            4u
/* Record header: start(1) type(1) block number(2) length(2) data crc(2) reserved(2) crc(2) */
#define FEE_REC_HDR_BYTES           12u
#define FEE_REC_START               0x52u
#define FEE_REC_TYPE_DATA           0x01u
#define FEE_REC_TYPE_INVALID        0x02u
/* Record commit marker */
#define FEE_COMMIT_BYTES            4u

#define FEE_CRC_INIT                0xFFFFu

/* Number of times a failed flash read is repeated during the start-up scan. */
#ifndef FEE_STARTUP_READ_RETRIES
#define FEE_STARTUP_READ_RETRIES    3u
#endif
#define FEE_NO_SECTOR               0xFFu
#define FEE_NO_BLOCK                0xFFFFu

static const uint8 Fee_InfoMagic[4]    = { 0x46u, 0x45u, 0x45u, 0x53u };   /* "FEES" */
static const uint8 Fee_ActiveMarker[4] = { 0x41u, 0x43u, 0x54u, 0x56u };   /* "ACTV" */
static const uint8 Fee_CommitMarker[4] = { 0x43u, 0x4Du, 0x54u, 0x21u };   /* "CMT!" */

/* ------------------------------------------------------------------------- */
/* State                                                                      */
/* ------------------------------------------------------------------------- */

typedef enum {
    FEE_STEP_IDLE = 0,
    /* start-up: find the active sector and rebuild the block index */
    FEE_STEP_INIT_SECTOR,
    FEE_STEP_SCAN_CHUNK,
    FEE_STEP_SCAN_COMMIT,
    /* job steps (everything from here on belongs to a job of the upper layer) */
    FEE_STEP_READ_VERIFY,
    FEE_STEP_READ_DATA,
    FEE_STEP_WRITE_HDR,
    FEE_STEP_WRITE_DATA,
    FEE_STEP_WRITE_TAIL,
    FEE_STEP_WRITE_COMMIT,
    FEE_STEP_SWAP_ERASE,
    FEE_STEP_SWAP_INFO,
    FEE_STEP_SWAP_NEXT,
    FEE_STEP_SWAP_REC_HDR,
    FEE_STEP_SWAP_REC_READ,
    FEE_STEP_SWAP_REC_WRITE,
    FEE_STEP_SWAP_REC_COMMIT,
    FEE_STEP_SWAP_ACTIVE
} Fee_StepType;

typedef enum {
    FEE_JOB_NONE = 0,
    FEE_JOB_READ,
    FEE_JOB_WRITE,
    FEE_JOB_INVALIDATE
} Fee_JobKindType;

#define FEE_BLOCK_NONE              0u      /* no committed record found */
#define FEE_BLOCK_VALID             1u
#define FEE_BLOCK_INVALIDATED       2u

typedef struct {
    Fls_AddressType RecordAddress;          /* flash address of the record header */
    uint16          DataCrc;
    uint8           State;
} Fee_BlockStateType;

typedef struct {
    Fee_JobKindType Kind;
    uint16          BlockIndex;
    uint16          Offset;
    uint16          Length;
    uint16          DataCrc;
    uint8*          ReadPtr;
    const uint8*    WritePtr;
} Fee_JobType;

static const Fee_ConfigType* Fee_ConfigPtr;
static boolean               Fee_Initialized;
static boolean               Fee_InitFailed;      /* flash not readable at start-up        */
static Fee_StepType          Fee_StepState;
static boolean               Fee_FlsPending;      /* waiting for a flash driver job        */
static MemIf_JobResultType   Fee_JobResult = MEMIF_JOB_OK;
static boolean               Fee_JobPending;
static boolean               Fee_JobSwapped;      /* the job already triggered a swap      */
static Fee_JobType           Fee_Job;

static Fee_BlockStateType    Fee_Index[FEE_MAX_BLOCKS];
static uint8                 Fee_Work[FEE_WORK_BUFFER_SIZE];

/* Geometry derived from the configuration */
static uint32                Fee_PageSize;
static uint32                Fee_SectorSize;
static uint32                Fee_InfoSpan;
static uint32                Fee_SectorHdrSpan;
static uint32                Fee_RecHdrSpan;
static uint32                Fee_CommitSpan;
static uint32                Fee_CopyChunk;
static uint32                Fee_ImmediateReserve;

/* Active sector */
static uint8                 Fee_ActiveSector;
static uint32                Fee_ActiveSeq;
static uint32                Fee_WriteOffset;     /* next free offset in the active sector */
static boolean               Fee_NeedSwap;        /* tail of the active sector is unusable */

/* Start-up scan */
static uint8                 Fee_ScanSector;
static uint32                Fee_ScanOffset;
static uint32                Fee_ScanChunk;
static uint8                 Fee_ReadRetries;
static boolean               Fee_Resync;          /* searching behind a damaged area       */
static uint16                Fee_PendBlockNumber;
static uint16                Fee_PendLength;
static uint16                Fee_PendCrc;
static uint8                 Fee_PendType;
static uint32                Fee_PendSpan;

/* Read job */
static uint32                Fee_VerifyDone;
static uint16                Fee_VerifyCrc;
static uint32                Fee_VerifyChunk;

/* Sector swap */
static uint8                 Fee_SwapTarget;
static uint16                Fee_SwapBlock;
static uint32                Fee_SwapOffset;
static uint32                Fee_SwapDone;
static uint32                Fee_SwapChunk;
static uint16                Fee_SwapBadBlock;    /* block whose data could not be read last time */

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static uint32 Fee_Align(uint32 Length)
{
    return ((Length + Fee_PageSize - 1u) / Fee_PageSize) * Fee_PageSize;
}

static uint32 Fee_RecordSpan(uint32 DataLength)
{
    return Fee_RecHdrSpan + Fee_Align(DataLength) + Fee_CommitSpan;
}

/* CRC-16 CCITT-FALSE, continued from Start. */
static uint16 Fee_Crc16(uint16 Start, const uint8* Data, uint32 Length)
{
    uint16 Crc = Start;
    uint32 i;
    uint8  bit;

    for (i = 0u; i < Length; i++) {
        Crc ^= (uint16)((uint16)Data[i] << 8u);
        for (bit = 0u; bit < 8u; bit++) {
            if ((Crc & 0x8000u) != 0u) {
                Crc = (uint16)((uint16)(Crc << 1u) ^ 0x1021u);
            } else {
                Crc = (uint16)(Crc << 1u);
            }
        }
    }
    return Crc;
}

static void Fee_Put16(uint8* Buffer, uint16 Value)
{
    Buffer[0] = (uint8)(Value >> 8u);
    Buffer[1] = (uint8)Value;
}

static uint16 Fee_Get16(const uint8* Buffer)
{
    return (uint16)(((uint16)Buffer[0] << 8u) | Buffer[1]);
}

static void Fee_Put32(uint8* Buffer, uint32 Value)
{
    Buffer[0] = (uint8)(Value >> 24u);
    Buffer[1] = (uint8)(Value >> 16u);
    Buffer[2] = (uint8)(Value >> 8u);
    Buffer[3] = (uint8)Value;
}

static uint32 Fee_Get32(const uint8* Buffer)
{
    return ((uint32)Buffer[0] << 24u) | ((uint32)Buffer[1] << 16u) | ((uint32)Buffer[2] << 8u) | Buffer[3];
}

static boolean Fee_IsBlank(const uint8* Buffer, uint32 Length)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint32 i;

    for (i = 0u; (retDone == FALSE) && (i < Length); i++) {
        if (Buffer[i] != FLS_ERASED_VALUE) {
            retVal = FALSE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = TRUE;
    }

    return retVal;
}

static uint16 Fee_FindBlock(uint16 BlockNumber)
{
    uint16 retVal;
    boolean retDone = FALSE;
    uint16 i;

    for (i = 0u; (retDone == FALSE) && (i < Fee_ConfigPtr->NumBlocks); i++) {
        if (Fee_ConfigPtr->Blocks[i].BlockNumber == BlockNumber) {
            retVal = i;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FEE_NO_BLOCK;
    }

    return retVal;
}

static Fls_AddressType Fee_SectorStart(uint8 Sector)
{
    return Fee_ConfigPtr->Sectors[Sector].StartAddress;
}

/* Data length stored in the record of a block in the given state. */
static uint16 Fee_StoredLength(uint16 BlockIndex)
{
    return (Fee_Index[BlockIndex].State == FEE_BLOCK_VALID) ? Fee_ConfigPtr->Blocks[BlockIndex].BlockSize : 0u;
}

static void Fee_BuildInfo(uint8* Buffer, uint32 Sequence)
{
    (void)memset(Buffer, FLS_ERASED_VALUE, (size_t)Fee_InfoSpan);
    (void)memcpy(Buffer, Fee_InfoMagic, sizeof(Fee_InfoMagic));
    Buffer[4] = FEE_LAYOUT_VERSION;
    Buffer[5] = 0x00u;
    Fee_Put16(&Buffer[6], (uint16)Fee_PageSize);
    Fee_Put32(&Buffer[8], Sequence);
    Fee_Put16(&Buffer[12], Fee_Crc16(FEE_CRC_INIT, Buffer, 12u));
}

/* Returns TRUE and the sequence number if the buffer holds the header of an active sector. */
static boolean Fee_ParseSectorHeader(const uint8* Buffer, uint32* Sequence)
{
    boolean retVal;

    if ((memcmp(Buffer, Fee_InfoMagic, sizeof(Fee_InfoMagic)) != 0) ||
        (Buffer[4] != FEE_LAYOUT_VERSION) ||
        (Fee_Get16(&Buffer[6]) != (uint16)Fee_PageSize) ||
        (Fee_Get16(&Buffer[12]) != Fee_Crc16(FEE_CRC_INIT, Buffer, 12u)) ||
        (memcmp(&Buffer[Fee_InfoSpan], Fee_ActiveMarker, sizeof(Fee_ActiveMarker)) != 0)) {
        retVal = FALSE;
    } else {
        *Sequence = Fee_Get32(&Buffer[8]);
        retVal = TRUE;
    }

    return retVal;
}

static void Fee_BuildRecordHeader(uint8* Buffer, uint8 Type, uint16 BlockNumber, uint16 Length, uint16 DataCrc)
{
    (void)memset(Buffer, FLS_ERASED_VALUE, (size_t)Fee_RecHdrSpan);
    Buffer[0] = FEE_REC_START;
    Buffer[1] = Type;
    Fee_Put16(&Buffer[2], BlockNumber);
    Fee_Put16(&Buffer[4], Length);
    Fee_Put16(&Buffer[6], DataCrc);
    Buffer[8] = 0x00u;
    Buffer[9] = 0x00u;
    Fee_Put16(&Buffer[10], Fee_Crc16(FEE_CRC_INIT, Buffer, 10u));
}

static boolean Fee_ParseRecordHeader(const uint8* Buffer, uint8* Type, uint16* BlockNumber, uint16* Length,
                                     uint16* DataCrc)
{
    boolean retVal;

    if ((Buffer[0] != FEE_REC_START) ||
        ((Buffer[1] != FEE_REC_TYPE_DATA) && (Buffer[1] != FEE_REC_TYPE_INVALID)) ||
        (Fee_Get16(&Buffer[10]) != Fee_Crc16(FEE_CRC_INIT, Buffer, 10u))) {
        retVal = FALSE;
    } else {
        *Type        = Buffer[1];
        *BlockNumber = Fee_Get16(&Buffer[2]);
        *Length      = (Buffer[1] == FEE_REC_TYPE_DATA) ? Fee_Get16(&Buffer[4]) : 0u;
        *DataCrc     = Fee_Get16(&Buffer[6]);
        retVal = TRUE;
    }

    return retVal;
}

static void Fee_BuildMarker(uint8* Buffer, const uint8* Marker, uint32 Span)
{
    (void)memset(Buffer, FLS_ERASED_VALUE, (size_t)Span);
    (void)memcpy(Buffer, Marker, 4u);
}

static boolean Fee_IsConfigValid(const Fee_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->Blocks == NULL_PTR) || (ConfigPtr->Sectors == NULL_PTR) ||
        (ConfigPtr->NumBlocks == 0u) || (ConfigPtr->NumBlocks > FEE_MAX_BLOCKS) ||
        (ConfigPtr->NumSectors < 2u) || (ConfigPtr->NumSectors == FEE_NO_SECTOR) ||
        (ConfigPtr->VirtualPageSize == 0u)) {
        retVal = FALSE;
    } else {
        uint32 page;
        uint32 hdrSpan;
        uint32 commitSpan;
        uint32 sectorHdrSpan;

        page          = ConfigPtr->VirtualPageSize;
        hdrSpan       = ((FEE_REC_HDR_BYTES + page - 1u) / page) * page;
        commitSpan    = ((FEE_COMMIT_BYTES + page - 1u) / page) * page;
        sectorHdrSpan = (((FEE_INFO_BYTES + page - 1u) / page) * page) + (((FEE_ACTIVE_BYTES + page - 1u) / page) * page);

        /* The work buffer must hold a sector header, the smallest record and one page. */
        if ((FEE_WORK_BUFFER_SIZE < sectorHdrSpan) || (FEE_WORK_BUFFER_SIZE < (hdrSpan + commitSpan)) ||
            (FEE_WORK_BUFFER_SIZE < page)) {
            retVal = FALSE;
        } else {
            uint16 i;

            for (i = 1u; (retDone == FALSE) && (i < ConfigPtr->NumSectors); i++) {
                if (ConfigPtr->Sectors[i].Size != ConfigPtr->Sectors[0].Size) {
                    retVal = FALSE;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                if ((ConfigPtr->Sectors[0].Size % page) != 0u) {
                    retVal = FALSE;
                } else {
                    uint32 used;
                    uint32 largest = 0u;
                    uint32 reserve = 0u;
                    uint16 k;

                    used = sectorHdrSpan;
                    for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumBlocks); i++) {
                        const Fee_BlockConfigType* block = &ConfigPtr->Blocks[i];
                        uint32 span = hdrSpan + ((((uint32)block->BlockSize + page - 1u) / page) * page) + commitSpan;

                        if ((block->BlockNumber == 0u) || (block->BlockNumber == FEE_NO_BLOCK) || (block->BlockSize == 0u)) {
                            retVal = FALSE;
                            retDone = TRUE;
                        } else {
                            for (k = 0u; (retDone == FALSE) && (k < i); k++) {
                                if (ConfigPtr->Blocks[k].BlockNumber == block->BlockNumber) {
                                    retVal = FALSE;
                                    retDone = TRUE;
                                }
                            }
                            if (retDone == FALSE) {
                                used += span;
                                if (span > largest) {
                                    largest = span;
                                }
                                if (block->ImmediateData == TRUE) {
                                    reserve += span;
                                }
                            }
                        }
                    }
                    if (retDone == FALSE) {
                        retVal = (boolean)((used + largest + reserve) <= ConfigPtr->Sectors[0].Size);
                    }
                }
            }
        }
    }

    return retVal;
}

/* Starts tracking a flash driver job; a rejected request counts as a failed job. */
static void Fee_OnFlsDone(MemIf_JobResultType Result);

static void Fee_Await(Std_ReturnType Accepted)
{
    if (Accepted == E_OK) {
        Fee_FlsPending = TRUE;
    } else {
        Fee_OnFlsDone(MEMIF_JOB_FAILED);
    }
}

static void Fee_FinishJob(MemIf_JobResultType Result)
{
    Fee_NotificationFnType notification;

    SchM_Enter_Fee_FEE_EXCLUSIVE_AREA_0();
    Fee_StepState  = FEE_STEP_IDLE;
    Fee_Job.Kind   = FEE_JOB_NONE;
    Fee_JobResult  = Result;
    Fee_JobPending = FALSE;
    SchM_Exit_Fee_FEE_EXCLUSIVE_AREA_0();

    notification = (Result == MEMIF_JOB_OK) ? Fee_ConfigPtr->NvmJobEndNotification
                                            : Fee_ConfigPtr->NvmJobErrorNotification;
    if (notification != NULL_PTR) {
        notification();
    }
}

/* ------------------------------------------------------------------------- */
/* Start-up scan                                                              */
/* ------------------------------------------------------------------------- */

static void Fee_EndScan(void)
{
    Fee_WriteOffset = Fee_ScanOffset;
    Fee_StepState   = FEE_STEP_IDLE;
}

static void Fee_RegisterRecord(uint16 BlockNumber, uint8 Type, uint16 Length, uint16 DataCrc,
                               Fls_AddressType RecordAddress, boolean Committed)
{
    boolean retDone = FALSE;
    uint16 index = Fee_FindBlock(BlockNumber);

    if ((Committed == FALSE) || (index == FEE_NO_BLOCK)) {
        /* torn write or a block that is no longer configured */
    } else {
        if (Type == FEE_REC_TYPE_DATA) {
            if (Length != Fee_ConfigPtr->Blocks[index].BlockSize) {
                /* written by a configuration with another block size */
                retDone = TRUE;
            } else {
                Fee_Index[index].State = FEE_BLOCK_VALID;
            }
        } else {
            Fee_Index[index].State = FEE_BLOCK_INVALIDATED;
        }
        if (retDone == FALSE) {
            Fee_Index[index].RecordAddress = RecordAddress;
            Fee_Index[index].DataCrc       = DataCrc;
        }
    }
}

/* Evaluates the records held in the work buffer (read at Fee_ScanOffset). */
static void Fee_ParseChunk(uint32 ChunkLength)
{
    boolean retDone = FALSE;
    uint32 pos = 0u;

    while (retDone == FALSE) {
        const uint8* header;
        uint8  type;
        uint16 blockNumber;
        uint16 length;
        uint16 dataCrc;
        uint32 span;
        uint32 commitPos;

        if ((Fee_SectorSize - Fee_ScanOffset) < (Fee_RecHdrSpan + Fee_CommitSpan)) {
            Fee_EndScan();                          /* no room for another record */
            retDone = TRUE;
        } else if ((pos + FEE_REC_HDR_BYTES) > ChunkLength) {
            Fee_StepState = FEE_STEP_SCAN_CHUNK;    /* continue with the next chunk */
            retDone = TRUE;
        } else {
            header = &Fee_Work[pos];
            if (Fee_IsBlank(header, FEE_REC_HDR_BYTES) == TRUE) {
                if (Fee_Resync == FALSE) {
                    Fee_EndScan();                      /* end of the log */
                    retDone = TRUE;
                } else {
                    pos            += Fee_PageSize;         /* keep searching behind a damaged area */
                    Fee_ScanOffset += Fee_PageSize;
                    continue;
                }
            }
            if (retDone == FALSE) {
                span = 0u;
                if (Fee_ParseRecordHeader(header, &type, &blockNumber, &length, &dataCrc) == TRUE) {
                    span = Fee_RecordSpan(length);
                }
                if ((span == 0u) || (span > (Fee_SectorSize - Fee_ScanOffset))) {
                    /* Not a record header (torn write or damaged flash).  The rest of the
                     * sector is searched page by page for further records and the next
                     * write moves the store to a fresh sector.                           */
                    Fee_NeedSwap    = TRUE;
                    Fee_Resync      = TRUE;
                    pos            += Fee_PageSize;
                    Fee_ScanOffset += Fee_PageSize;
                    continue;
                }
                commitPos = (pos + span) - Fee_CommitSpan;
                if ((commitPos + FEE_COMMIT_BYTES) > ChunkLength) {
                    /* The commit marker lies behind the chunk: fetch it separately. */
                    Fee_PendBlockNumber = blockNumber;
                    Fee_PendType        = type;
                    Fee_PendLength      = length;
                    Fee_PendCrc         = dataCrc;
                    Fee_PendSpan        = span;
                    Fee_StepState       = FEE_STEP_SCAN_COMMIT;
                    retDone = TRUE;
                } else {
                    Fee_RegisterRecord(blockNumber, type, length, dataCrc,
                                       Fee_SectorStart(Fee_ActiveSector) + Fee_ScanOffset,
                                       (boolean)(memcmp(&Fee_Work[commitPos], Fee_CommitMarker, FEE_COMMIT_BYTES) == 0));
                    pos            += span;
                    Fee_ScanOffset += span;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Jobs                                                                       */
/* ------------------------------------------------------------------------- */

/* Decides whether the record of the write job fits or a sector swap is needed first. */
static void Fee_BeginWrite(void)
{
    const Fee_BlockConfigType* block = &Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex];
    uint32 span = Fee_RecordSpan((Fee_Job.Kind == FEE_JOB_WRITE) ? block->BlockSize : 0u);
    uint32 need = span;

    if ((Fee_JobSwapped == FALSE) && (block->ImmediateData == FALSE)) {
        need += Fee_ImmediateReserve;       /* keep room for the immediate blocks */
    }
    if ((Fee_ActiveSector != FEE_NO_SECTOR) && (Fee_NeedSwap == FALSE) &&
        (Fee_WriteOffset <= Fee_SectorSize) && (need <= (Fee_SectorSize - Fee_WriteOffset))) {
        Fee_StepState = FEE_STEP_WRITE_HDR;
    } else if (Fee_JobSwapped == TRUE) {
        Fee_FinishJob(MEMIF_JOB_FAILED);    /* does not fit even into a fresh sector */
    } else {
        Fee_SwapTarget = (Fee_ActiveSector == FEE_NO_SECTOR)
                             ? 0u
                             : (uint8)((Fee_ActiveSector + 1u) % Fee_ConfigPtr->NumSectors);
        Fee_StepState  = FEE_STEP_SWAP_ERASE;
    }
}

static void Fee_StartJob(void)
{
    const Fee_BlockConfigType* block = &Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex];
    const Fee_BlockStateType*  state = &Fee_Index[Fee_Job.BlockIndex];

    if (Fee_InitFailed == TRUE) {
        Fee_FinishJob(MEMIF_JOB_FAILED);
    } else {
        switch (Fee_Job.Kind) {
        case FEE_JOB_READ:
            if (state->State == FEE_BLOCK_NONE) {
                Fee_FinishJob(MEMIF_BLOCK_INCONSISTENT);
            } else if (state->State == FEE_BLOCK_INVALIDATED) {
                Fee_FinishJob(MEMIF_BLOCK_INVALID);
            } else if ((Fee_Job.Offset == 0u) && (Fee_Job.Length == block->BlockSize)) {
                Fee_StepState = FEE_STEP_READ_DATA;     /* checksum is verified on the caller's buffer */
            } else {
                Fee_VerifyDone = 0u;
                Fee_VerifyCrc  = FEE_CRC_INIT;
                Fee_StepState  = FEE_STEP_READ_VERIFY;
            }
            break;
        case FEE_JOB_WRITE:
            Fee_Job.DataCrc = Fee_Crc16(FEE_CRC_INIT, Fee_Job.WritePtr, block->BlockSize);
            Fee_BeginWrite();
            break;
        case FEE_JOB_INVALIDATE:
            if (state->State == FEE_BLOCK_INVALIDATED) {
                Fee_FinishJob(MEMIF_JOB_OK);            /* nothing to do */
            } else {
                Fee_Job.DataCrc = 0u;
                Fee_BeginWrite();
            }
            break;
        default:
            Fee_FinishJob(MEMIF_JOB_FAILED);
            break;
        }
    }
}

/* Makes the swap target the active sector and moves the index to the copied records. */
static void Fee_CommitSwap(void)
{
    uint32 offset = Fee_SectorHdrSpan;
    uint16 i;

    for (i = 0u; i < Fee_ConfigPtr->NumBlocks; i++) {
        if (Fee_Index[i].State != FEE_BLOCK_NONE) {
            Fee_Index[i].RecordAddress = Fee_SectorStart(Fee_SwapTarget) + offset;
            offset += Fee_RecordSpan(Fee_StoredLength(i));
        }
    }
    Fee_ActiveSeq    = (Fee_ActiveSector == FEE_NO_SECTOR) ? 1u : (Fee_ActiveSeq + 1u);
    Fee_ActiveSector = Fee_SwapTarget;
    Fee_WriteOffset  = offset;
    Fee_NeedSwap     = FALSE;
    Fee_JobSwapped   = TRUE;
    Fee_SwapBadBlock = FEE_NO_BLOCK;
}

/* ------------------------------------------------------------------------- */
/* State machine                                                              */
/* ------------------------------------------------------------------------- */

/* Starts the flash job of the current step.  Returns FALSE if nothing can be done right now. */
static boolean Fee_Step(void)
{
    boolean retVal;
    Fls_AddressType active = (Fee_ActiveSector != FEE_NO_SECTOR) ? Fee_SectorStart(Fee_ActiveSector) : 0u;
    Fls_AddressType target = Fee_SectorStart(Fee_SwapTarget);
    uint32 length;

    if (Fee_StepState == FEE_STEP_IDLE) {
        if (Fee_JobPending == FALSE) {
            retVal = FALSE;
        } else {
            Fee_StartJob();
            retVal = TRUE;
        }
    } else if (Fee_StepState == FEE_STEP_SWAP_NEXT) {
        while ((Fee_SwapBlock < Fee_ConfigPtr->NumBlocks) && (Fee_Index[Fee_SwapBlock].State == FEE_BLOCK_NONE)) {
            Fee_SwapBlock++;
        }
        Fee_StepState = (Fee_SwapBlock < Fee_ConfigPtr->NumBlocks) ? FEE_STEP_SWAP_REC_HDR : FEE_STEP_SWAP_ACTIVE;
        retVal = TRUE;
    } else if (Fls_GetStatus() != MEMIF_IDLE) {
        retVal = FALSE;       /* the flash driver is not available yet: try again later */
    } else {
        switch (Fee_StepState) {
        case FEE_STEP_INIT_SECTOR:
            Fee_Await(Fls_Read(Fee_SectorStart(Fee_ScanSector), Fee_Work, Fee_SectorHdrSpan));
            break;

        case FEE_STEP_SCAN_CHUNK:
            length = Fee_SectorSize - Fee_ScanOffset;
            if (length < (Fee_RecHdrSpan + Fee_CommitSpan)) {
                Fee_EndScan();
                break;
            }
            if (length > FEE_WORK_BUFFER_SIZE) {
                length = FEE_WORK_BUFFER_SIZE;
            }
            Fee_ScanChunk = length;
            Fee_Await(Fls_Read(active + Fee_ScanOffset, Fee_Work, length));
            break;

        case FEE_STEP_SCAN_COMMIT:
            Fee_Await(Fls_Read((active + Fee_ScanOffset + Fee_PendSpan) - Fee_CommitSpan, Fee_Work, FEE_COMMIT_BYTES));
            break;

        case FEE_STEP_READ_VERIFY:
            length = (uint32)Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockSize - Fee_VerifyDone;
            if (length > FEE_WORK_BUFFER_SIZE) {
                length = FEE_WORK_BUFFER_SIZE;
            }
            Fee_VerifyChunk = length;
            Fee_Await(Fls_Read(Fee_Index[Fee_Job.BlockIndex].RecordAddress + Fee_RecHdrSpan + Fee_VerifyDone,
                               Fee_Work, length));
            break;

        case FEE_STEP_READ_DATA:
            Fee_Await(Fls_Read(Fee_Index[Fee_Job.BlockIndex].RecordAddress + Fee_RecHdrSpan + Fee_Job.Offset,
                               Fee_Job.ReadPtr, Fee_Job.Length));
            break;

        case FEE_STEP_WRITE_HDR:
            if (Fee_Job.Kind == FEE_JOB_WRITE) {
                Fee_BuildRecordHeader(Fee_Work, FEE_REC_TYPE_DATA, Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockNumber,
                                      Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockSize, Fee_Job.DataCrc);
            } else {
                Fee_BuildRecordHeader(Fee_Work, FEE_REC_TYPE_INVALID,
                                      Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockNumber, 0u, 0u);
            }
            Fee_Await(Fls_Write(active + Fee_WriteOffset, Fee_Work, Fee_RecHdrSpan));
            break;

        case FEE_STEP_WRITE_DATA:
            /* Whole pages straight from the caller's buffer. */
            length = Fee_Job.Length - (Fee_Job.Length % Fee_PageSize);
            Fee_Await(Fls_Write(active + Fee_WriteOffset + Fee_RecHdrSpan, Fee_Job.WritePtr, length));
            break;

        case FEE_STEP_WRITE_TAIL:
            /* The last, partly used page is padded in the work buffer. */
            length = Fee_Job.Length - (Fee_Job.Length % Fee_PageSize);
            (void)memset(Fee_Work, FLS_ERASED_VALUE, (size_t)Fee_PageSize);
            (void)memcpy(Fee_Work, &Fee_Job.WritePtr[length], (size_t)(Fee_Job.Length - length));
            Fee_Await(Fls_Write(active + Fee_WriteOffset + Fee_RecHdrSpan + length, Fee_Work, Fee_PageSize));
            break;

        case FEE_STEP_WRITE_COMMIT:
            Fee_BuildMarker(Fee_Work, Fee_CommitMarker, Fee_CommitSpan);
            Fee_Await(Fls_Write(active + Fee_WriteOffset + Fee_RecHdrSpan + Fee_Align(Fee_Job.Length),
                                Fee_Work, Fee_CommitSpan));
            break;

        case FEE_STEP_SWAP_ERASE:
            Fee_Await(Fls_Erase(target, Fee_SectorSize));
            break;

        case FEE_STEP_SWAP_INFO:
            Fee_BuildInfo(Fee_Work, (Fee_ActiveSector == FEE_NO_SECTOR) ? 1u : (Fee_ActiveSeq + 1u));
            Fee_Await(Fls_Write(target, Fee_Work, Fee_InfoSpan));
            break;

        case FEE_STEP_SWAP_REC_HDR:
            Fee_BuildRecordHeader(Fee_Work,
                                  (Fee_Index[Fee_SwapBlock].State == FEE_BLOCK_VALID) ? FEE_REC_TYPE_DATA
                                                                                      : FEE_REC_TYPE_INVALID,
                                  Fee_ConfigPtr->Blocks[Fee_SwapBlock].BlockNumber,
                                  Fee_StoredLength(Fee_SwapBlock), Fee_Index[Fee_SwapBlock].DataCrc);
            Fee_Await(Fls_Write(target + Fee_SwapOffset, Fee_Work, Fee_RecHdrSpan));
            break;

        case FEE_STEP_SWAP_REC_READ:
            length = Fee_Align(Fee_StoredLength(Fee_SwapBlock)) - Fee_SwapDone;
            if (length > Fee_CopyChunk) {
                length = Fee_CopyChunk;
            }
            Fee_SwapChunk = length;
            Fee_Await(Fls_Read(Fee_Index[Fee_SwapBlock].RecordAddress + Fee_RecHdrSpan + Fee_SwapDone,
                               Fee_Work, length));
            break;

        case FEE_STEP_SWAP_REC_WRITE:
            Fee_Await(Fls_Write(target + Fee_SwapOffset + Fee_RecHdrSpan + Fee_SwapDone, Fee_Work, Fee_SwapChunk));
            break;

        case FEE_STEP_SWAP_REC_COMMIT:
            Fee_BuildMarker(Fee_Work, Fee_CommitMarker, Fee_CommitSpan);
            Fee_Await(Fls_Write(target + Fee_SwapOffset + Fee_RecHdrSpan + Fee_Align(Fee_StoredLength(Fee_SwapBlock)),
                                Fee_Work, Fee_CommitSpan));
            break;

        case FEE_STEP_SWAP_ACTIVE:
            Fee_BuildMarker(Fee_Work, Fee_ActiveMarker, Fee_SectorHdrSpan - Fee_InfoSpan);
            Fee_Await(Fls_Write(target + Fee_InfoSpan, Fee_Work, Fee_SectorHdrSpan - Fee_InfoSpan));
            break;

        default:
            Fee_StepState = FEE_STEP_IDLE;
            break;
        }
        retVal = TRUE;
    }

    return retVal;
}

/* A job step failed: the active sector may hold a torn record, so the next write swaps. */
static void Fee_FailWriteJob(void)
{
    if (Fee_ActiveSector != FEE_NO_SECTOR) {
        Fee_NeedSwap = TRUE;
    }
    Fee_FinishJob(MEMIF_JOB_FAILED);
}

/* Evaluates the result of the flash job that belongs to the current step. */
static void Fee_OnFlsDone(MemIf_JobResultType Result)
{
    boolean ok = (boolean)(Result == MEMIF_JOB_OK);
    uint32  sequence = 0u;
    uint32  tail;

    switch (Fee_StepState) {
    case FEE_STEP_INIT_SECTOR:
        if (ok == FALSE) {
            if (Fee_ReadRetries < FEE_STARTUP_READ_RETRIES) {
                Fee_ReadRetries++;                  /* the step is started again */
            } else {
                /* Without all sector headers the newest sector is unknown: the
                 * store stays unusable (and untouched) until the next start.    */
                Fee_InitFailed = TRUE;
                Fee_StepState  = FEE_STEP_IDLE;
            }
            break;
        }
        Fee_ReadRetries = 0u;
        if (Fee_ParseSectorHeader(Fee_Work, &sequence) == TRUE) {
            if ((Fee_ActiveSector == FEE_NO_SECTOR) || (sequence > Fee_ActiveSeq)) {
                Fee_ActiveSector = Fee_ScanSector;
                Fee_ActiveSeq    = sequence;
            }
        }
        Fee_ScanSector++;
        if (Fee_ScanSector >= Fee_ConfigPtr->NumSectors) {
            if (Fee_ActiveSector != FEE_NO_SECTOR) {
                Fee_ScanOffset = Fee_SectorHdrSpan;
                Fee_StepState  = FEE_STEP_SCAN_CHUNK;
            } else {
                Fee_StepState  = FEE_STEP_IDLE;     /* blank device: the first write formats sector 0 */
            }
        }
        break;

    case FEE_STEP_SCAN_CHUNK:
    case FEE_STEP_SCAN_COMMIT:
        if (ok == FALSE) {
            if (Fee_ReadRetries < FEE_STARTUP_READ_RETRIES) {
                Fee_ReadRetries++;                  /* the step is started again */
            } else {
                /* Unreadable area: skip one page and search for the records behind it. */
                Fee_ReadRetries = 0u;
                Fee_NeedSwap    = TRUE;
                Fee_Resync      = TRUE;
                Fee_ScanOffset += Fee_PageSize;
                Fee_StepState   = FEE_STEP_SCAN_CHUNK;
            }
            break;
        }
        Fee_ReadRetries = 0u;
        if (Fee_StepState == FEE_STEP_SCAN_CHUNK) {
            Fee_ParseChunk(Fee_ScanChunk);
        } else {
            Fee_RegisterRecord(Fee_PendBlockNumber, Fee_PendType, Fee_PendLength, Fee_PendCrc,
                               Fee_SectorStart(Fee_ActiveSector) + Fee_ScanOffset,
                               (boolean)(memcmp(Fee_Work, Fee_CommitMarker, FEE_COMMIT_BYTES) == 0));
            Fee_ScanOffset += Fee_PendSpan;
            Fee_StepState   = FEE_STEP_SCAN_CHUNK;
        }
        break;

    case FEE_STEP_READ_VERIFY:
        if (ok == FALSE) {
            Fee_FinishJob(MEMIF_JOB_FAILED);
            break;
        }
        Fee_VerifyCrc   = Fee_Crc16(Fee_VerifyCrc, Fee_Work, Fee_VerifyChunk);
        Fee_VerifyDone += Fee_VerifyChunk;
        if (Fee_VerifyDone >= Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockSize) {
            if (Fee_VerifyCrc == Fee_Index[Fee_Job.BlockIndex].DataCrc) {
                Fee_StepState = FEE_STEP_READ_DATA;
            } else {
                Fee_FinishJob(MEMIF_BLOCK_INCONSISTENT);
            }
        }
        break;

    case FEE_STEP_READ_DATA:
        if (ok == FALSE) {
            Fee_FinishJob(MEMIF_JOB_FAILED);
        } else if ((Fee_Job.Offset == 0u) &&
                   (Fee_Job.Length == Fee_ConfigPtr->Blocks[Fee_Job.BlockIndex].BlockSize) &&
                   (Fee_Crc16(FEE_CRC_INIT, Fee_Job.ReadPtr, Fee_Job.Length) !=
                    Fee_Index[Fee_Job.BlockIndex].DataCrc)) {
            Fee_FinishJob(MEMIF_BLOCK_INCONSISTENT);
        } else {
            Fee_FinishJob(MEMIF_JOB_OK);
        }
        break;

    case FEE_STEP_WRITE_HDR:
    case FEE_STEP_WRITE_DATA:
    case FEE_STEP_WRITE_TAIL:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        tail = Fee_Job.Length % Fee_PageSize;
        if ((Fee_StepState == FEE_STEP_WRITE_HDR) && (Fee_Job.Length >= Fee_PageSize)) {
            Fee_StepState = FEE_STEP_WRITE_DATA;
        } else if ((Fee_StepState != FEE_STEP_WRITE_TAIL) && (tail != 0u)) {
            Fee_StepState = FEE_STEP_WRITE_TAIL;
        } else {
            Fee_StepState = FEE_STEP_WRITE_COMMIT;
        }
        break;

    case FEE_STEP_WRITE_COMMIT:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_Index[Fee_Job.BlockIndex].RecordAddress = Fee_SectorStart(Fee_ActiveSector) + Fee_WriteOffset;
        Fee_Index[Fee_Job.BlockIndex].DataCrc       = Fee_Job.DataCrc;
        Fee_Index[Fee_Job.BlockIndex].State         = (Fee_Job.Kind == FEE_JOB_WRITE) ? FEE_BLOCK_VALID
                                                                                      : FEE_BLOCK_INVALIDATED;
        Fee_WriteOffset += Fee_RecordSpan(Fee_Job.Length);
        Fee_FinishJob(MEMIF_JOB_OK);
        break;

    case FEE_STEP_SWAP_ERASE:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_StepState = FEE_STEP_SWAP_INFO;
        break;

    case FEE_STEP_SWAP_INFO:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_SwapBlock  = 0u;
        Fee_SwapOffset = Fee_SectorHdrSpan;
        Fee_StepState  = FEE_STEP_SWAP_NEXT;
        break;

    case FEE_STEP_SWAP_REC_HDR:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_SwapDone  = 0u;
        Fee_StepState = (Fee_StoredLength(Fee_SwapBlock) > 0u) ? FEE_STEP_SWAP_REC_READ : FEE_STEP_SWAP_REC_COMMIT;
        break;

    case FEE_STEP_SWAP_REC_READ:
        if (ok == FALSE) {
            /* The old record cannot be read.  The swap is retried with the next
             * write; if the same block fails again it is given up (it then reads
             * as inconsistent) so that one bad record cannot block the store.   */
            if (Fee_SwapBadBlock == Fee_SwapBlock) {
                Fee_Index[Fee_SwapBlock].State = FEE_BLOCK_NONE;
                Fee_SwapBadBlock               = FEE_NO_BLOCK;
            } else {
                Fee_SwapBadBlock = Fee_SwapBlock;
            }
            Fee_FailWriteJob();
            break;
        }
        Fee_StepState = FEE_STEP_SWAP_REC_WRITE;
        break;

    case FEE_STEP_SWAP_REC_WRITE:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_SwapDone += Fee_SwapChunk;
        Fee_StepState = (Fee_SwapDone < Fee_Align(Fee_StoredLength(Fee_SwapBlock))) ? FEE_STEP_SWAP_REC_READ
                                                                                    : FEE_STEP_SWAP_REC_COMMIT;
        break;

    case FEE_STEP_SWAP_REC_COMMIT:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_SwapOffset += Fee_RecordSpan(Fee_StoredLength(Fee_SwapBlock));
        Fee_SwapBlock++;
        Fee_StepState = FEE_STEP_SWAP_NEXT;
        break;

    case FEE_STEP_SWAP_ACTIVE:
        if (ok == FALSE) {
            Fee_FailWriteJob();
            break;
        }
        Fee_CommitSwap();
        Fee_BeginWrite();
        break;

    default:
        break;
    }
}

static void Fee_Process(void)
{
    while ((Fee_FlsPending == FALSE) && (Fee_Step() == TRUE)) {
        /* advance until a flash job is pending or nothing is left to do */
    }
}

static void Fee_OnFlsNotification(void)
{
    if ((Fee_Initialized == TRUE) && (Fee_FlsPending == TRUE)) {
        Fee_FlsPending = FALSE;
        Fee_OnFlsDone(Fls_GetJobResult());
        Fee_Process();
    }
}

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */

void Fee_Init(const Fee_ConfigType* ConfigPtr)
{
    Fee_Initialized = FALSE;
    if (Fee_IsConfigValid(ConfigPtr) == FALSE) {
        FEE_DET_REPORT(FEE_SID_INIT, FEE_E_INIT_FAILED);
    } else {
        uint16 i;

        Fee_ConfigPtr        = ConfigPtr;
        Fee_PageSize         = ConfigPtr->VirtualPageSize;
        Fee_SectorSize       = ConfigPtr->Sectors[0].Size;
        Fee_InfoSpan         = Fee_Align(FEE_INFO_BYTES);
        Fee_SectorHdrSpan    = Fee_InfoSpan + Fee_Align(FEE_ACTIVE_BYTES);
        Fee_RecHdrSpan       = Fee_Align(FEE_REC_HDR_BYTES);
        Fee_CommitSpan       = Fee_Align(FEE_COMMIT_BYTES);
        Fee_CopyChunk        = FEE_WORK_BUFFER_SIZE - (FEE_WORK_BUFFER_SIZE % Fee_PageSize);
        Fee_ImmediateReserve = 0u;
        for (i = 0u; i < ConfigPtr->NumBlocks; i++) {
            Fee_Index[i].State         = FEE_BLOCK_NONE;
            Fee_Index[i].RecordAddress = 0u;
            Fee_Index[i].DataCrc       = 0u;
            if (ConfigPtr->Blocks[i].ImmediateData == TRUE) {
                Fee_ImmediateReserve += Fee_RecordSpan(ConfigPtr->Blocks[i].BlockSize);
            }
        }

        Fee_ActiveSector = FEE_NO_SECTOR;
        Fee_ActiveSeq    = 0u;
        Fee_WriteOffset  = 0u;
        Fee_NeedSwap     = FALSE;
        Fee_InitFailed   = FALSE;
        Fee_ReadRetries  = 0u;
        Fee_Resync       = FALSE;
        Fee_ScanSector   = 0u;
        Fee_ScanOffset   = 0u;
        Fee_SwapTarget   = 0u;
        Fee_SwapBadBlock = FEE_NO_BLOCK;
        Fee_FlsPending   = FALSE;
        Fee_JobPending   = FALSE;
        Fee_JobSwapped   = FALSE;
        Fee_Job.Kind     = FEE_JOB_NONE;
        Fee_JobResult    = MEMIF_JOB_OK;
        Fee_StepState    = FEE_STEP_INIT_SECTOR;
        Fee_Initialized  = TRUE;
    }
}

void Fee_SetMode(MemIf_ModeType Mode)
{
    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_SET_MODE, FEE_E_UNINIT);
    } else if ((Fee_JobPending == TRUE) || (Fee_FlsPending == TRUE) || (Fls_GetStatus() != MEMIF_IDLE)) {
        FEE_RUNTIME_ERROR(FEE_SID_SET_MODE, FEE_E_BUSY);
    } else {
        Fls_SetMode(Mode);
    }
}

/* Takes over a job if no other job of the upper layer is pending. */
static Std_ReturnType Fee_AcceptJob(uint8 ServiceId, Fee_JobKindType Kind, uint16 BlockIndex, uint16 Offset,
                                    uint16 Length, uint8* ReadPtr, const uint8* WritePtr)
{
    Std_ReturnType result = E_NOT_OK;

    SchM_Enter_Fee_FEE_EXCLUSIVE_AREA_0();
    if (Fee_JobPending == FALSE) {
        Fee_Job.Kind       = Kind;
        Fee_Job.BlockIndex = BlockIndex;
        Fee_Job.Offset     = Offset;
        Fee_Job.Length     = Length;
        Fee_Job.DataCrc    = 0u;
        Fee_Job.ReadPtr    = ReadPtr;
        Fee_Job.WritePtr   = WritePtr;
        Fee_JobSwapped     = FALSE;
        Fee_JobResult      = MEMIF_JOB_PENDING;
        Fee_JobPending     = TRUE;
        result             = E_OK;
    }
    SchM_Exit_Fee_FEE_EXCLUSIVE_AREA_0();

    if (result != E_OK) {
        FEE_RUNTIME_ERROR(ServiceId, FEE_E_BUSY);
    }
    return result;
}

Std_ReturnType Fee_Read(uint16 BlockNumber, uint16 BlockOffset, uint8* DataBufferPtr, uint16 Length)
{
    Std_ReturnType retVal;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_READ, FEE_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        uint16 index;

        index = Fee_FindBlock(BlockNumber);
        if (index == FEE_NO_BLOCK) {
            FEE_DET_REPORT(FEE_SID_READ, FEE_E_INVALID_BLOCK_NO);
            retVal = E_NOT_OK;
        } else if (BlockOffset >= Fee_ConfigPtr->Blocks[index].BlockSize) {
            FEE_DET_REPORT(FEE_SID_READ, FEE_E_INVALID_BLOCK_OFS);
            retVal = E_NOT_OK;
        } else if ((Length == 0u) || (Length > (uint16)(Fee_ConfigPtr->Blocks[index].BlockSize - BlockOffset))) {
            FEE_DET_REPORT(FEE_SID_READ, FEE_E_INVALID_BLOCK_LEN);
            retVal = E_NOT_OK;
        } else if (DataBufferPtr == NULL_PTR) {
            FEE_DET_REPORT(FEE_SID_READ, FEE_E_PARAM_POINTER);
            retVal = E_NOT_OK;
        } else {
            retVal = Fee_AcceptJob(FEE_SID_READ, FEE_JOB_READ, index, BlockOffset, Length, DataBufferPtr, NULL_PTR);
        }
    }

    return retVal;
}

Std_ReturnType Fee_Write(uint16 BlockNumber, const uint8* DataBufferPtr)
{
    Std_ReturnType retVal;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_WRITE, FEE_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        uint16 index;

        index = Fee_FindBlock(BlockNumber);
        if (index == FEE_NO_BLOCK) {
            FEE_DET_REPORT(FEE_SID_WRITE, FEE_E_INVALID_BLOCK_NO);
            retVal = E_NOT_OK;
        } else if (DataBufferPtr == NULL_PTR) {
            FEE_DET_REPORT(FEE_SID_WRITE, FEE_E_PARAM_POINTER);
            retVal = E_NOT_OK;
        } else {
            retVal = Fee_AcceptJob(FEE_SID_WRITE, FEE_JOB_WRITE, index, 0u, Fee_ConfigPtr->Blocks[index].BlockSize,
                                 NULL_PTR, DataBufferPtr);
        }
    }

    return retVal;
}

Std_ReturnType Fee_InvalidateBlock(uint16 BlockNumber)
{
    Std_ReturnType retVal;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_INVALIDATE_BLOCK, FEE_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        uint16 index;

        index = Fee_FindBlock(BlockNumber);
        if (index == FEE_NO_BLOCK) {
            FEE_DET_REPORT(FEE_SID_INVALIDATE_BLOCK, FEE_E_INVALID_BLOCK_NO);
            retVal = E_NOT_OK;
        } else {
            retVal = Fee_AcceptJob(FEE_SID_INVALIDATE_BLOCK, FEE_JOB_INVALIDATE, index, 0u, 0u, NULL_PTR, NULL_PTR);
        }
    }

    return retVal;
}

Std_ReturnType Fee_EraseImmediateBlock(uint16 BlockNumber)
{
    Std_ReturnType retVal;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_ERASE_IMMEDIATE_BLOCK, FEE_E_UNINIT);
        retVal = E_NOT_OK;
    } else {
        uint16 index;

        index = Fee_FindBlock(BlockNumber);
        if ((index == FEE_NO_BLOCK) || (Fee_ConfigPtr->Blocks[index].ImmediateData == FALSE)) {
            FEE_DET_REPORT(FEE_SID_ERASE_IMMEDIATE_BLOCK, FEE_E_INVALID_BLOCK_NO);
            retVal = E_NOT_OK;
        } else {
            /* In a log structured store "erasing" a block means superseding it with an
             * invalidation record; room for the next immediate write is always reserved. */
            retVal = Fee_AcceptJob(FEE_SID_ERASE_IMMEDIATE_BLOCK, FEE_JOB_INVALIDATE, index, 0u, 0u, NULL_PTR, NULL_PTR);
        }
    }

    return retVal;
}

void Fee_Cancel(void)
{
    boolean canceled    = FALSE;
    boolean cancelFlash = FALSE;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_CANCEL, FEE_E_UNINIT);
    } else {
        SchM_Enter_Fee_FEE_EXCLUSIVE_AREA_0();
        if (Fee_JobPending == TRUE) {
            if (Fee_StepState >= FEE_STEP_READ_VERIFY) {
                /* The job is being processed (otherwise it still waits for the start-up scan). */
                if (Fee_Job.Kind != FEE_JOB_READ) {
                    if (Fee_ActiveSector != FEE_NO_SECTOR) {
                        Fee_NeedSwap = TRUE;        /* a partly written record may be left behind */
                    }
                }
                cancelFlash    = Fee_FlsPending;
                Fee_FlsPending = FALSE;
                Fee_StepState  = FEE_STEP_IDLE;
            }
            Fee_Job.Kind   = FEE_JOB_NONE;
            Fee_JobResult  = MEMIF_JOB_CANCELED;
            Fee_JobPending = FALSE;
            canceled       = TRUE;
        }
        SchM_Exit_Fee_FEE_EXCLUSIVE_AREA_0();

        if (canceled == FALSE) {
            FEE_RUNTIME_ERROR(FEE_SID_CANCEL, FEE_E_INVALID_CANCEL);
        } else if (cancelFlash == TRUE) {
            Fls_Cancel();
        } else {
            /* no flash job was running */
        }
    }
}

MemIf_StatusType Fee_GetStatus(void)
{
    MemIf_StatusType retVal;

    if (Fee_Initialized == FALSE) {
        retVal = MEMIF_UNINIT;
    } else if (Fee_JobPending == TRUE) {
        retVal = MEMIF_BUSY;
    } else {
        retVal = (Fee_StepState != FEE_STEP_IDLE) ? MEMIF_BUSY_INTERNAL : MEMIF_IDLE;
    }

    return retVal;
}

MemIf_JobResultType Fee_GetJobResult(void)
{
    MemIf_JobResultType retVal;

    if (Fee_Initialized == FALSE) {
        FEE_DET_REPORT(FEE_SID_GET_JOB_RESULT, FEE_E_UNINIT);
        retVal = MEMIF_JOB_FAILED;
    } else {
        retVal = Fee_JobResult;
    }

    return retVal;
}

void Fee_MainFunction(void)
{
    boolean retDone = FALSE;

    if (Fee_Initialized == FALSE) {
        /* nothing to do */
    } else {
        if (Fee_FlsPending == TRUE) {
            if (Fls_GetStatus() == MEMIF_BUSY) {
                retDone = TRUE;
            } else {
                Fee_FlsPending = FALSE;
                Fee_OnFlsDone(Fls_GetJobResult());
            }
        }
        if (retDone == FALSE) {
            Fee_Process();
        }
    }
}

void Fee_JobEndNotification(void)
{
    Fee_OnFlsNotification();
}

void Fee_JobErrorNotification(void)
{
    Fee_OnFlsNotification();
}

void Fee_GetVersionInfo(Std_VersionInfoType* VersionInfoPtr)
{
    if (VersionInfoPtr == NULL_PTR) {
        FEE_DET_REPORT(FEE_SID_GET_VERSION_INFO, FEE_E_PARAM_POINTER);
    } else {
        VersionInfoPtr->vendorID         = FEE_VENDOR_ID;
        VersionInfoPtr->moduleID         = FEE_MODULE_ID;
        VersionInfoPtr->sw_major_version = FEE_SW_MAJOR_VERSION;
        VersionInfoPtr->sw_minor_version = FEE_SW_MINOR_VERSION;
        VersionInfoPtr->sw_patch_version = FEE_SW_PATCH_VERSION;
    }
}
