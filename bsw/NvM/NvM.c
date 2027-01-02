/**
 * @file    NvM.c
 * @brief   NVRAM Manager implementation.
 *
 * Requests are queued by the API and processed by NvM_MainFunction():
 *
 *   1. jobs of the immediate queue (write requests of priority 0 blocks),
 *   2. the blocks of a running multi-block request (ReadAll / WriteAll),
 *   3. jobs of the standard queue,
 *   4. a multi-block request that has not started yet.
 *
 * So a multi-block request starts when the single-block queues are empty and
 * is then interrupted by immediate jobs only (between two blocks; a running
 * block job is never aborted).  One block job is processed at a time through
 * the MemIf, which is polled for its status and job result.
 */
#include <string.h>

#include "NvM.h"
#include "NvM_Cfg.h"
#include "MemIf.h"
#include "Crc.h"
#include "BswM_NvM.h"
#include "SchM_NvM.h"
#include "Det.h"

#if (NVM_DEV_ERROR_DETECT == STD_ON)
#define NVM_DET_REPORT(api, err)    (void)Det_ReportError(NVM_MODULE_ID, 0u, (api), (err))
#else
#define NVM_DET_REPORT(api, err)
#endif
#define NVM_RUNTIME_ERROR(api, err) (void)Det_ReportRuntimeError(NVM_MODULE_ID, 0u, (api), (err))

#define NVM_MAX_CRC_LENGTH          4u
#define NVM_CONFIG_ID_LENGTH        2u

/* Administrative block flags */
#define NVM_FLAG_VALID              0x01u   /* RAM block holds valid data                     */
#define NVM_FLAG_CHANGED            0x02u   /* RAM block differs from the NV block            */
#define NVM_FLAG_WRITE_PROT         0x04u
#define NVM_FLAG_LOCKED             0x08u
#define NVM_FLAG_REDUNDANCY_LOST    0x10u   /* one copy of a redundant block is defective     */
#define NVM_FLAG_READ_DONE          0x20u   /* write-once status is known                     */

typedef enum {
    NVM_JOB_NONE = 0,
    NVM_JOB_READ,
    NVM_JOB_WRITE,
    NVM_JOB_RESTORE,
    NVM_JOB_ERASE,
    NVM_JOB_INVALIDATE
} NvM_JobKindType;

typedef enum {
    NVM_STEP_IDLE = 0,
    NVM_STEP_READ_START,
    NVM_STEP_READ_WAIT,
    NVM_STEP_WRITE_START,
    NVM_STEP_WRITE_WAIT,
    NVM_STEP_OP_START,          /* erase / invalidate */
    NVM_STEP_OP_WAIT
} NvM_StepType;

typedef enum {
    NVM_FAIL_NONE = 0,
    NVM_FAIL_INVALID,           /* MemIf: block invalidated                    */
    NVM_FAIL_INTEGRITY,         /* MemIf: block inconsistent, or CRC mismatch  */
    NVM_FAIL_HARDWARE           /* MemIf: job failed or request rejected       */
} NvM_FailureType;

typedef enum {
    NVM_MULTI_NONE = 0,
    NVM_MULTI_READ_ALL,
    NVM_MULTI_WRITE_ALL,
    NVM_MULTI_VALIDATE_ALL
} NvM_MultiKindType;

typedef struct {
    NvM_RequestResultType Result;
    uint8                 DataIndex;
    uint8                 Flags;
} NvM_AdminBlockType;

typedef struct {
    NvM_BlockIdType BlockId;
    NvM_JobKindType Kind;
    void*           DataPtr;        /* destination given with a read request or NULL_PTR */
    const void*     SrcPtr;         /* source given with a write request or NULL_PTR     */
} NvM_QueueEntryType;

typedef struct {
    NvM_QueueEntryType* Entries;
    uint8               Size;
    uint8               Head;
    uint8               Count;
} NvM_QueueType;

static const NvM_ConfigType* NvM_ConfigPtr;
static boolean               NvM_Initialized;
static NvM_AdminBlockType    NvM_Admin[NVM_MAX_BLOCKS + 1u];       /* index = block ID, [0] = multi-block */
static uint8                 NvM_Buffer[NVM_MAX_BLOCK_LENGTH + NVM_MAX_CRC_LENGTH];
static uint8                 NvM_ConfigIdRam[NVM_CONFIG_ID_LENGTH]; /* RAM block of block 1 */
static boolean               NvM_ConfigIdMismatch;

static NvM_QueueType         NvM_StandardQueue;
static NvM_QueueType         NvM_ImmediateQueue;

/* Block job in progress */
static NvM_StepType          NvM_Step;
static NvM_JobKindType       NvM_CurKind;
static NvM_BlockIdType       NvM_CurBlock;
static void*                 NvM_CurPtr;
static const void*           NvM_CurSrc;
static boolean               NvM_CurMulti;
static uint8                 NvM_CurCopy;
static uint8                 NvM_CurLastCopy;
static uint8                 NvM_CurRetries;
static uint8                 NvM_CurCopiesOk;
static NvM_FailureType       NvM_CurFailure[2];

/* Multi-block request */
static NvM_MultiKindType     NvM_MultiKind;
static boolean               NvM_MultiStarted;
static boolean               NvM_MultiFailed;
static boolean               NvM_MultiCancel;
static uint16                NvM_MultiCursor;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static const NvM_BlockDescriptorType* NvM_Desc(NvM_BlockIdType BlockId)
{
    return &NvM_ConfigPtr->BlockDescriptors[BlockId - 1u];
}

static boolean NvM_IsBlockIdValid(NvM_BlockIdType BlockId)
{
    return (boolean)((BlockId >= 1u) && (BlockId <= NvM_ConfigPtr->NumBlocks));
}

static uint16 NvM_CrcLength(const NvM_BlockDescriptorType* Desc)
{
    uint16 retVal;

    if (Desc->CrcType == NVM_CRC16) {
        retVal = 2u;
    } else {
        retVal = (Desc->CrcType == NVM_CRC32) ? (uint16)4u : (uint16)0u;
    }

    return retVal;
}

static uint32 NvM_CalcCrc(const NvM_BlockDescriptorType* Desc, const uint8* Data)
{
    uint32 retVal;

    if (Desc->CrcType == NVM_CRC16) {
        retVal = Crc_CalculateCRC16(Data, Desc->NvBlockLength, 0xFFFFu, TRUE);
    } else {
        retVal = Crc_CalculateCRC32(Data, Desc->NvBlockLength, 0xFFFFFFFFu, TRUE);
    }

    return retVal;
}

static void NvM_PutCrc(const NvM_BlockDescriptorType* Desc, uint8* Buffer, uint32 Crc)
{
    if (Desc->CrcType == NVM_CRC16) {
        Buffer[0] = (uint8)(Crc >> 8u);
        Buffer[1] = (uint8)Crc;
    } else {
        Buffer[0] = (uint8)(Crc >> 24u);
        Buffer[1] = (uint8)(Crc >> 16u);
        Buffer[2] = (uint8)(Crc >> 8u);
        Buffer[3] = (uint8)Crc;
    }
}

static uint32 NvM_GetCrc(const NvM_BlockDescriptorType* Desc, const uint8* Buffer)
{
    uint32 retVal;

    if (Desc->CrcType == NVM_CRC16) {
        retVal = ((uint32)Buffer[0] << 8u) | Buffer[1];
    } else {
        retVal = ((uint32)Buffer[0] << 24u) | ((uint32)Buffer[1] << 16u) | ((uint32)Buffer[2] << 8u) | Buffer[3];
    }

    return retVal;
}

static uint16 NvM_MemIfBlockNumber(const NvM_BlockDescriptorType* Desc, uint8 Copy)
{
    return (uint16)((uint16)(Desc->NvBlockBaseNumber << NVM_DATASET_SELECTION_BITS) | Copy);
}

