/* Unit test of Com with a mocked PduR. */
#include "Com.h"
#include "Com_Cbk.h"
#include "PduR_Com.h"
#include "Det.h"
#include "utest.h"

/* ---- PduR mock ------------------------------------------------------------ */
typedef struct { PduIdType id; uint8 data[8]; uint16 len; } TxRecord;
static TxRecord       tx[64];
static int            ntx;
static Std_ReturnType pdur_result = E_OK;

Std_ReturnType PduR_ComTransmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    if (ntx < 64) {
        tx[ntx].id = TxPduId;
        tx[ntx].len = PduInfoPtr->SduLength;
        memcpy(tx[ntx].data, PduInfoPtr->SduDataPtr, PduInfoPtr->SduLength);
        ntx++;
    }
    return pdur_result;
}

Std_ReturnType PduR_ComCancelTransmit(PduIdType TxPduId) { (void)TxPduId; return E_NOT_OK; }

static int count_tx(PduIdType id)
{
    int i, n = 0;
    for (i = 0; i < ntx; i++) { if (tx[i].id == id) { n++; } }
    return n;
}

static const TxRecord* last_tx(PduIdType id)
{
    const TxRecord* retVal;
    boolean retDone = FALSE;
    int i;
    for (i = ntx - 1; (retDone == FALSE) && (i >= 0); i--) {
        if (tx[i].id == id) {
            retVal = &tx[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

/* ---- notifications -------------------------------------------------------- */
static int n_ack, n_err, n_tout, n_rx8, n_rx9, n_inv9, n_rx10, n_rxtout8, n_g2, n_g3, n_g2tout;
static void cb_ack(void)     { n_ack++; }
static void cb_err(void)     { n_err++; }
static void cb_tout(void)    { n_tout++; }
static void cb_rx8(void)     { n_rx8++; }
static void cb_rx9(void)     { n_rx9++; }
static void cb_inv9(void)    { n_inv9++; }
static void cb_rx10(void)    { n_rx10++; }
static void cb_rxtout8(void) { n_rxtout8++; }
static void cb_g2(void)      { n_g2++; }
static void cb_g3(void)      { n_g3++; }
static void cb_g2tout(void)  { n_g2tout++; }

static boolean rx_callout_result = TRUE;
static boolean rx_callout(PduIdType id, const PduInfoType* info) { (void)id; (void)info; return rx_callout_result; }

/* ---- configuration -------------------------------------------------------- */
enum { IPDU_TX_DIRECT, IPDU_TX_PERIODIC, IPDU_TX_TMS, IPDU_RX_MAIN, IPDU_TX_GROUP, IPDU_RX_GROUP,
       IPDU_RX_GW, IPDU_TX_GW, NUM_IPDUS };
enum { S0, S1, S2, S3, S4, S5, S6, S7, S8, S9, S10, S11, S12, S13, S14, S15, S16, S17, S18, S19, S20,
       NUM_SIGNALS };
enum { G0, G1, G2, G3, NUM_GROUPS };
enum { GRP_TX, GRP_RX, NUM_IPDU_GROUPS };

static uint8 Buf[NUM_IPDUS][8];
static uint8 ShadowG0[8];
static uint8 ShadowG2[8];

static const uint16 Init8  = 0x1234u;
static const sint8  Inv9   = -128;
static const uint8  Init10 = 15u;
static const uint8  Init4[2] = { 0xAAu, 0xBBu };

static const Com_FilterType FilterTms    = { COM_FILTER_MASKED_NEW_DIFFERS_X, 0xFFu, 0u, 0, 0, 0u, 0u };
static const Com_FilterType FilterWithin = { COM_FILTER_NEW_IS_WITHIN, 0u, 0u, 10, 20, 0u, 0u };

#define NOUB COM_NO_UPDATE_BIT
#define NOGRP COM_NO_SIGNAL_GROUP

static const Com_SignalType Signals[NUM_SIGNALS] = {
    [S0]  = { .ipduId = IPDU_TX_DIRECT, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_TRIGGERED,
              .updateBitPosition = NOUB, .notification = cb_ack, .errorNotification = cb_err,
              .timeoutNotification = cb_tout },
    [S1]  = { .ipduId = IPDU_TX_DIRECT, .signalGroupId = NOGRP, .bitPosition = 16u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
              .updateBitPosition = NOUB },
    [S2]  = { .ipduId = IPDU_TX_DIRECT, .signalGroupId = NOGRP, .bitPosition = 31u, .bitSize = 12u,
              .type = COM_SINT16, .endianness = COM_BIG_ENDIAN, .transferProperty = COM_TRIGGERED_ON_CHANGE,
              .updateBitPosition = NOUB },
    [S3]  = { .ipduId = IPDU_TX_DIRECT, .signalGroupId = NOGRP, .bitPosition = 44u, .bitSize = 1u,
              .type = COM_BOOLEAN, .endianness = COM_LITTLE_ENDIAN,
              .transferProperty = COM_TRIGGERED_WITHOUT_REPETITION, .updateBitPosition = 45u },
    [S4]  = { .ipduId = IPDU_TX_DIRECT, .signalGroupId = NOGRP, .bitPosition = 48u, .bitSize = 16u,
              .type = COM_UINT8_N, .endianness = COM_OPAQUE, .transferProperty = COM_PENDING,
              .updateBitPosition = NOUB, .initValue = Init4 },
    [S5]  = { .ipduId = IPDU_TX_PERIODIC, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 32u,
              .type = COM_UINT32, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
              .updateBitPosition = NOUB },
    [S6]  = { .ipduId = IPDU_TX_PERIODIC, .signalGroupId = NOGRP, .bitPosition = 32u, .bitSize = 32u,
              .type = COM_FLOAT32, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
              .updateBitPosition = NOUB },
    [S7]  = { .ipduId = IPDU_TX_TMS, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_TRIGGERED,
              .updateBitPosition = NOUB, .filter = &FilterTms },
    [S8]  = { .ipduId = IPDU_RX_MAIN, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB,
              .initValue = &Init8, .firstTimeout = 8u, .timeout = 5u,
              .timeoutAction = COM_TIMEOUT_ACTION_REPLACE, .notification = cb_rx8,
              .timeoutNotification = cb_rxtout8 },
    [S9]  = { .ipduId = IPDU_RX_MAIN, .signalGroupId = NOGRP, .bitPosition = 16u, .bitSize = 8u,
              .type = COM_SINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB,
              .invalidValue = &Inv9, .invalidAction = COM_INVALID_ACTION_NOTIFY, .notification = cb_rx9,
              .invalidNotification = cb_inv9 },
    [S10] = { .ipduId = IPDU_RX_MAIN, .signalGroupId = NOGRP, .bitPosition = 24u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = 32u,
              .initValue = &Init10, .filter = &FilterWithin, .notification = cb_rx10 },
    [S11] = { .ipduId = IPDU_RX_MAIN, .signalGroupId = NOGRP, .bitPosition = 47u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_BIG_ENDIAN, .updateBitPosition = NOUB },
    [S12] = { .ipduId = IPDU_TX_GROUP, .signalGroupId = G0, .bitPosition = 0u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S13] = { .ipduId = IPDU_TX_GROUP, .signalGroupId = G0, .bitPosition = 16u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S14] = { .ipduId = IPDU_TX_GROUP, .signalGroupId = G1, .bitPosition = 32u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S15] = { .ipduId = IPDU_TX_GROUP, .signalGroupId = G1, .bitPosition = 55u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_BIG_ENDIAN, .updateBitPosition = NOUB },
    [S16] = { .ipduId = IPDU_RX_GROUP, .signalGroupId = G2, .bitPosition = 0u, .bitSize = 16u,
              .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S17] = { .ipduId = IPDU_RX_GROUP, .signalGroupId = G2, .bitPosition = 16u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S18] = { .ipduId = IPDU_RX_GROUP, .signalGroupId = G3, .bitPosition = 32u, .bitSize = 32u,
              .type = COM_UINT32, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S19] = { .ipduId = IPDU_RX_GW, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB },
    [S20] = { .ipduId = IPDU_TX_GW, .signalGroupId = NOGRP, .bitPosition = 8u, .bitSize = 8u,
              .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_TRIGGERED,
              .updateBitPosition = NOUB }
};

static const Com_SignalIdType G0Signals[] = { S12, S13 };
static const Com_SignalIdType G1Signals[] = { S14, S15 };
static const Com_SignalIdType G2Signals[] = { S16, S17 };
static const Com_SignalIdType G3Signals[] = { S18 };

static const Com_SignalGroupType Groups[NUM_GROUPS] = {
    [G0] = { .ipduId = IPDU_TX_GROUP, .groupSignals = G0Signals, .numGroupSignals = 2u,
             .shadowBuffer = ShadowG0, .transferProperty = COM_TRIGGERED_ON_CHANGE,
             .updateBitPosition = 24u },
    [G1] = { .ipduId = IPDU_TX_GROUP, .groupSignals = G1Signals, .numGroupSignals = 2u,
             .transferProperty = COM_TRIGGERED, .updateBitPosition = NOUB, .arrayAccess = TRUE,
             .arrayStartByte = 4u, .arrayLength = 4u },
    [G2] = { .ipduId = IPDU_RX_GROUP, .groupSignals = G2Signals, .numGroupSignals = 2u,
             .shadowBuffer = ShadowG2, .updateBitPosition = NOUB, .firstTimeout = 4u, .timeout = 4u,
             .notification = cb_g2, .timeoutNotification = cb_g2tout },
    [G3] = { .ipduId = IPDU_RX_GROUP, .groupSignals = G3Signals, .numGroupSignals = 1u,
             .updateBitPosition = NOUB, .arrayAccess = TRUE, .arrayStartByte = 4u, .arrayLength = 4u,
             .notification = cb_g3 }
};

static const Com_SignalIdType TxDirectSignals[]   = { S0, S1, S2, S3, S4 };
static const Com_SignalIdType TxPeriodicSignals[] = { S5, S6 };
static const Com_SignalIdType TxTmsSignals[]      = { S7 };
static const Com_SignalIdType RxMainSignals[]     = { S8, S9, S10, S11 };
static const Com_SignalIdType RxGwSignals[]       = { S19 };
static const Com_SignalIdType TxGwSignals[]       = { S20 };
static const Com_SignalGroupIdType TxGroupGroups[] = { G0, G1 };
static const Com_SignalGroupIdType RxGroupGroups[] = { G2, G3 };
static const Com_IpduGroupIdType   InTxGroup[]     = { GRP_TX };
static const Com_IpduGroupIdType   InRxGroup[]     = { GRP_RX };

static const Com_IpduType Ipdus[NUM_IPDUS] = {
    [IPDU_TX_DIRECT] = { .direction = COM_SEND, .length = 8u, .buffer = Buf[IPDU_TX_DIRECT],
        .pduRHandleId = 100u, .signals = TxDirectSignals, .numSignals = 5u,
        .ipduGroups = InTxGroup, .numIpduGroups = 1u,
        .txModeTrue = { COM_TX_MODE_DIRECT, 3u, 2u, 0u, 0u }, .txTimeout = 10u,
        .unusedAreasDefault = 0xFFu, .clearUpdateBit = COM_CLEAR_UPDATE_BIT_CONFIRMATION },
    [IPDU_TX_PERIODIC] = { .direction = COM_SEND, .length = 8u, .buffer = Buf[IPDU_TX_PERIODIC],
        .pduRHandleId = 101u, .signals = TxPeriodicSignals, .numSignals = 2u,
        .txModeTrue = { COM_TX_MODE_PERIODIC, 0u, 0u, 3u, 10u }, .minimumDelayTime = 4u },
    [IPDU_TX_TMS] = { .direction = COM_SEND, .length = 4u, .buffer = Buf[IPDU_TX_TMS],
        .pduRHandleId = 102u, .signals = TxTmsSignals, .numSignals = 1u,
        .txModeTrue = { COM_TX_MODE_MIXED, 1u, 0u, 0u, 5u }, .txModeFalse = { COM_TX_MODE_NONE, 0u, 0u, 0u, 0u } },
    [IPDU_RX_MAIN] = { .direction = COM_RECEIVE, .length = 8u, .buffer = Buf[IPDU_RX_MAIN],
        .signals = RxMainSignals, .numSignals = 4u, .ipduGroups = InRxGroup, .numIpduGroups = 1u,
        .signalProcessing = COM_IMMEDIATE, .rxCallout = rx_callout },
    [IPDU_TX_GROUP] = { .direction = COM_SEND, .length = 8u, .buffer = Buf[IPDU_TX_GROUP],
        .pduRHandleId = 104u, .signalGroups = TxGroupGroups, .numSignalGroups = 2u,
        .txModeTrue = { COM_TX_MODE_DIRECT, 0u, 0u, 0u, 0u }, .clearUpdateBit = COM_CLEAR_UPDATE_BIT_TRANSMIT },
    [IPDU_RX_GROUP] = { .direction = COM_RECEIVE, .length = 8u, .buffer = Buf[IPDU_RX_GROUP],
        .signalGroups = RxGroupGroups, .numSignalGroups = 2u, .signalProcessing = COM_DEFERRED },
    [IPDU_RX_GW] = { .direction = COM_RECEIVE, .length = 2u, .buffer = Buf[IPDU_RX_GW],
        .signals = RxGwSignals, .numSignals = 1u },
    [IPDU_TX_GW] = { .direction = COM_SEND, .length = 2u, .buffer = Buf[IPDU_TX_GW],
        .pduRHandleId = 107u, .signals = TxGwSignals, .numSignals = 1u,
        .txModeTrue = { COM_TX_MODE_DIRECT, 0u, 0u, 0u, 0u } }
};

static const Com_GwMappingType Gw[] = { { S19, S20 } };

static const Com_ConfigType Config = {
    .ipdus = Ipdus, .numIpdus = NUM_IPDUS, .signals = Signals, .numSignals = NUM_SIGNALS,
    .signalGroups = Groups, .numSignalGroups = NUM_GROUPS, .numIpduGroups = NUM_IPDU_GROUPS,
    .gwMappings = Gw, .numGwMappings = 1u, .enableMdtForCyclicTransmission = TRUE
};

/* ---- helpers --------------------------------------------------------------- */
static void setup(void)
{
    Det_Init(NULL_PTR);
    ntx = 0;
    pdur_result = E_OK;
    rx_callout_result = TRUE;
    n_ack = n_err = n_tout = n_rx8 = n_rx9 = n_inv9 = n_rx10 = n_rxtout8 = n_g2 = n_g3 = n_g2tout = 0;
    Com_Init(&Config);
    Com_IpduGroupStart(GRP_TX, TRUE);
    Com_IpduGroupStart(GRP_RX, TRUE);
}

static void run_tx(int cycles) { while (cycles-- > 0) { Com_MainFunctionTx(); } }
static void run_rx(int cycles) { while (cycles-- > 0) { Com_MainFunctionRx(); } }

static void receive(PduIdType id, const uint8* data, PduLengthType len)
{
    uint8 copy[8];
    PduInfoType info;
    memcpy(copy, data, len);
    info.SduDataPtr = copy;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength = len;
    Com_RxIndication(id, &info);
}

/* ---- tests ----------------------------------------------------------------- */
static void test_init_and_packing(void)
{
    uint16 u16 = 0xBEEFu;
    uint8  u8  = 0x5Au;
    sint16 s12 = -2;            /* 0xFFE as 12 bit big endian */
    boolean b  = TRUE;
    const uint8 arr[2] = { 0x11u, 0x22u };
    const TxRecord* r;

    setup();
    UT_CHECK_EQ(Com_GetStatus(), COM_INIT);
    /* init image: unused areas 0xFF, signals 0, uint8[2] init value, update bit cleared */
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][0], 0x00);
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][5], 0xCF);     /* bit 44 (value) and bit 45 (update bit) cleared */
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][6], 0xAA);
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][7], 0xBB);

    UT_CHECK_EQ(Com_SendSignal(S1, &u8), E_OK);     /* pending: no transmission */
    UT_CHECK_EQ(Com_SendSignal(S4, arr), E_OK);
    run_tx(3);
    UT_CHECK_EQ(count_tx(100u), 0);

    UT_CHECK_EQ(Com_SendSignal(S2, &s12), E_OK);    /* on change: triggers */
    UT_CHECK_EQ(Com_SendSignal(S3, &b), E_OK);
    UT_CHECK_EQ(Com_SendSignal(S0, &u16), E_OK);
    run_tx(1);
    r = last_tx(100u);
    UT_REQUIRE(r != NULL_PTR);
    UT_CHECK_EQ(r->len, 8);
    UT_CHECK_EQ(r->data[0], 0xEF);
    UT_CHECK_EQ(r->data[1], 0xBE);
    UT_CHECK_EQ(r->data[2], 0x5A);
    UT_CHECK_EQ(r->data[3], 0xFF);                  /* 12 bit BE: byte 3 = 0xFF, upper nibble of byte 4 = 0xE */
    UT_CHECK_EQ(r->data[4], 0xEF);
    UT_CHECK_EQ(r->data[5], 0xFF);                  /* value bit 44 and update bit 45 set */
    UT_CHECK_EQ(r->data[6], 0x11);
    UT_CHECK_EQ(r->data[7], 0x22);

    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);       /* update bit cleared on confirmation */
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][5] & 0x20, 0x00);
    UT_CHECK_EQ(Buf[IPDU_TX_DIRECT][5] & 0x10, 0x10);
}

