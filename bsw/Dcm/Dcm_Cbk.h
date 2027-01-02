/**
 * @file    Dcm_Cbk.h
 * @brief   Diagnostic Communication Manager - callbacks invoked by PduR and ComM.
 */
#ifndef DCM_CBK_H
#define DCM_CBK_H

#include "ComStack_Types.h"

/* --- PduR (transport protocol upper-layer interface) --------------------- */
BufReq_ReturnType Dcm_StartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                       PduLengthType* bufferSizePtr);
BufReq_ReturnType Dcm_CopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr);
void Dcm_TpRxIndication(PduIdType id, Std_ReturnType result);
BufReq_ReturnType Dcm_CopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                 PduLengthType* availableDataPtr);
void Dcm_TpTxConfirmation(PduIdType id, Std_ReturnType result);
void Dcm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);

/* --- ComM (communication mode of the diagnostic channels) ---------------- */
void Dcm_ComM_NoComModeEntered(uint8 NetworkId);
void Dcm_ComM_SilentComModeEntered(uint8 NetworkId);
void Dcm_ComM_FullComModeEntered(uint8 NetworkId);

#endif /* DCM_CBK_H */
