/*
 * Unit test of the CAN Transport Layer.  CanIf (lower layer) and PduR (upper
 * layer) are replaced by stubs that record every call and can be told to
 * misbehave.
 */
#include "CanTp.h"
#include "CanIf.h"
#include "PduR_CanTp.h"
#include "Det.h"
#include "utest.h"

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */

enum { RXS_PHYS, RXS_FUNC, RXS_EXT, RXS_MIXED, RXS_BS3, RXS_FD, RXS_COUNT };
enum { TXS_PHYS, TXS_FUNC, TXS_EXT, TXS_FD, TXS_NO_FC, TXS_COUNT };

/* N-PDU ids used by the CAN Interface in CanTp_RxIndication() */
#define NPDU_PHYS       0u      /* data of RXS_PHYS and flow control of TXS_PHYS */
#define NPDU_FUNC       1u
#define NPDU_EXT        2u      /* RXS_EXT (0x55), RXS_MIXED (0x56), flow control of TXS_EXT */
#define NPDU_BS3        4u
#define NPDU_FD_FC      5u
#define NPDU_FD         6u
#define NPDU_UNKNOWN    9u

#define CANIF_FC(rx)    ((PduIdType)(100u + (rx)))  /* CanIf_Transmit id of a flow control frame */
#define CANIF_TX(tx)    ((PduIdType)(200u + (tx)))  /* CanIf_Transmit id of the data frames      */
#define CONF_FC(rx)     ((PduIdType)(rx))           /* CanTp_TxConfirmation ids                   */
#define CONF_TX(tx)     ((PduIdType)(10u + (tx)))
#define PDUR_RX(rx)     ((PduIdType)(50u + (rx)))
#define PDUR_TX(tx)     ((PduIdType)(60u + (tx)))

#define PERIOD_US       1000u
#define N_AR            CANTP_MS_TO_TICKS(5u, PERIOD_US)
#define N_BR            CANTP_US_TO_TICKS(2500u, PERIOD_US)     /* rounds up to 3 calls */
#define N_CR            10u
#define N_AS            5u
#define N_BS            10u
#define N_CS            4u
#define PAD             0xCCu

