/**
 * @file    Os_Port_CortexM.c
 * @brief   Kernel port for ARM Cortex-M (GCC), reference implementation.
 *
 * The board start-up code has to configure the SysTick timer for the tick
 * period of the OS configuration (1 ms in the example ECU) before StartOS and
 * route the SysTick exception to SysTick_Handler below.
 */
#include "Os_Port.h"

#if defined(__arm__) && defined(__GNUC__)

uint32 Os_Port_DisableInterrupts(void)
{
    uint32 primask;

    __asm volatile ("mrs %0, primask\n cpsid i" : "=r" (primask) : : "memory");
    return primask;
}

void Os_Port_RestoreInterrupts(uint32 state)
{
    __asm volatile ("msr primask, %0" : : "r" (state) : "memory");
}

void Os_Port_StartScheduler(void)
{
    while (Os_IsShutdown() == FALSE) {
        if (Os_Dispatch() == FALSE) {
            __asm volatile ("wfi");         /* sleep until the next interrupt */
        }
    }
}

void Os_Port_Shutdown(StatusType Error)
{
    (void)Error;
    (void)Os_Port_DisableInterrupts();
    for (;;) {
        __asm volatile ("wfi");             /* wait for the reset requested by the EcuM */
    }
}

void SysTick_Handler(void);
void SysTick_Handler(void)
{
    Os_Tick();
}

#else
#error "Os_Port_CortexM.c is only meant for ARM Cortex-M targets built with GCC"
#endif
