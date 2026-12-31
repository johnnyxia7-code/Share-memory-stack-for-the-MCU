/**
 * @file    PduR_CanTp.h
 * @brief   PDU Router - lower-layer transport protocol interface towards CanTp.
 */
#ifndef PDUR_CANTP_H
#define PDUR_CANTP_H

#include "ComStack_Types.h"

BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType* info,
                                             PduLengthType TpSduLength, PduLengthType* bufferSizePtr);
BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr);
void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result);
BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                       PduLengthType* availableDataPtr);
void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result);

#endif /* PDUR_CANTP_H */
