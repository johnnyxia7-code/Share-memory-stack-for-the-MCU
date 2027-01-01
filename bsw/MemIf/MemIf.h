/**
 * @file    MemIf.h
 * @brief   Memory Abstraction Interface (SWS_MemoryAbstractionInterface).
 *
 * Dispatches the block services of the NvM to the memory abstraction module
 * that owns the addressed device (Fee, Ea).  The devices are described by a
 * link-time table of function pointers, so the static code does not depend on
 * a particular abstraction module:
 *
 *   const MemIf_DeviceType MemIf_DeviceTable[MEMIF_NUMBER_OF_DEVICES] = {
 *       { Fee_Read, Fee_Write, Fee_Cancel, Fee_GetStatus, Fee_GetJobResult,
 *         Fee_InvalidateBlock, Fee_EraseImmediateBlock, Fee_SetMode }
 *   };
 */
#ifndef MEMIF_H
#define MEMIF_H

#include "MemIf_Types.h"

#define MEMIF_VENDOR_ID                   STD_VENDOR_ID
#define MEMIF_MODULE_ID                   22u
#define MEMIF_SW_MAJOR_VERSION            1u
#define MEMIF_SW_MINOR_VERSION            0u
#define MEMIF_SW_PATCH_VERSION            0u

/* Service IDs */
#define MEMIF_SID_SET_MODE                0x01u
#define MEMIF_SID_READ                    0x02u
#define MEMIF_SID_WRITE                   0x03u
#define MEMIF_SID_CANCEL                  0x04u
#define MEMIF_SID_GET_STATUS              0x05u
#define MEMIF_SID_GET_JOB_RESULT          0x06u
#define MEMIF_SID_INVALIDATE_BLOCK        0x07u
#define MEMIF_SID_GET_VERSION_INFO        0x08u
#define MEMIF_SID_ERASE_IMMEDIATE_BLOCK   0x09u

/* Development errors */
#define MEMIF_E_PARAM_DEVICE              0x01u
#define MEMIF_E_PARAM_POINTER             0x02u

/** Services of one memory abstraction module (signatures of Fee / Ea). */
typedef struct {
    Std_ReturnType      (*Read)(uint16 BlockNumber, uint16 BlockOffset, uint8* DataBufferPtr, uint16 Length);
    Std_ReturnType      (*Write)(uint16 BlockNumber, const uint8* DataBufferPtr);
    void                (*Cancel)(void);
    MemIf_StatusType    (*GetStatus)(void);
    MemIf_JobResultType (*GetJobResult)(void);
    Std_ReturnType      (*InvalidateBlock)(uint16 BlockNumber);
    Std_ReturnType      (*EraseImmediateBlock)(uint16 BlockNumber);
    void                (*SetMode)(MemIf_ModeType Mode);
} MemIf_DeviceType;

/* The link-time device table MemIf_DeviceTable[MEMIF_NUMBER_OF_DEVICES] is
 * declared in MemIf_Cfg.h, which knows its size, and defined in MemIf_Lcfg.c. */

void MemIf_SetMode(MemIf_ModeType Mode);
Std_ReturnType MemIf_Read(uint16 DeviceIndex, uint16 BlockNumber, uint16 BlockOffset,
                          uint8* DataBufferPtr, uint16 Length);
Std_ReturnType MemIf_Write(uint16 DeviceIndex, uint16 BlockNumber, const uint8* DataBufferPtr);
void MemIf_Cancel(uint16 DeviceIndex);
MemIf_StatusType MemIf_GetStatus(uint16 DeviceIndex);
MemIf_JobResultType MemIf_GetJobResult(uint16 DeviceIndex);
Std_ReturnType MemIf_InvalidateBlock(uint16 DeviceIndex, uint16 BlockNumber);
Std_ReturnType MemIf_EraseImmediateBlock(uint16 DeviceIndex, uint16 BlockNumber);
void MemIf_GetVersionInfo(Std_VersionInfoType* VersionInfoPtr);

#endif /* MEMIF_H */
