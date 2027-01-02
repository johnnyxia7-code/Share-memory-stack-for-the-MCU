/* Unit test of the PDU Router with mocked neighbour modules. */
#include "PduR.h"
#include "PduR_Com.h"
#include "PduR_LdCom.h"
#include "PduR_Dcm.h"
#include "PduR_CanIf.h"
#include "PduR_CanTp.h"
#include "PduR_CddShm.h"
#include "Det.h"
#include "utest.h"

/* ---- call recorder ------------------------------------------------------- */
typedef struct {
    const char* fn;
    PduIdType   id;
    uint8       data[8];
    uint16      len;
    uint8       result;
} Call;

static Call calls[32];
static int  ncalls;

static void record(const char* fn, PduIdType id, const PduInfoType* info, uint8 result)
{
    Call* c = &calls[ncalls++];
    c->fn = fn;
    c->id = id;
    c->len = 0u;
    c->result = result;
    if ((info != NULL_PTR) && (info->SduDataPtr != NULL_PTR)) {
        c->len = info->SduLength;
        memcpy(c->data, info->SduDataPtr, (info->SduLength > 8u) ? 8u : info->SduLength);
    }
}

static int count_calls(const char* fn)
{
    int i, n = 0;
    for (i = 0; i < ncalls; i++) { if (strcmp(calls[i].fn, fn) == 0) { n++; } }
    return n;
}

