/**
 * @file    PduR_Dcm.h
 * @brief   PDU Router - upper-layer interface towards the Dcm.
 */
#ifndef PDUR_DCM_H
#define PDUR_DCM_H

#include "ComStack_Types.h"

Std_ReturnType PduR_DcmTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
Std_ReturnType PduR_DcmCancelTransmit(PduIdType TxPduId);
Std_ReturnType PduR_DcmCancelReceive(PduIdType RxPduId);

#endif /* PDUR_DCM_H */
