/* MemIf device table of the memory stack example: one device, the Fee. */
#include "MemIf.h"
#include "MemIf_Cfg.h"
#include "Fee.h"

const MemIf_DeviceType MemIf_DeviceTable[MEMIF_NUMBER_OF_DEVICES] = {
    { Fee_Read, Fee_Write, Fee_Cancel, Fee_GetStatus, Fee_GetJobResult,
      Fee_InvalidateBlock, Fee_EraseImmediateBlock, Fee_SetMode }
};
