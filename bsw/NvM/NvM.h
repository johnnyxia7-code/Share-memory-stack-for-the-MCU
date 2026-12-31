/**
 * @file    NvM.h
 * @brief   NVRAM Manager (SWS_NVRAMManager) - public API.
 */
#ifndef NVM_H
#define NVM_H

#include "Std_Types.h"

#define NVM_VENDOR_ID                 STD_VENDOR_ID
#define NVM_MODULE_ID                 20u

typedef uint16 NvM_BlockIdType;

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

/* Post-build configuration root (defined by the module owner). */
typedef struct NvM_ConfigType_s NvM_ConfigType;

void NvM_Init(const NvM_ConfigType* ConfigPtr);
Std_ReturnType NvM_SetDataIndex(NvM_BlockIdType BlockId, uint8 DataIndex);
Std_ReturnType NvM_GetDataIndex(NvM_BlockIdType BlockId, uint8* DataIndexPtr);
Std_ReturnType NvM_SetBlockProtection(NvM_BlockIdType BlockId, boolean ProtectionEnabled);
Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType* RequestResultPtr);
Std_ReturnType NvM_SetRamBlockStatus(NvM_BlockIdType BlockId, boolean BlockChanged);
Std_ReturnType NvM_ReadBlock(NvM_BlockIdType BlockId, void* NvM_DstPtr);
Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void* NvM_SrcPtr);
Std_ReturnType NvM_RestoreBlockDefaults(NvM_BlockIdType BlockId, void* NvM_DestPtr);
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
