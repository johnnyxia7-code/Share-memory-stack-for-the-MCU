/**
 * @file    DemoSim_Port_Host.c
 * @brief   Harness port for host builds: virtual time, no interrupts.
 */
#include "DemoSim_Port.h"
#include "Os.h"
#include "Os_Port_Sim.h"

void DemoSim_Port_PowerOn(void)
{
    OsSim_Reset();
}

void DemoSim_Port_WaitTick(void)
{
    Os_Tick();
}

uint32 DemoSim_Port_TickOverruns(void)
{
    return 0u;
}
