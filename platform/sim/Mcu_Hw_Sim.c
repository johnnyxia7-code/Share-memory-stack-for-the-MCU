/** @file Mcu_Hw_Sim.c  @brief Simulated MCU hardware: records what the driver asks for. */
#include "Mcu_Hw.h"
#include "Mcu_Hw_Sim.h"

static Mcu_ResetType    McuSim_Reason = MCU_POWER_ON_RESET;
static Mcu_RawResetType McuSim_Raw = 0x00000001u;
static boolean          McuSim_Locked = TRUE;
static uint32           McuSim_Resets;
static Mcu_ModeType     McuSim_Mode;

Std_ReturnType Mcu_Hw_InitClock(Mcu_ClockType clockSetting) { (void)clockSetting; return E_OK; }
boolean Mcu_Hw_PllLocked(void) { return McuSim_Locked; }
void Mcu_Hw_DistributePllClock(void) { }
Mcu_ResetType Mcu_Hw_GetResetReason(Mcu_RawResetType* rawValue) { *rawValue = McuSim_Raw; return McuSim_Reason; }
void Mcu_Hw_PerformReset(void) { McuSim_Resets++; }
void Mcu_Hw_SetMode(Mcu_ModeType mode) { McuSim_Mode = mode; }

void McuSim_Reset(void)
{
    McuSim_Reason = MCU_POWER_ON_RESET;
    McuSim_Raw    = 0x00000001u;
    McuSim_Locked = TRUE;
    McuSim_Resets = 0u;
    McuSim_Mode   = 0u;
}
void McuSim_SetResetReason(Mcu_ResetType reason, Mcu_RawResetType raw) { McuSim_Reason = reason; McuSim_Raw = raw; }
void McuSim_SetPllLocked(boolean locked) { McuSim_Locked = locked; }
uint32 McuSim_GetResetRequests(void) { return McuSim_Resets; }
Mcu_ModeType McuSim_GetMode(void) { return McuSim_Mode; }
