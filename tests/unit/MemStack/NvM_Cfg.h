/* NvM configuration of the memory stack example. */
#ifndef NVM_CFG_H
#define NVM_CFG_H

#include "NvM.h"

#define NVM_DEV_ERROR_DETECT              STD_ON

/* Highest block ID (size of the administrative block table). */
#define NVM_MAX_BLOCKS                    8u
/* Largest NvBlockLength; the internal buffer adds room for the CRC. */
#define NVM_MAX_BLOCK_LENGTH              100u
#define NVM_SIZE_STANDARD_JOB_QUEUE       8u
#define NVM_SIZE_IMMEDIATE_JOB_QUEUE      2u
/* Low bits of the MemIf block number that select the data set / redundant copy. */
#define NVM_DATASET_SELECTION_BITS        2u

#define NVM_CFG_COMPILED_CONFIG_ID        0x0101u

/* Block IDs (0 = multi-block request result, 1 = configuration ID) */
#define NvMConf_NvMBlockDescriptor_ConfigId       1u
#define NvMConf_NvMBlockDescriptor_Odometer       2u
#define NvMConf_NvMBlockDescriptor_Calibration    3u
#define NvMConf_NvMBlockDescriptor_DtcMemory      4u
#define NvMConf_NvMBlockDescriptor_CrashRecord    5u
#define NvMConf_NvMBlockDescriptor_Profile        6u
#define NvMConf_NvMBlockDescriptor_Vin            7u

extern const NvM_ConfigType NvM_Config;

#endif /* NVM_CFG_H */