/* Permanent RAM block of a block (block 1 uses the internal configuration ID variable). */
static void* NvM_PermanentRam(NvM_BlockIdType BlockId)
{
    return (BlockId == NVM_CONFIG_ID_BLOCK) ? (void*)NvM_ConfigIdRam : NvM_Desc(BlockId)->RamBlockDataAddress;
}

/* TRUE if the block can be processed without a RAM pointer in the request. */
static boolean NvM_HasOwnRam(NvM_BlockIdType BlockId)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(BlockId);

    return (boolean)((NvM_PermanentRam(BlockId) != NULL_PTR) ||
                     ((desc->ReadRamBlockFromNvCallback != NULL_PTR) &&
                      (desc->WriteRamBlockToNvCallback != NULL_PTR)));
}

static boolean NvM_HasDefaults(NvM_BlockIdType BlockId)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(BlockId);

    return (boolean)((desc->RomBlockDataAddress != NULL_PTR) || (desc->InitBlockCallback != NULL_PTR));
}

static boolean NvM_IsFlagSet(NvM_BlockIdType BlockId, uint8 Flag)
{
    return (boolean)((NvM_Admin[BlockId].Flags & Flag) != 0u);
}

static void NvM_SetFlag(NvM_BlockIdType BlockId, uint8 Flag, boolean Value)
{
    if (Value == TRUE) {
        NvM_Admin[BlockId].Flags |= Flag;
    } else {
        NvM_Admin[BlockId].Flags &= (uint8)~Flag;
    }
}

static void NvM_SetResult(NvM_BlockIdType BlockId, NvM_RequestResultType Result)
{
    NvM_Admin[BlockId].Result = Result;
    if (NvM_Desc(BlockId)->BswMBlockStatusInformation == TRUE) {
        BswM_NvM_CurrentBlockMode(BlockId, Result);
    }
}

static void NvM_ReportProductionError(NvM_BlockIdType BlockId, NvM_ProductionErrorType Error)
{
    if (NvM_ConfigPtr->ProductionErrorCallback != NULL_PTR) {
        NvM_ConfigPtr->ProductionErrorCallback(BlockId, Error);
    }
}

/* ------------------------------------------------------------------------- */
/* Queues                                                                     */
/* ------------------------------------------------------------------------- */

static boolean NvM_QueuePush(NvM_QueueType* Queue, NvM_BlockIdType BlockId, NvM_JobKindType Kind, void* DataPtr,
                             const void* SrcPtr)
{
    boolean retVal;

    if (Queue->Count >= Queue->Size) {
        retVal = FALSE;
    } else {
        NvM_QueueEntryType* entry;

        entry          = &Queue->Entries[(uint8)((Queue->Head + Queue->Count) % Queue->Size)];
        entry->BlockId = BlockId;
        entry->Kind    = Kind;
        entry->DataPtr = DataPtr;
        entry->SrcPtr  = SrcPtr;
        Queue->Count++;
        retVal = TRUE;
    }

    return retVal;
}

static boolean NvM_QueuePop(NvM_QueueType* Queue, NvM_QueueEntryType* Entry)
{
    boolean available = FALSE;

    SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
    if (Queue->Count > 0u) {
        *Entry      = Queue->Entries[Queue->Head];
        Queue->Head = (uint8)((Queue->Head + 1u) % Queue->Size);
        Queue->Count--;
        available   = TRUE;
    }
    SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();
    return available;
}

/* Removes the entry of a block; the order of the remaining entries is kept. */
static boolean NvM_QueueRemove(NvM_QueueType* Queue, NvM_BlockIdType BlockId)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;
    uint8 k;

    for (i = 0u; (retDone == FALSE) && (i < Queue->Count); i++) {
        if (Queue->Entries[(uint8)((Queue->Head + i) % Queue->Size)].BlockId == BlockId) {
            for (k = i; (uint8)(k + 1u) < Queue->Count; k++) {
                Queue->Entries[(uint8)((Queue->Head + k) % Queue->Size)] =
                    Queue->Entries[(uint8)((Queue->Head + k + 1u) % Queue->Size)];
            }
            Queue->Count--;
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* RAM block access                                                           */
/* ------------------------------------------------------------------------- */

/* Copies block data to the RAM block of the running job. */
static Std_ReturnType NvM_CopyToRam(const void* Source)
{
    Std_ReturnType retVal;
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    void* ram = (NvM_CurPtr != NULL_PTR) ? NvM_CurPtr : NvM_PermanentRam(NvM_CurBlock);

    if (ram != NULL_PTR) {
        (void)memcpy(ram, Source, desc->NvBlockLength);
        retVal = E_OK;
    } else if (desc->ReadRamBlockFromNvCallback != NULL_PTR) {
        retVal = desc->ReadRamBlockFromNvCallback(Source);
    } else {
        retVal = E_NOT_OK;
    }

    return retVal;
}

/* Copies the RAM block of the running job into the NvM buffer. */
static Std_ReturnType NvM_CopyFromRam(void)
{
    Std_ReturnType retVal;
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    const void* ram = (NvM_CurSrc != NULL_PTR) ? NvM_CurSrc : NvM_PermanentRam(NvM_CurBlock);

    if (ram != NULL_PTR) {
        (void)memcpy(NvM_Buffer, ram, desc->NvBlockLength);
        retVal = E_OK;
    } else if (desc->WriteRamBlockToNvCallback != NULL_PTR) {
        retVal = desc->WriteRamBlockToNvCallback(NvM_Buffer);
    } else {
        retVal = E_NOT_OK;
    }

    return retVal;
}

/* Loads the default data into the RAM block of the running job. */
static Std_ReturnType NvM_LoadDefaults(NvM_InitBlockRequestType InitRequest)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    const uint8* rom = (const uint8*)desc->RomBlockDataAddress;

    if (rom != NULL_PTR) {
        if (desc->ManagementType == NVM_BLOCK_DATASET) {
            uint8 index = NvM_Admin[NvM_CurBlock].DataIndex;

            if ((index < desc->NvBlockNum) || (index >= (uint8)(desc->NvBlockNum + desc->RomBlockNum))) {
                retVal = E_NOT_OK;            /* the data index does not select a ROM block */
                retDone = TRUE;
            } else {
                rom = &rom[(uint32)(index - desc->NvBlockNum) * desc->NvBlockLength];
            }
        }
        if (retDone == FALSE) {
            retVal = NvM_CopyToRam(rom);
        }
    } else if (desc->InitBlockCallback != NULL_PTR) {
        retVal = desc->InitBlockCallback(InitRequest);
    } else {
        retVal = E_NOT_OK;
    }

    return retVal;
}

/* RAM block state bookkeeping applies to requests that use the block's own RAM block. */
static void NvM_SetRamState(boolean Valid, boolean Changed)
{
    if ((NvM_CurPtr == NULL_PTR) && (NvM_CurSrc == NULL_PTR)) {
        NvM_SetFlag(NvM_CurBlock, NVM_FLAG_VALID, Valid);
        NvM_SetFlag(NvM_CurBlock, NVM_FLAG_CHANGED, Changed);
    }
}

/* ------------------------------------------------------------------------- */
/* Block jobs                                                                 */
/* ------------------------------------------------------------------------- */

static void NvM_FinishBlockJob(NvM_RequestResultType Result)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    NvM_BlockRequestType request;

    switch (NvM_CurKind) {
    case NVM_JOB_READ:
        request = (NvM_CurMulti == TRUE) ? NVM_READ_ALL_BLOCK : NVM_READ_BLOCK;
        break;
    case NVM_JOB_WRITE:
        request = NVM_WRITE_BLOCK;
        break;
    case NVM_JOB_RESTORE:
        request = NVM_RESTORE_BLOCK_DEFAULTS;
        break;
    case NVM_JOB_ERASE:
        request = NVM_ERASE_NV_BLOCK;
        break;
    default:
        request = NVM_INVALIDATE_NV_BLOCK;
        break;
    }

    if ((NvM_CurMulti == TRUE) && (Result != NVM_REQ_OK)) {
        NvM_MultiFailed = TRUE;
    }
    NvM_Step    = NVM_STEP_IDLE;
    NvM_CurKind = NVM_JOB_NONE;
    NvM_SetResult(NvM_CurBlock, Result);
    if (desc->SingleBlockCallback != NULL_PTR) {
        (void)desc->SingleBlockCallback(request, Result);
    }
}