static const CanTp_RxNSduConfigType rx_nsdus[RXS_COUNT] = {
    /* RxNPdu     FC CanIf id     FC conf id  PduR id     Format          RxAddr TxAddr TaType            Ch  BS  STmin  Wft Pad    Nar   Nbr   Ncr */
    { NPDU_PHYS,  CANIF_FC(0u),   CONF_FC(0u), PDUR_RX(0u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   0u, 0u, 0x00u, 2u, TRUE,  N_AR, N_BR, N_CR },
    { NPDU_FUNC,  PDU_ID_INVALID, 0xFFFFu,     PDUR_RX(1u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_FUNCTIONAL, 0u, 0u, 0x00u, 0u, TRUE,  N_AR, N_BR, N_CR },
    { NPDU_EXT,   CANIF_FC(2u),   CONF_FC(2u), PDUR_RX(2u), CANTP_EXTENDED, 0x55u, 0xAAu, CANTP_PHYSICAL,   1u, 2u, 0x05u, 0u, FALSE, N_AR, N_BR, N_CR },
    { NPDU_EXT,   CANIF_FC(3u),   CONF_FC(3u), PDUR_RX(3u), CANTP_MIXED,    0x56u, 0x56u, CANTP_PHYSICAL,   2u, 0u, 0xF3u, 0u, FALSE, N_AR, N_BR, N_CR },
    { NPDU_BS3,   CANIF_FC(4u),   CONF_FC(4u), PDUR_RX(4u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   2u, 3u, 0x00u, 2u, TRUE,  N_AR, N_BR, N_CR },
    { NPDU_FD,    CANIF_FC(5u),   CONF_FC(5u), PDUR_RX(5u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   3u, 0u, 0x00u, 0u, TRUE,  N_AR, N_BR, N_CR }
};

static const CanTp_TxNSduConfigType tx_nsdus[TXS_COUNT] = {
    /* CanIf id      conf id      FC RxNPdu       PduR id      Format          TxAddr RxAddr TaType            Ch  TxDl Pad    Nas   Nbs   Ncs */
    { CANIF_TX(0u), CONF_TX(0u), NPDU_PHYS,      PDUR_TX(0u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   0u, 8u,  TRUE,  N_AS, N_BS, N_CS },
    { CANIF_TX(1u), CONF_TX(1u), PDU_ID_INVALID, PDUR_TX(1u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_FUNCTIONAL, 0u, 8u,  FALSE, N_AS, N_BS, N_CS },
    { CANIF_TX(2u), CONF_TX(2u), NPDU_EXT,       PDUR_TX(2u), CANTP_EXTENDED, 0xAAu, 0x55u, CANTP_PHYSICAL,   1u, 8u,  FALSE, N_AS, N_BS, N_CS },
    { CANIF_TX(3u), CONF_TX(3u), NPDU_FD_FC,     PDUR_TX(3u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   3u, 64u, TRUE,  N_AS, N_BS, N_CS },
    /* physical connection without a flow control channel: single frames only */
    { CANIF_TX(4u), CONF_TX(4u), PDU_ID_INVALID, PDUR_TX(4u), CANTP_STANDARD, 0x00u, 0x00u, CANTP_PHYSICAL,   2u, 8u,  TRUE,  N_AS, N_BS, N_CS }
};

static const CanTp_ChannelModeType channel_modes[] = {
    CANTP_MODE_FULL_DUPLEX, CANTP_MODE_HALF_DUPLEX, CANTP_MODE_FULL_DUPLEX, CANTP_MODE_FULL_DUPLEX
};

static const CanTp_ConfigType config = {
    rx_nsdus, RXS_COUNT, tx_nsdus, TXS_COUNT, channel_modes, 4u, PERIOD_US, PAD
};

/* ------------------------------------------------------------------------- */
/* CAN Interface stub                                                         */
/* ------------------------------------------------------------------------- */

#define MAX_FRAMES 1200

typedef struct {
    PduIdType id;
    uint8     length;
    uint8     data[64];
} frame_record;

static frame_record   frames[MAX_FRAMES];
static int            frame_count;
static Std_ReturnType canif_result;
static boolean        canif_auto_confirm;   /* confirm inside CanIf_Transmit(), like an interrupt */

static PduIdType confirmation_id(PduIdType canif_id)
{
    return (canif_id >= 200u) ? (PduIdType)(canif_id - 200u + 10u) : (PduIdType)(canif_id - 100u);
}

Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;

    if (canif_result != E_OK) {
        retVal = canif_result;
    } else {
        if (frame_count < MAX_FRAMES) {
            frames[frame_count].id     = TxPduId;
            frames[frame_count].length = (uint8)PduInfoPtr->SduLength;
            memcpy(frames[frame_count].data, PduInfoPtr->SduDataPtr, PduInfoPtr->SduLength);
        }
        frame_count++;
        if (canif_auto_confirm) {
            CanTp_TxConfirmation(confirmation_id(TxPduId), E_OK);
        }
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* PDU Router stub                                                            */
/* ------------------------------------------------------------------------- */

#define SDU_MAX 6000

static uint8             up_rx[SDU_MAX];
static PduLengthType     up_rx_pos;
static PduLengthType     up_rx_total;
static PduLengthType     up_rx_room;            /* buffer the upper layer still offers */
static PduIdType         up_rx_id;
static int               up_start_count;
static BufReq_ReturnType up_start_result;
static BufReq_ReturnType up_copy_rx_result;
static int               up_query_count;        /* CopyRxData calls with length 0 */
static int               up_rx_ind_count;
static PduIdType         up_rx_ind_id;
static Std_ReturnType    up_rx_ind_result;

static uint8             up_tx[SDU_MAX];
static PduLengthType     up_tx_pos;
static int               up_copy_tx_count;
static int               up_copy_tx_busy;       /* answer BUFREQ_E_BUSY this many times */
static boolean           up_cancel_in_copy;     /* the upper layer cancels while CanTp fetches data */
static BufReq_ReturnType up_copy_tx_result;
static PduIdType         up_tx_id;
static boolean           up_retry_was_null;
static int               up_tx_conf_count;
static PduIdType         up_tx_conf_id;
static Std_ReturnType    up_tx_conf_result;

BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                             PduLengthType* bufferSizePtr)
{
    (void)info;
    up_start_count++;
    up_rx_id    = id;
    up_rx_total = TpSduLength;
    up_rx_pos   = 0u;
    *bufferSizePtr = up_rx_room;
    return up_start_result;
}

BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    up_rx_id = id;
    if (info->SduLength == 0u) {
        up_query_count++;
        *bufferSizePtr = up_rx_room;
        retVal = up_copy_rx_result;
    } else if ((up_copy_rx_result != BUFREQ_OK) || (info->SduLength > up_rx_room)) {
        retVal = BUFREQ_E_NOT_OK;
    } else {
        memcpy(&up_rx[up_rx_pos], info->SduDataPtr, info->SduLength);
        up_rx_pos  = (PduLengthType)(up_rx_pos + info->SduLength);
        up_rx_room = (PduLengthType)(up_rx_room - info->SduLength);
        *bufferSizePtr = up_rx_room;
        retVal = BUFREQ_OK;
    }

    return retVal;
}

void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result)
{
    up_rx_ind_count++;
    up_rx_ind_id     = id;
    up_rx_ind_result = result;
}

BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                       PduLengthType* availableDataPtr)
{
    BufReq_ReturnType retVal;
    up_copy_tx_count++;
    up_tx_id          = id;
    up_retry_was_null = (boolean)(retry == NULL_PTR);
    if (up_copy_tx_busy > 0) {
        up_copy_tx_busy--;
        retVal = BUFREQ_E_BUSY;
    } else if (up_copy_tx_result != BUFREQ_OK) {
        retVal = up_copy_tx_result;
    } else {
        if (up_cancel_in_copy) {
            up_cancel_in_copy = FALSE;
            (void)CanTp_CancelTransmit(TXS_PHYS);
        }
        memcpy(info->SduDataPtr, &up_tx[up_tx_pos], info->SduLength);
        up_tx_pos = (PduLengthType)(up_tx_pos + info->SduLength);
        *availableDataPtr = 0u;
        retVal = BUFREQ_OK;
    }

    return retVal;
}

void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result)
{
    up_tx_conf_count++;
    up_tx_conf_id     = id;
    up_tx_conf_result = result;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static void setup(void)
{
    int i;

    Det_Init(NULL_PTR);
    frame_count = 0; canif_result = E_OK; canif_auto_confirm = FALSE;
    up_rx_pos = 0u; up_rx_total = 0u; up_rx_room = SDU_MAX; up_rx_id = 0xFFFFu; up_start_count = 0;
    up_start_result = BUFREQ_OK; up_copy_rx_result = BUFREQ_OK; up_query_count = 0;
    up_rx_ind_count = 0; up_rx_ind_id = 0xFFFFu; up_rx_ind_result = 0xEEu;
    up_tx_pos = 0u; up_copy_tx_count = 0; up_copy_tx_busy = 0; up_copy_tx_result = BUFREQ_OK;
    up_cancel_in_copy = FALSE;
    up_tx_id = 0xFFFFu; up_retry_was_null = FALSE; up_tx_conf_count = 0; up_tx_conf_id = 0xFFFFu;
    up_tx_conf_result = 0xEEu;
    memset(up_rx, 0, sizeof(up_rx));
    for (i = 0; i < SDU_MAX; i++) {
        up_tx[i] = (uint8)((i * 7) + 3);
    }
    CanTp_Init(&config);
}

static void rx(PduIdType npdu, const uint8* bytes, PduLengthType length)
{
    PduInfoType info;
    uint8       copy[64];

    memcpy(copy, bytes, length);
    info.SduDataPtr  = copy;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = length;
    CanTp_RxIndication(npdu, &info);
}

#define RX(npdu, ...) \
    do { const uint8 rx_bytes_[] = { __VA_ARGS__ }; rx((npdu), rx_bytes_, (PduLengthType)sizeof(rx_bytes_)); } while (0)

static void mains(int count)
{
    while (count-- > 0) {
        CanTp_MainFunction();
    }
}

static Std_ReturnType transmit(PduIdType nsdu, PduLengthType length)
{
    PduInfoType info;

    info.SduDataPtr  = NULL_PTR;       /* CanTp only uses the length */
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = length;
    return CanTp_Transmit(nsdu, &info);
}

/* Checks frame @p index handed to the CAN Interface. */
static void expect_frame(int index, PduIdType id, const uint8* bytes, uint8 length)
{
    UT_REQUIRE(index < frame_count);
    UT_CHECK_EQ(frames[index].id, id);
    UT_CHECK_EQ(frames[index].length, length);
    UT_CHECK_MEM(frames[index].data, bytes, length);
}

#define EXPECT_FRAME(index, id, ...) \
    do { const uint8 exp_bytes_[] = { __VA_ARGS__ }; \
         expect_frame((index), (id), exp_bytes_, (uint8)sizeof(exp_bytes_)); } while (0)

static uint8 last_error(Det_ErrorKindType kind)
{
    uint8 retVal;
    Det_LogEntryType entry;

    if ((Det_GetLastEntry(&entry) == E_OK) && (entry.Kind == kind) && (entry.ModuleId == CANTP_MODULE_ID)) {
        retVal = entry.ErrorId;
    } else {
        retVal = 0u;
    }

    return retVal;
}

/* A consecutive frame of a classic CAN message with 7 payload bytes counting up from @p first. */
static void rx_cf(PduIdType npdu, uint8 sn, uint8 first, uint8 count)
{
    uint8 frame[8];
    uint8 i;

    memset(frame, PAD, sizeof(frame));
    frame[0] = (uint8)(0x20u | sn);
    for (i = 0u; i < count; i++) {
        frame[1u + i] = (uint8)(first + i);
    }
    rx(npdu, frame, 8u);
}

/* ------------------------------------------------------------------------- */
/* General                                                                    */
/* ------------------------------------------------------------------------- */

static void test_uninitialised_module(void)
{
    static const CanTp_TxNSduConfigType bad_tx[1] = {
        { CANIF_TX(0u), CONF_TX(0u), NPDU_PHYS, PDUR_TX(0u), CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL, 0u, 10u, TRUE, 1u, 1u, 1u }
    };
    static const CanTp_ConfigType bad_dl = { rx_nsdus, RXS_COUNT, bad_tx, 1u, NULL_PTR, 0u, 1000u, PAD };
    static const CanTp_ConfigType too_many = { rx_nsdus, 9u, tx_nsdus, TXS_COUNT, NULL_PTR, 0u, 1000u, PAD };
    uint16 value = 0u;

    setup();
    CanTp_Shutdown();
    Det_Init(NULL_PTR);

    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_UNINIT);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_PHYS), E_NOT_OK);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_PHYS, TP_BS, 1u), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BS, &value), E_NOT_OK);
    RX(NPDU_PHYS, 0x01, 0xAA, PAD, PAD, PAD, PAD, PAD, PAD);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    CanTp_Shutdown();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 8);
    CanTp_MainFunction();                               /* allowed while off */
    UT_CHECK_EQ(up_start_count, 0);

    Det_Init(NULL_PTR);
    CanTp_Init(NULL_PTR);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_POINTER);
    CanTp_Init(&bad_dl);                                /* 10 is not a CAN frame length */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_INIT_FAILED);
    CanTp_Init(&too_many);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_NOT_OK);      /* still off */
}

