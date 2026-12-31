/**
 * @file    Mcu.h
 * @brief   MCU driver (SWS_MCUDriver): clock, reset and power mode services.
 *
 * Register access is delegated to the board port (Mcu_Hw.h).
 */
#ifndef MCU_H
#define MCU_H

#include "Std_Types.h"

#define MCU_VENDOR_ID                     STD_VENDOR_ID
#define MCU_MODULE_ID                     101u
#define MCU_SW_MAJOR_VERSION              1u
#define MCU_SW_MINOR_VERSION              0u
#define MCU_SW_PATCH_VERSION              0u

/* Service IDs */
#define MCU_SID_INIT                      0x00u
#define MCU_SID_INIT_CLOCK                0x02u
#define MCU_SID_DISTRIBUTE_PLL_CLOCK      0x03u
#define MCU_SID_GET_PLL_STATUS            0x04u
#define MCU_SID_GET_RESET_REASON          0x05u
#define MCU_SID_GET_RESET_RAW_VALUE       0x06u
#define MCU_SID_PERFORM_RESET             0x07u
#define MCU_SID_SET_MODE                  0x08u
#define MCU_SID_GET_VERSION_INFO          0x09u

/* Development errors */
#define MCU_E_PARAM_CONFIG                0x0Au
#define MCU_E_PARAM_CLOCK                 0x0Bu
#define MCU_E_PARAM_MODE                  0x0Cu
#define MCU_E_PARAM_RAMSECTION            0x0Du
#define MCU_E_PLL_NOT_LOCKED              0x0Eu
#define MCU_E_UNINIT                      0x0Fu
#define MCU_E_PARAM_POINTER               0x10u
#define MCU_E_INIT_FAILED                 0x11u

typedef uint8  Mcu_ClockType;
typedef uint8  Mcu_ModeType;
typedef uint32 Mcu_RawResetType;

typedef enum {
    MCU_PLL_LOCKED = 0,
    MCU_PLL_UNLOCKED,
    MCU_PLL_STATUS_UNDEFINED
} Mcu_PllStatusType;

typedef enum {
    MCU_POWER_ON_RESET = 0,
    MCU_WATCHDOG_RESET,
    MCU_SW_RESET,
    MCU_RESET_UNDEFINED
} Mcu_ResetType;

typedef struct Mcu_ConfigType_s {
    uint8 numClockSettings;
    uint8 numModes;
} Mcu_ConfigType;

void Mcu_Init(const Mcu_ConfigType* ConfigPtr);
Std_ReturnType Mcu_InitClock(Mcu_ClockType ClockSetting);
Std_ReturnType Mcu_DistributePllClock(void);
Mcu_PllStatusType Mcu_GetPllStatus(void);
Mcu_ResetType Mcu_GetResetReason(void);
Mcu_RawResetType Mcu_GetResetRawValue(void);
void Mcu_PerformReset(void);
void Mcu_SetMode(Mcu_ModeType McuMode);
void Mcu_GetVersionInfo(Std_VersionInfoType* versioninfo);

#endif /* MCU_H */
