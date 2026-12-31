/* Unit test of LdCom with a mocked PduR and mocked RTE callbacks. */
#include "LdCom.h"
#include "LdCom_Cbk.h"
#include "PduR_LdCom.h"
#include "Det.h"
#include "utest.h"

static PduIdType      pdur_id;
static PduLengthType  pdur_len;
static int            n_rx, n_conf, n_tprx, n_tptx;
static Std_ReturnType last_result;
static uint8          rx_first;

Std_ReturnType PduR_LdComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{ pdur_id = TxPduId; pdur_len = PduInfoPtr->SduLength; return E_OK; }
Std_ReturnType PduR_LdComCancelTransmit(PduIdType TxPduId) { (void)TxPduId; return E_NOT_OK; }
Std_ReturnType PduR_LdComCancelReceive(PduIdType RxPduId) { (void)RxPduId; return E_NOT_OK; }

static void rx_ind(const PduInfoType* info) { n_rx++; rx_first = info->SduDataPtr[0]; }
static void tx_conf(Std_ReturnType r) { n_conf++; last_result = r; }
static Std_ReturnType trig(PduInfoType* info) { info->SduDataPtr[0] = 0x99u; info->SduLength = 1u; return E_OK; }
static BufReq_ReturnType sor(const PduInfoType* info, PduLengthType len, PduLengthType* size)
{ (void)info; *size = (PduLengthType)(len + 1u); return BUFREQ_OK; }
static BufReq_ReturnType crx(const PduInfoType* info, PduLengthType* size)
{ *size = (PduLengthType)(100u - info->SduLength); return BUFREQ_OK; }
static void tprx(Std_ReturnType r) { n_tprx++; last_result = r; }
static BufReq_ReturnType ctx(const PduInfoType* info, const RetryInfoType* retry, PduLengthType* avail)
{ (void)retry; memset(info->SduDataPtr, 0x7E, info->SduLength); *avail = 3u; return BUFREQ_OK; }
static void tptx(Std_ReturnType r) { n_tptx++; last_result = r; }

static const LdCom_IpduType Ipdus[] = {
    { LDCOM_SEND,    LDCOM_IF, 11u, NULL_PTR, tx_conf, trig, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    { LDCOM_RECEIVE, LDCOM_IF, 0u, rx_ind, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR },
    { LDCOM_SEND,    LDCOM_TP, 12u, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, ctx, tptx },
    { LDCOM_RECEIVE, LDCOM_TP, 0u, NULL_PTR, NULL_PTR, NULL_PTR, sor, crx, tprx, NULL_PTR, NULL_PTR }
};
static const LdCom_ConfigType Config = { Ipdus, 4u };

static void test_interface_pdus(void)
{
    uint8 data[4] = { 1u, 2u, 3u, 4u };
    PduInfoType info = { data, NULL_PTR, 4u };

    Det_Init(NULL_PTR);
    LdCom_DeInit();
    UT_CHECK_EQ(LdCom_Transmit(0u, &info), E_NOT_OK);           /* not initialised */
    LdCom_Init(&Config);
    UT_CHECK_EQ(LdCom_Transmit(0u, &info), E_OK);
    UT_CHECK_EQ(pdur_id, 11);
    UT_CHECK_EQ(pdur_len, 4);
    LdCom_TxConfirmation(0u, E_OK);
    UT_CHECK_EQ(n_conf, 1);
    LdCom_RxIndication(1u, &info);
    UT_CHECK_EQ(n_rx, 1);
    UT_CHECK_EQ(rx_first, 1);
    info.SduLength = 4u;
    UT_CHECK_EQ(LdCom_TriggerTransmit(0u, &info), E_OK);
    UT_CHECK_EQ(data[0], 0x99);

    UT_CHECK_EQ(LdCom_Transmit(1u, &info), E_NOT_OK);           /* wrong direction */
    UT_CHECK_EQ(LdCom_Transmit(9u, &info), E_NOT_OK);           /* unknown id      */
    UT_CHECK_EQ(LdCom_Transmit(0u, NULL_PTR), E_NOT_OK);
    LdCom_RxIndication(0u, &info);
    UT_CHECK_EQ(n_rx, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 5);
}

static void test_transport_protocol_pdus(void)
{
    uint8 data[4] = { 0u, 0u, 0u, 0u };
    PduInfoType info = { data, NULL_PTR, 4u };
    PduLengthType size = 0u;

    Det_Init(NULL_PTR);
    LdCom_Init(&Config);
    UT_CHECK_EQ(LdCom_Transmit(2u, &info), E_OK);
    UT_CHECK_EQ(pdur_id, 12);
    UT_CHECK_EQ(LdCom_CopyTxData(2u, &info, NULL_PTR, &size), BUFREQ_OK);
    UT_CHECK_EQ(data[3], 0x7E);
    UT_CHECK_EQ(size, 3);
    LdCom_TpTxConfirmation(2u, E_OK);
    UT_CHECK_EQ(n_tptx, 1);

    UT_CHECK_EQ(LdCom_StartOfReception(3u, &info, 40u, &size), BUFREQ_OK);
    UT_CHECK_EQ(size, 41);
    UT_CHECK_EQ(LdCom_CopyRxData(3u, &info, &size), BUFREQ_OK);
    UT_CHECK_EQ(size, 96);
    LdCom_TpRxIndication(3u, E_NOT_OK);
    UT_CHECK_EQ(n_tprx, 1);
    UT_CHECK_EQ(last_result, E_NOT_OK);

    UT_CHECK_EQ(LdCom_CopyTxData(0u, &info, NULL_PTR, &size), BUFREQ_E_NOT_OK);   /* IF PDU has no TP callback */
    UT_CHECK_EQ(LdCom_StartOfReception(2u, &info, 40u, &size), BUFREQ_E_NOT_OK);  /* wrong direction */
}

int main(void)
{
    UT_RUN(test_interface_pdus);
    UT_RUN(test_transport_protocol_pdus);
    return UT_RESULT();
}