static void test_version_and_unknown_ids(void)
{
    Std_VersionInfoType version;
    PduInfoType info = { NULL_PTR, NULL_PTR, 8u };

    setup();
    CanTp_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, CANTP_MODULE_ID);
    CanTp_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_POINTER);

    RX(NPDU_UNKNOWN, 0x01, 0xAA, PAD, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_INVALID_RX_ID);
    CanTp_TxConfirmation(99u, E_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_INVALID_TX_ID);
    CanTp_RxIndication(NPDU_PHYS, NULL_PTR);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_POINTER);
    CanTp_RxIndication(NPDU_PHYS, &info);               /* no data pointer */
    UT_CHECK_EQ(transmit(TXS_COUNT, 5u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_INVALID_TX_ID);
    UT_CHECK_EQ(CanTp_Transmit(TXS_PHYS, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_POINTER);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 7);

    /* A confirmation nobody waits for is ignored without an error. */
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    CanTp_TxConfirmation(CONF_FC(0u), E_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 7);
    UT_CHECK_EQ(up_start_count, 0);
    UT_CHECK_EQ(up_tx_conf_count, 0);
}

/* ------------------------------------------------------------------------- */
/* Reception                                                                  */
/* ------------------------------------------------------------------------- */

static void test_rx_single_frame(void)
{
    setup();
    RX(NPDU_PHYS, 0x03, 0x11, 0x22, 0x33, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_start_count, 1);
    UT_CHECK_EQ(up_rx_id, PDUR_RX(0u));
    UT_CHECK_EQ(up_rx_total, 3);
    UT_CHECK_EQ(up_rx_pos, 3);
    UT_CHECK_EQ(up_rx[0], 0x11);
    UT_CHECK_EQ(up_rx[2], 0x33);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_id, PDUR_RX(0u));
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    mains(20);
    UT_CHECK_EQ(frame_count, 0);                        /* no flow control for single frames */
    UT_CHECK_EQ(up_rx_ind_count, 1);

    /* Functional request with the maximum single frame payload */
    RX(NPDU_FUNC, 0x07, 1, 2, 3, 4, 5, 6, 7);
    UT_CHECK_EQ(up_rx_id, PDUR_RX(1u));
    UT_CHECK_EQ(up_rx_total, 7);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
}

static void test_rx_single_frame_rejected(void)
{
    setup();

    RX(NPDU_PHYS, 0x00, 0x11, 0x22, 0x33, PAD, PAD, PAD, PAD);     /* SF_DL 0 */
    RX(NPDU_PHYS, 0x08, 1, 2, 3, 4, 5, 6, 7);                      /* SF_DL 8 does not fit */
    UT_CHECK_EQ(up_start_count, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    RX(NPDU_PHYS, 0x02, 0x11, 0x22);                               /* not padded although required */
    UT_CHECK_EQ(up_start_count, 0);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_PADDING);

    /* Upper layer refuses: no indication at all */
    up_start_result = BUFREQ_E_NOT_OK;
    RX(NPDU_PHYS, 0x02, 0x11, 0x22, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_start_count, 1);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    up_start_result = BUFREQ_E_OVFL;
    RX(NPDU_PHYS, 0x02, 0x11, 0x22, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    mains(3);
    UT_CHECK_EQ(frame_count, 0);                        /* no FC(OVFLW) for a single frame */

    /* Upper layer accepts but its buffer is too small */
    up_start_result = BUFREQ_OK;
    up_rx_room      = 1u;
    RX(NPDU_PHYS, 0x02, 0x11, 0x22, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);

    /* Copy fails */
    up_rx_room        = 100u;
    up_copy_rx_result = BUFREQ_E_NOT_OK;
    RX(NPDU_PHYS, 0x02, 0x11, 0x22, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);

    /* The connection is free again afterwards. */
    up_copy_rx_result = BUFREQ_OK;
    RX(NPDU_PHYS, 0x02, 0x11, 0x22, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
}

static void test_rx_segmented(void)
{
    setup();

    /* 20 bytes: FF with 6, CF with 7, CF with 7 */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(up_start_count, 1);
    UT_CHECK_EQ(up_rx_total, 20);
    UT_CHECK_EQ(up_rx_pos, 6);
    UT_CHECK_EQ(frame_count, 0);                        /* flow control is sent by the main function */
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(0u), 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    CanTp_TxConfirmation(CONF_FC(0u), E_OK);

    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    UT_CHECK_EQ(up_rx_pos, 13);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    mains(N_CR - 1);                                    /* N_Cr not yet expired */
    rx_cf(NPDU_PHYS, 2u, 13u, 7u);
    UT_CHECK_EQ(up_rx_pos, 20);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    {
        uint8 i;

        for (i = 0u; i < 20u; i++) {
            UT_CHECK_EQ(up_rx[i], i);
        }
    }
    mains(30);
    UT_CHECK_EQ(frame_count, 1);                        /* BS = 0: one flow control only */
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_rx_last_frame_shorter_than_a_full_frame(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* 10 bytes: FF with 6, last CF with 4 payload bytes and padding */
    RX(NPDU_PHYS, 0x10, 0x0A, 0, 1, 2, 3, 4, 5);
    mains(1);
    RX(NPDU_PHYS, 0x21, 6, 7, 8, 9, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_pos, 10);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx[9], 9);

    /* Same message, but the last CF comes without padding although it is required. */
    RX(NPDU_PHYS, 0x10, 0x0A, 0, 1, 2, 3, 4, 5);
    mains(1);
    RX(NPDU_PHYS, 0x21, 6, 7, 8, 9);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_PADDING);

    /* A last CF that is too short for the outstanding data is ignored. */
    RX(NPDU_EXT, 0x55, 0x10, 0x0A, 0, 1, 2, 3, 4);     /* extended: FF carries 5 bytes */
    mains(1);
    RX(NPDU_EXT, 0x55, 0x21, 5, 6, 7);                 /* 5 bytes outstanding, only 3 delivered */
    UT_CHECK_EQ(up_rx_ind_count, 2);
    RX(NPDU_EXT, 0x55, 0x21, 5, 6, 7, 8, 9);           /* without padding: allowed on this N-SDU */
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx_id, PDUR_RX(2u));
    UT_CHECK_EQ(up_rx[9], 9);
}

static void test_rx_timeouts(void)
{
    setup();

    /* N_Ar: the flow control frame is never confirmed */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    UT_CHECK_EQ(frame_count, 1);
    mains(N_AR - 1);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    mains(1);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_RX_COM);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);                       /* too late: ignored */
    UT_CHECK_EQ(up_rx_pos, 6);

    /* N_Cr: no consecutive frame after the flow control */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    CanTp_TxConfirmation(CONF_FC(0u), E_OK);
    mains(N_CR - 1);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    mains(1);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);

    /* N_Cr between two consecutive frames */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    CanTp_TxConfirmation(CONF_FC(0u), E_OK);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    mains(N_CR);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 3);

    /* Negative confirmation of the flow control frame */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    CanTp_TxConfirmation(CONF_FC(0u), E_NOT_OK);
    UT_CHECK_EQ(up_rx_ind_count, 4);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);

    /* The CAN Interface refuses the flow control frame */
    canif_result = E_NOT_OK;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    UT_CHECK_EQ(up_rx_ind_count, 5);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    canif_result = E_OK;

    /* After all these failures a normal reception still works. */
    canif_auto_confirm = TRUE;
    RX(NPDU_PHYS, 0x10, 0x0A, 0, 1, 2, 3, 4, 5);
    mains(1);
    RX(NPDU_PHYS, 0x21, 6, 7, 8, 9, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 6);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
}

