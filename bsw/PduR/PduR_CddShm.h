/** @file PduR_CddShm.h  @brief PDU Router - lower-layer interface towards the shared-memory CDD. */
#ifndef PDUR_CDDSHM_H
#define PDUR_CDDSHM_H

#include "ComStack_Types.h"

void PduR_CddShmRxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
void PduR_CddShmTxConfirmation(PduIdType TxPduId, Std_ReturnType result);
Std_ReturnType PduR_CddShmTriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr);

#endif /* PDUR_CDDSHM_H */
