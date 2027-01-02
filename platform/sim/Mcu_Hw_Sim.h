/** @file Mcu_Hw_Sim.h  @brief Simulated MCU hardware for host builds. */
#ifndef MCU_HW_SIM_H
#define MCU_HW_SIM_H

#include "Mcu.h"

void McuSim_Reset(void);
void McuSim_SetResetReason(Mcu_ResetType reason, Mcu_RawResetType raw);
void McuSim_SetPllLocked(boolean locked);
uint32 McuSim_GetResetRequests(void);
Mcu_ModeType McuSim_GetMode(void);

#endif /* MCU_HW_SIM_H */