static void test_rx_sequence_error_and_copy_failure(void)
{
    setup();
    canif_auto_confirm = TRUE;

    RX(NPDU_PHYS, 0x10, 0x1E, 0, 1, 2, 3, 4, 5);
    mains(1);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    rx_cf(NPDU_PHYS, 3u, 13u, 7u);                      /* SN 2 expected */
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_RX_COM);
    rx_cf(NPDU_PHYS, 2u, 13u, 7u);                      /* connection is closed */
    UT_CHECK_EQ(up_rx_pos, 13);

    /* Upper layer fails while copying a consecutive frame */
    RX(NPDU_PHYS, 0x10, 0x1E, 0, 1, 2, 3, 4, 5);
    mains(1);
    up_copy_rx_result = BUFREQ_E_NOT_OK;
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    up_copy_rx_result = BUFREQ_OK;

    /* The sequence number wraps from 15 to 0. */
    RX(NPDU_PHYS, 0x10, 0x7E, 0, 1, 2, 3, 4, 5);       /* 126 bytes: FF + 18 CF */
    mains(1);
    {
        uint8 sn    = 1u;
        uint8 first = 6u;
        int   i;

        for (i = 0; i < 17; i++) {
            rx_cf(NPDU_PHYS, sn, first, 7u);
            sn    = (uint8)((sn + 1u) & 0x0Fu);
            first = (uint8)(first + 7u);
        }
        UT_CHECK_EQ(sn, 2);
        UT_CHECK_EQ(up_rx_ind_count, 2);
        rx_cf(NPDU_PHYS, sn, first, 1u);
        UT_CHECK_EQ(up_rx_ind_count, 3);
        UT_CHECK_EQ(up_rx_ind_result, E_OK);
        UT_CHECK_EQ(up_rx_pos, 126);
        UT_CHECK_EQ(up_rx[125], 125);
    }
}

static void test_rx_block_size(void)
{
    uint8 sn    = 1u;
    uint8 first = 6u;
    int   i;

    setup();
    canif_auto_confirm = TRUE;

    /* 60 bytes with BS = 3: FF, 3 CF, FC, 3 CF, FC, 2 CF */
    RX(NPDU_BS3, 0x10, 0x3C, 0, 1, 2, 3, 4, 5);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(4u), 0x30, 0x03, 0x00, PAD, PAD, PAD, PAD, PAD);
    for (i = 0; i < 3; i++) {
        rx_cf(NPDU_BS3, sn++, first, 7u);
        first = (uint8)(first + 7u);
    }
    UT_CHECK_EQ(frame_count, 1);
    /* The block is complete: further frames are not accepted before the next flow control. */
    rx_cf(NPDU_BS3, sn, first, 7u);
    UT_CHECK_EQ(up_rx_pos, 27);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
    for (i = 0; i < 3; i++) {
        rx_cf(NPDU_BS3, sn++, first, 7u);
        first = (uint8)(first + 7u);
    }
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
    rx_cf(NPDU_BS3, sn++, first, 7u);
    first = (uint8)(first + 7u);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    rx_cf(NPDU_BS3, sn, first, 5u);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx_pos, 60);
    UT_CHECK_EQ(up_rx[59], 59);
    mains(5);
    UT_CHECK_EQ(frame_count, 3);
}

static void test_rx_waits_for_upper_layer_buffer(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* 60 bytes, BS = 3 (21 bytes per block), but the upper layer offers 10 bytes only. */
    up_rx_room = 10u;
    RX(NPDU_BS3, 0x10, 0x3C, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(up_rx_pos, 6);
    mains(N_BR - 1);
    UT_CHECK_EQ(frame_count, 0);                        /* still asking for room */
    UT_CHECK_EQ(up_query_count, N_BR - 1);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(4u), 0x31, 0x03, 0x00, PAD, PAD, PAD, PAD, PAD);  /* FC(WAIT) */
    mains(N_BR);
    UT_CHECK_EQ(frame_count, 2);                        /* second FC(WAIT) */
    UT_CHECK_EQ(frames[1].data[0], 0x31);

    /* Room for the next block appears: FC(CTS) at once. */
    up_rx_room = 30u;
    mains(1);
    UT_REQUIRE_EQ(frame_count, 3);
    UT_CHECK_EQ(frames[2].data[0], 0x30);
    rx_cf(NPDU_BS3, 1u, 6u, 7u);
    rx_cf(NPDU_BS3, 2u, 13u, 7u);
    rx_cf(NPDU_BS3, 3u, 20u, 7u);
    UT_CHECK_EQ(up_rx_pos, 27);
    UT_CHECK_EQ(up_rx_room, 9);

    /* Again not enough for the next block; this time the upper layer never recovers:
     * WFTmax (2) wait frames, then the reception is given up.                     */
    mains(N_BR);
    UT_CHECK_EQ(frame_count, 4);
    mains(N_BR);
    UT_CHECK_EQ(frame_count, 5);
    UT_CHECK_EQ(frames[4].data[0], 0x31);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    mains(N_BR);
    UT_CHECK_EQ(frame_count, 5);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_RX_COM);

    /* The upper layer reports an error while CanTp is waiting. */
    up_rx_room = 10u;
    RX(NPDU_BS3, 0x10, 0x3C, 0, 1, 2, 3, 4, 5);
    up_copy_rx_result = BUFREQ_E_NOT_OK;
    mains(1);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
}

static void test_rx_first_frame_rejected(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Upper layer cannot take a message of this size: FC(OVFLW), no indication */
    up_start_result = BUFREQ_E_OVFL;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(0u), 0x32, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(20);
    UT_CHECK_EQ(up_rx_ind_count, 0);
    UT_CHECK_EQ(frame_count, 1);

    /* Upper layer rejects the message: silence */
    up_start_result = BUFREQ_E_NOT_OK;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(3);
    UT_CHECK_EQ(frame_count, 1);
    UT_CHECK_EQ(up_rx_ind_count, 0);

    /* Buffer smaller than the first frame payload */
    up_start_result = BUFREQ_OK;
    up_rx_room      = 4u;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    up_rx_room = SDU_MAX;

    /* Upper layer fails to take the first frame payload */
    up_copy_rx_result = BUFREQ_E_NOT_OK;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    up_copy_rx_result = BUFREQ_OK;
    mains(2);
    UT_CHECK_EQ(frame_count, 1);

    /* A refused message (FC(OVFLW) still to be sent) can neither be cancelled nor does
     * a new request produce a negative indication for it.                           */
    up_start_result = BUFREQ_E_OVFL;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_NOT_OK);
    up_start_result = BUFREQ_OK;
    RX(NPDU_PHYS, 0x01, 0x99, PAD, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    mains(2);
    UT_CHECK_EQ(frame_count, 1);                        /* the overflow frame is obsolete */
    UT_CHECK_EQ(up_start_count, 6);
    up_start_count = 3;

    /* Segmented message on a functional connection */
    RX(NPDU_FUNC, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_INVALID_TATYPE);
    UT_CHECK_EQ(up_start_count, 3);

    /* FF_DL that would have fitted into a single frame, and a truncated FF */
    RX(NPDU_PHYS, 0x10, 0x07, 0, 1, 2, 3, 4, 5);
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2);
    UT_CHECK_EQ(up_start_count, 3);

    /* 32 bit length: escape sequence with a value that needs no escape is invalid */
    RX(NPDU_PHYS, 0x10, 0x00, 0x00, 0x00, 0x0F, 0xFF, 0xA0, 0xA1);
    UT_CHECK_EQ(up_start_count, 3);
    /* 5000 bytes announced with the escape sequence: 2 payload bytes in the FF */
    RX(NPDU_PHYS, 0x10, 0x00, 0x00, 0x00, 0x13, 0x88, 0xA0, 0xA1);
    UT_CHECK_EQ(up_start_count, 4);
    UT_CHECK_EQ(up_rx_total, 5000);
    UT_CHECK_EQ(up_rx_pos, 2);
    UT_CHECK_EQ(up_rx[1], 0xA1);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_OK);

    /* More than PduLengthType can hold: FC(OVFLW) without asking the upper layer */
    frame_count = 0;
    RX(NPDU_PHYS, 0x10, 0x00, 0x00, 0x01, 0x00, 0x00, 0xA0, 0xA1);
    mains(1);
    UT_CHECK_EQ(up_start_count, 4);
    UT_REQUIRE_EQ(frame_count, 1);
    UT_CHECK_EQ(frames[0].data[0], 0x32);
}

