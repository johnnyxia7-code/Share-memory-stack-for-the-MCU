/**
 * @file    CanSM_ComM.h
 * @brief   CAN State Manager - interface used by the ComM.
 *
 * Both functions match the bus state manager function pointer types of the
 * ComM channel configuration.
 */
#ifndef CANSM_COMM_H
#define CANSM_COMM_H

#include "ComM_Types.h"

/** Requests a communication mode for the CAN network; the change is confirmed with ComM_BusSM_ModeIndication(). */
Std_ReturnType CanSM_RequestComMode(NetworkHandleType network, ComM_ModeType ComM_Mode);
/** Provides the communication mode the CAN network currently is in. */
Std_ReturnType CanSM_GetCurrentComMode(NetworkHandleType network, ComM_ModeType* ComM_ModePtr);

#endif /* CANSM_COMM_H */