static void test_direct_n_times_and_deadline(void)
{
    uint16 v = 1u;
    sint16 s = 5;

    setup();
    UT_CHECK_EQ(Com_SendSignal(S0, &v), E_OK);
    run_tx(1);
    UT_CHECK_EQ(count_tx(100u), 1);                 /* first of three */
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    UT_CHECK_EQ(n_ack, 0);                          /* not the last repetition */
    run_tx(1);
    UT_CHECK_EQ(count_tx(100u), 1);
    run_tx(1);
    UT_CHECK_EQ(count_tx(100u), 2);                 /* repetition period 2 */
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    run_tx(2);
    UT_CHECK_EQ(count_tx(100u), 3);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    UT_CHECK_EQ(n_ack, 1);                          /* acknowledged with the last one */
    run_tx(10);
    UT_CHECK_EQ(count_tx(100u), 3);
    UT_CHECK_EQ(n_tout, 0);

    /* on-change signal: same value does not trigger, new value does */
    ntx = 0;
    UT_CHECK_EQ(Com_SendSignal(S2, &s), E_OK);
    run_tx(1);
    UT_CHECK_EQ(count_tx(100u), 1);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    run_tx(6);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    ntx = 0;
    UT_CHECK_EQ(Com_SendSignal(S2, &s), E_OK);
    run_tx(3);
    UT_CHECK_EQ(count_tx(100u), 0);

    /* missing confirmation: timeout notification after 10 cycles, repetitions cancelled */
    ntx = 0;
    v = 2u;
    UT_CHECK_EQ(Com_SendSignal(S0, &v), E_OK);
    run_tx(9);
    UT_CHECK_EQ(n_tout, 0);
    run_tx(2);
    UT_CHECK_EQ(n_tout, 1);

    /* failed confirmation: error notification */
    v = 3u;
    UT_CHECK_EQ(Com_SendSignal(S0, &v), E_OK);
    run_tx(1);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_NOT_OK);
    UT_CHECK_EQ(n_err, 1);
}

