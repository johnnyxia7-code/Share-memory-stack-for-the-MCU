/* NvM configuration of the NvM unit test. */
#ifndef NVM_CFG_H
#define NVM_CFG_H

#include "Std_Types.h"

#define NVM_DEV_ERROR_DETECT              STD_ON

/* Highest block ID (size of the administrative block table). */
#define NVM_MAX_BLOCKS                    12u
/* Largest NvBlockLength; the internal buffer adds room for the CRC. */
#define NVM_MAX_BLOCK_LENGTH              64u
#define NVM_SIZE_STANDARD_JOB_QUEUE       4u
#define NVM_SIZE_IMMEDIATE_JOB_QUEUE      2u
/* Low bits of the MemIf block number that select the data set / redundant copy. */
#define NVM_DATASET_SELECTION_BITS        2u

/* Block IDs */
#define NvMConf_NvMBlockDescriptor_ConfigId       1u
#define NvMConf_NvMBlockDescriptor_Plain          2u
#define NvMConf_NvMBlockDescriptor_Crc16          3u
#define NvMConf_NvMBlockDescriptor_Redundant      4u
#define NvMConf_NvMBlockDescriptor_Dataset        5u
#define NvMConf_NvMBlockDescriptor_Immediate      6u
#define NvMConf_NvMBlockDescriptor_WriteOnce      7u
#define NvMConf_NvMBlockDescriptor_Protected      8u
#define NvMConf_NvMBlockDescriptor_NoRam          9u
#define NvMConf_NvMBlockDescriptor_ExplicitSync   10u
#define NvMConf_NvMBlockDescriptor_NotResistant   11u
#define NvMConf_NvMBlockDescriptor_AutoValidate   12u

#endif /* NVM_CFG_H */
