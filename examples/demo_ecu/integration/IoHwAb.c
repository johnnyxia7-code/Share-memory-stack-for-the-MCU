/** @file IoHwAb.c  @brief Simulated wheel speed sensor inputs and the entropy pool of the example. */
#include "IoHwAb.h"
#include "Os.h"

static uint16 IoHwAb_Front;
static uint16 IoHwAb_Rear;
static uint32 IoHwAb_EntropyPool;       /* on purpose not cleared by IoHwAb_Init */

/* Mixes a value and the current time into the pool (see IoHwAb_GetEntropy). */
static void IoHwAb_Stir(uint32 value)
{
    TickType ticks = 0u;

    (void)GetCounterValue(OS_SYSTEM_COUNTER, &ticks);
    IoHwAb_EntropyPool ^= value + (uint32)ticks;
    IoHwAb_EntropyPool *= 0x9E3779B1u;
    IoHwAb_EntropyPool ^= IoHwAb_EntropyPool >> 15;
}

void IoHwAb_Init(void)
{
    IoHwAb_Front = 0u;
    IoHwAb_Rear  = 0u;
}

void IoHwAb_GetWheelSpeeds(uint16* front, uint16* rear)
{
    *front = IoHwAb_Front;
    *rear  = IoHwAb_Rear;
    IoHwAb_Stir(((uint32)IoHwAb_Front << 16) | IoHwAb_Rear);    /* measurement noise of real sensors */
}

uint32 IoHwAb_GetEntropy(void)
{
    IoHwAb_Stir(0xA5A5A5A5u);
    return IoHwAb_EntropyPool;
}

void IoHwAb_SetWheelSpeeds(uint16 front, uint16 rear)
{
    IoHwAb_Front = front;
    IoHwAb_Rear  = rear;
}