static void test_rx_unexpected_frames(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Consecutive frame and flow control without a message in progress */
    rx_cf(NPDU_PHYS, 1u, 0u, 7u);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    RX(NPDU_PHYS, 0x40, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);     /* unknown N_PCI type */
    UT_CHECK_EQ(up_start_count, 0);
    UT_CHECK_EQ(up_tx_conf_count, 0);

    /* A new first frame terminates the reception in progress and starts over. */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    RX(NPDU_PHYS, 0x10, 0x0A, 0x80, 0x81, 0x82, 0x83, 0x84, 0x85);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    UT_CHECK_EQ(up_start_count, 2);
    UT_CHECK_EQ(up_rx_total, 10);
    mains(1);
    RX(NPDU_PHYS, 0x21, 0x86, 0x87, 0x88, 0x89, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx[0], 0x80);
    UT_CHECK_EQ(up_rx[9], 0x89);

    /* A single frame does the same. */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    RX(NPDU_PHYS, 0x01, 0x42, PAD, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 4);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx_total, 1);
    UT_CHECK_EQ(up_rx[0], 0x42);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);                       /* belongs to the aborted message */
    UT_CHECK_EQ(up_rx_pos, 1);

    /* A consecutive frame of full length is required while more than one frame is outstanding. */
    RX(NPDU_EXT, 0x55, 0x10, 0x14, 0, 1, 2, 3, 4);
    mains(1);
    RX(NPDU_EXT, 0x55, 0x21, 5, 6, 7);                 /* short frame in the middle: ignored */
    UT_CHECK_EQ(up_rx_pos, 5);
    RX(NPDU_EXT, 0x55, 0x21, 5, 6, 7, 8, 9, 10);
    UT_CHECK_EQ(up_rx_pos, 11);
}

static void test_rx_consecutive_frame_before_fc_confirmation(void)
{
    setup();

    /* The sender answers so fast that its frame is processed before our FC is confirmed. */
    RX(NPDU_PHYS, 0x10, 0x0A, 0, 1, 2, 3, 4, 5);
    mains(1);
    UT_CHECK_EQ(frame_count, 1);
    RX(NPDU_PHYS, 0x21, 6, 7, 8, 9, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    CanTp_TxConfirmation(CONF_FC(0u), E_OK);            /* late confirmation is harmless */
    mains(20);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* With a block size the block counter has to start with that early frame. */
    RX(NPDU_BS3, 0x10, 0x3C, 0, 1, 2, 3, 4, 5);        /* 60 bytes, BS = 3 */
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
    rx_cf(NPDU_BS3, 1u, 6u, 7u);                        /* before the confirmation */
    CanTp_TxConfirmation(CONF_FC(4u), E_OK);
    rx_cf(NPDU_BS3, 2u, 13u, 7u);
    rx_cf(NPDU_BS3, 3u, 20u, 7u);
    UT_CHECK_EQ(up_rx_pos, 27);
    rx_cf(NPDU_BS3, 4u, 27u, 7u);                       /* block is complete: not accepted yet */
    UT_CHECK_EQ(up_rx_pos, 27);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);                        /* next flow control */
    UT_CHECK_EQ(up_rx_ind_count, 1);
}

static void test_rx_extended_and_mixed_addressing(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Extended addressing: 0x55 is our address, the flow control goes to 0xAA. */
    RX(NPDU_EXT, 0x55, 0x10, 0x10, 0, 1, 2, 3, 4);     /* 16 bytes: 5 + 6 + 5 */
    UT_CHECK_EQ(up_rx_id, PDUR_RX(2u));
    UT_CHECK_EQ(up_rx_total, 16);
    UT_CHECK_EQ(up_rx_pos, 5);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(2u), 0xAA, 0x30, 0x02, 0x05);          /* BS 2, STmin 5 ms, no padding */
    RX(NPDU_EXT, 0x55, 0x21, 5, 6, 7, 8, 9, 10);
    RX(NPDU_EXT, 0x55, 0x22, 11, 12, 13, 14, 15);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx[15], 15);

    /* Same N-PDU, other address: mixed addressing N-SDU with N_AE 0x56. */
    RX(NPDU_EXT, 0x56, 0x02, 0xC1, 0xC2);
    UT_CHECK_EQ(up_rx_id, PDUR_RX(3u));
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx[1], 0xC2);
    RX(NPDU_EXT, 0x56, 0x10, 0x08, 0, 1, 2, 3, 4);
    mains(1);
    EXPECT_FRAME(1, CANIF_FC(3u), 0x56, 0x30, 0x00, 0xF3);
    RX(NPDU_EXT, 0x56, 0x21, 5, 6, 7);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);

    /* Unknown address: not for us. */
    RX(NPDU_EXT, 0x57, 0x02, 0xC1, 0xC2);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);

    /* Extended single frame carries at most 6 bytes. */
    RX(NPDU_EXT, 0x55, 0x07, 1, 2, 3, 4, 5, 6);
    RX(NPDU_EXT, 0x55, 0x05, 1, 2);                    /* announces more than the frame holds */
    UT_CHECK_EQ(up_rx_ind_count, 3);
    RX(NPDU_EXT, 0x55, 0x06, 1, 2, 3, 4, 5, 6);
    UT_CHECK_EQ(up_rx_ind_count, 4);
    UT_CHECK_EQ(up_rx_total, 6);
}

static void test_rx_cancel_and_parameters(void)
{
    uint16 value = 0xFFFFu;

    setup();
    canif_auto_confirm = TRUE;

    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_NOT_OK);           /* nothing to cancel */
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_OPER_NOT_SUPPORTED);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_COUNT), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_ID);

    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    /* Parameters cannot be changed while the message is being received. */
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_PHYS, TP_BS, 4u), E_NOT_OK);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_OK);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_NOT_OK);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    UT_CHECK_EQ(up_rx_pos, 6);

    /* Not allowed any more once the last consecutive frame is awaited. */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_PHYS), E_NOT_OK);
    rx_cf(NPDU_PHYS, 2u, 13u, 7u);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);

    /* Changed parameters show up in the next flow control frame. */
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BS, &value), E_OK);
    UT_CHECK_EQ(value, 0);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_PHYS, TP_BS, 4u), E_OK);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_PHYS, TP_STMIN, 0xF2u), E_OK);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BS, &value), E_OK);
    UT_CHECK_EQ(value, 4);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_STMIN, &value), E_OK);
    UT_CHECK_EQ(value, 0xF2);
    frame_count = 0;
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(0u), 0x30, 0x04, 0xF2, PAD, PAD, PAD, PAD, PAD);

    /* Invalid requests */
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_FUNC, TP_STMIN, 0x80u), E_NOT_OK);    /* reserved STmin */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_CONFIG);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_FUNC, TP_BS, 0x100u), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_FUNC, TP_BC, 1u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_ID);
    UT_CHECK_EQ(CanTp_ChangeParameter(RXS_COUNT, TP_BS, 1u), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_COUNT, TP_BS, &value), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BC, &value), E_NOT_OK);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BS, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_POINTER);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 7);

    /* Re-initialisation restores the configured values. */
    CanTp_Init(&config);
    UT_CHECK_EQ(CanTp_ReadParameter(RXS_PHYS, TP_BS, &value), E_OK);
    UT_CHECK_EQ(value, 0);
}

