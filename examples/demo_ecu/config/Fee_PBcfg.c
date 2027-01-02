/** @file Fee_PBcfg.c  @brief Flash EEPROM emulation: two logical sectors of 4 KiB. */
#include "Fee_Cfg.h"
#include "NvM_Cfg.h"
#include "Dem_Cfg.h"
#include "Dem_NvData.h"

#define FEE_CRC16_LENGTH    2u

static const Fee_BlockConfigType Fee_Blocks[] = {
    { FeeConf_FeeBlockConfiguration_ConfigId_0,       2u + FEE_CRC16_LENGTH, FALSE },
    { FeeConf_FeeBlockConfiguration_ConfigId_1,       2u + FEE_CRC16_LENGTH, FALSE },
    { FeeConf_FeeBlockConfiguration_DemStatus,        (uint16)(sizeof(Dem_NvStatusDataType) + FEE_CRC16_LENGTH), FALSE },
    { FeeConf_FeeBlockConfiguration_DemPrimaryMemory, (uint16)(sizeof(Dem_NvPrimaryMemoryType) + FEE_CRC16_LENGTH), FALSE },
    { FeeConf_FeeBlockConfiguration_Vin,              NVM_BLOCK_LENGTH_Vin + FEE_CRC16_LENGTH, FALSE },
    { FeeConf_FeeBlockConfiguration_Calibration_0,    NVM_BLOCK_LENGTH_Calibration + FEE_CRC16_LENGTH, FALSE },
    { FeeConf_FeeBlockConfiguration_Calibration_1,    NVM_BLOCK_LENGTH_Calibration + FEE_CRC16_LENGTH, FALSE }
};

static const Fee_SectorConfigType Fee_Sectors[] = {
    { 0u,    4096u },
    { 4096u, 4096u }
};

const Fee_ConfigType Fee_Config = {
    Fee_Blocks, (uint16)(sizeof(Fee_Blocks) / sizeof(Fee_Blocks[0])),
    Fee_Sectors, 2u,
    8u,
    NvM_JobEndNotification,
    NvM_JobErrorNotification
};
