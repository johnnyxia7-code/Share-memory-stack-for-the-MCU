/**
 * @file    DemoSim_Port.h
 * @brief   What the harness needs from the machine it runs on.
 *
 * Host builds use virtual time (DemoSim_Port_Host.c); the QEMU Cortex-M build
 * waits for the SysTick interrupt (platform/qemu-mps2/DemoSim_Port_Qemu.c).
 */
#ifndef DEMOSIM_PORT_H
#define DEMOSIM_PORT_H

#include "Std_Types.h"

/** Called at every simulated power-on before the ECU starts. */
void DemoSim_Port_PowerOn(void);
/** Lets one OS tick (1 ms) pass; the caller then runs the dispatcher. */
void DemoSim_Port_WaitTick(void);
/** Number of ticks the harness missed because a millisecond took too long. */
uint32 DemoSim_Port_TickOverruns(void);

#endif /* DEMOSIM_PORT_H */
