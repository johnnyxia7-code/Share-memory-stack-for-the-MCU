/**
 * @file    MemIf.c
 * @brief   Memory Abstraction Interface implementation.
 */
#include "MemIf.h"
#include "MemIf_Cfg.h"

#if (MEMIF_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define MEMIF_DET_REPORT(api, err)  (void)Det_ReportError(MEMIF_MODULE_ID, 0u, (api), (err))
#else
#define MEMIF_DET_REPORT(api, err)
#endif

void MemIf_SetMode(MemIf_ModeType Mode)
{
    uint16 device;

    for (device = 0u; device < MEMIF_NUMBER_OF_DEVICES; device++) {
        MemIf_DeviceTable[device].SetMode(Mode);
    }
}

Std_ReturnType MemIf_Read(uint16 DeviceIndex, uint16 BlockNumber, uint16 BlockOffset,
                          uint8* DataBufferPtr, uint16 Length)
{
    Std_ReturnType retVal;

    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_READ, MEMIF_E_PARAM_DEVICE);
        retVal = E_NOT_OK;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].Read(BlockNumber, BlockOffset, DataBufferPtr, Length);
    }

    return retVal;
}

Std_ReturnType MemIf_Write(uint16 DeviceIndex, uint16 BlockNumber, const uint8* DataBufferPtr)
{
    Std_ReturnType retVal;

    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_WRITE, MEMIF_E_PARAM_DEVICE);
        retVal = E_NOT_OK;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].Write(BlockNumber, DataBufferPtr);
    }

    return retVal;
}

void MemIf_Cancel(uint16 DeviceIndex)
{
    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_CANCEL, MEMIF_E_PARAM_DEVICE);
    } else {
        MemIf_DeviceTable[DeviceIndex].Cancel();
    }
}

MemIf_StatusType MemIf_GetStatus(uint16 DeviceIndex)
{
    MemIf_StatusType retVal;
    MemIf_StatusType result = MEMIF_IDLE;

    if (DeviceIndex == MEMIF_BROADCAST_ID) {
        uint16 device;

        /* Combined status: UNINIT dominates BUSY dominates BUSY_INTERNAL dominates IDLE. */
        for (device = 0u; device < MEMIF_NUMBER_OF_DEVICES; device++) {
            MemIf_StatusType status = MemIf_DeviceTable[device].GetStatus();

            if (status == MEMIF_UNINIT) {
                result = MEMIF_UNINIT;
            } else if ((status == MEMIF_BUSY) && (result != MEMIF_UNINIT)) {
                result = MEMIF_BUSY;
            } else if ((status == MEMIF_BUSY_INTERNAL) && (result == MEMIF_IDLE)) {
                result = MEMIF_BUSY_INTERNAL;
            } else {
                /* keep the current combined status */
            }
        }
        retVal = result;
    } else if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_GET_STATUS, MEMIF_E_PARAM_DEVICE);
        retVal = MEMIF_UNINIT;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].GetStatus();
    }

    return retVal;
}

MemIf_JobResultType MemIf_GetJobResult(uint16 DeviceIndex)
{
    MemIf_JobResultType retVal;

    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_GET_JOB_RESULT, MEMIF_E_PARAM_DEVICE);
        retVal = MEMIF_JOB_FAILED;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].GetJobResult();
    }

    return retVal;
}

Std_ReturnType MemIf_InvalidateBlock(uint16 DeviceIndex, uint16 BlockNumber)
{
    Std_ReturnType retVal;

    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_INVALIDATE_BLOCK, MEMIF_E_PARAM_DEVICE);
        retVal = E_NOT_OK;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].InvalidateBlock(BlockNumber);
    }

    return retVal;
}

Std_ReturnType MemIf_EraseImmediateBlock(uint16 DeviceIndex, uint16 BlockNumber)
{
    Std_ReturnType retVal;

    if (DeviceIndex >= MEMIF_NUMBER_OF_DEVICES) {
        MEMIF_DET_REPORT(MEMIF_SID_ERASE_IMMEDIATE_BLOCK, MEMIF_E_PARAM_DEVICE);
        retVal = E_NOT_OK;
    } else {
        retVal = MemIf_DeviceTable[DeviceIndex].EraseImmediateBlock(BlockNumber);
    }

    return retVal;
}

void MemIf_GetVersionInfo(Std_VersionInfoType* VersionInfoPtr)
{
    if (VersionInfoPtr == NULL_PTR) {
        MEMIF_DET_REPORT(MEMIF_SID_GET_VERSION_INFO, MEMIF_E_PARAM_POINTER);
    } else {
        VersionInfoPtr->vendorID         = MEMIF_VENDOR_ID;
        VersionInfoPtr->moduleID         = MEMIF_MODULE_ID;
        VersionInfoPtr->sw_major_version = MEMIF_SW_MAJOR_VERSION;
        VersionInfoPtr->sw_minor_version = MEMIF_SW_MINOR_VERSION;
        VersionInfoPtr->sw_patch_version = MEMIF_SW_PATCH_VERSION;
    }
}
