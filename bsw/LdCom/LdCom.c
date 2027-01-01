/**
 * @file    LdCom.c
 * @brief   Large Data COM implementation: a stateless dispatcher between the
 *          PduR and the per-I-PDU callbacks of the RTE.
 */
#include "LdCom.h"
#include "LdCom_Cbk.h"
#include "LdCom_Cfg.h"
#include "PduR_LdCom.h"

#if (LDCOM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define LDCOM_DET_REPORT(api, err)  (void)Det_ReportError(LDCOM_MODULE_ID, 0u, (api), (err))
#else
#define LDCOM_DET_REPORT(api, err)
#endif

static const LdCom_ConfigType* LdCom_ConfigPtr = NULL_PTR;

/* Looks up an I-PDU and checks its direction; reports to the Det on failure. */
static const LdCom_IpduType* LdCom_GetIpdu(PduIdType id, LdCom_IpduDirectionType direction, uint8 apiId)
{
    const LdCom_IpduType* retVal;

    if (LdCom_ConfigPtr == NULL_PTR) {
        LDCOM_DET_REPORT(apiId, LDCOM_E_UNINIT);
        retVal = NULL_PTR;
    } else if ((id >= LdCom_ConfigPtr->numIpdus) || (LdCom_ConfigPtr->ipdus[id].direction != direction)) {
        LDCOM_DET_REPORT(apiId, (apiId == LDCOM_SID_TRANSMIT) ? LDCOM_E_INVALID_SIGNAL_ID
                                                              : LDCOM_E_INVALID_PDU_SDU_ID);
        retVal = NULL_PTR;
    } else {
        (void)apiId;
        retVal = &LdCom_ConfigPtr->ipdus[id];
    }

    return retVal;
}

void LdCom_Init(const LdCom_ConfigType* config)
{
    if ((config == NULL_PTR) || ((config->numIpdus > 0u) && (config->ipdus == NULL_PTR))) {
        LDCOM_DET_REPORT(LDCOM_SID_INIT, LDCOM_E_INIT_FAILED);
        LdCom_ConfigPtr = NULL_PTR;
    } else {
        LdCom_ConfigPtr = config;
    }
}

void LdCom_DeInit(void)
{
    LdCom_ConfigPtr = NULL_PTR;
}

void LdCom_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        LDCOM_DET_REPORT(LDCOM_SID_GET_VERSION_INFO, LDCOM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = LDCOM_VENDOR_ID;
        versioninfo->moduleID         = LDCOM_MODULE_ID;
        versioninfo->sw_major_version = LDCOM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = LDCOM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = LDCOM_SW_PATCH_VERSION;
    }
}

Std_ReturnType LdCom_Transmit(PduIdType Id, const PduInfoType* InfoPtr)
{
    Std_ReturnType retVal;
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(Id, LDCOM_SEND, LDCOM_SID_TRANSMIT);

    if (ipdu == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (InfoPtr == NULL_PTR) {
        LDCOM_DET_REPORT(LDCOM_SID_TRANSMIT, LDCOM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        retVal = PduR_LdComTransmit(ipdu->pduRHandleId, InfoPtr);
    }

    return retVal;
}

BufReq_ReturnType LdCom_CopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                   PduLengthType* availableDataPtr)
{
    BufReq_ReturnType retVal;
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(id, LDCOM_SEND, LDCOM_SID_COPY_TX_DATA);

    if ((ipdu == NULL_PTR) || (ipdu->copyTxData == NULL_PTR)) {
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (availableDataPtr == NULL_PTR)) {
        LDCOM_DET_REPORT(LDCOM_SID_COPY_TX_DATA, LDCOM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = ipdu->copyTxData(info, retry, availableDataPtr);
    }

    return retVal;
}

void LdCom_TpTxConfirmation(PduIdType id, Std_ReturnType result)
{
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(id, LDCOM_SEND, LDCOM_SID_TP_TX_CONFIRMATION);

    if ((ipdu != NULL_PTR) && (ipdu->tpTxConfirmation != NULL_PTR)) {
        ipdu->tpTxConfirmation(result);
    }
}

BufReq_ReturnType LdCom_StartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                         PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(id, LDCOM_RECEIVE, LDCOM_SID_START_OF_RECEPTION);

    if ((ipdu == NULL_PTR) || (ipdu->startOfReception == NULL_PTR)) {
        retVal = BUFREQ_E_NOT_OK;
    } else if (bufferSizePtr == NULL_PTR) {
        LDCOM_DET_REPORT(LDCOM_SID_START_OF_RECEPTION, LDCOM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = ipdu->startOfReception(info, TpSduLength, bufferSizePtr);
    }

    return retVal;
}

BufReq_ReturnType LdCom_CopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(id, LDCOM_RECEIVE, LDCOM_SID_COPY_RX_DATA);

    if ((ipdu == NULL_PTR) || (ipdu->copyRxData == NULL_PTR)) {
        retVal = BUFREQ_E_NOT_OK;
    } else if ((info == NULL_PTR) || (bufferSizePtr == NULL_PTR)) {
        LDCOM_DET_REPORT(LDCOM_SID_COPY_RX_DATA, LDCOM_E_PARAM_POINTER);
        retVal = BUFREQ_E_NOT_OK;
    } else {
        retVal = ipdu->copyRxData(info, bufferSizePtr);
    }

    return retVal;
}

void LdCom_TpRxIndication(PduIdType id, Std_ReturnType result)
{
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(id, LDCOM_RECEIVE, LDCOM_SID_TP_RX_INDICATION);

    if ((ipdu != NULL_PTR) && (ipdu->tpRxIndication != NULL_PTR)) {
        ipdu->tpRxIndication(result);
    }
}

void LdCom_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(RxPduId, LDCOM_RECEIVE, LDCOM_SID_RX_INDICATION);

    if (ipdu == NULL_PTR) {
        /* nothing to do */
    } else if (PduInfoPtr == NULL_PTR) {
        LDCOM_DET_REPORT(LDCOM_SID_RX_INDICATION, LDCOM_E_PARAM_POINTER);
    } else if (ipdu->rxIndication != NULL_PTR) {
        ipdu->rxIndication(PduInfoPtr);
    } else {
        /* nothing to do */
    }
}

void LdCom_TxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(TxPduId, LDCOM_SEND, LDCOM_SID_TX_CONFIRMATION);

    if ((ipdu != NULL_PTR) && (ipdu->txConfirmation != NULL_PTR)) {
        ipdu->txConfirmation(result);
    }
}

Std_ReturnType LdCom_TriggerTransmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;
    const LdCom_IpduType* ipdu = LdCom_GetIpdu(TxPduId, LDCOM_SEND, LDCOM_SID_TRIGGER_TRANSMIT);

    if ((ipdu == NULL_PTR) || (ipdu->triggerTransmit == NULL_PTR)) {
        retVal = E_NOT_OK;
    } else if (PduInfoPtr == NULL_PTR) {
        LDCOM_DET_REPORT(LDCOM_SID_TRIGGER_TRANSMIT, LDCOM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        retVal = ipdu->triggerTransmit(PduInfoPtr);
    }

    return retVal;
}
