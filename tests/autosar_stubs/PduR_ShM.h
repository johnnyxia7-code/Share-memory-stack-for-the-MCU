/**
 * @file    PduR_ShM.h
 * @brief   TEST STUB of the PduR interface generated for the lower layer
 *          Complex Driver "ShM" (SWS PduR R22-11, 8.3.3 and SWS_PduR_00504).
 */
#ifndef PDUR_SHM_H
#define PDUR_SHM_H

#include "ComStack_Types.h"

void PduR_ShMRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr);
void PduR_ShMTxConfirmation(PduIdType TxPduId, Std_ReturnType result);

/* --- generated PDU handles of the example system -------------------------- */
#define PduRConf_PduRSrcPdu_ShM_DiagEvent_Rx        ((PduIdType)7U)
#define PduRConf_PduRDestPdu_ShM_ComCommand_Tx      ((PduIdType)21U)
#define PduRConf_PduRDestPdu_ShM_VehicleState_Tx    ((PduIdType)22U)
#define PduRConf_PduRSrcPdu_ShM_VehicleState_Rx     ((PduIdType)8U)

#endif /* PDUR_SHM_H */
