#ifndef NVM_CFG_H
#define NVM_CFG_H

#include "NvM.h"

#define NVM_DEV_ERROR_DETECT                        STD_ON
#define NVM_MAX_BLOCKS                              6u
#define NVM_MAX_BLOCK_LENGTH                        256u
#define NVM_SIZE_STANDARD_JOB_QUEUE                 8u
#define NVM_SIZE_IMMEDIATE_JOB_QUEUE                2u
#define NVM_DATASET_SELECTION_BITS                  2u
#define NVM_CFG_COMPILED_CONFIG_ID                  0x0001u

#define NvMConf_NvMBlockDescriptor_ConfigId         1u
#define NvMConf_NvMBlockDescriptor_DemStatus        2u
#define NvMConf_NvMBlockDescriptor_DemPrimaryMemory 3u
#define NvMConf_NvMBlockDescriptor_Vin              4u
#define NvMConf_NvMBlockDescriptor_Calibration      5u

#define NVM_BLOCK_LENGTH_Vin                        17u
#define NVM_BLOCK_LENGTH_Calibration                4u

/* Permanent RAM blocks of the application */
extern uint8 NvM_RamBlock_Vin[NVM_BLOCK_LENGTH_Vin];
extern uint8 NvM_RamBlock_Calibration[NVM_BLOCK_LENGTH_Calibration];

extern const NvM_ConfigType NvM_Config;

#endif /* NVM_CFG_H */