static const Call* find_call(const char* fn, int nth)
{
    const Call* retVal;
    boolean retDone = FALSE;
    int i;
    for (i = 0; (retDone == FALSE) && (i < ncalls); i++) {
        if ((strcmp(calls[i].fn, fn) == 0) && (nth-- == 0)) {
            retVal = &calls[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

/* ---- mocked modules ------------------------------------------------------ */
static Std_ReturnType canif_tx_result = E_OK;
static Std_ReturnType shm_tx_result   = E_OK;
static boolean        shm_confirm_in_transmit;

static Std_ReturnType CanIf_TransmitMock(PduIdType id, const PduInfoType* info)
{ record("CanIf_Transmit", id, info, 0u); return canif_tx_result; }

static Std_ReturnType CddShm_TransmitMock(PduIdType id, const PduInfoType* info)
{
    record("CddShm_Transmit", id, info, (uint8)utest_schm_depth());     /* result: nesting of exclusive areas */
    if ((shm_tx_result == E_OK) && shm_confirm_in_transmit) {
        PduR_CddShmTxConfirmation((PduIdType)((id == 20u) ? 0u : 2u), E_OK);
    }
    return shm_tx_result;
}

static Std_ReturnType CanTp_TransmitMock(PduIdType id, const PduInfoType* info)
{ record("CanTp_Transmit", id, info, 0u); return E_OK; }
static Std_ReturnType CanTp_CancelTransmitMock(PduIdType id)
{ record("CanTp_CancelTransmit", id, NULL_PTR, 0u); return E_OK; }
static Std_ReturnType CanTp_CancelReceiveMock(PduIdType id)
{ record("CanTp_CancelReceive", id, NULL_PTR, 0u); return E_OK; }

static void Com_RxIndicationMock(PduIdType id, const PduInfoType* info) { record("Com_RxIndication", id, info, 0u); }
static void Com_TxConfirmationMock(PduIdType id, Std_ReturnType r) { record("Com_TxConfirmation", id, NULL_PTR, r); }
static Std_ReturnType Com_TriggerTransmitMock(PduIdType id, PduInfoType* info)
{
    record("Com_TriggerTransmit", id, NULL_PTR, 0u);
    info->SduDataPtr[0] = 0x5Au;
    info->SduLength = 1u;
    return E_OK;
}

static void LdCom_RxIndicationMock(PduIdType id, const PduInfoType* info) { record("LdCom_RxIndication", id, info, 0u); }
static void LdCom_TxConfirmationMock(PduIdType id, Std_ReturnType r) { record("LdCom_TxConfirmation", id, NULL_PTR, r); }

static BufReq_ReturnType Dcm_StartOfReceptionMock(PduIdType id, const PduInfoType* info, PduLengthType len,
                                                  PduLengthType* bufferSizePtr)
{ (void)info; record("Dcm_StartOfReception", id, NULL_PTR, (uint8)len); *bufferSizePtr = 100u; return BUFREQ_OK; }
static BufReq_ReturnType Dcm_CopyRxDataMock(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{ record("Dcm_CopyRxData", id, info, 0u); *bufferSizePtr = 90u; return BUFREQ_OK; }
static void Dcm_TpRxIndicationMock(PduIdType id, Std_ReturnType r) { record("Dcm_TpRxIndication", id, NULL_PTR, r); }
static BufReq_ReturnType Dcm_CopyTxDataMock(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                            PduLengthType* availableDataPtr)
{
    (void)retry;
    record("Dcm_CopyTxData", id, NULL_PTR, 0u);
    memset(info->SduDataPtr, 0xA5, info->SduLength);
    *availableDataPtr = 0u;
    return BUFREQ_OK;
}
static void Dcm_TpTxConfirmationMock(PduIdType id, Std_ReturnType r) { record("Dcm_TpTxConfirmation", id, NULL_PTR, r); }

static const PduR_ModuleApiType ComApi = {
    NULL_PTR, NULL_PTR, NULL_PTR, Com_RxIndicationMock, Com_TxConfirmationMock, Com_TriggerTransmitMock,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};
static const PduR_ModuleApiType LdComApi = {
    NULL_PTR, NULL_PTR, NULL_PTR, LdCom_RxIndicationMock, LdCom_TxConfirmationMock, NULL_PTR,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};
static const PduR_ModuleApiType DcmApi = {
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR,
    Dcm_StartOfReceptionMock, Dcm_CopyRxDataMock, Dcm_TpRxIndicationMock, Dcm_CopyTxDataMock,
    Dcm_TpTxConfirmationMock
};
static const PduR_ModuleApiType CanIfApi = {
    CanIf_TransmitMock, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};
static const PduR_ModuleApiType CanTpApi = {
    CanTp_TransmitMock, CanTp_CancelTransmitMock, CanTp_CancelReceiveMock, NULL_PTR, NULL_PTR, NULL_PTR,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};
static const PduR_ModuleApiType CddShmApi = {
    CddShm_TransmitMock, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR
};

/* ---- routing configuration ----------------------------------------------- */
#define NOGRP PDUR_NO_ROUTING_PATH_GROUP
#define NOQ   PDUR_NO_QUEUE

static const PduR_DestPduType D0[] = { { PDUR_MODULE_CANIF, 10u, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D1[] = { { PDUR_MODULE_CANIF, 11u, TRUE, NOGRP, NOQ, PDUR_DIRECT },
                                       { PDUR_MODULE_CDDSHM, 20u, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D2[] = { { PDUR_MODULE_COM, 5u, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D3[] = { { PDUR_MODULE_COM, 6u, FALSE, NOGRP, NOQ, PDUR_DIRECT },
                                       { PDUR_MODULE_CDDSHM, 21u, TRUE, NOGRP, 0u, PDUR_DIRECT } };
static const PduR_DestPduType D4[] = { { PDUR_MODULE_CANTP, 3u, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D5[] = { { PDUR_MODULE_DCM, 7u, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D6[] = { { PDUR_MODULE_CDDSHM, 22u, TRUE, 0u, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D7[] = { { PDUR_MODULE_LDCOM, 9u, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType D8[] = { { PDUR_MODULE_CDDSHM, 23u, TRUE, NOGRP, 1u, PDUR_TRIGGERTRANSMIT } };

static const PduR_RoutingPathType Paths[] = {
    { PDUR_MODULE_COM,    40u, 1u, D0 },
    { PDUR_MODULE_COM,    41u, 2u, D1 },
    { PDUR_MODULE_CANIF,   0u, 1u, D2 },
    { PDUR_MODULE_CANIF,   1u, 2u, D3 },
    { PDUR_MODULE_DCM,    50u, 1u, D4 },
    { PDUR_MODULE_CANTP,  33u, 1u, D5 },
    { PDUR_MODULE_LDCOM,  60u, 1u, D6 },
    { PDUR_MODULE_CDDSHM,  0u, 1u, D7 },
    { PDUR_MODULE_CANIF,   2u, 1u, D8 }
};

static const uint16 ComSrc[]    = { 0u, 1u };
static const uint16 LdComSrc[]  = { 6u };
static const uint16 DcmSrc[]    = { 4u };
static const uint16 CanIfSrc[]  = { 2u, 3u, 8u };
static const uint16 CanTpSrc[]  = { 5u };
static const uint16 CddShmSrc[] = { 7u };

static const PduR_DestRefType CanIfDest[]  = { { 0u, 0u }, { 1u, 0u } };
static const PduR_DestRefType CanTpDest[]  = { { 4u, 0u } };
static const PduR_DestRefType CddShmDest[] = { { 1u, 1u }, { 3u, 1u }, { 6u, 0u }, { 8u, 0u } };

static uint8         Q0Storage[2 * 8];
static PduLengthType Q0Lengths[2];
static uint8         Q1Storage[1 * 8];
static PduLengthType Q1Lengths[1];
static const PduR_QueueCfgType Queues[] = {
    { Q0Storage, Q0Lengths, 2u, 8u },
    { Q1Storage, Q1Lengths, 1u, 8u }
};
static const boolean GroupInit[] = { TRUE };

static const PduR_PBConfigType Config = {
    0x1234u, Paths, 9u,
    {
        { &ComApi,    ComSrc,    2u, NULL_PTR,   0u },
        { &LdComApi,  LdComSrc,  1u, NULL_PTR,   0u },
        { &DcmApi,    DcmSrc,    1u, NULL_PTR,   0u },
        { &CanIfApi,  CanIfSrc,  3u, CanIfDest,  2u },
        { &CanTpApi,  CanTpSrc,  1u, CanTpDest,  1u },
        { &CddShmApi, CddShmSrc, 1u, CddShmDest, 4u }
    },
    Queues, 2u, GroupInit, 1u
};

static void setup(void)
{
    Det_Init(NULL_PTR);
    ncalls = 0;
    canif_tx_result = E_OK;
    shm_tx_result = E_OK;
    shm_confirm_in_transmit = FALSE;
    PduR_Init(&Config);
}

static PduInfoType make_pdu(uint8* buf, uint8 first, PduLengthType len)
{
    PduInfoType info;
    uint8 i;
    for (i = 0u; i < len; i++) { buf[i] = (uint8)(first + i); }
    info.SduDataPtr = buf;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength = len;
    return info;
}

/* ---- tests ---------------------------------------------------------------- */
static void test_uninit_is_rejected(void)
{
    uint8 buf[8];
    PduInfoType info = make_pdu(buf, 1u, 2u);

    Det_Init(NULL_PTR);
    ncalls = 0;
    PduR_Init(NULL_PTR);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
    UT_CHECK_EQ(PduR_ComTransmit(0u, &info), E_NOT_OK);
    PduR_CanIfRxIndication(0u, &info);
    UT_CHECK_EQ(ncalls, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
}

static void test_single_transmit_and_confirmation(void)
{
    uint8 buf[8];
    PduInfoType info = make_pdu(buf, 0x10u, 3u);

    setup();
    UT_CHECK_EQ(PduR_GetConfigurationId(), 0x1234);
    UT_CHECK_EQ(PduR_ComTransmit(0u, &info), E_OK);
    UT_REQUIRE(find_call("CanIf_Transmit", 0) != NULL_PTR);
    UT_CHECK_EQ(find_call("CanIf_Transmit", 0)->id, 10);
    UT_CHECK_EQ(find_call("CanIf_Transmit", 0)->len, 3);
    UT_CHECK_EQ(find_call("CanIf_Transmit", 0)->data[2], 0x12);

    PduR_CanIfTxConfirmation(0u, E_OK);
    UT_REQUIRE(find_call("Com_TxConfirmation", 0) != NULL_PTR);
    UT_CHECK_EQ(find_call("Com_TxConfirmation", 0)->id, 40);
    UT_CHECK_EQ(find_call("Com_TxConfirmation", 0)->result, E_OK);

    canif_tx_result = E_NOT_OK;
    UT_CHECK_EQ(PduR_ComTransmit(0u, &info), E_NOT_OK);
    UT_CHECK_EQ(PduR_ComTransmit(7u, &info), E_NOT_OK);        /* unknown handle */
    UT_CHECK_EQ(PduR_ComTransmit(0u, NULL_PTR), E_NOT_OK);     /* null pointer   */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_multicast_confirms_once(void)
{
    uint8 buf[8];
    PduInfoType info = make_pdu(buf, 0x20u, 4u);

    setup();
    UT_CHECK_EQ(PduR_ComTransmit(1u, &info), E_OK);
    UT_CHECK_EQ(count_calls("CanIf_Transmit"), 1);
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);
    PduR_CanIfTxConfirmation(1u, E_NOT_OK);
    UT_CHECK_EQ(count_calls("Com_TxConfirmation"), 0);
    PduR_CddShmTxConfirmation(0u, E_OK);
    UT_REQUIRE_EQ(count_calls("Com_TxConfirmation"), 1);
    UT_CHECK_EQ(find_call("Com_TxConfirmation", 0)->id, 41);
    UT_CHECK_EQ(find_call("Com_TxConfirmation", 0)->result, E_OK);   /* one destination succeeded */

    /* one destination rejects the request: still E_OK, confirmation after the remaining one */
    ncalls = 0;
    canif_tx_result = E_NOT_OK;
    UT_CHECK_EQ(PduR_ComTransmit(1u, &info), E_OK);
    PduR_CddShmTxConfirmation(0u, E_NOT_OK);
    UT_REQUIRE_EQ(count_calls("Com_TxConfirmation"), 1);
    UT_CHECK_EQ(find_call("Com_TxConfirmation", 0)->result, E_NOT_OK);

    /* a destination that confirms from inside its transmit function */
    ncalls = 0;
    canif_tx_result = E_OK;
    shm_confirm_in_transmit = TRUE;
    UT_CHECK_EQ(PduR_ComTransmit(1u, &info), E_OK);
    UT_CHECK_EQ(count_calls("Com_TxConfirmation"), 0);
    PduR_CanIfTxConfirmation(1u, E_OK);
    UT_CHECK_EQ(count_calls("Com_TxConfirmation"), 1);

    /* ... and the other destination fails afterwards: confirmation comes from the transmit call */
    ncalls = 0;
    shm_confirm_in_transmit = FALSE;
    UT_CHECK_EQ(PduR_ComTransmit(1u, &info), E_OK);
    PduR_CanIfTxConfirmation(1u, E_OK);
    PduR_CddShmTxConfirmation(0u, E_OK);
    UT_CHECK_EQ(count_calls("Com_TxConfirmation"), 1);
}

static void test_reception_and_trigger_transmit(void)
{
    uint8 buf[8];
    uint8 tt[8];
    PduInfoType info = make_pdu(buf, 0x30u, 8u);
    PduInfoType ttInfo;

    setup();
    PduR_CanIfRxIndication(0u, &info);
    UT_REQUIRE_EQ(count_calls("Com_RxIndication"), 1);
    UT_CHECK_EQ(find_call("Com_RxIndication", 0)->id, 5);
    UT_CHECK_EQ(find_call("Com_RxIndication", 0)->data[7], 0x37);

    PduR_CddShmRxIndication(0u, &info);
    UT_REQUIRE_EQ(count_calls("LdCom_RxIndication"), 1);
    UT_CHECK_EQ(find_call("LdCom_RxIndication", 0)->id, 9);

    ttInfo.SduDataPtr = tt;
    ttInfo.MetaDataPtr = NULL_PTR;
    ttInfo.SduLength = 8u;
    UT_CHECK_EQ(PduR_CanIfTriggerTransmit(0u, &ttInfo), E_OK);
    UT_CHECK_EQ(find_call("Com_TriggerTransmit", 0)->id, 40);
    UT_CHECK_EQ(tt[0], 0x5A);
    UT_CHECK_EQ(ttInfo.SduLength, 1);

    PduR_CanIfRxIndication(9u, &info);                          /* unknown handle */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
}

static void test_gateway_fifo(void)
{
    uint8 b1[8], b2[8], b3[8], b4[8];
    PduInfoType p1 = make_pdu(b1, 0x01u, 2u);
    PduInfoType p2 = make_pdu(b2, 0x11u, 3u);
    PduInfoType p3 = make_pdu(b3, 0x21u, 4u);
    PduInfoType p4 = make_pdu(b4, 0x31u, 5u);

    setup();
    PduR_CanIfRxIndication(1u, &p1);                 /* forwarded immediately + local reception */
    UT_CHECK_EQ(count_calls("Com_RxIndication"), 1);
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 1);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 0)->id, 21);
    PduR_CanIfRxIndication(1u, &p2);                 /* destination busy: queued */
    PduR_CanIfRxIndication(1u, &p3);                 /* queued */
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);

    PduR_CddShmTxConfirmation(1u, E_OK);             /* p2 goes out */
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 2);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 1)->len, 3);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 1)->data[0], 0x11);
    PduR_CddShmTxConfirmation(1u, E_OK);             /* p3 goes out */
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 3);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 2)->data[0], 0x21);
    PduR_CddShmTxConfirmation(1u, E_OK);             /* queue empty: destination idle */
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 3);
    UT_CHECK_EQ(count_calls("Com_TxConfirmation"), 0);

    /* overrun: p1 in flight, p2+p3 fill the queue, p4 flushes it and is transmitted */
    ncalls = 0;
    PduR_CanIfRxIndication(1u, &p1);
    PduR_CanIfRxIndication(1u, &p2);
    PduR_CanIfRxIndication(1u, &p3);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);
    PduR_CanIfRxIndication(1u, &p4);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 2);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 1)->data[0], 0x31);
    PduR_CddShmTxConfirmation(1u, E_OK);             /* nothing queued behind p4 */
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 2);
}

/* A confirmation that never arrives (bus-off, stopped controller) does not
 * block the destination for good: the path restarts with the FIFO overrun.   */
static void test_gateway_fifo_recovers_from_a_lost_confirmation(void)
{
    uint8 b1[8], b2[8], b3[8], b4[8], b5[8];
    PduInfoType p1 = make_pdu(b1, 0x01u, 2u);
    PduInfoType p2 = make_pdu(b2, 0x11u, 2u);
    PduInfoType p3 = make_pdu(b3, 0x21u, 2u);
    PduInfoType p4 = make_pdu(b4, 0x31u, 2u);
    PduInfoType p5 = make_pdu(b5, 0x41u, 2u);

    setup();
    PduR_CanIfRxIndication(1u, &p1);                 /* transmitted, its confirmation is lost */
    PduR_CanIfRxIndication(1u, &p2);
    PduR_CanIfRxIndication(1u, &p3);
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);
    PduR_CanIfRxIndication(1u, &p4);                 /* overrun: transmitted directly */
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 2);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 1)->data[0], 0x31);

    PduR_CanIfRxIndication(1u, &p5);                 /* normal operation again: queued ... */
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 2);
    PduR_CddShmTxConfirmation(1u, E_OK);             /* ... and sent with the confirmation of p4 */
    UT_REQUIRE_EQ(count_calls("CddShm_Transmit"), 3);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 2)->data[0], 0x41);
    /* The lower layer takes its copy of a queued instance inside the exclusive
     * area, so that no reception can reuse the entry in between.             */
    UT_CHECK_EQ(find_call("CddShm_Transmit", 0)->result, 0);
    UT_CHECK(find_call("CddShm_Transmit", 2)->result > 0u);
    PduR_CddShmTxConfirmation(1u, E_OK);
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 3);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