/* ------------------------------------------------------------------------- */
/* Transmission                                                               */
/* ------------------------------------------------------------------------- */

static void test_tx_single_frame(void)
{
    setup();

    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    UT_CHECK_EQ(frame_count, 0);                        /* sent by the main function */
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_NOT_OK);      /* connection is busy */
    mains(1);
    UT_CHECK_EQ(up_copy_tx_count, 1);
    UT_CHECK_EQ(up_tx_id, PDUR_TX(0u));
    UT_CHECK(up_retry_was_null);
    EXPECT_FRAME(0, CANIF_TX(0u), 0x05, 3, 10, 17, 24, 31, PAD, PAD);
    UT_CHECK_EQ(up_tx_conf_count, 0);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_id, PDUR_TX(0u));
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
    mains(20);
    UT_CHECK_EQ(frame_count, 1);
    UT_CHECK_EQ(up_tx_conf_count, 1);

    /* Largest single frame, unpadded functional connection */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FUNC, 7u), E_OK);
    mains(1);
    EXPECT_FRAME(1, CANIF_TX(1u), 0x07, 3, 10, 17, 24, 31, 38, 45);
    CanTp_TxConfirmation(CONF_TX(1u), E_OK);
    UT_CHECK_EQ(up_tx_conf_id, PDUR_TX(1u));
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FUNC, 2u), E_OK);
    mains(1);
    EXPECT_FRAME(2, CANIF_TX(1u), 0x02, 3, 10);        /* no padding configured */
    CanTp_TxConfirmation(CONF_TX(1u), E_OK);

    /* Functional connections cannot send segmented messages. */
    UT_CHECK_EQ(transmit(TXS_FUNC, 8u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_INVALID_TATYPE);
    UT_CHECK_EQ(transmit(TXS_PHYS, 0u), E_NOT_OK);      /* empty message */
    /* Physical connection without flow control channel: single frames only. */
    UT_CHECK_EQ(transmit(TXS_NO_FC, 8u), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    mains(3);
    UT_CHECK_EQ(frame_count, 3);
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_NO_FC, 7u), E_OK);
    mains(1);
    EXPECT_FRAME(3, CANIF_TX(4u), 0x07, 3, 10, 17, 24, 31, 38, 45);
}

static void test_tx_segmented(void)
{
    setup();

    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    EXPECT_FRAME(0, CANIF_TX(0u), 0x10, 0x14, 3, 10, 17, 24, 31, 38);
    mains(2);
    UT_CHECK_EQ(frame_count, 1);                        /* waits for the confirmation */
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(2);
    UT_CHECK_EQ(frame_count, 1);                        /* waits for the flow control */
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    EXPECT_FRAME(1, CANIF_TX(0u), 0x21, 45, 52, 59, 66, 73, 80, 87);
    mains(2);
    UT_CHECK_EQ(frame_count, 2);                        /* one frame per confirmation */
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(1);
    EXPECT_FRAME(2, CANIF_TX(0u), 0x22, 94, 101, 108, 115, 122, 129, 136);
    UT_CHECK_EQ(up_tx_conf_count, 0);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
    UT_CHECK_EQ(up_tx_pos, 20);
    mains(20);
    UT_CHECK_EQ(frame_count, 3);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* Last frame shorter than 8 bytes is padded; the connection can be reused. */
    up_tx_pos = 0u;
    canif_auto_confirm = TRUE;
    UT_CHECK_EQ(transmit(TXS_PHYS, 9u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    EXPECT_FRAME(4, CANIF_TX(0u), 0x21, 45, 52, 59, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_tx_conf_count, 2);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
}

static void test_tx_separation_time(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* STmin 3 ms with a 1 ms main function: at least 3 full periods between frames. */
    UT_CHECK_EQ(transmit(TXS_PHYS, 27u), E_OK);         /* FF + 3 CF */
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x03, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);                        /* first CF goes out immediately */
    mains(3);
    UT_CHECK_EQ(frame_count, 2);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
    mains(3);
    UT_CHECK_EQ(frame_count, 3);
    mains(1);
    UT_CHECK_EQ(frame_count, 4);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);

    /* Sub-millisecond STmin (0xF1 = 100 us) rounds up to one period. */
    up_tx_pos = 0u;
    frame_count = 0;
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0xF1, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
    UT_CHECK_EQ(up_tx_conf_count, 2);

    /* A reserved STmin value is treated as the longest one (127 ms). */
    up_tx_pos = 0u;
    frame_count = 0;
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x80, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
    mains(127);
    UT_CHECK_EQ(frame_count, 2);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
}

static void test_tx_block_size_and_flow_status(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* BS = 2: after two consecutive frames the next flow control is needed. */
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);         /* FF + 4 CF */
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x02, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(5);
    UT_CHECK_EQ(frame_count, 3);
    /* FC(WAIT) restarts N_Bs each time. */
    mains(N_BS - 4 - 1);
    RX(NPDU_PHYS, 0x31, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(N_BS - 1);
    RX(NPDU_PHYS, 0x31, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(N_BS - 1);
    UT_CHECK_EQ(up_tx_conf_count, 0);
    /* New block size 1 for the rest of the message. */
    RX(NPDU_PHYS, 0x30, 0x01, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(3);
    UT_CHECK_EQ(frame_count, 4);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);       /* no more flow control */
    mains(1);
    UT_CHECK_EQ(frame_count, 5);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
    UT_CHECK_EQ(frames[4].data[0], 0x24);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* N_Bs expires at the end of a block. */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x02, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(2);                                           /* both CF of the block are out */
    mains(N_BS - 1);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 2);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_TX_COM);

    /* FC(OVFLW) and an invalid flow status abort the transmission. */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x32, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_tx_conf_count, 3);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x35, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_tx_conf_count, 4);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_COM);

    /* A flow control frame without BS / STmin is no flow control at all. */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_EXT, 20u), E_OK);
    mains(1);
    RX(NPDU_EXT, 0x55, 0x30, 0x00);
    mains(2);
    UT_CHECK_EQ(up_tx_conf_count, 4);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_EXT), E_OK);
    UT_CHECK_EQ(up_tx_conf_count, 5);
    up_tx_conf_count = 4;

    /* Flow control shorter than 8 bytes although padding is required */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00);
    UT_CHECK_EQ(up_tx_conf_count, 5);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_PADDING);
}

static void test_tx_timeouts_and_lower_layer_errors(void)
{
    setup();

    /* N_As: single frame never confirmed */
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(1);
    mains(N_AS - 1);
    UT_CHECK_EQ(up_tx_conf_count, 0);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_TX_COM);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);            /* too late */
    UT_CHECK_EQ(up_tx_conf_count, 1);

    /* N_Bs: no flow control after the first frame */
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(N_BS - 1);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 2);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);

    /* Negative confirmation from the CAN Interface (e.g. bus-off) */
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(1);
    CanTp_TxConfirmation(CONF_TX(0u), E_NOT_OK);
    UT_CHECK_EQ(up_tx_conf_count, 3);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);

    /* The CAN Interface refuses the frame */
    canif_result = E_NOT_OK;
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 4);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    canif_result = E_OK;

    /* Back to normal */
    up_tx_pos = 0u;
    canif_auto_confirm = TRUE;
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 5);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
}

