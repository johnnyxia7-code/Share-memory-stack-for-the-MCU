/* Fee configuration of the memory stack example. */
#ifndef FEE_CFG_H
#define FEE_CFG_H

#include "Fee.h"

#define FEE_DEV_ERROR_DETECT              STD_ON

/* Maximum number of configured blocks (size of the RAM block index). */
#define FEE_MAX_BLOCKS                    16u
/* Bytes of the buffer used for scanning and for copying during a sector swap
 * (a multiple of the virtual page size).                                     */
#define FEE_WORK_BUFFER_SIZE              64u

/* Block numbers = (NvM block base number << NVM_DATASET_SELECTION_BITS) | copy */
#define FeeConf_FeeBlockConfiguration_ConfigId_0      4u
#define FeeConf_FeeBlockConfiguration_ConfigId_1      5u
#define FeeConf_FeeBlockConfiguration_Odometer        8u
#define FeeConf_FeeBlockConfiguration_Calibration_0   12u
#define FeeConf_FeeBlockConfiguration_Calibration_1   13u
#define FeeConf_FeeBlockConfiguration_DtcMemory       16u
#define FeeConf_FeeBlockConfiguration_CrashRecord     20u
#define FeeConf_FeeBlockConfiguration_Profile_0       24u
#define FeeConf_FeeBlockConfiguration_Profile_1       25u
#define FeeConf_FeeBlockConfiguration_Vin             28u

extern const Fee_ConfigType Fee_Config;

#endif /* FEE_CFG_H */
