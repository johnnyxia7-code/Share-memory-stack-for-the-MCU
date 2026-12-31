/** @file PduR_LdCom.h  @brief PDU Router - upper-layer interface towards LdCom (IF and TP). */
#ifndef PDUR_LDCOM_H
#define PDUR_LDCOM_H

#include "ComStack_Types.h"

Std_ReturnType PduR_LdComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
Std_ReturnType PduR_LdComCancelTransmit(PduIdType TxPduId);
Std_ReturnType PduR_LdComCancelReceive(PduIdType RxPduId);

#endif /* PDUR_LDCOM_H */
