#ifndef COMXF_CFG_H
#define COMXF_CFG_H

#include "ComXf.h"
#include "Rte_Type.h"

#define COMXF_DEV_ERROR_DETECT          STD_ON

/* Transformer functions (transformerId = Com_<ComSignalGroupName>) */
uint8 ComXf_Com_WheelSpeeds(uint8* buffer, uint32* bufferLength, const WheelSpeeds_T* dataElement);
uint8 ComXf_Inv_Com_TorqueRequest(const uint8* buffer, uint32 bufferLength, TorqueRequest_T* dataElement);

#endif /* COMXF_CFG_H */
