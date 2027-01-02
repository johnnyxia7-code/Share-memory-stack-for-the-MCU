/**
 * @file    NvM.h
 * @brief   NVRAM Manager (SWS_NVRAMManager) - public API.
 *
 * Block identifiers: 0 addresses the multi-block request result
 * (NvM_GetErrorStatus only), 1 is the configuration ID block, the application
 * blocks start at 2.  Block descriptor i of the configuration describes
 * block i + 1.
 *
 * NV layout of a block: user data followed by the CRC (big endian) when one
 * is configured.  The block number passed to the MemIf is
 * (NvBlockBaseNumber << NVM_DATASET_SELECTION_BITS) | copy, where copy is the
 * dataset index or 0 / 1 for the two copies of a redundant block.
 */
#ifndef NVM_H
#define NVM_H

#include "Std_Types.h"

#define NVM_VENDOR_ID                 STD_VENDOR_ID
#define NVM_MODULE_ID                 20u
#define NVM_SW_MAJOR_VERSION          1u
#define NVM_SW_MINOR_VERSION          0u
#define NVM_SW_PATCH_VERSION          0u

/* Service IDs */
#define NVM_SID_INIT                          0x00u
#define NVM_SID_SET_DATA_INDEX                0x01u
#define NVM_SID_GET_DATA_INDEX                0x02u
#define NVM_SID_SET_BLOCK_PROTECTION          0x03u
#define NVM_SID_GET_ERROR_STATUS              0x04u
#define NVM_SID_SET_RAM_BLOCK_STATUS          0x05u
#define NVM_SID_READ_BLOCK                    0x06u
#define NVM_SID_WRITE_BLOCK                   0x07u
#define NVM_SID_RESTORE_BLOCK_DEFAULTS        0x08u
#define NVM_SID_ERASE_NV_BLOCK                0x09u
#define NVM_SID_CANCEL_WRITE_ALL              0x0Au
#define NVM_SID_INVALIDATE_NV_BLOCK           0x0Bu
#define NVM_SID_READ_ALL                      0x0Cu
#define NVM_SID_WRITE_ALL                     0x0Du
#define NVM_SID_MAIN_FUNCTION                 0x0Eu
#define NVM_SID_GET_VERSION_INFO              0x0Fu
#define NVM_SID_CANCEL_JOBS                   0x10u
#define NVM_SID_JOB_END_NOTIFICATION          0x11u
#define NVM_SID_JOB_ERROR_NOTIFICATION        0x12u
#define NVM_SID_SET_BLOCK_LOCK_STATUS         0x13u
#define NVM_SID_READ_PRAM_BLOCK               0x16u
#define NVM_SID_WRITE_PRAM_BLOCK              0x17u
#define NVM_SID_RESTORE_PRAM_BLOCK_DEFAULTS   0x18u
#define NVM_SID_VALIDATE_ALL                  0x19u

/* Development errors */
#define NVM_E_PARAM_BLOCK_ID                  0x0Au
#define NVM_E_PARAM_BLOCK_DATA_IDX            0x0Cu
#define NVM_E_PARAM_ADDRESS                   0x0Du
#define NVM_E_PARAM_DATA                      0x0Eu
#define NVM_E_PARAM_POINTER                   0x0Fu
#define NVM_E_BLOCK_WITHOUT_DEFAULTS          0x11u
#define NVM_E_UNINIT                          0x14u
#define NVM_E_BLOCK_PENDING                   0x15u
#define NVM_E_BLOCK_CONFIG                    0x18u
#define NVM_E_BLOCK_LOCKED                    0x19u
#define NVM_E_WRITE_ONCE_STATUS_UNKNOWN       0x1Au
#define NVM_E_WRITE_PROTECTED                 0x1Bu

/* Runtime errors */
#define NVM_E_QUEUE_FULL                      0xA0u

typedef uint16 NvM_BlockIdType;

/** Block ID of the configuration ID block. */
#define NVM_CONFIG_ID_BLOCK           ((NvM_BlockIdType)1u)

