/* NvM configuration of the memory stack example. */
#include "NvM_Cfg.h"
#include "MemIf_Cfg.h"
#include "MemStack_App.h"

uint8 App_Odometer[4];
uint8 App_Calibration[APP_CALIBRATION_LENGTH];
uint8 App_DtcMemory[APP_DTC_MEMORY_LENGTH];
uint8 App_CrashRecord[APP_CRASH_RECORD_LENGTH];
uint8 App_Profile[APP_PROFILE_LENGTH];
uint8 App_Vin[APP_VIN_LENGTH];

const uint8 App_OdometerDefault[4] = { 0u, 0u, 0u, 0u };
const uint8 App_CalibrationDefault[APP_CALIBRATION_LENGTH] = {
    0x10u, 0x11u, 0x12u, 0x13u, 0x14u, 0x15u, 0x16u, 0x17u, 0x18u, 0x19u, 0x1Au, 0x1Bu,
    0x1Cu, 0x1Du, 0x1Eu, 0x1Fu, 0x20u, 0x21u, 0x22u, 0x23u, 0x24u, 0x25u, 0x26u, 0x27u
};
const uint8 App_ProfileFactory[APP_PROFILE_LENGTH] = { 0xF0u, 0xF1u, 0xF2u, 0xF3u, 0xF4u, 0xF5u, 0xF6u, 0xF7u };

#define NVM_NO_CALLBACKS    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
#define NVM_FEE             MemIfConf_MemIfDevice_Fee

/*  management, CRC, length, base number, device, NV sets, ROM sets, priority, read retries, write retries,
 *  RAM block, ROM block, init callback, single block callback, explicit sync read, explicit sync write,
 *  ReadAll, WriteAll, auto validation, write protection, write once, resistant to changed SW, BswM info  */
static const NvM_BlockDescriptorType NvM_BlockDescriptors[] = {
    /* 1: configuration ID */
    { NVM_BLOCK_REDUNDANT, NVM_CRC16, 2u, 1u, NVM_FEE, 0u, 0u, 1u, 1u, 1u,
      NULL_PTR, NULL_PTR, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 2: odometer */
    { NVM_BLOCK_NATIVE, NVM_CRC32, 4u, 2u, NVM_FEE, 0u, 0u, 1u, 0u, 0u,
      App_Odometer, App_OdometerDefault, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 3: calibration data, stored twice */
    { NVM_BLOCK_REDUNDANT, NVM_CRC16, APP_CALIBRATION_LENGTH, 3u, NVM_FEE, 0u, 0u, 1u, 0u, 0u,
      App_Calibration, App_CalibrationDefault, NVM_NO_CALLBACKS,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 4: diagnostic event memory, defaults from a callback */
    { NVM_BLOCK_NATIVE, NVM_CRC16, APP_DTC_MEMORY_LENGTH, 4u, NVM_FEE, 0u, 0u, 1u, 0u, 0u,
      App_DtcMemory, NULL_PTR, App_InitDtcMemory, NULL_PTR, NULL_PTR, NULL_PTR,
      TRUE, TRUE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 5: crash record, written with immediate priority */
    { NVM_BLOCK_NATIVE, NVM_CRC_NONE, APP_CRASH_RECORD_LENGTH, 5u, NVM_FEE, 0u, 0u, 0u, 0u, 0u,
      App_CrashRecord, NULL_PTR, NVM_NO_CALLBACKS,
      TRUE, FALSE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 6: two user profiles and one factory profile */
    { NVM_BLOCK_DATASET, NVM_CRC16, APP_PROFILE_LENGTH, 6u, NVM_FEE, 2u, 1u, 1u, 0u, 0u,
      App_Profile, App_ProfileFactory, NVM_NO_CALLBACKS,
      FALSE, FALSE, FALSE, FALSE, FALSE, TRUE, FALSE },
    /* 7: vehicle identification number, written once */
    { NVM_BLOCK_NATIVE, NVM_CRC16, APP_VIN_LENGTH, 7u, NVM_FEE, 0u, 0u, 1u, 0u, 0u,
      App_Vin, NULL_PTR, NVM_NO_CALLBACKS,
      TRUE, FALSE, FALSE, FALSE, TRUE, TRUE, FALSE }
};

const NvM_ConfigType NvM_Config = {
    NvM_BlockDescriptors,
    (uint16)(sizeof(NvM_BlockDescriptors) / sizeof(NvM_BlockDescriptors[0])),
    NVM_CFG_COMPILED_CONFIG_ID,
    FALSE,                      /* dynamic configuration             */
    FALSE,                      /* multi-block job status to the BswM */
    App_MultiBlockJobEnd,
    App_ProductionError
};
