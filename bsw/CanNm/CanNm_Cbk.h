/**
 * @file    CanNm_Cbk.h
 * @brief   CAN Network Management - callbacks invoked by the CAN Interface.
 */
#ifndef CANNM_CBK_H
#define CANNM_CBK_H

#include "ComStack_Types.h"

/** An NM PDU was received.  May be called in interrupt context. */
void CanNm_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
/** The transmission of an NM PDU was confirmed (E_OK) or failed (E_NOT_OK). */
void CanNm_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);

#endif /* CANNM_CBK_H */