static void test_periodic_with_minimum_delay(void)
{
    uint32 v = 0xDEADBEEFu;
    float32 f = 1.5f;
    const TxRecord* r;

    setup();
    UT_CHECK_EQ(Com_SendSignal(S5, &v), E_OK);
    UT_CHECK_EQ(Com_SendSignal(S6, &f), E_OK);
    run_tx(2);
    UT_CHECK_EQ(count_tx(101u), 0);
    run_tx(1);                                      /* offset 3 */
    UT_CHECK_EQ(count_tx(101u), 1);
    r = last_tx(101u);
    UT_CHECK_EQ(r->data[0], 0xEF);
    UT_CHECK_EQ(r->data[3], 0xDE);
    UT_CHECK_EQ(r->data[4], 0x00);                  /* 1.5f = 0x3FC00000 little endian */
    UT_CHECK_EQ(r->data[6], 0xC0);
    UT_CHECK_EQ(r->data[7], 0x3F);
    run_tx(9);
    UT_CHECK_EQ(count_tx(101u), 1);
    run_tx(1);                                      /* period 10 */
    UT_CHECK_EQ(count_tx(101u), 2);

    /* Com_TriggerIPDUSend right after a transmission is delayed by the MDT of 4 cycles */
    UT_CHECK_EQ(Com_TriggerIPDUSend(IPDU_TX_PERIODIC), E_OK);
    UT_CHECK_EQ(count_tx(101u), 2);
    run_tx(3);
    UT_CHECK_EQ(count_tx(101u), 2);
    run_tx(1);
    UT_CHECK_EQ(count_tx(101u), 3);
    run_tx(4);
    UT_CHECK_EQ(Com_TriggerIPDUSend(IPDU_TX_PERIODIC), E_OK);   /* MDT elapsed: immediately */
    UT_CHECK_EQ(count_tx(101u), 4);
}