static void test_gateway_trigger_transmit_last_is_best(void)
{
    uint8 b1[8], b2[8], out[8];
    PduInfoType p1 = make_pdu(b1, 0x41u, 2u);
    PduInfoType p2 = make_pdu(b2, 0x51u, 3u);
    PduInfoType tt;

    setup();
    tt.SduDataPtr = out;
    tt.MetaDataPtr = NULL_PTR;
    tt.SduLength = 8u;
    UT_CHECK_EQ(PduR_CddShmTriggerTransmit(3u, &tt), E_NOT_OK);   /* nothing received yet */

    PduR_CanIfRxIndication(2u, &p1);
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);
    PduR_CanIfRxIndication(2u, &p2);                              /* overwrites, no second request */
    UT_CHECK_EQ(count_calls("CddShm_Transmit"), 1);

    tt.SduLength = 8u;
    UT_CHECK_EQ(PduR_CddShmTriggerTransmit(3u, &tt), E_OK);
    UT_CHECK_EQ(tt.SduLength, 3);
    UT_CHECK_EQ(out[0], 0x51);
    PduR_CddShmTxConfirmation(3u, E_OK);
    tt.SduLength = 8u;
    UT_CHECK_EQ(PduR_CddShmTriggerTransmit(3u, &tt), E_OK);       /* value is kept */
    tt.SduLength = 2u;
    UT_CHECK_EQ(PduR_CddShmTriggerTransmit(3u, &tt), E_NOT_OK);   /* buffer too small */
}

