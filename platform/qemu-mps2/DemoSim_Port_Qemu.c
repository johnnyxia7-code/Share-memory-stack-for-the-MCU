/**
 * @file    DemoSim_Port_Qemu.c
 * @brief   Harness port for QEMU's "mps2-an386" machine.
 *
 * The OS tick comes from the SysTick interrupt of the emulated Cortex-M4
 * (25 MHz system clock, 1 ms period) through SysTick_Handler of the Cortex-M
 * kernel port; the harness sleeps with WFI until the next tick arrived.
 */
#include "DemoSim_Port.h"
#include "Os_Port.h"
#include "Os_Port_CortexM.h"

#define BOARD_CPU_HZ            25000000u
#define BOARD_TICK_HZ           1000u

#define SYST_CSR                (*(volatile uint32*)0xE000E010u)
#define SYST_RVR                (*(volatile uint32*)0xE000E014u)
#define SYST_CVR                (*(volatile uint32*)0xE000E018u)
#define SYST_CSR_ENABLE         0x01u
#define SYST_CSR_TICKINT        0x02u
#define SYST_CSR_CLKSOURCE      0x04u

static uint32 Qemu_LastTick;
static uint32 Qemu_Overruns;

void DemoSim_Port_PowerOn(void)
{
    /* No tick while the OS data is initialised; the first wait restarts the timer. */
    SYST_CSR = 0u;
    Qemu_Overruns = 0u;
}

void DemoSim_Port_WaitTick(void)
{
    uint32 now;

    if ((SYST_CSR & SYST_CSR_ENABLE) == 0u) {
        Qemu_LastTick = Os_Port_CortexM_GetTickCount();
        SYST_RVR = (BOARD_CPU_HZ / BOARD_TICK_HZ) - 1u;
        SYST_CVR = 0u;
        SYST_CSR = SYST_CSR_CLKSOURCE | SYST_CSR_TICKINT | SYST_CSR_ENABLE;
    }
    for (;;) {
        /* Check and sleep without an interrupt in between (see Os_Port_StartScheduler). */
        uint32 state = Os_Port_DisableInterrupts();

        now = Os_Port_CortexM_GetTickCount();
        if (now == Qemu_LastTick) {
            __asm volatile ("wfi");
        }
        Os_Port_RestoreInterrupts(state);       /* a pending tick interrupt is handled here */
        if (now != Qemu_LastTick) {
            break;
        }
    }
    Qemu_Overruns += (now - Qemu_LastTick) - 1u;    /* more than one tick: the last millisecond took too long */
    Qemu_LastTick = now;
}

uint32 DemoSim_Port_TickOverruns(void)
{
    return Qemu_Overruns;
}
