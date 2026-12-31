#ifndef FEE_CFG_H
#define FEE_CFG_H

#include "Fee.h"

#define FEE_DEV_ERROR_DETECT                              STD_ON
#define FEE_MAX_BLOCKS                                    8u
#define FEE_WORK_BUFFER_SIZE                              64u

/* Fee block number = (NvM base number << NVM_DATASET_SELECTION_BITS) | copy */
#define FeeConf_FeeBlockConfiguration_ConfigId_0          4u
#define FeeConf_FeeBlockConfiguration_ConfigId_1          5u
#define FeeConf_FeeBlockConfiguration_DemStatus           8u
#define FeeConf_FeeBlockConfiguration_DemPrimaryMemory    12u
#define FeeConf_FeeBlockConfiguration_Vin                 16u
#define FeeConf_FeeBlockConfiguration_Calibration_0       20u
#define FeeConf_FeeBlockConfiguration_Calibration_1       21u

extern const Fee_ConfigType Fee_Config;

#endif /* FEE_CFG_H */
