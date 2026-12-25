/**
 * @file    Mcu.h
 * @brief   Minimal stand-in for the AUTOSAR MCU driver: reset reason
 *          (AUTOSAR_SWS_MCUDriver R22-11, [SWS_Mcu_00158], [SWS_Mcu_00252]).
 */
#ifndef MCU_H
#define MCU_H

#include "Std_Types.h"

typedef enum
{
    MCU_POWER_ON_RESET  = 0x00,
    MCU_WATCHDOG_RESET  = 0x01,
    MCU_SW_RESET        = 0x02,
    MCU_RESET_UNDEFINED = 0x03
} Mcu_ResetType;

Mcu_ResetType Mcu_GetResetReason(void);

#endif /* MCU_H */
