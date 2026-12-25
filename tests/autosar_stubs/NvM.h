/**
 * @file    NvM.h
 * @brief   Mock of the AUTOSAR NVRAM Manager interface used by the ECU
 *          reaction (AUTOSAR CP R22-11, SWS_NVRAMManager: NvM_ReadBlock
 *          [SWS_NvM_00454], NvM_WriteBlock [SWS_NvM_00455],
 *          NvM_GetErrorStatus [SWS_NvM_00451], NvM_MainFunction
 *          [SWS_NvM_00464]).
 */
#ifndef NVM_H
#define NVM_H

#include "Std_Types.h"

typedef uint16 NvM_BlockIdType;
typedef uint8  NvM_RequestResultType;

#define NVM_REQ_OK                  ((NvM_RequestResultType)0x00U)
#define NVM_REQ_NOT_OK              ((NvM_RequestResultType)0x01U)
#define NVM_REQ_PENDING             ((NvM_RequestResultType)0x02U)
#define NVM_REQ_INTEGRITY_FAILED    ((NvM_RequestResultType)0x03U)
#define NVM_REQ_BLOCK_SKIPPED       ((NvM_RequestResultType)0x04U)
#define NVM_REQ_NV_INVALIDATED      ((NvM_RequestResultType)0x05U)

Std_ReturnType NvM_ReadBlock(NvM_BlockIdType BlockId, void *NvM_DstPtr);
Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void *NvM_SrcPtr);
Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType *RequestResultPtr);
void NvM_MainFunction(void);

/* --- generated block identifiers of the example system -------------------- */
/* 0 is reserved for the multi block requests, 1 for the configuration id */
#define NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory     ((NvM_BlockIdType)0x0012U)

#endif /* NVM_H */