static void test_tx_upper_layer_data_not_available(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Busy twice, then the data arrives in time */
    up_copy_tx_busy = 2;
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(2);
    UT_CHECK_EQ(frame_count, 0);
    mains(1);
    UT_CHECK_EQ(frame_count, 1);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);

    /* Busy until N_Cs expires */
    up_copy_tx_busy = 100;
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(N_CS - 1);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 2);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_TX_COM);
    UT_CHECK_EQ(frame_count, 1);
    up_copy_tx_busy = 0;

    /* N_Cs also guards the data of a consecutive frame */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    up_copy_tx_busy = 100;
    mains(N_CS);
    UT_CHECK_EQ(up_tx_conf_count, 3);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    up_copy_tx_busy = 0;

    /* Upper layer gives up */
    up_copy_tx_result = BUFREQ_E_NOT_OK;
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    mains(1);
    UT_CHECK_EQ(up_tx_conf_count, 4);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
}

static void test_tx_flow_control_before_confirmation(void)
{
    setup();

    /* The receiver's flow control is processed before the first frame is confirmed. */
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x01, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(2);
    UT_CHECK_EQ(frame_count, 1);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(1);
    UT_CHECK_EQ(frame_count, 2);                        /* CF 1, end of the block (BS = 1) */
    /* Same race at the end of the block. */
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);

    /* A flow control in the middle of a block is not expected and ignored. */
    up_tx_pos = 0u;
    frame_count = 0;
    UT_CHECK_EQ(transmit(TXS_PHYS, 34u), E_OK);
    mains(1);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    RX(NPDU_PHYS, 0x32, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);       /* overflow, but nobody asked */
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    mains(1);
    UT_CHECK_EQ(frame_count, 3);
    UT_CHECK_EQ(up_tx_conf_count, 1);
}

static void test_tx_cancel(void)
{
    setup();

    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_PHYS), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANTP_E_OPER_NOT_SUPPORTED);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_COUNT), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANTP_E_PARAM_ID);

    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    CanTp_TxConfirmation(CONF_TX(0u), E_OK);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_PHYS), E_OK);
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(3);
    UT_CHECK_EQ(frame_count, 1);                        /* nothing more is sent */

    /* Cancelled before the first frame went out */
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_PHYS), E_OK);
    mains(3);
    UT_CHECK_EQ(frame_count, 1);
    UT_CHECK_EQ(up_tx_conf_count, 2);

    /* Cancelled by the upper layer from inside its copy function: the frame is not sent. */
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);
    up_cancel_in_copy = TRUE;
    mains(3);
    UT_CHECK_EQ(frame_count, 1);
    UT_CHECK_EQ(up_tx_conf_count, 3);
    UT_CHECK_EQ(up_tx_conf_result, E_NOT_OK);
    UT_CHECK_EQ(transmit(TXS_PHYS, 5u), E_OK);          /* connection is free */
    mains(1);
    UT_CHECK_EQ(frame_count, 2);
}

static void test_tx_extended_addressing_and_half_duplex(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Extended: address byte in front, 6 bytes in a single frame, 5 in a first frame. */
    UT_CHECK_EQ(transmit(TXS_EXT, 6u), E_OK);
    mains(1);
    EXPECT_FRAME(0, CANIF_TX(2u), 0xAA, 0x06, 3, 10, 17, 24, 31, 38);
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_EXT, 7u), E_OK);
    mains(1);
    EXPECT_FRAME(1, CANIF_TX(2u), 0xAA, 0x10, 0x07, 3, 10, 17, 24, 31);
    /* Flow control for another address is not ours. */
    RX(NPDU_EXT, 0x56, 0x30, 0x00, 0x00);
    mains(2);
    UT_CHECK_EQ(frame_count, 2);
    RX(NPDU_EXT, 0x55, 0x30, 0x00, 0x00);
    mains(1);
    EXPECT_FRAME(2, CANIF_TX(2u), 0xAA, 0x21, 38, 45);  /* not padded */
    UT_CHECK_EQ(up_tx_conf_count, 2);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);

    /* Channel 1 is half duplex: no reception while a transmission runs ... */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_EXT, 20u), E_OK);
    mains(1);
    RX(NPDU_EXT, 0x55, 0x02, 0xC1, 0xC2);
    RX(NPDU_EXT, 0x55, 0x10, 0x10, 0, 1, 2, 3, 4);
    UT_CHECK_EQ(up_start_count, 0);
    UT_CHECK_EQ(CanTp_CancelTransmit(TXS_EXT), E_OK);
    /* ... and no transmission while a reception runs. */
    RX(NPDU_EXT, 0x55, 0x10, 0x10, 0, 1, 2, 3, 4);
    UT_CHECK_EQ(up_start_count, 1);
    UT_CHECK_EQ(transmit(TXS_EXT, 3u), E_NOT_OK);
    UT_CHECK_EQ(CanTp_CancelReceive(RXS_EXT), E_OK);
    UT_CHECK_EQ(transmit(TXS_EXT, 3u), E_OK);

    /* The full duplex channel 0 does both at the same time. */
    RX(NPDU_PHYS, 0x10, 0x14, 0, 1, 2, 3, 4, 5);
    UT_CHECK_EQ(transmit(TXS_PHYS, 20u), E_OK);
    mains(1);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);       /* FC for our transmission */
    rx_cf(NPDU_PHYS, 1u, 6u, 7u);                                   /* CF of the reception */
    mains(2);
    rx_cf(NPDU_PHYS, 2u, 13u, 7u);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
    UT_CHECK_EQ(up_tx_conf_id, PDUR_TX(0u));
}

/* ------------------------------------------------------------------------- */
/* Long messages and CAN FD                                                   */
/* ------------------------------------------------------------------------- */