/* All read attempts failed: decide between default data and an error result. */
static void NvM_FinishFailedRead(void)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    NvM_FailureType failure = NvM_CurFailure[0];
    NvM_RequestResultType result;

    if (desc->ManagementType == NVM_BLOCK_REDUNDANT) {
        if ((NvM_CurFailure[0] == NVM_FAIL_INVALID) && (NvM_CurFailure[1] == NVM_FAIL_INVALID)) {
            failure = NVM_FAIL_INVALID;
        } else if ((NvM_CurFailure[0] == NVM_FAIL_INTEGRITY) || (NvM_CurFailure[1] == NVM_FAIL_INTEGRITY)) {
            failure = NVM_FAIL_INTEGRITY;
        } else {
            failure = NVM_FAIL_HARDWARE;
        }
    }

    if (failure == NVM_FAIL_INVALID) {
        result = NVM_REQ_NV_INVALIDATED;
    } else if (failure == NVM_FAIL_INTEGRITY) {
        result = NVM_REQ_INTEGRITY_FAILED;
        NvM_ReportProductionError(NvM_CurBlock, NVM_E_INTEGRITY_FAILED);
    } else {
        result = NVM_REQ_NOT_OK;
        NvM_ReportProductionError(NvM_CurBlock, NVM_E_REQ_FAILED);
    }

    /* Defaults replace unreadable data; an invalidated block gets them during ReadAll only. */
    if ((desc->ManagementType != NVM_BLOCK_DATASET) && (NvM_HasDefaults(NvM_CurBlock) == TRUE) &&
        ((failure != NVM_FAIL_INVALID) || (NvM_CurMulti == TRUE)) &&
        (NvM_LoadDefaults((NvM_CurMulti == TRUE) ? NVM_INIT_READ_ALL_BLOCK : NVM_INIT_READ_BLOCK) == E_OK)) {
        NvM_SetRamState(TRUE, TRUE);
        result = NVM_REQ_RESTORED_DEFAULTS;
    } else {
        NvM_SetRamState(FALSE, FALSE);
    }
    NvM_SetFlag(NvM_CurBlock, NVM_FLAG_READ_DONE, TRUE);
    NvM_FinishBlockJob(result);
}

/* One read attempt on the current copy ended with a failure. */
static void NvM_OnReadFailure(NvM_FailureType Failure)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    boolean retry = (boolean)((Failure == NVM_FAIL_HARDWARE) ||
                              ((Failure == NVM_FAIL_INTEGRITY) && (NvM_CrcLength(desc) > 0u)));

    if ((retry == TRUE) && (NvM_CurRetries < desc->MaxNumOfReadRetries)) {
        NvM_CurRetries++;
        NvM_Step = NVM_STEP_READ_START;
    } else {
        /* Remember the failure per copy of a redundant block ([0] otherwise). */
        NvM_CurFailure[(desc->ManagementType == NVM_BLOCK_REDUNDANT) ? NvM_CurCopy : 0u] = Failure;
        if (NvM_CurCopy < NvM_CurLastCopy) {
            NvM_CurCopy++;                      /* second copy of a redundant block */
            NvM_CurRetries = 0u;
            NvM_Step       = NVM_STEP_READ_START;
        } else {
            NvM_FinishFailedRead();
        }
    }
}

static void NvM_OnReadDone(MemIf_JobResultType JobResult)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);

    if (JobResult == MEMIF_BLOCK_INVALID) {
        NvM_OnReadFailure(NVM_FAIL_INVALID);
    } else if (JobResult == MEMIF_BLOCK_INCONSISTENT) {
        NvM_OnReadFailure(NVM_FAIL_INTEGRITY);
    } else if (JobResult != MEMIF_JOB_OK) {
        NvM_OnReadFailure(NVM_FAIL_HARDWARE);
    } else if ((NvM_CrcLength(desc) > 0u) &&
               (NvM_CalcCrc(desc, NvM_Buffer) != NvM_GetCrc(desc, &NvM_Buffer[desc->NvBlockLength]))) {
        NvM_OnReadFailure(NVM_FAIL_INTEGRITY);
    } else if (NvM_CopyToRam(NvM_Buffer) != E_OK) {
        NvM_SetRamState(FALSE, FALSE);
        NvM_FinishBlockJob(NVM_REQ_NOT_OK);
    } else {
        NvM_SetRamState(TRUE, FALSE);
        NvM_SetFlag(NvM_CurBlock, NVM_FLAG_READ_DONE, TRUE);
        if (desc->WriteBlockOnce == TRUE) {
            NvM_SetFlag(NvM_CurBlock, NVM_FLAG_WRITE_PROT, TRUE);
        }
        if ((desc->ManagementType == NVM_BLOCK_REDUNDANT) && (NvM_CurCopy != 0u)) {
            /* Only the second copy is intact: repaired by the next WriteAll. */
            NvM_SetFlag(NvM_CurBlock, NVM_FLAG_REDUNDANCY_LOST, TRUE);
            NvM_ReportProductionError(NvM_CurBlock, NVM_E_LOSS_OF_REDUNDANCY);
        }
        NvM_FinishBlockJob(NVM_REQ_OK);
    }
}

static void NvM_OnWriteDone(MemIf_JobResultType JobResult)
{
    boolean retDone = FALSE;
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);

    if (JobResult == MEMIF_JOB_OK) {
        NvM_CurCopiesOk++;
    } else if (NvM_CurRetries < desc->MaxNumOfWriteRetries) {
        NvM_CurRetries++;
        NvM_Step = NVM_STEP_WRITE_START;
        retDone = TRUE;
    } else {
        /* nothing to do */
    }
    if (retDone == FALSE) {
        if (NvM_CurCopy < NvM_CurLastCopy) {
            NvM_CurCopy++;
            NvM_CurRetries = 0u;
            NvM_Step       = NVM_STEP_WRITE_START;
        } else {
            if (desc->ManagementType == NVM_BLOCK_REDUNDANT) {
                NvM_SetFlag(NvM_CurBlock, NVM_FLAG_REDUNDANCY_LOST, (boolean)(NvM_CurCopiesOk == 1u));
                if (NvM_CurCopiesOk == 1u) {
                    NvM_ReportProductionError(NvM_CurBlock, NVM_E_LOSS_OF_REDUNDANCY);
                }
            }
            if (NvM_CurCopiesOk > 0u) {
                NvM_SetRamState(TRUE, FALSE);
                NvM_SetFlag(NvM_CurBlock, NVM_FLAG_READ_DONE, TRUE);
                if (desc->WriteBlockOnce == TRUE) {
                    NvM_SetFlag(NvM_CurBlock, NVM_FLAG_WRITE_PROT, TRUE);
                }
                NvM_FinishBlockJob(NVM_REQ_OK);
            } else {
                NvM_ReportProductionError(NvM_CurBlock, NVM_E_REQ_FAILED);
                NvM_FinishBlockJob(NVM_REQ_NOT_OK);
            }
        }
    }
}

