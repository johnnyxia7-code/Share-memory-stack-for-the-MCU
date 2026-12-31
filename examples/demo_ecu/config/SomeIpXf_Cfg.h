#ifndef SOMEIPXF_CFG_H
#define SOMEIPXF_CFG_H

#include "SomeIpXf.h"
#include "Rte_Type.h"

#define SOMEIPXF_DEV_ERROR_DETECT               STD_ON

/* Sizes of the buffers the RTE provides (header + largest payload) */
#define SOMEIPXF_BUFFER_SIZE_VehicleStatus      40u
#define SOMEIPXF_BUFFER_SIZE_DriverCommand      16u
#define SOMEIPXF_BUFFER_SIZE_SetLimit           16u

#define SOMEIPXF_INTERFACE_VERSION              1u

extern const SomeIpXf_ConfigType SomeIpXf_Config;

/* Transformer functions (transformerId = LdCom_<LdComIPduName>) */
uint8 SomeIpXf_LdCom_VehicleStatus(uint8* buffer, uint32* bufferLength, const VehicleStatus_T* dataElement);
uint8 SomeIpXf_Inv_LdCom_DriverCommand(const uint8* buffer, uint32 bufferLength, DriverCommand_T* dataElement);

/* CalibrationService.SetTorqueLimit(IN uint16 limit, OUT uint16 applied), server side */
uint8 SomeIpXf_Inv_LdCom_SetLimitRequest(Rte_Cs_TransactionHandleType* TransactionHandle, const uint8* buffer,
                                         uint32 bufferLength, uint16* limit);
uint8 SomeIpXf_LdCom_SetLimitResponse(const Rte_Cs_TransactionHandleType* TransactionHandle, uint8* buffer,
                                      uint32* bufferLength, Std_ReturnType returnValue, uint16 applied);

#endif /* SOMEIPXF_CFG_H */
