/**
 * @file    Os_Port_CortexM.h
 * @brief   Additions of the Cortex-M kernel port.
 */
#ifndef OS_PORT_CORTEXM_H
#define OS_PORT_CORTEXM_H

#include "Std_Types.h"

/** Number of SysTick interrupts since reset (free running, wraps). */
uint32 Os_Port_CortexM_GetTickCount(void);

#endif /* OS_PORT_CORTEXM_H */