/* Erase / invalidate: every NV copy has to succeed. */
static void NvM_OnOperationDone(MemIf_JobResultType JobResult)
{
    if (JobResult != MEMIF_JOB_OK) {
        NvM_ReportProductionError(NvM_CurBlock, NVM_E_REQ_FAILED);
        NvM_FinishBlockJob(NVM_REQ_NOT_OK);
    } else if (NvM_CurCopy < NvM_CurLastCopy) {
        NvM_CurCopy++;
        NvM_Step = NVM_STEP_OP_START;
    } else {
        NvM_FinishBlockJob(NVM_REQ_OK);
    }
}

/* Takes a job out of a queue or out of a multi-block request and prepares it. */
static void NvM_StartBlockJob(NvM_JobKindType Kind, NvM_BlockIdType BlockId, void* DataPtr, const void* SrcPtr,
                              boolean Multi)
{
    const NvM_BlockDescriptorType* desc = NvM_Desc(BlockId);
    uint8 index = NvM_Admin[BlockId].DataIndex;

    NvM_CurKind       = Kind;
    NvM_CurBlock      = BlockId;
    NvM_CurPtr        = DataPtr;
    NvM_CurSrc        = SrcPtr;
    NvM_CurMulti      = Multi;
    NvM_CurRetries    = 0u;
    NvM_CurCopiesOk   = 0u;
    NvM_CurFailure[0] = NVM_FAIL_NONE;
    NvM_CurFailure[1] = NVM_FAIL_NONE;

    /* NV copies to process: the selected data set, or both copies of a redundant block. */
    if (desc->ManagementType == NVM_BLOCK_DATASET) {
        NvM_CurCopy     = index;
        NvM_CurLastCopy = index;
    } else {
        NvM_CurCopy     = 0u;
        NvM_CurLastCopy = (desc->ManagementType == NVM_BLOCK_REDUNDANT) ? 1u : 0u;
    }

    switch (Kind) {
    case NVM_JOB_READ:
        if ((desc->ManagementType == NVM_BLOCK_DATASET) && (index >= desc->NvBlockNum)) {
            /* The data index selects a ROM block. */
            if (NvM_LoadDefaults(NVM_INIT_READ_BLOCK) == E_OK) {
                NvM_SetRamState(TRUE, FALSE);
                NvM_FinishBlockJob(NVM_REQ_OK);
            } else {
                NvM_SetRamState(FALSE, FALSE);
                NvM_FinishBlockJob(NVM_REQ_NOT_OK);
            }
        } else {
            NvM_Step = NVM_STEP_READ_START;
        }
        break;

    case NVM_JOB_WRITE:
        if (((desc->ManagementType == NVM_BLOCK_DATASET) && (index >= desc->NvBlockNum)) ||
            (NvM_CopyFromRam() != E_OK)) {
            NvM_FinishBlockJob(NVM_REQ_NOT_OK);
        } else {
            if (NvM_CrcLength(desc) > 0u) {
                NvM_PutCrc(desc, &NvM_Buffer[desc->NvBlockLength], NvM_CalcCrc(desc, NvM_Buffer));
            }
            NvM_Step = NVM_STEP_WRITE_START;
        }
        break;

    case NVM_JOB_RESTORE:
        if (NvM_LoadDefaults(NVM_INIT_RESTORE_BLOCK_DEFAULTS) == E_OK) {
            NvM_SetRamState(TRUE, TRUE);
            NvM_FinishBlockJob(NVM_REQ_OK);
        } else {
            NvM_SetRamState(FALSE, FALSE);
            NvM_FinishBlockJob(NVM_REQ_NOT_OK);
        }
        break;

    case NVM_JOB_ERASE:
    case NVM_JOB_INVALIDATE:
        if ((desc->ManagementType == NVM_BLOCK_DATASET) && (index >= desc->NvBlockNum)) {
            NvM_FinishBlockJob(NVM_REQ_NOT_OK);
        } else {
            NvM_Step = NVM_STEP_OP_START;
        }
        break;

    default:
        NvM_Step = NVM_STEP_IDLE;
        break;
    }
}

