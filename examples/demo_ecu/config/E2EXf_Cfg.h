#ifndef E2EXF_CFG_H
#define E2EXF_CFG_H

#include "E2EXf.h"

#define E2EXF_DEV_ERROR_DETECT                  STD_ON

/* E2E Data IDs agreed with the communication partners */
#define E2EXF_DATAID_WheelSpeeds                0x0101u
#define E2EXF_DATAID_TorqueRequest              0x0200u
#define E2EXF_DATAID_VehicleStatus              0x00010010u
#define E2EXF_DATAID_DriverCommand              0x00010011u

/* Profile 4 header inserted behind the 8 byte SOME/IP header */
#define E2EXF_P04_HEADER_BYTES                  12u

extern const E2EXf_ConfigType E2EXf_Config;

/* In-place transformers inside the Com signal group arrays (profile 5) */
uint8 E2EXf_Com_WheelSpeeds(uint8* buffer, uint32* bufferLength, uint32 inputBufferLength);
uint8 E2EXf_Inv_Com_TorqueRequest(uint8* buffer, uint32* bufferLength, uint32 inputBufferLength);

/* Out-of-place transformers behind the SOME/IP serializer (profile 4) */
uint8 E2EXf_LdCom_VehicleStatus(uint8* buffer, uint32* bufferLength, const uint8* inputBuffer,
                                uint32 inputBufferLength);
uint8 E2EXf_Inv_LdCom_DriverCommand(uint8* buffer, uint32* bufferLength, const uint8* inputBuffer,
                                    uint32 inputBufferLength);

#endif /* E2EXF_CFG_H */
