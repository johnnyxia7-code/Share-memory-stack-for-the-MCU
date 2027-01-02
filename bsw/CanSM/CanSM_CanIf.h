/**
 * @file    CanSM_CanIf.h
 * @brief   CAN State Manager - callbacks invoked by the CAN Interface.
 */
#ifndef CANSM_CANIF_H
#define CANSM_CANIF_H

#include "Can_GeneralTypes.h"

/** A bus-off occurred on the controller.  May be called in interrupt context. */
void CanSM_ControllerBusOff(uint8 ControllerId);
/** The controller reached the given mode.  May be called in interrupt context. */
void CanSM_ControllerModeIndication(uint8 ControllerId, Can_ControllerStateType ControllerMode);

#endif /* CANSM_CANIF_H */
