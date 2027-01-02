/** @file PduR_Com.h  @brief PDU Router - upper-layer interface towards Com. */
#ifndef PDUR_COM_H
#define PDUR_COM_H

#include "ComStack_Types.h"

Std_ReturnType PduR_ComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
Std_ReturnType PduR_ComCancelTransmit(PduIdType TxPduId);

#endif /* PDUR_COM_H */
