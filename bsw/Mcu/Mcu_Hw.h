/** @file Mcu_Hw.h  @brief Board port of the MCU driver (implemented under platform/<port>/). */
#ifndef MCU_HW_H
#define MCU_HW_H

#include "Mcu.h"

Std_ReturnType Mcu_Hw_InitClock(Mcu_ClockType clockSetting);
boolean Mcu_Hw_PllLocked(void);
void Mcu_Hw_DistributePllClock(void);
Mcu_ResetType Mcu_Hw_GetResetReason(Mcu_RawResetType* rawValue);
void Mcu_Hw_PerformReset(void);
void Mcu_Hw_SetMode(Mcu_ModeType mode);

#endif /* MCU_HW_H */
