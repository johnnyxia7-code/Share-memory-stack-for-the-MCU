/**
 * @file    ShM_PduR.c
 * @brief   Adapter between the AUTOSAR PDU Router and the Shared Memory
 *          Manager (lower layer communication interface).
 */
#include "ShM_PduR.h"
#include "ShM.h"
#include "ShM_Port.h"
#include "PduR_ShM.h"

Std_ReturnType ShM_Transmit(PduIdType TxPduId, const PduInfoType *PduInfoPtr)
{
    const ShM_PduR_ConfigType *cfg = &ShM_PduR_Config;
    Std_ReturnType ret = E_NOT_OK;

    if (((uint32)TxPduId < cfg->numTxPdus) && (PduInfoPtr != NULL_PTR) &&
        (PduInfoPtr->SduDataPtr != NULL_PTR))
    {
        const ShM_PduR_TxPduCfgType *pdu = &cfg->txPdus[TxPduId];

        /* identity, state, length and queue level are checked by ShM_Write */
        if (ShM_Write(pdu->channel, PduInfoPtr->SduDataPtr, (uint32_t)PduInfoPtr->SduLength) ==
            SHM_E_OK)
        {
            if (pdu->txConfirmation == TRUE)
            {
                pdu->state->accepted++;
            }

            ret = E_OK;
        }
    }

    return ret;
}

void ShM_PduR_MainFunctionRx(void)
{
    const ShM_PduR_ConfigType *cfg = &ShM_PduR_Config;
    const ShM_PartitionIdType caller = ShM_Port_GetCallerPartition();
    uint32 i;

    for (i = 0U; i < cfg->numRxPdus; i++)
    {
        const ShM_PduR_RxPduCfgType *pdu = &cfg->rxPdus[i];
        uint32 taken = 0U;
        boolean more = (boolean)((pdu->partition == caller) ? TRUE : FALSE);

        while ((more == TRUE) && (taken < pdu->maxPerCycle))
        {
            uint32_t length = 0U;

            if (ShM_Read(pdu->channel, pdu->buffer, (uint32_t)pdu->bufferSize, &length) ==
                SHM_E_OK)
            {
                PduInfoType info;

                info.SduDataPtr = pdu->buffer;
                info.MetaDataPtr = NULL_PTR;
                info.SduLength = (PduLengthType)length;
                PduR_ShMRxIndication(pdu->indicationId, &info);
                taken++;
            }
            else
            {
                /* nothing new or rejected: fail-silent towards the PduR, the
                 * reason is available through ShM_GetChannelState() */
                more = FALSE;
            }
        }
    }
}

void ShM_PduR_MainFunctionTx(void)
{
    const ShM_PduR_ConfigType *cfg = &ShM_PduR_Config;
    const ShM_PartitionIdType caller = ShM_Port_GetCallerPartition();
    uint32 i;

    for (i = 0U; i < cfg->numTxPdus; i++)
    {
        const ShM_PduR_TxPduCfgType *pdu = &cfg->txPdus[i];

        if ((pdu->partition == caller) && (pdu->txConfirmation == TRUE))
        {
            /* one snapshot: PDUs accepted from now on are confirmed in the
             * next call; bounded by the range of the counter */
            uint16 pending = (uint16)(pdu->state->accepted - pdu->state->confirmed);

            while (pending > 0U)
            {
                pdu->state->confirmed++;
                pending--;
                PduR_ShMTxConfirmation(pdu->confirmationId, E_OK);
            }
        }
    }
}
