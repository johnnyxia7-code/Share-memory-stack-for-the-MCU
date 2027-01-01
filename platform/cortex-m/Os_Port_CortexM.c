/**
 * @file    Os_Port_CortexM.c
 * @brief   Kernel port for ARM Cortex-M (GCC).
 *
 * The board start-up code has to configure the SysTick timer for the tick
 * period of the OS configuration (1 ms in the example ECU) before StartOS and
 * route the SysTick exception to SysTick_Handler below.
 *
 * OS_PORT_CORTEXM_BENCH: build option for test benches that run the dispatcher
 * from their own loop and simulate several power cycles in one program (see
 * platform/qemu-mps2).  StartOS and ShutdownOS then return to their caller.
 */
#include "Os_Port.h"
#include "Os_Port_CortexM.h"

#if defined(__arm__) && defined(__GNUC__)

static volatile uint32 Os_Port_TickCount;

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

#if !defined(OS_PORT_CORTEXM_BENCH)
/* Sleeps until the next interrupt (also one that is pending while PRIMASK is set). */
static void Os_Port_WaitForInterrupt(void)
{
    __asm volatile ("wfi");
}
#endif

void Os_Port_StartScheduler(void)
{
#if !defined(OS_PORT_CORTEXM_BENCH)
    while (Os_IsShutdown() == FALSE) {
        if (Os_Dispatch() == FALSE) {
            /* Sleep until the next interrupt.  The last check and WFI are not
             * separated by an interrupt: WFI also wakes up on an interrupt that
             * becomes pending while PRIMASK is set, and its handler runs as soon
             * as the interrupts are enabled again.                            */
            uint32 state = Os_Port_DisableInterrupts();

            if (Os_IsIdle() == TRUE) {
                Os_Port_WaitForInterrupt();
            }
            Os_Port_RestoreInterrupts(state);
        }
    }
#endif
}

void Os_Port_Shutdown(StatusType Error)
{
    (void)Error;
#if !defined(OS_PORT_CORTEXM_BENCH)
    (void)Os_Port_DisableInterrupts();
    for (;;) {
        Os_Port_WaitForInterrupt();         /* wait for the reset requested by the EcuM */
    }
#endif
}

uint32 Os_Port_CortexM_GetTickCount(void)
{
    return Os_Port_TickCount;
}

void SysTick_Handler(void);
void SysTick_Handler(void)
{
    Os_Port_TickCount++;
    Os_Tick();
}

#else
#error "Os_Port_CortexM.c is only meant for ARM Cortex-M targets built with GCC"
#endif
