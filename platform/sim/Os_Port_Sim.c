/**
 * @file    Os_Port_Sim.c
 * @brief   Host simulation port of the kernel (single threaded, virtual time).
 */
#include "Os_Port.h"
#include "Os_Port_Sim.h"

static uint32     OsSim_LockDepth;
static uint32     OsSim_Shutdowns;
static StatusType OsSim_ShutdownError;

uint32 Os_Port_DisableInterrupts(void)
{
    return OsSim_LockDepth++;
}

void Os_Port_RestoreInterrupts(uint32 state)
{
    OsSim_LockDepth = state;
}

void Os_Port_StartScheduler(void)
{
    /* The simulation loop drives the kernel. */
}

void Os_Port_Shutdown(StatusType Error)
{
    OsSim_Shutdowns++;
    OsSim_ShutdownError = Error;
}

uint32 OsSim_InterruptLockDepth(void)
{
    return OsSim_LockDepth;
}

uint32 OsSim_ShutdownCount(void)
{
    return OsSim_Shutdowns;
}

StatusType OsSim_LastShutdownError(void)
{
    return OsSim_ShutdownError;
}

void OsSim_Reset(void)
{
    OsSim_LockDepth     = 0u;
    OsSim_Shutdowns     = 0u;
    OsSim_ShutdownError = E_OK;
}

void OsSim_Run(uint32 ticks)
{
    uint32 i;

    for (i = 0u; (i < ticks) && (Os_IsShutdown() == FALSE); i++) {
        Os_Tick();
        Os_RunUntilIdle();
    }
}
