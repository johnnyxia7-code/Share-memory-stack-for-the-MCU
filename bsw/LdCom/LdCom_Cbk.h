/** @file LdCom_Cbk.h  @brief Large Data COM - callbacks invoked by the PduR. */
#ifndef LDCOM_CBK_H
#define LDCOM_CBK_H

#include "ComStack_Types.h"

BufReq_ReturnType LdCom_CopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                   PduLengthType* availableDataPtr);
void LdCom_TpTxConfirmation(PduIdType id, Std_ReturnType result);
BufReq_ReturnType LdCom_StartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                         PduLengthType* bufferSizePtr);
BufReq_ReturnType LdCom_CopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr);
void LdCom_TpRxIndication(PduIdType id, Std_ReturnType result);
void LdCom_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
void LdCom_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);
Std_ReturnType LdCom_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr);

#endif /* LDCOM_CBK_H */