static void test_transport_protocol_paths(void)
{
    uint8 buf[8];
    uint8 tx[4];
    PduInfoType info = make_pdu(buf, 0x60u, 6u);
    PduInfoType txInfo;
    PduLengthType size = 0u;
    PduLengthType avail = 99u;

    setup();
    UT_CHECK_EQ(PduR_CanTpStartOfReception(0u, &info, 60u, &size), BUFREQ_OK);
    UT_CHECK_EQ(size, 100);
    UT_CHECK_EQ(find_call("Dcm_StartOfReception", 0)->id, 7);
    UT_CHECK_EQ(find_call("Dcm_StartOfReception", 0)->result, 60);
    UT_CHECK_EQ(PduR_CanTpCopyRxData(0u, &info, &size), BUFREQ_OK);
    UT_CHECK_EQ(size, 90);
    PduR_CanTpRxIndication(0u, E_OK);
    UT_CHECK_EQ(find_call("Dcm_TpRxIndication", 0)->id, 7);

    UT_CHECK_EQ(PduR_DcmTransmit(0u, &info), E_OK);
    UT_CHECK_EQ(find_call("CanTp_Transmit", 0)->id, 3);
    txInfo.SduDataPtr = tx;
    txInfo.MetaDataPtr = NULL_PTR;
    txInfo.SduLength = 4u;
    UT_CHECK_EQ(PduR_CanTpCopyTxData(0u, &txInfo, NULL_PTR, &avail), BUFREQ_OK);
    UT_CHECK_EQ(find_call("Dcm_CopyTxData", 0)->id, 50);
    UT_CHECK_EQ(tx[3], 0xA5);
    UT_CHECK_EQ(avail, 0);
    PduR_CanTpTxConfirmation(0u, E_OK);
    UT_CHECK_EQ(find_call("Dcm_TpTxConfirmation", 0)->id, 50);

    UT_CHECK_EQ(PduR_DcmCancelTransmit(0u), E_OK);
    UT_CHECK_EQ(find_call("CanTp_CancelTransmit", 0)->id, 3);
    UT_CHECK_EQ(PduR_DcmCancelReceive(7u), E_OK);
    UT_CHECK_EQ(find_call("CanTp_CancelReceive", 0)->id, 33);
    UT_CHECK_EQ(PduR_ComCancelTransmit(0u), E_NOT_OK);            /* CanIf cannot cancel */

    UT_CHECK_EQ(PduR_CanTpStartOfReception(4u, &info, 60u, &size), BUFREQ_E_NOT_OK);
    UT_CHECK_EQ(PduR_CanTpCopyTxData(4u, &txInfo, NULL_PTR, &avail), BUFREQ_E_NOT_OK);
}

