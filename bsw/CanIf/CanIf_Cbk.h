/**
 * @file    CanIf_Cbk.h
 * @brief   CAN Interface - callbacks invoked by the CAN driver.
 *
 * ControllerId and Mailbox->ControllerId are the controller ids of the CAN
 * driver; the CanIf translates them to its own controller ids before it
 * notifies its users.
 */
#ifndef CANIF_CBK_H
#define CANIF_CBK_H

#include "Can_GeneralTypes.h"

void CanIf_TxConfirmation(PduIdType CanTxPduId);
void CanIf_RxIndication(const Can_HwType* Mailbox, const PduInfoType* PduInfoPtr);
void CanIf_ControllerBusOff(uint8 ControllerId);
void CanIf_ControllerModeIndication(uint8 ControllerId, Can_ControllerStateType ControllerMode);
Std_ReturnType CanIf_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr);

#endif /* CANIF_CBK_H */