/* Advances the running block job.  Returns FALSE if it has to wait for the MemIf. */
static boolean NvM_ProcessBlockJob(void)
{
    boolean retVal;
    const NvM_BlockDescriptorType* desc = NvM_Desc(NvM_CurBlock);
    uint16 blockNumber = NvM_MemIfBlockNumber(desc, NvM_CurCopy);
    MemIf_JobResultType jobResult;

    switch (NvM_Step) {
    case NVM_STEP_READ_START:
    case NVM_STEP_WRITE_START:
    case NVM_STEP_OP_START:
        if (MemIf_GetStatus(desc->DeviceId) != MEMIF_IDLE) {
            retVal = FALSE;       /* busy with internal management or not yet initialised */
        } else {
            Std_ReturnType accepted;

            if (NvM_Step == NVM_STEP_READ_START) {
                accepted = MemIf_Read(desc->DeviceId, blockNumber, 0u, NvM_Buffer,
                                      (uint16)(desc->NvBlockLength + NvM_CrcLength(desc)));
                NvM_Step = NVM_STEP_READ_WAIT;
                if (accepted != E_OK) {
                    NvM_OnReadDone(MEMIF_JOB_FAILED);
                }
            } else if (NvM_Step == NVM_STEP_WRITE_START) {
                accepted = MemIf_Write(desc->DeviceId, blockNumber, NvM_Buffer);
                NvM_Step = NVM_STEP_WRITE_WAIT;
                if (accepted != E_OK) {
                    NvM_OnWriteDone(MEMIF_JOB_FAILED);
                }
            } else {
                accepted = (NvM_CurKind == NVM_JOB_ERASE) ? MemIf_EraseImmediateBlock(desc->DeviceId, blockNumber)
                                                          : MemIf_InvalidateBlock(desc->DeviceId, blockNumber);
                NvM_Step = NVM_STEP_OP_WAIT;
                if (accepted != E_OK) {
                    NvM_OnOperationDone(MEMIF_JOB_FAILED);
                }
            }
            retVal = TRUE;
        }
        break;
    case NVM_STEP_READ_WAIT:
    case NVM_STEP_WRITE_WAIT:
    case NVM_STEP_OP_WAIT:
        jobResult = MemIf_GetJobResult(desc->DeviceId);
        if (jobResult == MEMIF_JOB_PENDING) {
            retVal = FALSE;
        } else {
            if (NvM_Step == NVM_STEP_READ_WAIT) {
                NvM_OnReadDone(jobResult);
            } else if (NvM_Step == NVM_STEP_WRITE_WAIT) {
                NvM_OnWriteDone(jobResult);
            } else {
                NvM_OnOperationDone(jobResult);
            }
            retVal = TRUE;
        }
        break;
    default:
        retVal = FALSE;
        break;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Multi-block requests                                                       */
/* ------------------------------------------------------------------------- */

static void NvM_FinishMulti(NvM_RequestResultType Result)
{
    NvM_MultiBlockRequestType request;

    if (NvM_MultiKind == NVM_MULTI_READ_ALL) {
        request = NVM_READ_ALL;
    } else if (NvM_MultiKind == NVM_MULTI_WRITE_ALL) {
        request = NVM_WRITE_ALL;
    } else {
        request = NVM_VALIDATE_ALL;
    }

    SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
    NvM_MultiKind       = NVM_MULTI_NONE;
    NvM_MultiStarted    = FALSE;
    NvM_Admin[0].Result = Result;
    SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();

    if (NvM_ConfigPtr->BswMMultiBlockJobStatusInformation == TRUE) {
        BswM_NvM_CurrentJobMode(request, Result);
    }
    if (NvM_ConfigPtr->MultiBlockCallback != NULL_PTR) {
        (void)NvM_ConfigPtr->MultiBlockCallback(request, Result);
    }
}

/* TRUE if NvM_WriteAll has to look at the block at all. */
static boolean NvM_IsWriteAllCandidate(NvM_BlockIdType BlockId)
{
    return (boolean)(((BlockId == NVM_CONFIG_ID_BLOCK) || (NvM_Desc(BlockId)->SelectBlockForWriteAll == TRUE)) &&
                     (NvM_HasOwnRam(BlockId) == TRUE));
}

static boolean NvM_IsReadAllCandidate(NvM_BlockIdType BlockId)
{
    return (boolean)(((BlockId == NVM_CONFIG_ID_BLOCK) || (NvM_Desc(BlockId)->SelectBlockForReadAll == TRUE)) &&
                     (NvM_HasOwnRam(BlockId) == TRUE));
}

/* Marks the blocks of the request as pending and starts with the first one. */
static void NvM_StartMulti(void)
{
    NvM_BlockIdType blockId;

    NvM_MultiStarted = TRUE;
    NvM_MultiFailed  = FALSE;
    NvM_MultiCursor  = 0u;

    for (blockId = 1u; blockId <= NvM_ConfigPtr->NumBlocks; blockId++) {
        const NvM_BlockDescriptorType* desc = NvM_Desc(blockId);

        if (NvM_MultiKind == NVM_MULTI_READ_ALL) {
            NvM_SetResult(blockId, (NvM_IsReadAllCandidate(blockId) == TRUE) ? NVM_REQ_PENDING
                                                                             : NVM_REQ_BLOCK_SKIPPED);
        } else if (NvM_MultiKind == NVM_MULTI_WRITE_ALL) {
            if (NvM_IsWriteAllCandidate(blockId) == TRUE) {
                NvM_SetResult(blockId, NVM_REQ_PENDING);
            }
        } else {
            if ((desc->BlockUseAutoValidation == TRUE) && (NvM_PermanentRam(blockId) != NULL_PTR)) {
                NvM_SetFlag(blockId, NVM_FLAG_VALID, TRUE);
                NvM_SetFlag(blockId, NVM_FLAG_CHANGED, TRUE);
                NvM_SetResult(blockId, NVM_REQ_OK);
            }
        }
    }
    if (NvM_MultiKind == NVM_MULTI_VALIDATE_ALL) {
        NvM_FinishMulti(NVM_REQ_OK);
    }
}

/* Evaluates the configuration ID read by NvM_ReadAll. */
static void NvM_CheckConfigId(void)
{
    uint16 stored = (uint16)(((uint16)NvM_ConfigIdRam[0] << 8u) | NvM_ConfigIdRam[1]);

    if ((NvM_Admin[NVM_CONFIG_ID_BLOCK].Result == NVM_REQ_OK) && (stored == NvM_ConfigPtr->CompiledConfigId)) {
        NvM_ConfigIdMismatch = FALSE;
    } else {
        /* Changed or unreadable: store the compiled ID with the next WriteAll. */
        if (NvM_Admin[NVM_CONFIG_ID_BLOCK].Result == NVM_REQ_OK) {
            NvM_SetResult(NVM_CONFIG_ID_BLOCK, NVM_REQ_NOT_OK);
            NvM_MultiFailed = TRUE;
        }
        NvM_ConfigIdMismatch = TRUE;
        NvM_ConfigIdRam[0]   = (uint8)(NvM_ConfigPtr->CompiledConfigId >> 8u);
        NvM_ConfigIdRam[1]   = (uint8)NvM_ConfigPtr->CompiledConfigId;
        NvM_SetFlag(NVM_CONFIG_ID_BLOCK, NVM_FLAG_VALID, TRUE);
        NvM_SetFlag(NVM_CONFIG_ID_BLOCK, NVM_FLAG_CHANGED, TRUE);
    }
}

/* Handles the next block of NvM_ReadAll; returns TRUE if a block job was started. */
static boolean NvM_ReadAllNext(void)
{
    boolean retVal;
    boolean retDone = FALSE;

    while ((retDone == FALSE) && (NvM_MultiCursor < NvM_ConfigPtr->NumBlocks)) {
        NvM_BlockIdType blockId = (NvM_BlockIdType)(NvM_MultiCursor + 1u);
        const NvM_BlockDescriptorType* desc = NvM_Desc(blockId);

        if (NvM_MultiCursor == 1u) {
            NvM_CheckConfigId();            /* block 1 has just been read */
        }
        NvM_MultiCursor++;

        if (NvM_Admin[blockId].Result != NVM_REQ_PENDING) {
            continue;                       /* not part of the request */
        }
        if ((blockId != NVM_CONFIG_ID_BLOCK) && (NvM_ConfigIdMismatch == TRUE) &&
            (NvM_ConfigPtr->DynamicConfiguration == TRUE) && (desc->ResistantToChangedSw == FALSE)) {
            /* New software: the stored data of this block is not used. */
            NvM_CurKind  = NVM_JOB_READ;
            NvM_CurBlock = blockId;
            NvM_CurPtr   = NULL_PTR;
            NvM_CurSrc   = NULL_PTR;
            NvM_CurMulti = TRUE;
            if ((NvM_HasDefaults(blockId) == TRUE) && (NvM_LoadDefaults(NVM_INIT_READ_ALL_BLOCK) == E_OK)) {
                NvM_SetRamState(TRUE, TRUE);
                NvM_FinishBlockJob(NVM_REQ_RESTORED_DEFAULTS);
            } else {
                NvM_SetRamState(FALSE, FALSE);
                NvM_FinishBlockJob(NVM_REQ_NV_INVALIDATED);
            }
            continue;
        }
        NvM_StartBlockJob(NVM_JOB_READ, blockId, NULL_PTR, NULL_PTR, TRUE);
        retVal = TRUE;
        retDone = TRUE;
    }
    if (retDone == FALSE) {
        if ((NvM_ConfigPtr->NumBlocks == 1u) && (NvM_MultiCursor == 1u)) {
            NvM_CheckConfigId();
            NvM_MultiCursor++;
        }
        NvM_FinishMulti((NvM_MultiFailed == TRUE) ? NVM_REQ_NOT_OK : NVM_REQ_OK);
        retVal = FALSE;
    }

    return retVal;
}

/* Handles the next block of NvM_WriteAll; returns TRUE if a block job was started. */
static boolean NvM_WriteAllNext(void)
{
    boolean retVal;
    boolean retDone = FALSE;

    while ((retDone == FALSE) && (NvM_MultiCursor < NvM_ConfigPtr->NumBlocks)) {
        /* Blocks 2..n first, the configuration ID block last. */
        NvM_BlockIdType blockId = (NvM_MultiCursor == (uint16)(NvM_ConfigPtr->NumBlocks - 1u))
                                      ? NVM_CONFIG_ID_BLOCK
                                      : (NvM_BlockIdType)(NvM_MultiCursor + 2u);
        const NvM_BlockDescriptorType* desc = NvM_Desc(blockId);
        boolean repair;
        boolean write;

        NvM_MultiCursor++;
        if (NvM_Admin[blockId].Result != NVM_REQ_PENDING) {
            continue;                       /* not part of the request */
        }
        if (NvM_MultiCancel == TRUE) {
            NvM_SetResult(blockId, NVM_REQ_CANCELED);
            continue;
        }

        repair = (boolean)((NvM_IsFlagSet(blockId, NVM_FLAG_REDUNDANCY_LOST) == TRUE) &&
                           (NvM_IsFlagSet(blockId, NVM_FLAG_VALID) == TRUE));
        write  = (boolean)((NvM_IsFlagSet(blockId, NVM_FLAG_VALID) == TRUE) &&
                           (NvM_IsFlagSet(blockId, NVM_FLAG_CHANGED) == TRUE) &&
                           (NvM_IsFlagSet(blockId, NVM_FLAG_WRITE_PROT) == FALSE) &&
                           (NvM_IsFlagSet(blockId, NVM_FLAG_LOCKED) == FALSE));
        if ((desc->ManagementType == NVM_BLOCK_DATASET) && (NvM_Admin[blockId].DataIndex >= desc->NvBlockNum)) {
            write = FALSE;                  /* a ROM data set is selected */
        }
        if ((write == FALSE) && (repair == FALSE)) {
            NvM_SetResult(blockId, NVM_REQ_BLOCK_SKIPPED);
            continue;
        }
        NvM_StartBlockJob(NVM_JOB_WRITE, blockId, NULL_PTR, NULL_PTR, TRUE);
        retVal = TRUE;
        retDone = TRUE;
    }
    if (retDone == FALSE) {
        if (NvM_MultiCancel == TRUE) {
            NvM_FinishMulti(NVM_REQ_CANCELED);
        } else {
            NvM_FinishMulti((NvM_MultiFailed == TRUE) ? NVM_REQ_NOT_OK : NVM_REQ_OK);
        }
        retVal = FALSE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* API helpers                                                                */
/* ------------------------------------------------------------------------- */

/* Common checks of the single-block services; reports the DET error itself. */
static boolean NvM_CheckBlockRequest(uint8 ServiceId, NvM_BlockIdType BlockId)
{
    boolean retVal;

    if (NvM_Initialized == FALSE) {
        NVM_DET_REPORT(ServiceId, NVM_E_UNINIT);
        retVal = FALSE;
    } else if (NvM_IsBlockIdValid(BlockId) == FALSE) {
        NVM_DET_REPORT(ServiceId, NVM_E_PARAM_BLOCK_ID);
        retVal = FALSE;
    } else {
        retVal = TRUE;
    }

    return retVal;
}

/* Queues a single-block job; the block must not have another request pending. */
static Std_ReturnType NvM_QueueRequest(uint8 ServiceId, NvM_BlockIdType BlockId, NvM_JobKindType Kind,
                                       void* DataPtr, const void* SrcPtr, boolean Immediate, boolean InvalidateRam)
{
    Std_ReturnType result = E_NOT_OK;
    boolean pending;
    boolean queued = FALSE;

    SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
    pending = (boolean)(NvM_Admin[BlockId].Result == NVM_REQ_PENDING);
    if (pending == FALSE) {
        queued = NvM_QueuePush((Immediate == TRUE) ? &NvM_ImmediateQueue : &NvM_StandardQueue, BlockId, Kind, DataPtr,
                               SrcPtr);
        if (queued == TRUE) {
            NvM_Admin[BlockId].Result = NVM_REQ_PENDING;
            if ((InvalidateRam == TRUE) && (DataPtr == NULL_PTR)) {
                NvM_Admin[BlockId].Flags &= (uint8)~(NVM_FLAG_VALID | NVM_FLAG_CHANGED);
            }
            result = E_OK;
        }
    }
    SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();

    if (pending == TRUE) {
        NVM_DET_REPORT(ServiceId, NVM_E_BLOCK_PENDING);
    } else if (queued == FALSE) {
        NVM_RUNTIME_ERROR(ServiceId, NVM_E_QUEUE_FULL);
    } else if (NvM_Desc(BlockId)->BswMBlockStatusInformation == TRUE) {
        BswM_NvM_CurrentBlockMode(BlockId, NVM_REQ_PENDING);
    } else {
        /* queued */
    }
    return result;
}

static boolean NvM_IsConfigValid(const NvM_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint16 i;

    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->BlockDescriptors == NULL_PTR) ||
        (ConfigPtr->NumBlocks == 0u) || (ConfigPtr->NumBlocks > NVM_MAX_BLOCKS)) {
        retVal = FALSE;
    } else if ((ConfigPtr->BlockDescriptors[0].NvBlockLength != NVM_CONFIG_ID_LENGTH) ||
        (ConfigPtr->BlockDescriptors[0].ManagementType == NVM_BLOCK_DATASET)) {
        retVal = FALSE;
    } else {
        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->NumBlocks); i++) {
            const NvM_BlockDescriptorType* desc = &ConfigPtr->BlockDescriptors[i];

            if ((desc->NvBlockLength == 0u) || (desc->NvBlockLength > NVM_MAX_BLOCK_LENGTH)) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((desc->ManagementType == NVM_BLOCK_DATASET) &&
                ((desc->NvBlockNum == 0u) ||
                 (((uint16)desc->NvBlockNum + desc->RomBlockNum) > ((uint16)1u << NVM_DATASET_SELECTION_BITS)) ||
                 ((desc->RomBlockNum > 0u) && (desc->RomBlockDataAddress == NULL_PTR)))) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((desc->ReadRamBlockFromNvCallback == NULL_PTR) != (desc->WriteRamBlockToNvCallback == NULL_PTR)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            retVal = TRUE;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */

void NvM_Init(const NvM_ConfigType* ConfigPtr)
{
    static NvM_QueueEntryType    NvM_ImmediateEntries[NVM_SIZE_IMMEDIATE_JOB_QUEUE];
    static NvM_QueueEntryType    NvM_StandardEntries[NVM_SIZE_STANDARD_JOB_QUEUE];
    NvM_BlockIdType blockId;

    NvM_Initialized = FALSE;
    if (ConfigPtr == NULL_PTR) {
        NVM_DET_REPORT(NVM_SID_INIT, NVM_E_PARAM_POINTER);
    } else if (NvM_IsConfigValid(ConfigPtr) == FALSE) {
        NVM_DET_REPORT(NVM_SID_INIT, NVM_E_BLOCK_CONFIG);
    } else {
        NvM_ConfigPtr = ConfigPtr;
        NvM_Admin[0].Result    = NVM_REQ_OK;
        NvM_Admin[0].DataIndex = 0u;
        NvM_Admin[0].Flags     = 0u;
        for (blockId = 1u; blockId <= ConfigPtr->NumBlocks; blockId++) {
            NvM_Admin[blockId].Result    = NVM_REQ_OK;
            NvM_Admin[blockId].DataIndex = 0u;
            NvM_Admin[blockId].Flags     = (NvM_Desc(blockId)->BlockWriteProt == TRUE) ? NVM_FLAG_WRITE_PROT : 0u;
        }
        NvM_ConfigIdRam[0]   = (uint8)(ConfigPtr->CompiledConfigId >> 8u);
        NvM_ConfigIdRam[1]   = (uint8)ConfigPtr->CompiledConfigId;
        NvM_ConfigIdMismatch = FALSE;

        NvM_StandardQueue.Entries  = NvM_StandardEntries;
        NvM_StandardQueue.Size     = NVM_SIZE_STANDARD_JOB_QUEUE;
        NvM_StandardQueue.Head     = 0u;
        NvM_StandardQueue.Count    = 0u;
        NvM_ImmediateQueue.Entries = NvM_ImmediateEntries;
        NvM_ImmediateQueue.Size    = NVM_SIZE_IMMEDIATE_JOB_QUEUE;
        NvM_ImmediateQueue.Head    = 0u;
        NvM_ImmediateQueue.Count   = 0u;

        NvM_Step         = NVM_STEP_IDLE;
        NvM_CurKind      = NVM_JOB_NONE;
        NvM_CurBlock     = NVM_CONFIG_ID_BLOCK;
        NvM_CurPtr       = NULL_PTR;
        NvM_CurSrc       = NULL_PTR;
        NvM_CurMulti     = FALSE;
        NvM_MultiKind    = NVM_MULTI_NONE;
        NvM_MultiStarted = FALSE;
        NvM_MultiFailed  = FALSE;
        NvM_MultiCancel  = FALSE;
        NvM_MultiCursor  = 0u;
        NvM_Initialized  = TRUE;
    }
}

Std_ReturnType NvM_SetDataIndex(NvM_BlockIdType BlockId, uint8 DataIndex)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_SET_DATA_INDEX, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        const NvM_BlockDescriptorType* desc;

        desc = NvM_Desc(BlockId);
        if (desc->ManagementType != NVM_BLOCK_DATASET) {
            NVM_DET_REPORT(NVM_SID_SET_DATA_INDEX, NVM_E_BLOCK_CONFIG);
            retVal = E_NOT_OK;
        } else if (DataIndex >= (uint8)(desc->NvBlockNum + desc->RomBlockNum)) {
            NVM_DET_REPORT(NVM_SID_SET_DATA_INDEX, NVM_E_PARAM_BLOCK_DATA_IDX);
            retVal = E_NOT_OK;
        } else if (NvM_Admin[BlockId].Result == NVM_REQ_PENDING) {
            NVM_DET_REPORT(NVM_SID_SET_DATA_INDEX, NVM_E_BLOCK_PENDING);
            retVal = E_NOT_OK;
        } else {
            NvM_Admin[BlockId].DataIndex = DataIndex;
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType NvM_GetDataIndex(NvM_BlockIdType BlockId, uint8* DataIndexPtr)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_GET_DATA_INDEX, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (DataIndexPtr == NULL_PTR) {
        NVM_DET_REPORT(NVM_SID_GET_DATA_INDEX, NVM_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else if (NvM_Desc(BlockId)->ManagementType != NVM_BLOCK_DATASET) {
        *DataIndexPtr = 0u;
        NVM_DET_REPORT(NVM_SID_GET_DATA_INDEX, NVM_E_BLOCK_CONFIG);
        retVal = E_NOT_OK;
    } else {
        *DataIndexPtr = NvM_Admin[BlockId].DataIndex;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType NvM_SetBlockProtection(NvM_BlockIdType BlockId, boolean ProtectionEnabled)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_SET_BLOCK_PROTECTION, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (NvM_Desc(BlockId)->WriteBlockOnce == TRUE) {
        NVM_DET_REPORT(NVM_SID_SET_BLOCK_PROTECTION, NVM_E_BLOCK_CONFIG);
        retVal = E_NOT_OK;
    } else if (NvM_Admin[BlockId].Result == NVM_REQ_PENDING) {
        NVM_DET_REPORT(NVM_SID_SET_BLOCK_PROTECTION, NVM_E_BLOCK_PENDING);
        retVal = E_NOT_OK;
    } else {
        NvM_SetFlag(BlockId, NVM_FLAG_WRITE_PROT, ProtectionEnabled);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType* RequestResultPtr)
{
    Std_ReturnType retVal;

    if (NvM_Initialized == FALSE) {
        NVM_DET_REPORT(NVM_SID_GET_ERROR_STATUS, NVM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (BlockId > NvM_ConfigPtr->NumBlocks) {
        NVM_DET_REPORT(NVM_SID_GET_ERROR_STATUS, NVM_E_PARAM_BLOCK_ID);
        retVal = E_NOT_OK;
    } else if (RequestResultPtr == NULL_PTR) {
        NVM_DET_REPORT(NVM_SID_GET_ERROR_STATUS, NVM_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else {
        *RequestResultPtr = NvM_Admin[BlockId].Result;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType BlockId, boolean BlockChanged)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_SET_RAM_BLOCK_STATUS, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (NvM_HasOwnRam(BlockId) == FALSE) {
        retVal = E_NOT_OK;                    /* no RAM block the status could refer to */
    } else if (NvM_Admin[BlockId].Result == NVM_REQ_PENDING) {
        NVM_DET_REPORT(NVM_SID_SET_RAM_BLOCK_STATUS, NVM_E_BLOCK_PENDING);
        retVal = E_NOT_OK;
    } else {
        SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
        NvM_SetFlag(BlockId, NVM_FLAG_VALID, BlockChanged);
        NvM_SetFlag(BlockId, NVM_FLAG_CHANGED, BlockChanged);
        SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

void NvM_SetBlockLockStatus(NvM_BlockIdType BlockId, boolean BlockLocked)
{
    if (NvM_CheckBlockRequest(NVM_SID_SET_BLOCK_LOCK_STATUS, BlockId) == FALSE) {
        /* nothing to do */
    } else if (NvM_Admin[BlockId].Result == NVM_REQ_PENDING) {
        NVM_DET_REPORT(NVM_SID_SET_BLOCK_LOCK_STATUS, NVM_E_BLOCK_PENDING);
    } else if (NvM_Desc(BlockId)->WriteBlockOnce == TRUE) {
        NVM_DET_REPORT(NVM_SID_SET_BLOCK_LOCK_STATUS, NVM_E_BLOCK_CONFIG);
    } else {
        NvM_SetFlag(BlockId, NVM_FLAG_LOCKED, BlockLocked);
    }
}

static Std_ReturnType NvM_RequestRead(uint8 ServiceId, NvM_BlockIdType BlockId, void* DstPtr)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(ServiceId, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if ((DstPtr == NULL_PTR) && (NvM_HasOwnRam(BlockId) == FALSE)) {
        NVM_DET_REPORT(ServiceId, NVM_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else {
        retVal = NvM_QueueRequest(ServiceId, BlockId, NVM_JOB_READ, DstPtr, NULL_PTR, FALSE, TRUE);
    }

    return retVal;
}

/* Refuses to modify the NV data of a protected block. */
static boolean NvM_CheckWritable(uint8 ServiceId, NvM_BlockIdType BlockId)
{
    boolean retVal;

    if (NvM_IsFlagSet(BlockId, NVM_FLAG_LOCKED) == TRUE) {
        NVM_DET_REPORT(ServiceId, NVM_E_BLOCK_LOCKED);
        retVal = FALSE;
    } else if ((NvM_Desc(BlockId)->WriteBlockOnce == TRUE) && (NvM_IsFlagSet(BlockId, NVM_FLAG_READ_DONE) == FALSE)) {
        NVM_DET_REPORT(ServiceId, NVM_E_WRITE_ONCE_STATUS_UNKNOWN);
        retVal = FALSE;
    } else if (NvM_IsFlagSet(BlockId, NVM_FLAG_WRITE_PROT) == TRUE) {
        NVM_DET_REPORT(ServiceId, NVM_E_WRITE_PROTECTED);
        retVal = FALSE;
    } else {
        retVal = TRUE;
    }

    return retVal;
}

static Std_ReturnType NvM_RequestWrite(uint8 ServiceId, NvM_BlockIdType BlockId, const void* SrcPtr)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(ServiceId, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        const NvM_BlockDescriptorType* desc;

        desc = NvM_Desc(BlockId);
        if ((SrcPtr == NULL_PTR) && (NvM_HasOwnRam(BlockId) == FALSE)) {
            NVM_DET_REPORT(ServiceId, NVM_E_PARAM_ADDRESS);
            retVal = E_NOT_OK;
        } else if (NvM_CheckWritable(ServiceId, BlockId) == FALSE) {
            retVal = E_NOT_OK;
        } else if ((desc->ManagementType == NVM_BLOCK_DATASET) && (NvM_Admin[BlockId].DataIndex >= desc->NvBlockNum)) {
            retVal = E_NOT_OK;                    /* ROM data sets cannot be written */
        } else {
            retVal = NvM_QueueRequest(ServiceId, BlockId, NVM_JOB_WRITE, NULL_PTR, SrcPtr,
                                    (boolean)(desc->JobPriority == 0u), FALSE);
        }
    }

    return retVal;
}

static Std_ReturnType NvM_RequestRestore(uint8 ServiceId, NvM_BlockIdType BlockId, void* DestPtr)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(ServiceId, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        const NvM_BlockDescriptorType* desc;

        desc = NvM_Desc(BlockId);
        if (NvM_HasDefaults(BlockId) == FALSE) {
            NVM_DET_REPORT(ServiceId, NVM_E_BLOCK_WITHOUT_DEFAULTS);
            retVal = E_NOT_OK;
        } else if ((DestPtr == NULL_PTR) && (NvM_HasOwnRam(BlockId) == FALSE)) {
            NVM_DET_REPORT(ServiceId, NVM_E_PARAM_ADDRESS);
            retVal = E_NOT_OK;
        } else if ((desc->ManagementType == NVM_BLOCK_DATASET) && (desc->RomBlockNum > 0u) &&
            (NvM_Admin[BlockId].DataIndex < desc->NvBlockNum)) {
            retVal = E_NOT_OK;                    /* the data index must select a ROM block */
        } else {
            retVal = NvM_QueueRequest(ServiceId, BlockId, NVM_JOB_RESTORE, DestPtr, NULL_PTR, FALSE, TRUE);
        }
    }

    return retVal;
}

Std_ReturnType NvM_ReadBlock(NvM_BlockIdType BlockId, void* NvM_DstPtr)
{
    return NvM_RequestRead(NVM_SID_READ_BLOCK, BlockId, NvM_DstPtr);
}

Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void* NvM_SrcPtr)
{
    return NvM_RequestWrite(NVM_SID_WRITE_BLOCK, BlockId, NvM_SrcPtr);
}

Std_ReturnType NvM_RestoreBlockDefaults(NvM_BlockIdType BlockId, void* NvM_DestPtr)
{
    return NvM_RequestRestore(NVM_SID_RESTORE_BLOCK_DEFAULTS, BlockId, NvM_DestPtr);
}

Std_ReturnType NvM_ReadPRAMBlock(NvM_BlockIdType BlockId)
{
    return NvM_RequestRead(NVM_SID_READ_PRAM_BLOCK, BlockId, NULL_PTR);
}

Std_ReturnType NvM_WritePRAMBlock(NvM_BlockIdType BlockId)
{
    return NvM_RequestWrite(NVM_SID_WRITE_PRAM_BLOCK, BlockId, NULL_PTR);
}

Std_ReturnType NvM_RestorePRAMBlockDefaults(NvM_BlockIdType BlockId)
{
    return NvM_RequestRestore(NVM_SID_RESTORE_PRAM_BLOCK_DEFAULTS, BlockId, NULL_PTR);
}

Std_ReturnType NvM_EraseNvBlock(NvM_BlockIdType BlockId)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_ERASE_NV_BLOCK, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (NvM_Desc(BlockId)->JobPriority != 0u) {
        NVM_DET_REPORT(NVM_SID_ERASE_NV_BLOCK, NVM_E_BLOCK_CONFIG);
        retVal = E_NOT_OK;                    /* only immediate blocks can be erased */
    } else if (NvM_CheckWritable(NVM_SID_ERASE_NV_BLOCK, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        retVal = NvM_QueueRequest(NVM_SID_ERASE_NV_BLOCK, BlockId, NVM_JOB_ERASE, NULL_PTR, NULL_PTR, FALSE, FALSE);
    }

    return retVal;
}

Std_ReturnType NvM_InvalidateNvBlock(NvM_BlockIdType BlockId)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_INVALIDATE_NV_BLOCK, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else if (NvM_CheckWritable(NVM_SID_INVALIDATE_NV_BLOCK, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        retVal = NvM_QueueRequest(NVM_SID_INVALIDATE_NV_BLOCK, BlockId, NVM_JOB_INVALIDATE, NULL_PTR, NULL_PTR, FALSE, FALSE);
    }

    return retVal;
}

Std_ReturnType NvM_CancelJobs(NvM_BlockIdType BlockId)
{
    Std_ReturnType retVal;

    if (NvM_CheckBlockRequest(NVM_SID_CANCEL_JOBS, BlockId) == FALSE) {
        retVal = E_NOT_OK;
    } else {
        boolean removed;

        SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
        removed = NvM_QueueRemove(&NvM_ImmediateQueue, BlockId);
        if (removed == FALSE) {
            removed = NvM_QueueRemove(&NvM_StandardQueue, BlockId);
        }
        SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();

        if (removed == FALSE) {
            retVal = E_NOT_OK;                    /* nothing queued, or already being processed */
        } else {
            NvM_SetResult(BlockId, NVM_REQ_CANCELED);
            retVal = E_OK;
        }
    }

    return retVal;
}

static void NvM_RequestMulti(uint8 ServiceId, NvM_MultiKindType Kind, NvM_MultiBlockRequestType Request)
{
    boolean accepted = FALSE;

    if (NvM_Initialized == FALSE) {
        NVM_DET_REPORT(ServiceId, NVM_E_UNINIT);
    } else {
        SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0();
        if (NvM_MultiKind == NVM_MULTI_NONE) {
            NvM_MultiKind       = Kind;
            NvM_MultiStarted    = FALSE;
            NvM_MultiCancel     = FALSE;
            NvM_Admin[0].Result = NVM_REQ_PENDING;
            accepted            = TRUE;
        }
        SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0();

        if ((accepted == TRUE) && (NvM_ConfigPtr->BswMMultiBlockJobStatusInformation == TRUE)) {
            BswM_NvM_CurrentJobMode(Request, NVM_REQ_PENDING);
        }
    }
}

void NvM_ReadAll(void)
{
    NvM_RequestMulti(NVM_SID_READ_ALL, NVM_MULTI_READ_ALL, NVM_READ_ALL);
}

void NvM_WriteAll(void)
{
    NvM_RequestMulti(NVM_SID_WRITE_ALL, NVM_MULTI_WRITE_ALL, NVM_WRITE_ALL);
}

void NvM_ValidateAll(void)
{
    NvM_RequestMulti(NVM_SID_VALIDATE_ALL, NVM_MULTI_VALIDATE_ALL, NVM_VALIDATE_ALL);
}

void NvM_CancelWriteAll(void)
{
    if (NvM_Initialized == FALSE) {
        NVM_DET_REPORT(NVM_SID_CANCEL_WRITE_ALL, NVM_E_UNINIT);
    } else if (NvM_MultiKind == NVM_MULTI_WRITE_ALL) {
        NvM_MultiCancel = TRUE;             /* takes effect after the block in progress */
    } else {
        /* nothing to do */
    }
}

void NvM_MainFunction(void)
{
    NvM_QueueEntryType entry;
    boolean progress = TRUE;

    if (NvM_Initialized == FALSE) {
        /* nothing to do */
    } else {
        while (progress == TRUE) {
            if (NvM_Step != NVM_STEP_IDLE) {
                progress = NvM_ProcessBlockJob();
            } else if (NvM_QueuePop(&NvM_ImmediateQueue, &entry) == TRUE) {
                NvM_StartBlockJob(entry.Kind, entry.BlockId, entry.DataPtr, entry.SrcPtr, FALSE);
            } else if ((NvM_MultiKind != NVM_MULTI_NONE) && (NvM_MultiStarted == TRUE)) {
                progress = (NvM_MultiKind == NVM_MULTI_READ_ALL) ? NvM_ReadAllNext() : NvM_WriteAllNext();
            } else if (NvM_QueuePop(&NvM_StandardQueue, &entry) == TRUE) {
                NvM_StartBlockJob(entry.Kind, entry.BlockId, entry.DataPtr, entry.SrcPtr, FALSE);
            } else if (NvM_MultiKind != NVM_MULTI_NONE) {
                NvM_StartMulti();
            } else {
                progress = FALSE;
            }
        }
    }
}

void NvM_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        NVM_DET_REPORT(NVM_SID_GET_VERSION_INFO, NVM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = NVM_VENDOR_ID;
        versioninfo->moduleID         = NVM_MODULE_ID;
        versioninfo->sw_major_version = NVM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = NVM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = NVM_SW_PATCH_VERSION;
    }
}

void NvM_JobEndNotification(void)
{
    /* The job result is fetched with MemIf_GetJobResult() by NvM_MainFunction(). */
}

void NvM_JobErrorNotification(void)
{
    /* See NvM_JobEndNotification(). */
}