static void test_transmission_mode_selection(void)
{
    uint8 v = 0u;

    setup();
    run_tx(12);
    UT_CHECK_EQ(count_tx(102u), 0);                 /* condition false: mode NONE */
    v = 7u;
    UT_CHECK_EQ(Com_SendSignal(S7, &v), E_OK);      /* switches to MIXED and triggers */
    run_tx(1);
    UT_CHECK_EQ(count_tx(102u), 1);
    run_tx(5);
    UT_CHECK_EQ(count_tx(102u), 2);                 /* periodic part, period 5 */
    v = 0u;
    UT_CHECK_EQ(Com_SendSignal(S7, &v), E_OK);      /* back to NONE */
    ntx = 0;
    run_tx(12);
    UT_CHECK_EQ(count_tx(102u), 0);

    Com_SwitchIpduTxMode(IPDU_TX_TMS, TRUE);        /* explicit switch */
    run_tx(1);
    UT_CHECK_EQ(count_tx(102u), 1);
}

static void test_reception_signals(void)
{
    const uint8 pdu1[8] = { 0x34u, 0x12u, 0xF0u, 12u, 0x01u, 0xABu, 0xCDu, 0x00u };
    const uint8 pdu2[8] = { 0x78u, 0x56u, 0x80u, 99u, 0x01u, 0x00u, 0x01u, 0x00u };
    const uint8 pdu3[8] = { 0x01u, 0x00u, 0x05u, 18u, 0x00u, 0x00u, 0x02u, 0x00u };
    uint16 u16 = 0u;
    sint8  s8 = 0;
    uint8  u8 = 0u;

    setup();
    UT_CHECK_EQ(Com_ReceiveSignal(S8, &u16), E_OK);
    UT_CHECK_EQ(u16, 0x1234);                       /* init value */
    UT_CHECK_EQ(Com_ReceiveSignal(S10, &u8), E_OK);
    UT_CHECK_EQ(u8, 15);

    receive(IPDU_RX_MAIN, pdu1, 8u);
    UT_CHECK_EQ(n_rx8, 1);
    UT_CHECK_EQ(n_rx9, 1);
    UT_CHECK_EQ(n_rx10, 1);
    (void)Com_ReceiveSignal(S9, &s8);
    UT_CHECK_EQ(s8, -16);
    (void)Com_ReceiveSignal(S10, &u8);
    UT_CHECK_EQ(u8, 12);
    (void)Com_ReceiveSignal(S11, &u16);
    UT_CHECK_EQ(u16, 0xABCD);

    /* invalid value is not stored, value outside the filter window is discarded */
    receive(IPDU_RX_MAIN, pdu2, 8u);
    UT_CHECK_EQ(n_inv9, 1);
    UT_CHECK_EQ(n_rx9, 1);
    UT_CHECK_EQ(n_rx10, 1);
    (void)Com_ReceiveSignal(S9, &s8);
    UT_CHECK_EQ(s8, -16);
    (void)Com_ReceiveSignal(S10, &u8);
    UT_CHECK_EQ(u8, 12);
    (void)Com_ReceiveSignal(S8, &u16);
    UT_CHECK_EQ(u16, 0x5678);

    /* update bit not set: signal untouched although the value would pass */
    receive(IPDU_RX_MAIN, pdu3, 8u);
    UT_CHECK_EQ(n_rx10, 1);
    (void)Com_ReceiveSignal(S10, &u8);
    UT_CHECK_EQ(u8, 12);

    /* short PDU: only completely received signals are taken, missing update bit counts as set */
    receive(IPDU_RX_MAIN, pdu3, 4u);
    UT_CHECK_EQ(n_rx8, 4);
    UT_CHECK_EQ(n_rx10, 2);
    (void)Com_ReceiveSignal(S10, &u8);
    UT_CHECK_EQ(u8, 18);
    (void)Com_ReceiveSignal(S11, &u16);
    UT_CHECK_EQ(u16, 0x0002);                       /* from pdu3, untouched by the short PDU */

    /* callout veto */
    rx_callout_result = FALSE;
    receive(IPDU_RX_MAIN, pdu1, 8u);
    UT_CHECK_EQ(n_rx8, 4);

    /* stopped I-PDU group: reception ignored, service not available */
    rx_callout_result = TRUE;
    Com_IpduGroupStop(GRP_RX);
    receive(IPDU_RX_MAIN, pdu1, 8u);
    UT_CHECK_EQ(n_rx8, 4);
    UT_CHECK_EQ(Com_ReceiveSignal(S8, &u16), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(u16, 0x0001);
}

static void test_reception_deadline_monitoring(void)
{
    const uint8 pdu[8] = { 0x11u, 0x22u, 0u, 0u, 0u, 0u, 0u, 0u };
    uint16 u16 = 0u;

    setup();
    run_rx(20);
    UT_CHECK_EQ(n_rxtout8, 0);                      /* monitoring not enabled yet */
    Com_EnableReceptionDM(GRP_RX);
    run_rx(7);
    UT_CHECK_EQ(n_rxtout8, 0);
    run_rx(1);                                      /* first timeout 8 */
    UT_CHECK_EQ(n_rxtout8, 1);
    run_rx(5);                                      /* then every 5 */
    UT_CHECK_EQ(n_rxtout8, 2);

    receive(IPDU_RX_MAIN, pdu, 8u);
    (void)Com_ReceiveSignal(S8, &u16);
    UT_CHECK_EQ(u16, 0x2211);
    run_rx(4);
    receive(IPDU_RX_MAIN, pdu, 8u);                 /* reception restarts the timer */
    run_rx(4);
    UT_CHECK_EQ(n_rxtout8, 2);
    run_rx(1);
    UT_CHECK_EQ(n_rxtout8, 3);
    (void)Com_ReceiveSignal(S8, &u16);
    UT_CHECK_EQ(u16, 0x1234);                       /* replaced by the init value */

    Com_DisableReceptionDM(GRP_RX);
    run_rx(20);
    UT_CHECK_EQ(n_rxtout8, 3);
}

static void test_signal_groups_tx(void)
{
    uint16 a = 0x0102u;
    uint8  b = 0x03u;
    const uint8 arr[4] = { 0x10u, 0x20u, 0x30u, 0x40u };
    const TxRecord* r;

    setup();
    UT_CHECK_EQ(Com_SendSignal(S12, &a), E_OK);     /* shadow buffer only */
    UT_CHECK_EQ(Com_SendSignal(S13, &b), E_OK);
    run_tx(2);
    UT_CHECK_EQ(count_tx(104u), 0);
    UT_CHECK_EQ(Buf[IPDU_TX_GROUP][0], 0x00);

    UT_CHECK_EQ(Com_SendSignalGroup(G0), E_OK);
    run_tx(1);
    r = last_tx(104u);
    UT_REQUIRE(r != NULL_PTR);
    UT_CHECK_EQ(r->data[0], 0x02);
    UT_CHECK_EQ(r->data[1], 0x01);
    UT_CHECK_EQ(r->data[2], 0x03);
    UT_CHECK_EQ(r->data[3] & 0x01, 0x01);           /* group update bit */
    UT_CHECK_EQ(Buf[IPDU_TX_GROUP][3] & 0x01, 0x00);/* cleared after the transmit call */

    UT_CHECK_EQ(Com_SendSignalGroup(G0), E_OK);     /* unchanged: no transmission */
    run_tx(2);
    UT_CHECK_EQ(count_tx(104u), 1);

    UT_CHECK_EQ(Com_SendSignalGroupArray(G1, arr), E_OK);
    run_tx(1);
    r = last_tx(104u);
    UT_CHECK_EQ(count_tx(104u), 2);
    UT_CHECK_MEM(&r->data[4], arr, 4);
    UT_CHECK_EQ(r->data[0], 0x02);                  /* other group untouched */

    UT_CHECK_EQ(Com_SendSignalGroupArray(G0, arr), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(Com_SendSignalGroup(G1), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_signal_groups_rx_deferred(void)
{
    const uint8 pdu[8] = { 0xCDu, 0xABu, 0x42u, 0u, 0x78u, 0x56u, 0x34u, 0x12u };
    uint16 a = 0u;
    uint8  b = 0u;
    uint32 c = 0u;
    uint8  arr[4];

    setup();
    receive(IPDU_RX_GROUP, pdu, 8u);
    UT_CHECK_EQ(n_g2, 0);                           /* deferred */
    run_rx(1);
    UT_CHECK_EQ(n_g2, 1);
    UT_CHECK_EQ(n_g3, 1);

    (void)Com_ReceiveSignal(S16, &a);
    UT_CHECK_EQ(a, 0);                              /* shadow not yet updated */
    UT_CHECK_EQ(Com_ReceiveSignalGroup(G2), E_OK);
    (void)Com_ReceiveSignal(S16, &a);
    (void)Com_ReceiveSignal(S17, &b);
    UT_CHECK_EQ(a, 0xABCD);
    UT_CHECK_EQ(b, 0x42);

    UT_CHECK_EQ(Com_ReceiveSignalGroupArray(G3, arr), E_OK);
    UT_CHECK_MEM(arr, &pdu[4], 4);
    (void)Com_ReceiveSignal(S18, &c);               /* array-access group signal read directly */
    UT_CHECK_EQ(c, 0x12345678);

    /* group deadline monitoring (I-PDU without group is always monitored):
     * timeout 4, one cycle already elapsed since the reception               */
    run_rx(2);
    UT_CHECK_EQ(n_g2tout, 0);
    run_rx(1);
    UT_CHECK_EQ(n_g2tout, 1);

    /* a PDU that is too short for a group does not update it */
    receive(IPDU_RX_GROUP, pdu, 2u);
    run_rx(1);
    UT_CHECK_EQ(n_g2, 1);
}

static void test_group_stop_and_errors(void)
{
    uint16 v = 9u;

    setup();
    UT_CHECK_EQ(Com_SendSignal(S0, &v), E_OK);
    run_tx(1);
    Com_IpduGroupStop(GRP_TX);                      /* outstanding confirmation: error notification */
    UT_CHECK_EQ(n_err, 1);
    Com_TxConfirmation(IPDU_TX_DIRECT, E_OK);
    UT_CHECK_EQ(n_ack, 0);
    UT_CHECK_EQ(Com_SendSignal(S0, &v), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(Com_TriggerIPDUSend(IPDU_TX_DIRECT), E_NOT_OK);

    UT_CHECK_EQ(Com_SendSignal(S8, &v), COM_SERVICE_NOT_AVAILABLE);     /* Rx signal */
    UT_CHECK_EQ(Com_SendSignal(99u, &v), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(Com_SendSignal(S0, NULL_PTR), COM_SERVICE_NOT_AVAILABLE);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);

    Com_DeInit();
    UT_CHECK_EQ(Com_GetStatus(), COM_UNINIT);
    UT_CHECK_EQ(Com_SendSignal(S0, &v), COM_SERVICE_NOT_AVAILABLE);
    Com_MainFunctionTx();
    Com_MainFunctionRx();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 4);
}

static void test_trigger_transmit_and_gateway(void)
{
    uint8 out[8];
    PduInfoType info;
    const uint8 gwPdu[2] = { 0x77u, 0x00u };
    uint32 v = 0x01020304u;

    setup();
    (void)Com_SendSignal(S5, &v);
    info.SduDataPtr = out;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength = 8u;
    UT_CHECK_EQ(Com_TriggerTransmit(IPDU_TX_PERIODIC, &info), E_OK);
    UT_CHECK_EQ(out[0], 0x04);
    UT_CHECK_EQ(info.SduLength, 8);
    info.SduLength = 4u;
    UT_CHECK_EQ(Com_TriggerTransmit(IPDU_TX_PERIODIC, &info), E_NOT_OK);

    receive(IPDU_RX_GW, gwPdu, 2u);
    Com_MainFunctionRouteSignals();
    run_tx(1);
    UT_REQUIRE(last_tx(107u) != NULL_PTR);
    UT_CHECK_EQ(last_tx(107u)->data[1], 0x77);
    ntx = 0;
    Com_MainFunctionRouteSignals();                 /* nothing new */
    run_tx(1);
    UT_CHECK_EQ(count_tx(107u), 0);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
}

static void test_invalid_configuration_is_rejected(void)
{
    Com_ConfigType bad = Config;

    Det_Init(NULL_PTR);
    bad.numSignals = 200u;                          /* exceeds COM_MAX_SIGNALS */
    Com_Init(&bad);
    UT_CHECK_EQ(Com_GetStatus(), COM_UNINIT);
    Com_Init(NULL_PTR);
    UT_CHECK_EQ(Com_GetStatus(), COM_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

int main(void)
{
    UT_RUN(test_init_and_packing);
    UT_RUN(test_direct_n_times_and_deadline);
    UT_RUN(test_periodic_with_minimum_delay);
    UT_RUN(test_transmission_mode_selection);
    UT_RUN(test_reception_signals);
    UT_RUN(test_reception_deadline_monitoring);
    UT_RUN(test_signal_groups_tx);
    UT_RUN(test_signal_groups_rx_deferred);
    UT_RUN(test_group_stop_and_errors);
    UT_RUN(test_trigger_transmit_and_gateway);
    UT_RUN(test_invalid_configuration_is_rejected);
    return UT_RESULT();
}
