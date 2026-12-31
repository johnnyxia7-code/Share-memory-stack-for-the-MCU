/**
 * @file    Os_Port.h
 * @brief   Functions the kernel needs from the CPU / board port.
 *
 * Implementations live under platform/<port>/.
 */
#ifndef OS_PORT_H
#define OS_PORT_H

#include "Os.h"

/** Disables interrupts and returns the previous interrupt state. */
uint32 Os_Port_DisableInterrupts(void);
/** Restores the interrupt state returned by Os_Port_DisableInterrupts(). */
void Os_Port_RestoreInterrupts(uint32 state);
/**
 * Runs the scheduler.  On a target this function starts the system timer and
 * loops over Os_Dispatch() until Os_IsShutdown(); a simulation port may return
 * immediately and drive Os_Tick() / Os_RunUntilIdle() from its own loop.
 */
void Os_Port_StartScheduler(void);
/** Final action of ShutdownOS after the shutdown hook returned. */
void Os_Port_Shutdown(StatusType Error);

#endif /* OS_PORT_H */
