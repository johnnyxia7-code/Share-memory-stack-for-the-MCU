/**
 * @file    PduR_CanIf.h
 * @brief   PDU Router - lower-layer interface towards the CAN Interface.
 */
#ifndef PDUR_CANIF_H
#define PDUR_CANIF_H

#include "ComStack_Types.h"

void PduR_CanIfRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
void PduR_CanIfTxConfirmation(PduIdType TxPduId, Std_ReturnType result);
Std_ReturnType PduR_CanIfTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr);

#endif /* PDUR_CANIF_H */
