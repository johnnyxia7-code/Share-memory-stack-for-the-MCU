/**
 * @file    NvM_PBcfg.c
 * @brief   NVRAM blocks of the demo ECU.
 *
 *   1  ConfigId          redundant, CRC16   configuration ID of the NvM
 *   2  DemStatus         native,    CRC16   UDS status bytes of all events
 *   3  DemPrimaryMemory  native,    CRC16   event memory entries
 *   4  Vin               native,    CRC16   vehicle identification number (DID 0xF190)
 *   5  Calibration       redundant, CRC16   torque limit (DID 0x0101)
 */
#include "NvM_Cfg.h"
#include "MemIf_Cfg.h"
#include "Dem_Cfg.h"
#include "Dem_NvData.h"

uint8 NvM_RamBlock_Vin[NVM_BLOCK_LENGTH_Vin];
uint8 NvM_RamBlock_Calibration[NVM_BLOCK_LENGTH_Calibration];

static const uint8 NvM_Default_Vin[NVM_BLOCK_LENGTH_Vin] = {
    'D', 'E', 'M', 'O', 'E', 'C', 'U', '0', '0', '0', '0', '0', '0', '0', '0', '0', '1'
};
static const uint8 NvM_Default_Calibration[NVM_BLOCK_LENGTH_Calibration] = { 0x01u, 0x2Cu, 0x00u, 0x00u };  /* 300 Nm */

/* The Dem blocks must fit the NvM work buffer. */
typedef char NvM_Cfg_CheckDemStatusFits[(sizeof(Dem_NvStatusDataType) <= NVM_MAX_BLOCK_LENGTH) ? 1 : -1];
typedef char NvM_Cfg_CheckDemMemoryFits[(sizeof(Dem_NvPrimaryMemoryType) <= NVM_MAX_BLOCK_LENGTH) ? 1 : -1];

#define NVM_NO_CALLBACKS    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
/* Job end callback of the Dem: marks changes that arrived while the block was busy. */
#define NVM_DEM_CALLBACKS   NULL_PTR, Dem_NvM_JobFinished, NULL_PTR, NULL_PTR
#define NVM_FEE             MemIfConf_MemIfDevice_Fee

static const NvM_BlockDescriptorType NvM_BlockDescriptors[] = {
    /* 1: configuration ID */
    { NVM_BLOCK_REDUNDANT, NVM_CRC16, 2u, 1u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      NULL_PTR, NULL_PTR, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 2: Dem status bytes */
    { NVM_BLOCK_NATIVE, NVM_CRC16, (uint16)sizeof(Dem_NvStatusDataType), 2u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      &Dem_NvStatusData, NULL_PTR, NVM_DEM_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 3: Dem event memory */
    { NVM_BLOCK_NATIVE, NVM_CRC16, (uint16)sizeof(Dem_NvPrimaryMemoryType), 3u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      &Dem_NvPrimaryMemory, NULL_PTR, NVM_DEM_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 4: VIN */
    { NVM_BLOCK_NATIVE, NVM_CRC16, NVM_BLOCK_LENGTH_Vin, 4u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      NvM_RamBlock_Vin, NvM_Default_Vin, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 5: calibration */
    { NVM_BLOCK_REDUNDANT, NVM_CRC16, NVM_BLOCK_LENGTH_Calibration, 5u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      NvM_RamBlock_Calibration, NvM_Default_Calibration, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE }
};

const NvM_ConfigType NvM_Config = {
    NvM_BlockDescriptors, 5u,
    NVM_CFG_COMPILED_CONFIG_ID,
    FALSE,
    TRUE,                       /* report ReadAll / WriteAll progress to the BswM */
    NULL_PTR,
    NULL_PTR
};
