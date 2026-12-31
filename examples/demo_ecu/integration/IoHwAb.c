/** @file IoHwAb.c  @brief Simulated wheel speed sensor inputs. */
#include "IoHwAb.h"

static uint16 IoHwAb_Front;
static uint16 IoHwAb_Rear;

void IoHwAb_Init(void)
{
    IoHwAb_Front = 0u;
    IoHwAb_Rear  = 0u;
}

void IoHwAb_GetWheelSpeeds(uint16* front, uint16* rear)
{
    *front = IoHwAb_Front;
    *rear  = IoHwAb_Rear;
}

void IoHwAb_SetWheelSpeeds(uint16 front, uint16 rear)
{
    IoHwAb_Front = front;
    IoHwAb_Rear  = rear;
}