static void test_routing_path_groups(void)
{
    uint8 buf[8];
    PduInfoType info = make_pdu(buf, 0x70u, 2u);

    setup();
    UT_CHECK_EQ(PduR_LdComTransmit(0u, &info), E_OK);
    UT_CHECK_EQ(find_call("CddShm_Transmit", 0)->id, 22);
    PduR_CddShmTxConfirmation(2u, E_OK);
    UT_CHECK_EQ(find_call("LdCom_TxConfirmation", 0)->id, 60);

    PduR_DisableRouting(0u, TRUE);
    ncalls = 0;
    UT_CHECK_EQ(PduR_LdComTransmit(0u, &info), E_NOT_OK);
    UT_CHECK_EQ(ncalls, 0);
    PduR_EnableRouting(0u);
    UT_CHECK_EQ(PduR_LdComTransmit(0u, &info), E_OK);

    PduR_EnableRouting(5u);
    PduR_DisableRouting(5u, FALSE);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_version_info(void)
{
    Std_VersionInfoType v;
    setup();
    PduR_GetVersionInfo(&v);
    UT_CHECK_EQ(v.moduleID, 51);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
}

int main(void)
{
    UT_RUN(test_uninit_is_rejected);
    UT_RUN(test_single_transmit_and_confirmation);
    UT_RUN(test_multicast_confirms_once);
    UT_RUN(test_reception_and_trigger_transmit);
    UT_RUN(test_gateway_fifo);
    UT_RUN(test_gateway_fifo_recovers_from_a_lost_confirmation);
    UT_RUN(test_gateway_trigger_transmit_last_is_best);
    UT_RUN(test_transport_protocol_paths);
    UT_RUN(test_routing_path_groups);
    UT_RUN(test_version_info);
    return UT_RESULT();
}
