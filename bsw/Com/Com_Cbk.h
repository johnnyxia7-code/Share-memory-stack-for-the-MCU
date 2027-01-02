/** @file Com_Cbk.h  @brief AUTOSAR COM - callbacks invoked by the PduR. */
#ifndef COM_CBK_H
#define COM_CBK_H

#include "ComStack_Types.h"

void Com_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
void Com_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);
Std_ReturnType Com_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr);

#endif /* COM_CBK_H */