typedef uint8 NvM_RequestResultType;
#define NVM_REQ_OK                    0x00u
#define NVM_REQ_NOT_OK                0x01u
#define NVM_REQ_PENDING               0x02u
#define NVM_REQ_INTEGRITY_FAILED      0x03u
#define NVM_REQ_BLOCK_SKIPPED         0x04u
#define NVM_REQ_NV_INVALIDATED        0x05u
#define NVM_REQ_CANCELED              0x06u
#define NVM_REQ_REDUNDANCY_FAILED     0x07u
#define NVM_REQ_RESTORED_DEFAULTS     0x08u

typedef uint8 NvM_MultiBlockRequestType;
#define NVM_READ_ALL                  0x00u
#define NVM_WRITE_ALL                 0x01u
#define NVM_VALIDATE_ALL              0x02u
#define NVM_FIRST_INIT_ALL            0x03u
#define NVM_CANCEL_WRITE_ALL          0x04u

/** Request reported to the single block callback. */
typedef uint8 NvM_BlockRequestType;
#define NVM_READ_BLOCK                0x00u
#define NVM_WRITE_BLOCK               0x01u
#define NVM_RESTORE_BLOCK_DEFAULTS    0x02u
#define NVM_ERASE_NV_BLOCK            0x03u
#define NVM_INVALIDATE_NV_BLOCK       0x04u
#define NVM_READ_ALL_BLOCK            0x05u

/** Request reported to the init block callback. */
typedef uint8 NvM_InitBlockRequestType;
#define NVM_INIT_READ_BLOCK               0x00u
#define NVM_INIT_RESTORE_BLOCK_DEFAULTS   0x01u
#define NVM_INIT_READ_ALL_BLOCK           0x02u
#define NVM_INIT_FIRST_INIT_ALL           0x03u

typedef enum {
    NVM_BLOCK_NATIVE    = 0,    /* one NV block                                       */
    NVM_BLOCK_REDUNDANT = 1,    /* two NV blocks with the same content                */
    NVM_BLOCK_DATASET   = 2     /* NvBlockNum NV blocks + RomBlockNum ROM blocks,     */
                                /* selected with NvM_SetDataIndex                     */
} NvM_BlockManagementType;

typedef enum {
    NVM_CRC_NONE = 0,
    NVM_CRC16    = 1,           /* CRC-16 CCITT-FALSE */
    NVM_CRC32    = 2            /* CRC-32 Ethernet    */
} NvM_BlockCrcType;

/** Failures that AUTOSAR reports as production errors (see NvM_ConfigType::ProductionErrorCallback). */
typedef enum {
    NVM_E_INTEGRITY_FAILED   = 0,   /* block inconsistent or CRC mismatch when reading */
    NVM_E_REQ_FAILED         = 1,   /* the memory abstraction reported a failed job    */
    NVM_E_LOSS_OF_REDUNDANCY = 2    /* only one copy of a redundant block is intact    */
} NvM_ProductionErrorType;

typedef Std_ReturnType (*NvM_SingleBlockCallbackType)(NvM_BlockRequestType BlockRequest,
                                                      NvM_RequestResultType JobResult);
typedef Std_ReturnType (*NvM_InitBlockCallbackType)(NvM_InitBlockRequestType InitBlockRequest);
typedef Std_ReturnType (*NvM_MultiBlockCallbackType)(NvM_MultiBlockRequestType MultiBlockRequest,
                                                     NvM_RequestResultType JobResult);
/** Explicit synchronisation: copy the RAM block of the application into the NvM buffer. */
typedef Std_ReturnType (*NvM_WriteRamBlockToNvmType)(void* NvMBuffer);
/** Explicit synchronisation: copy the NvM buffer into the RAM block of the application. */
typedef Std_ReturnType (*NvM_ReadRamBlockFromNvmType)(const void* NvMBuffer);
typedef void (*NvM_ProductionErrorCallbackType)(NvM_BlockIdType BlockId, NvM_ProductionErrorType Error);

