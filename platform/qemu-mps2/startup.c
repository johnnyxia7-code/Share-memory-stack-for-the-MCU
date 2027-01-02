/**
 * @file    startup.c
 * @brief   Reset code and vector table for QEMU's "mps2-an386" machine
 *          (ARM MPS2 board, Cortex-M4).
 *
 * Console output and the program exit use ARM semihosting (newlib rdimon), so
 * QEMU has to be started with -semihosting.
 */
#include <stdlib.h>
#include "Std_Types.h"

extern uint32 __stack_top;
extern uint32 __data_load;
extern uint32 __data_start;
extern uint32 __data_end;
extern uint32 __bss_start;
extern uint32 __bss_end;

extern int  main(void);
extern void initialise_monitor_handles(void);
extern void SysTick_Handler(void);

void Reset_Handler(void);
void Fault_Handler(void);
void Unused_Handler(void);

typedef union {
    void  (*handler)(void);
    void* stack;
} Board_VectorType;

/* Semihosting call: operation in r0, argument block in r1. */
static void Board_Semihost(uint32 operation, const void* argument)
{
    register uint32      r0 __asm("r0") = operation;
    register const void* r1 __asm("r1") = argument;

    __asm volatile ("bkpt 0xAB" : "+r" (r0) : "r" (r1) : "memory");
}

static void Board_Abort(const char* message)
{
    static const uint32 exitBlock[2] = { 0x20026u, 2u };    /* ADP_Stopped_ApplicationExit, exit code 2 */

    Board_Semihost(0x04u, message);                         /* SYS_WRITE0 */
    Board_Semihost(0x20u, exitBlock);                       /* SYS_EXIT_EXTENDED */
    for (;;) {
    }
}

void Reset_Handler(void)
{
    uint32* source = &__data_load;
    uint32* target = &__data_start;

    while (target < &__data_end) {
        *target = *source;
        target++;
        source++;
    }
    for (target = &__bss_start; target < &__bss_end; target++) {
        *target = 0u;
    }
    initialise_monitor_handles();
    exit(main());
}

void Fault_Handler(void)
{
    Board_Abort("\nFATAL: CPU fault exception\n");
}

void Unused_Handler(void)
{
    Board_Abort("\nFATAL: unexpected interrupt\n");
}

__attribute__((section(".vectors"), used))
static const Board_VectorType Board_Vectors[16] = {
    { .stack   = &__stack_top    },
    { .handler = Reset_Handler   },
    { .handler = Fault_Handler   },     /* NMI */
    { .handler = Fault_Handler   },     /* HardFault */
    { .handler = Fault_Handler   },     /* MemManage */
    { .handler = Fault_Handler   },     /* BusFault */
    { .handler = Fault_Handler   },     /* UsageFault */
    { .handler = Unused_Handler  },
    { .handler = Unused_Handler  },
    { .handler = Unused_Handler  },
    { .handler = Unused_Handler  },
    { .handler = Unused_Handler  },     /* SVCall */
    { .handler = Unused_Handler  },     /* DebugMonitor */
    { .handler = Unused_Handler  },
    { .handler = Unused_Handler  },     /* PendSV */
    { .handler = SysTick_Handler }      /* SysTick: tick of the OS (Os_Port_CortexM.c) */
};
