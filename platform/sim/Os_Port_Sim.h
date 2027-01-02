/**
 * @file    Os_Port_Sim.h
 * @brief   Host simulation port of the kernel.
 *
 * Os_Port_StartScheduler() returns immediately; the simulation (a test or the
 * demo main loop) advances time itself:
 *
 *     Os_Tick();              one system tick
 *     Os_RunUntilIdle();      run everything that became ready
 */
#ifndef OS_PORT_SIM_H
#define OS_PORT_SIM_H

#include "Os.h"

/** Current nesting depth of the simulated interrupt lock (0 = interrupts enabled). */
uint32 OsSim_InterruptLockDepth(void);
/** Number of ShutdownOS calls and the last error passed. */
uint32 OsSim_ShutdownCount(void);
StatusType OsSim_LastShutdownError(void);
/** Clears the recorded state (call before Os_Init in a test). */
void OsSim_Reset(void);
/** Advances the simulation by `ticks` system ticks, running all ready tasks after each. */
void OsSim_Run(uint32 ticks);

#endif /* OS_PORT_SIM_H */