/** One NVRAM block (NvMBlockDescriptor). */
typedef struct {
    NvM_BlockManagementType     ManagementType;
    NvM_BlockCrcType            CrcType;
    uint16                      NvBlockLength;          /* user data bytes (<= NVM_MAX_BLOCK_LENGTH)      */
    uint16                      NvBlockBaseNumber;      /* see file header                                */
    uint8                       DeviceId;               /* MemIf device index                             */
    uint8                       NvBlockNum;             /* NV datasets of a DATASET block (else unused)   */
    uint8                       RomBlockNum;            /* ROM datasets of a DATASET block (else unused)  */
    uint8                       JobPriority;            /* 0 = immediate, everything else = standard      */
    uint8                       MaxNumOfReadRetries;
    uint8                       MaxNumOfWriteRetries;
    void*                       RamBlockDataAddress;    /* permanent RAM block or NULL_PTR                */
    const void*                 RomBlockDataAddress;    /* default data or NULL_PTR (DATASET: RomBlockNum */
                                                        /* consecutive data sets)                         */
    NvM_InitBlockCallbackType   InitBlockCallback;      /* provides defaults when there is no ROM block   */
    NvM_SingleBlockCallbackType SingleBlockCallback;    /* job end of every request of the block          */
    NvM_ReadRamBlockFromNvmType ReadRamBlockFromNvCallback;  /* explicit synchronisation (no permanent    */
    NvM_WriteRamBlockToNvmType  WriteRamBlockToNvCallback;   /* RAM block), both or none                  */
    boolean                     SelectBlockForReadAll;
    boolean                     SelectBlockForWriteAll;
    boolean                     BlockUseAutoValidation; /* NvM_ValidateAll marks the RAM block changed    */
    boolean                     BlockWriteProt;         /* write protected after NvM_Init                 */
    boolean                     WriteBlockOnce;         /* write protected once it holds valid data       */
    boolean                     ResistantToChangedSw;   /* keep NV data when the configuration ID changes */
    boolean                     BswMBlockStatusInformation;  /* report status changes to the BswM         */
} NvM_BlockDescriptorType;

typedef struct NvM_ConfigType_s {
    const NvM_BlockDescriptorType*  BlockDescriptors;   /* [0] = block 1 (configuration ID, 2 bytes)      */
    uint16                          NumBlocks;          /* <= NVM_MAX_BLOCKS                              */
    uint16                          CompiledConfigId;
    boolean                         DynamicConfiguration;   /* restore defaults of non-resistant blocks   */
                                                            /* when the stored configuration ID differs   */
    boolean                         BswMMultiBlockJobStatusInformation;
    NvM_MultiBlockCallbackType      MultiBlockCallback;         /* may be NULL_PTR */
    NvM_ProductionErrorCallbackType ProductionErrorCallback;    /* may be NULL_PTR */
} NvM_ConfigType;

void NvM_Init(const NvM_ConfigType* ConfigPtr);
Std_ReturnType NvM_SetDataIndex(NvM_BlockIdType BlockId, uint8 DataIndex);
Std_ReturnType NvM_GetDataIndex(NvM_BlockIdType BlockId, uint8* DataIndexPtr);
Std_ReturnType NvM_SetBlockProtection(NvM_BlockIdType BlockId, boolean ProtectionEnabled);
Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType* RequestResultPtr);
Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType BlockId, boolean BlockChanged);
void NvM_SetBlockLockStatus(NvM_BlockIdType BlockId, boolean BlockLocked);
Std_ReturnType NvM_ReadBlock(NvM_BlockIdType BlockId, void* NvM_DstPtr);
Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void* NvM_SrcPtr);
Std_ReturnType NvM_RestoreBlockDefaults(NvM_BlockIdType BlockId, void* NvM_DestPtr);
Std_ReturnType NvM_ReadPRAMBlock(NvM_BlockIdType BlockId);
Std_ReturnType NvM_WritePRAMBlock(NvM_BlockIdType BlockId);
Std_ReturnType NvM_RestorePRAMBlockDefaults(NvM_BlockIdType BlockId);
Std_ReturnType NvM_EraseNvBlock(NvM_BlockIdType BlockId);
Std_ReturnType NvM_InvalidateNvBlock(NvM_BlockIdType BlockId);
Std_ReturnType NvM_CancelJobs(NvM_BlockIdType BlockId);
void NvM_ReadAll(void);
void NvM_WriteAll(void);
void NvM_CancelWriteAll(void);
void NvM_ValidateAll(void);
void NvM_MainFunction(void);
void NvM_GetVersionInfo(Std_VersionInfoType* versioninfo);

/* Callbacks used by the underlying memory abstraction (polling is supported as well). */
void NvM_JobEndNotification(void);
void NvM_JobErrorNotification(void);

#endif /* NVM_H */