static void test_tx_long_message_with_32bit_length(void)
{
    PduLengthType expected = 2u;
    int i;

    setup();
    canif_auto_confirm = TRUE;

    UT_CHECK_EQ(transmit(TXS_PHYS, 5000u), E_OK);
    mains(1);
    EXPECT_FRAME(0, CANIF_TX(0u), 0x10, 0x00, 0x00, 0x00, 0x13, 0x88, 3, 10);
    RX(NPDU_PHYS, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(800);
    UT_CHECK_EQ(frame_count, 1 + 714);                  /* 4998 bytes in 714 consecutive frames */
    UT_CHECK_EQ(up_tx_conf_count, 1);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);
    UT_CHECK_EQ(up_tx_pos, 5000);
    /* Every consecutive frame carries the right sequence number and data. */
    for (i = 1; i < frame_count; i++) {
        UT_CHECK_EQ(frames[i].data[0], 0x20 | (i & 0x0F));
        UT_CHECK_EQ(frames[i].data[1], up_tx[expected]);
        expected = (PduLengthType)(expected + 7u);
    }
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_tx_can_fd(void)
{
    setup();
    canif_auto_confirm = TRUE;

    /* Up to 7 bytes: classic single frame layout, padded to 8 */
    UT_CHECK_EQ(transmit(TXS_FD, 7u), E_OK);
    mains(1);
    EXPECT_FRAME(0, CANIF_TX(3u), 0x07, 3, 10, 17, 24, 31, 38, 45);

    /* 8..62 bytes: single frame with escape sequence, padded to a valid CAN FD length */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FD, 20u), E_OK);
    mains(1);
    UT_REQUIRE_EQ(frame_count, 2);
    UT_CHECK_EQ(frames[1].length, 24);
    UT_CHECK_EQ(frames[1].data[0], 0x00);
    UT_CHECK_EQ(frames[1].data[1], 20);
    UT_CHECK_MEM(&frames[1].data[2], up_tx, 20);
    UT_CHECK_EQ(frames[1].data[22], PAD);
    UT_CHECK_EQ(frames[1].data[23], PAD);

    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FD, 62u), E_OK);
    mains(1);
    UT_REQUIRE_EQ(frame_count, 3);
    UT_CHECK_EQ(frames[2].length, 64);
    UT_CHECK_EQ(frames[2].data[1], 62);
    UT_CHECK_MEM(&frames[2].data[2], up_tx, 62);
    UT_CHECK_EQ(up_tx_conf_count, 3);

    /* 100 bytes: FF with 62, last CF with 38 payload bytes padded from 39 to 48 */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FD, 100u), E_OK);
    mains(1);
    UT_REQUIRE_EQ(frame_count, 4);
    UT_CHECK_EQ(frames[3].length, 64);
    UT_CHECK_EQ(frames[3].data[0], 0x10);
    UT_CHECK_EQ(frames[3].data[1], 100);
    UT_CHECK_MEM(&frames[3].data[2], up_tx, 62);
    RX(NPDU_FD_FC, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(1);
    UT_REQUIRE_EQ(frame_count, 5);
    UT_CHECK_EQ(frames[4].length, 48);
    UT_CHECK_EQ(frames[4].data[0], 0x21);
    UT_CHECK_MEM(&frames[4].data[1], &up_tx[62], 38);
    UT_CHECK_EQ(frames[4].data[39], PAD);
    UT_CHECK_EQ(frames[4].data[47], PAD);
    UT_CHECK_EQ(up_tx_conf_count, 4);
    UT_CHECK_EQ(up_tx_conf_result, E_OK);

    /* 200 bytes: 62 + 63 + 63 + 12 */
    up_tx_pos = 0u;
    UT_CHECK_EQ(transmit(TXS_FD, 200u), E_OK);
    mains(1);
    RX(NPDU_FD_FC, 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    mains(3);
    UT_REQUIRE_EQ(frame_count, 9);
    UT_CHECK_EQ(frames[6].length, 64);
    UT_CHECK_EQ(frames[7].length, 64);
    UT_CHECK_EQ(frames[8].length, 16);                  /* 1 + 12 bytes padded to 16 */
    UT_CHECK_EQ(frames[8].data[0], 0x23);
    UT_CHECK_MEM(&frames[8].data[1], &up_tx[188], 12);
    UT_CHECK_EQ(up_tx_conf_count, 5);
}

static void test_rx_can_fd(void)
{
    uint8 frame[64];
    uint8 i;

    setup();
    canif_auto_confirm = TRUE;

    /* Single frame with escape sequence: 10 bytes in a 12 byte frame */
    RX(NPDU_FD, 0x00, 0x0A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    UT_CHECK_EQ(up_rx_total, 10);
    UT_CHECK_EQ(up_rx_ind_count, 1);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx[9], 9);

    /* A length that would have fitted into a shorter frame is invalid ... */
    RX(NPDU_FD, 0x00, 0x07, 0, 1, 2, 3, 4, 5, 6, PAD, PAD, PAD);
    /* ... as is one that does not fit into this frame, or a non-zero low nibble. */
    RX(NPDU_FD, 0x00, 0x0B, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    RX(NPDU_FD, 0x05, 0x0A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    UT_CHECK_EQ(up_start_count, 1);

    /* 16 byte frame: 11..14 bytes are valid, 10 would have fitted into 12 bytes. */
    RX(NPDU_FD, 0x00, 0x0A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_start_count, 1);
    RX(NPDU_FD, 0x00, 0x0C, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, PAD, PAD);
    UT_CHECK_EQ(up_start_count, 2);
    UT_CHECK_EQ(up_rx_total, 12);
    UT_CHECK_EQ(up_rx[11], 11);
    up_start_count = 1;
    up_rx_ind_count = 1;

    /* Classic layout in a short CAN FD frame still works. */
    RX(NPDU_FD, 0x03, 0xA1, 0xA2, 0xA3, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 2);
    UT_CHECK_EQ(up_rx_total, 3);

    /* 200 bytes: FF (64 byte frame, 62 payload), 2 full CF, last CF with 12 bytes in a 16 byte frame */
    for (i = 0u; i < 62u; i++) { frame[2u + i] = i; }
    frame[0] = 0x10u; frame[1] = 200u;
    rx(NPDU_FD, frame, 64u);
    UT_CHECK_EQ(up_rx_total, 200);
    UT_CHECK_EQ(up_rx_pos, 62);
    mains(1);
    EXPECT_FRAME(0, CANIF_FC(5u), 0x30, 0x00, 0x00, PAD, PAD, PAD, PAD, PAD);
    frame[0] = 0x21u;
    for (i = 0u; i < 63u; i++) { frame[1u + i] = (uint8)(62u + i); }
    rx(NPDU_FD, frame, 48u);                            /* wrong length for a frame in the middle */
    UT_CHECK_EQ(up_rx_pos, 62);
    rx(NPDU_FD, frame, 64u);
    UT_CHECK_EQ(up_rx_pos, 125);
    frame[0] = 0x22u;
    for (i = 0u; i < 63u; i++) { frame[1u + i] = (uint8)(125u + i); }
    rx(NPDU_FD, frame, 64u);
    UT_CHECK_EQ(up_rx_pos, 188);
    frame[0] = 0x23u;
    for (i = 0u; i < 12u; i++) { frame[1u + i] = (uint8)(188u + i); }
    memset(&frame[13], PAD, 3u);
    rx(NPDU_FD, frame, 16u);
    UT_CHECK_EQ(up_rx_pos, 200);
    UT_CHECK_EQ(up_rx_ind_count, 3);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    for (i = 0u; i < 200u; i++) {
        if (up_rx[i] != i) {
            UT_CHECK_EQ(up_rx[i], i);
            break;
        }
    }

    /* First frame in a 12 byte frame: a message of 11 bytes needs segmentation, 10 would not. */
    RX(NPDU_FD, 0x10, 0x0A, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    UT_CHECK_EQ(up_start_count, 3);
    RX(NPDU_FD, 0x10, 0x0B, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9);
    UT_CHECK_EQ(up_start_count, 4);
    UT_CHECK_EQ(up_rx_total, 11);
    mains(1);
    RX(NPDU_FD, 0x21, 10, PAD, PAD, PAD, PAD, PAD, PAD);
    UT_CHECK_EQ(up_rx_ind_count, 4);
    UT_CHECK_EQ(up_rx_ind_result, E_OK);
    UT_CHECK_EQ(up_rx[10], 10);
}

int main(void)
{
    UT_RUN(test_uninitialised_module);
    UT_RUN(test_version_and_unknown_ids);
    UT_RUN(test_rx_single_frame);
    UT_RUN(test_rx_single_frame_rejected);
    UT_RUN(test_rx_segmented);
    UT_RUN(test_rx_last_frame_shorter_than_a_full_frame);
    UT_RUN(test_rx_timeouts);
    UT_RUN(test_rx_sequence_error_and_copy_failure);
    UT_RUN(test_rx_block_size);
    UT_RUN(test_rx_waits_for_upper_layer_buffer);
    UT_RUN(test_rx_first_frame_rejected);
    UT_RUN(test_rx_unexpected_frames);
    UT_RUN(test_rx_consecutive_frame_before_fc_confirmation);
    UT_RUN(test_rx_extended_and_mixed_addressing);
    UT_RUN(test_rx_cancel_and_parameters);
    UT_RUN(test_tx_single_frame);
    UT_RUN(test_tx_segmented);
    UT_RUN(test_tx_separation_time);
    UT_RUN(test_tx_block_size_and_flow_status);
    UT_RUN(test_tx_timeouts_and_lower_layer_errors);
    UT_RUN(test_tx_upper_layer_data_not_available);
    UT_RUN(test_tx_flow_control_before_confirmation);
    UT_RUN(test_tx_cancel);
    UT_RUN(test_tx_extended_addressing_and_half_duplex);
    UT_RUN(test_tx_long_message_with_32bit_length);
    UT_RUN(test_tx_can_fd);
    UT_RUN(test_rx_can_fd);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
