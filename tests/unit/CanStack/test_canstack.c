/*
 * Integration test of the CAN lower stack: Can (on the simulated controller)
 * + CanIf + CanTp.  The PDU Router is replaced by a small request/response
 * application; a tester on the virtual bus plays the ISO 15765-2 peer.
 *
 *   connection A: controller 0, polled, classic CAN, 11 bit ids 0x7E0 / 0x7E8 (+ functional 0x7DF)
 *   connection B: controller 1, interrupt driven, CAN FD, 29 bit ids 0x18DA10F1 / 0x18DAF110
 */
#include "Can.h"
#include "Can_Hw_Sim.h"
#include "CanIf.h"
#include "CanIf_Cbk.h"
#include "CanTp.h"
#include "PduR_CanTp.h"
#include "Det.h"
#include "utest.h"

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */

#define CH_A            0u
#define CH_B            1u

#define ID_A_REQ        0x7E0u
#define ID_A_FUNC       0x7DFu
#define ID_A_RESP       0x7E8u
#define ID_B_REQ        (CAN_ID_EXTENDED_FLAG | CAN_ID_FD_FLAG | 0x18DA10F1u)
#define ID_B_RESP       (CAN_ID_EXTENDED_FLAG | CAN_ID_FD_FLAG | 0x18DAF110u)

/* Can hardware objects */
enum { HRH_A, HTH_A, HRH_B, HTH_B, HOH_COUNT };
/* CanIf transmit L-PDUs */
enum { LPDU_A_DATA, LPDU_A_FC, LPDU_B_DATA, LPDU_B_FC, LPDU_TX_COUNT };
/* CanTp N-PDU ids (reception) and confirmation ids are chosen equal to the L-PDU numbers */
enum { NPDU_A_PHYS, NPDU_A_FUNC, NPDU_B_PHYS };
/* CanTp N-SDUs */
enum { RXS_A_PHYS, RXS_A_FUNC, RXS_B_PHYS, RXS_COUNT };
enum { TXS_A, TXS_B, TXS_COUNT };
/* PduR ids */
#define PDUR_RX_A_PHYS  0u
#define PDUR_RX_A_FUNC  1u
#define PDUR_RX_B       2u
#define PDUR_TX_A       10u
#define PDUR_TX_B       11u

#define PAD             0x55u

static const Can_BaudrateConfigType baudrates[] = {
    { 0u, 500u, 0u,    6u, 7u, 2u, 1u },
    { 1u, 500u, 2000u, 6u, 7u, 2u, 1u }
};

static const Can_ControllerConfigType can_controllers[] = {
    { CH_A, baudrates, 2u, 0u, CAN_PROCESSING_POLLING,   CAN_PROCESSING_POLLING,   CAN_PROCESSING_POLLING },
    { CH_B, baudrates, 2u, 1u, CAN_PROCESSING_INTERRUPT, CAN_PROCESSING_INTERRUPT, CAN_PROCESSING_INTERRUPT }
};

static const Can_HardwareObjectConfigType can_objects[HOH_COUNT] = {
    { CAN_OBJECT_TYPE_RECEIVE,  0u, 0u, 0u, 0u, 0u,  FALSE },
    { CAN_OBJECT_TYPE_TRANSMIT, 0u, 0u, 0u, 0u, PAD, FALSE },
    { CAN_OBJECT_TYPE_RECEIVE,  1u, 0u, 0u, 0u, 0u,  FALSE },
    { CAN_OBJECT_TYPE_TRANSMIT, 1u, 0u, 0u, 0u, PAD, FALSE }
};

static const Can_ConfigType can_config = { can_controllers, 2u, can_objects, HOH_COUNT };

static int   busoff_count;
static uint8 busoff_controller;

static void on_bus_off(uint8 ControllerId)
{
    busoff_count++;
    busoff_controller = ControllerId;
}

static const CanIf_ControllerConfigType canif_controllers[] = { { 0u }, { 1u } };

static const CanIf_TxPduConfigType canif_tx[LPDU_TX_COUNT] = {
    { ID_A_RESP, HTH_A, 0u, 8u,  FALSE, FALSE, 0u, LPDU_A_DATA, CanTp_TxConfirmation, NULL_PTR },
    { ID_A_RESP, HTH_A, 0u, 8u,  FALSE, FALSE, 1u, LPDU_A_FC,   CanTp_TxConfirmation, NULL_PTR },
    { ID_B_RESP, HTH_B, 1u, 64u, FALSE, FALSE, 2u, LPDU_B_DATA, CanTp_TxConfirmation, NULL_PTR },
    { ID_B_RESP, HTH_B, 1u, 8u,  FALSE, FALSE, 3u, LPDU_B_FC,   CanTp_TxConfirmation, NULL_PTR }
};

static const CanIf_RxPduConfigType canif_rx[] = {
    { CANIF_RX_FILTER_MASK, ID_A_REQ,  CANIF_CANID_MASK_EXACT, 0u, HRH_A, 0u, FALSE, FALSE, NPDU_A_PHYS, CanTp_RxIndication },
    { CANIF_RX_FILTER_MASK, ID_A_FUNC, CANIF_CANID_MASK_EXACT, 0u, HRH_A, 0u, FALSE, FALSE, NPDU_A_FUNC, CanTp_RxIndication },
    { CANIF_RX_FILTER_MASK, ID_B_REQ,  CANIF_CANID_MASK_EXACT, 0u, HRH_B, 0u, FALSE, FALSE, NPDU_B_PHYS, CanTp_RxIndication }
};

static const CanIf_ConfigType canif_config = {
    canif_controllers, 2u, canif_tx, LPDU_TX_COUNT, canif_rx, 3u, on_bus_off, NULL_PTR
};

#define ECU_BS_A        4u      /* block size the ECU requests from the tester on connection A */

static const CanTp_RxNSduConfigType cantp_rx[RXS_COUNT] = {
    { NPDU_A_PHYS, LPDU_A_FC,      LPDU_A_FC, PDUR_RX_A_PHYS, CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL,   0u, ECU_BS_A, 1u, 5u, TRUE, 20u, 5u, 50u },
    { NPDU_A_FUNC, PDU_ID_INVALID, 0xFFFFu,   PDUR_RX_A_FUNC, CANTP_STANDARD, 0u, 0u, CANTP_FUNCTIONAL, 0u, 0u,       0u, 0u, TRUE, 20u, 5u, 50u },
    { NPDU_B_PHYS, LPDU_B_FC,      LPDU_B_FC, PDUR_RX_B,      CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL,   1u, 0u,       0u, 5u, TRUE, 20u, 5u, 50u }
};

static const CanTp_TxNSduConfigType cantp_tx[TXS_COUNT] = {
    { LPDU_A_DATA, LPDU_A_DATA, NPDU_A_PHYS, PDUR_TX_A, CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL, 0u, 8u,  TRUE, 20u, 50u, 20u },
    { LPDU_B_DATA, LPDU_B_DATA, NPDU_B_PHYS, PDUR_TX_B, CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL, 1u, 64u, TRUE, 20u, 50u, 20u }
};

static const CanTp_ConfigType cantp_config = {
    cantp_rx, RXS_COUNT, cantp_tx, TXS_COUNT, NULL_PTR, 0u, 1000u, PAD
};

/* ------------------------------------------------------------------------- */
/* Upper layer: a request/response application behind the PduR interface      */
/* ------------------------------------------------------------------------- */

#define APP_BUFFER      4200u

typedef struct {
    uint8          request[APP_BUFFER];
    PduLengthType  request_length;
    PduLengthType  request_pos;
    PduLengthType  room;                /* buffer offered to CanTp, grows by room_step per query */
    PduLengthType  room_step;
    int            requests_done;
    int            requests_failed;
    uint8          response[APP_BUFFER];
    PduLengthType  response_length;     /* answer to send for the next request, 0 = none */
    PduLengthType  response_pos;
    int            responses_done;
    int            responses_failed;
    PduIdType      last_rx_id;
} app_connection;

static app_connection app[2];

static app_connection* app_of_rx(PduIdType id)
{
    return (id == PDUR_RX_B) ? &app[1] : &app[0];
}

static app_connection* app_of_tx(PduIdType id)
{
    return (id == PDUR_TX_B) ? &app[1] : &app[0];
}

BufReq_ReturnType PduR_CanTpStartOfReception(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                             PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    app_connection* a = app_of_rx(id);

    (void)info;
    if (TpSduLength > APP_BUFFER) {
        retVal = BUFREQ_E_OVFL;
    } else {
        a->last_rx_id     = id;
        a->request_length = TpSduLength;
        a->request_pos    = 0u;
        *bufferSizePtr    = a->room;
        retVal = BUFREQ_OK;
    }

    return retVal;
}

BufReq_ReturnType PduR_CanTpCopyRxData(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr)
{
    BufReq_ReturnType retVal;
    boolean retDone = FALSE;
    app_connection* a = app_of_rx(id);

    if (info->SduLength == 0u) {
        /* CanTp asks for room: the application frees some more of its buffer. */
        if ((APP_BUFFER - a->room) >= a->room_step) {
            a->room = (PduLengthType)(a->room + a->room_step);
        }
    } else if (info->SduLength > a->room) {
        retVal = BUFREQ_E_NOT_OK;
        retDone = TRUE;
    } else {
        memcpy(&a->request[a->request_pos], info->SduDataPtr, info->SduLength);
        a->request_pos = (PduLengthType)(a->request_pos + info->SduLength);
        a->room        = (PduLengthType)(a->room - info->SduLength);
    }
    if (retDone == FALSE) {
        *bufferSizePtr = a->room;
        retVal = BUFREQ_OK;
    }

    return retVal;
}

void PduR_CanTpRxIndication(PduIdType id, Std_ReturnType result)
{
    app_connection* a = app_of_rx(id);

    if (result != E_OK) {
        a->requests_failed++;
    } else {
        a->requests_done++;
        if (a->response_length > 0u) {
            PduInfoType info;

            /* Answer from the indication context, the hardest case for the layers below. */
            info.SduDataPtr  = NULL_PTR;
            info.MetaDataPtr = NULL_PTR;
            info.SduLength   = a->response_length;
            a->response_pos  = 0u;
            if (CanTp_Transmit((id == PDUR_RX_B) ? TXS_B : TXS_A, &info) != E_OK) {
                a->responses_failed++;
            }
        }
    }
}

BufReq_ReturnType PduR_CanTpCopyTxData(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                       PduLengthType* availableDataPtr)
{
    app_connection* a = app_of_tx(id);

    (void)retry;
    memcpy(info->SduDataPtr, &a->response[a->response_pos], info->SduLength);
    a->response_pos   = (PduLengthType)(a->response_pos + info->SduLength);
    *availableDataPtr = (PduLengthType)(a->response_length - a->response_pos);
    return BUFREQ_OK;
}

void PduR_CanTpTxConfirmation(PduIdType id, Std_ReturnType result)
{
    app_connection* a = app_of_tx(id);

    if (result == E_OK) {
        a->responses_done++;
    } else {
        a->responses_failed++;
    }
}

/* ------------------------------------------------------------------------- */
/* Tester: ISO 15765-2 peer on the virtual bus                                */
/* ------------------------------------------------------------------------- */

typedef enum { T_IDLE, T_WAIT_FC, T_SEND_CF, T_SENT, T_ERROR } tester_tx_state;

typedef struct {
    uint8           channel;
    Can_IdType      request_id;
    Can_IdType      response_id;
    uint8           dl;                 /* 8 or 64 */
    /* request */
    const uint8*    request;
    uint16          request_length;
    uint16          request_pos;
    uint8           sn;
    uint8           block_left;
    boolean         block_unlimited;
    tester_tx_state state;
    boolean         manual;             /* the test sends the consecutive frames itself */
    int             fc_cts_seen;
    int             fc_wait_seen;
    uint8           ecu_bs;
    uint8           ecu_stmin;
    /* response */
    uint8           response[APP_BUFFER];
    uint32          response_length;
    uint32          response_pos;
    uint8           expected_sn;
    boolean         response_done;
    uint8           my_bs;              /* flow control parameters the tester sends */
    uint8           my_stmin;
    uint8           my_block_left;
    int             frames_seen;
    int             errors;
} tester_t;

static tester_t tester[2];
static boolean  tester_immediate;       /* react inside the transmit callback instead of the next step */

static void tester_inject(tester_t* t, Can_IdType id, uint8* frame, uint8 used)
{
    uint8 length = used;

    if (length < 8u) {
        memset(&frame[length], PAD, (size_t)(8u - length));
        length = 8u;
    } else if (length > 8u) {
        static const uint8 steps[] = { 12u, 16u, 20u, 24u, 32u, 48u, 64u };
        uint8 i;

        for (i = 0u; i < 7u; i++) {
            if (length <= steps[i]) {
                memset(&frame[length], PAD, (size_t)(steps[i] - length));
                length = steps[i];
                break;
            }
        }
    }
    if (CanSim_InjectRx(t->channel, id, frame, length) != E_OK) {
        t->errors++;
    }
}

static void tester_send_flow_control(tester_t* t)
{
    uint8 frame[8];

    frame[0] = 0x30u;
    frame[1] = t->my_bs;
    frame[2] = t->my_stmin;
    t->my_block_left = t->my_bs;
    tester_inject(t, t->request_id, frame, 3u);
}

static void tester_start(tester_t* t, Can_IdType id, const uint8* data, uint16 length)
{
    uint8 frame[64];
    const uint8 sf_max = (t->dl == 8u) ? 7u : (uint8)(t->dl - 2u);

    t->request        = data;
    t->request_length = length;
    t->request_pos    = 0u;
    t->sn             = 1u;
    t->response_done  = FALSE;
    t->response_pos   = 0u;
    t->response_length = 0u;
    if (length <= 7u) {
        frame[0] = (uint8)length;
        memcpy(&frame[1], data, length);
        t->state = T_SENT;
        tester_inject(t, id, frame, (uint8)(1u + length));
    } else if (length <= sf_max) {
        frame[0] = 0x00u;
        frame[1] = (uint8)length;
        memcpy(&frame[2], data, length);
        t->state = T_SENT;
        tester_inject(t, id, frame, (uint8)(2u + length));
    } else {
        const uint8 count = (uint8)(t->dl - 2u);

        frame[0] = (uint8)(0x10u | (length >> 8));
        frame[1] = (uint8)length;
        memcpy(&frame[2], data, count);
        t->request_pos = count;
        t->state       = T_WAIT_FC;
        tester_inject(t, id, frame, t->dl);
    }
}

/* Sends at most one consecutive frame of the request per call. */
static void tester_step(tester_t* t)
{
    uint8  frame[64];

    if ((t->state != T_SEND_CF) || (t->manual != FALSE)) {
        /* nothing to do */
    } else {
        uint16 count;

        count = (uint16)(t->request_length - t->request_pos);
        if (count > (uint16)(t->dl - 1u)) {
            count = (uint16)(t->dl - 1u);
        }
        frame[0] = (uint8)(0x20u | t->sn);
        memcpy(&frame[1], &t->request[t->request_pos], count);
        t->sn          = (uint8)((t->sn + 1u) & 0x0Fu);
        t->request_pos = (uint16)(t->request_pos + count);
        if (t->request_pos >= t->request_length) {
            t->state = T_SENT;
        } else if (t->block_unlimited == FALSE) {
            t->block_left--;
            if (t->block_left == 0u) {
                t->state = T_WAIT_FC;
            }
        } else {
            /* keep sending */
        }
        tester_inject(t, t->request_id, frame, (uint8)(1u + count));
    }
}

static void tester_handle(tester_t* t, const Can_HwFrameType* f)
{
    const uint8 pci = (uint8)(f->data[0] >> 4);

    t->frames_seen++;
    if (pci == 3u) {
        /* flow control from the ECU */
        const uint8 fs = (uint8)(f->data[0] & 0x0Fu);

        if (f->length != 8u) {
            t->errors++;
        }
        if (t->state != T_WAIT_FC) {
            t->errors++;
        } else if (fs == 0u) {
            t->fc_cts_seen++;
            t->ecu_bs          = f->data[1];
            t->ecu_stmin       = f->data[2];
            t->block_left      = f->data[1];
            t->block_unlimited = (boolean)(f->data[1] == 0u);
            t->state           = T_SEND_CF;
        } else if (fs == 1u) {
            t->fc_wait_seen++;
        } else {
            t->state = T_ERROR;
        }
    } else if (pci == 0u) {
        /* single frame response */
        uint8 offset = 1u;
        uint8 length = (uint8)(f->data[0] & 0x0Fu);

        if (length == 0u) {
            length = f->data[1];
            offset = 2u;
        }
        memcpy(t->response, &f->data[offset], length);
        t->response_length = length;
        t->response_pos    = length;
        t->response_done   = TRUE;
    } else if (pci == 1u) {
        /* first frame of the response */
        uint8 offset = 2u;

        t->response_length = (((uint32)f->data[0] & 0x0Fu) << 8) | f->data[1];
        if (t->response_length == 0u) {
            t->response_length = ((uint32)f->data[2] << 24) | ((uint32)f->data[3] << 16) |
                                 ((uint32)f->data[4] << 8) | f->data[5];
            offset = 6u;
        }
        if ((f->length != t->dl) || (t->response_length > APP_BUFFER)) {
            t->errors++;
        } else {
            memcpy(t->response, &f->data[offset], (size_t)(f->length - offset));
            t->response_pos = (uint32)(f->length - offset);
            t->expected_sn  = 1u;
            tester_send_flow_control(t);
        }
    } else if (pci == 2u) {
        /* consecutive frame of the response */
        uint32 count = t->response_length - t->response_pos;

        if (count > (uint32)(t->dl - 1u)) {
            count = (uint32)(t->dl - 1u);
        }
        if (((f->data[0] & 0x0Fu) != t->expected_sn) || (t->response_done != FALSE) ||
            (f->length < (count + 1u))) {
            t->errors++;
        } else {
            memcpy(&t->response[t->response_pos], &f->data[1], count);
            t->response_pos += count;
            t->expected_sn   = (uint8)((t->expected_sn + 1u) & 0x0Fu);
            if (t->response_pos >= t->response_length) {
                t->response_done = TRUE;
            } else if (t->my_bs > 0u) {
                t->my_block_left--;
                if (t->my_block_left == 0u) {
                    tester_send_flow_control(t);
                }
            } else {
                /* no further flow control */
            }
        }
    } else {
        t->errors++;
    }
}

static void tester_dispatch(uint8 channel, const Can_HwFrameType* frame)
{
    tester_t* t = &tester[(channel == CH_B) ? 1 : 0];

    if (frame->id == t->response_id) {
        tester_handle(t, frame);
    } else {
        t->errors++;
    }
}

static void tester_callback(uint8 HwChannel, const Can_HwFrameType* Frame)
{
    if (tester_immediate != FALSE) {
        tester_dispatch(HwChannel, Frame);
    }
}

/* ------------------------------------------------------------------------- */
/* Test bench                                                                 */
/* ------------------------------------------------------------------------- */

static uint8 request_data[APP_BUFFER];

static void setup(boolean immediate)
{
    Can_ControllerStateType mode;
    uint32 i;

    if (Can_GetControllerMode(0u, &mode) == E_OK) {
        (void)Can_SetControllerMode(0u, CAN_CS_STOPPED);
        (void)Can_SetControllerMode(1u, CAN_CS_STOPPED);
        Can_DeInit();
    }
    CanSim_Reset();
    Det_Init(NULL_PTR);
    memset(app, 0, sizeof(app));
    memset(tester, 0, sizeof(tester));
    busoff_count = 0;
    for (i = 0u; i < APP_BUFFER; i++) {
        request_data[i]    = (uint8)(i ^ (i >> 8));
        app[0].response[i] = (uint8)((i * 3u) + 1u);
        app[1].response[i] = (uint8)((i * 5u) + 2u);
    }
    app[0].room = APP_BUFFER;
    app[1].room = APP_BUFFER;

    tester[0].channel = CH_A; tester[0].request_id = ID_A_REQ; tester[0].response_id = ID_A_RESP; tester[0].dl = 8u;
    tester[1].channel = CH_B; tester[1].request_id = ID_B_REQ; tester[1].response_id = ID_B_RESP; tester[1].dl = 64u;
    tester_immediate = immediate;
    CanSim_SetTxCallback(tester_callback);

    Can_Init(&can_config);
    CanIf_Init(&canif_config);
    CanTp_Init(&cantp_config);
    (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
    (void)CanIf_SetControllerMode(1u, CAN_CS_STARTED);
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    (void)CanIf_SetPduMode(1u, CANIF_ONLINE);
}

/* One millisecond of ECU and tester activity. */
static void tick(void)
{
    uint8           channel;
    Can_HwFrameType frame;

    Can_MainFunction_Mode();
    Can_MainFunction_BusOff();
    Can_MainFunction_Read();
    Can_MainFunction_Write();
    CanTp_MainFunction();

    while (CanSim_PopTxFrame(&channel, &frame)) {
        if (tester_immediate == FALSE) {
            tester_dispatch(channel, &frame);
        }
    }
    tester_step(&tester[0]);
    tester_step(&tester[1]);
}

static int run_until_response(tester_t* t, int max_ticks)
{
    int ticks = 0;

    while ((t->response_done == FALSE) && (ticks < max_ticks)) {
        tick();
        ticks++;
    }
    return ticks;
}

static void run(int ticks)
{
    while (ticks-- > 0) {
        tick();
    }
}

static void check_clean(void)
{
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(tester[0].errors, 0);
    UT_CHECK_EQ(tester[1].errors, 0);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void single_frame_exchange(boolean immediate)
{
    setup(immediate);
    app[0].response_length = 5u;

    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    (void)run_until_response(&tester[0], 20);
    UT_CHECK(tester[0].response_done);
    UT_CHECK_EQ(app[0].requests_done, 1);
    UT_CHECK_EQ(app[0].last_rx_id, PDUR_RX_A_PHYS);
    UT_CHECK_EQ(app[0].request_length, 3);
    UT_CHECK_MEM(app[0].request, request_data, 3);
    UT_CHECK_EQ(tester[0].response_length, 5);
    UT_CHECK_MEM(tester[0].response, app[0].response, 5);
    run(2);
    UT_CHECK_EQ(app[0].responses_done, 1);
    UT_CHECK_EQ(tester[0].frames_seen, 1);

    /* Functional request on 0x7DF is answered on the same response id. */
    tester_start(&tester[0], ID_A_FUNC, request_data, 2u);
    (void)run_until_response(&tester[0], 20);
    UT_CHECK(tester[0].response_done);
    UT_CHECK_EQ(app[0].last_rx_id, PDUR_RX_A_FUNC);
    UT_CHECK_EQ(app[0].requests_done, 2);
    check_clean();
}

static void test_single_frames(void)
{
    single_frame_exchange(FALSE);
    single_frame_exchange(TRUE);
}

static void segmented_exchange_classic(boolean immediate, uint8 tester_bs, uint8 tester_stmin)
{
    int ticks;

    setup(immediate);
    app[0].response_length = 300u;
    tester[0].my_bs    = tester_bs;
    tester[0].my_stmin = tester_stmin;

    /* 100 byte request: FF + 14 CF, the ECU asks for blocks of 4 frames. */
    tester_start(&tester[0], ID_A_REQ, request_data, 100u);
    ticks = run_until_response(&tester[0], 2000);
    UT_CHECK(tester[0].response_done);
    UT_CHECK(ticks < 2000);
    UT_CHECK_EQ(app[0].requests_done, 1);
    UT_CHECK_EQ(app[0].requests_failed, 0);
    UT_CHECK_EQ(app[0].request_length, 100);
    UT_CHECK_MEM(app[0].request, request_data, 100);
    UT_CHECK_EQ(tester[0].fc_cts_seen, 4);              /* after FF, CF 4, CF 8, CF 12 */
    UT_CHECK_EQ(tester[0].fc_wait_seen, 0);
    UT_CHECK_EQ(tester[0].ecu_bs, ECU_BS_A);
    UT_CHECK_EQ(tester[0].ecu_stmin, 1);

    /* 300 byte response: FF + 42 CF. */
    UT_CHECK_EQ(tester[0].response_length, 300);
    UT_CHECK_MEM(tester[0].response, app[0].response, 300);
    run(3);
    UT_CHECK_EQ(app[0].responses_done, 1);
    UT_CHECK_EQ(app[0].responses_failed, 0);
    UT_CHECK_EQ(tester[0].frames_seen, 4 + 1 + 42);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    check_clean();
}

static void test_segmented_exchange_polled_classic_can(void)
{
    segmented_exchange_classic(FALSE, 0u, 0u);          /* no block limit, tester reacts in the next cycle */
    segmented_exchange_classic(FALSE, 5u, 2u);          /* blocks of 5, STmin 2 ms */
    segmented_exchange_classic(TRUE, 0u, 0u);           /* tester answers before the frame is confirmed */
    segmented_exchange_classic(TRUE, 1u, 0u);           /* flow control after every frame */
}

static void segmented_exchange_fd(boolean immediate, uint8 tester_bs)
{
    int ticks;

    setup(immediate);
    app[1].response_length = 4000u;
    tester[1].my_bs = tester_bs;

    /* 500 byte request in 64 byte frames: FF (62) + 7 CF; the ECU does not limit the block size. */
    tester_start(&tester[1], ID_B_REQ, request_data, 500u);
    ticks = run_until_response(&tester[1], 2000);
    UT_CHECK(tester[1].response_done);
    UT_CHECK(ticks < 2000);
    UT_CHECK_EQ(app[1].requests_done, 1);
    UT_CHECK_EQ(app[1].last_rx_id, PDUR_RX_B);
    UT_CHECK_EQ(app[1].request_length, 500);
    UT_CHECK_MEM(app[1].request, request_data, 500);
    UT_CHECK_EQ(tester[1].fc_cts_seen, 1);

    /* 4000 byte response: FF (62) + 63 CF (62 full ones and a last one with 32 bytes). */
    UT_CHECK_EQ(tester[1].response_length, 4000);
    UT_CHECK_MEM(tester[1].response, app[1].response, 4000);
    run(3);
    UT_CHECK_EQ(app[1].responses_done, 1);
    UT_CHECK_EQ(tester[1].frames_seen, 1 + 1 + 63);
    UT_CHECK_EQ(app[0].requests_done, 0);               /* connection A saw nothing of this */
    UT_CHECK_EQ(tester[0].frames_seen, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    check_clean();
}

static void test_segmented_exchange_interrupt_driven_can_fd(void)
{
    segmented_exchange_fd(FALSE, 0u);
    segmented_exchange_fd(TRUE, 0u);
    segmented_exchange_fd(TRUE, 8u);
}

static void test_both_connections_at_the_same_time(void)
{
    int ticks = 0;

    setup(FALSE);
    app[0].response_length = 600u;
    app[1].response_length = 2000u;
    tester[0].my_bs = 3u;

    tester_start(&tester[0], ID_A_REQ, request_data, 200u);
    tester_start(&tester[1], ID_B_REQ, &request_data[1000], 1000u);
    while (((tester[0].response_done == FALSE) || (tester[1].response_done == FALSE)) && (ticks < 3000)) {
        tick();
        ticks++;
    }
    UT_CHECK(tester[0].response_done);
    UT_CHECK(tester[1].response_done);
    UT_CHECK_MEM(app[0].request, request_data, 200);
    UT_CHECK_MEM(app[1].request, &request_data[1000], 1000);
    UT_CHECK_MEM(tester[0].response, app[0].response, 600);
    UT_CHECK_MEM(tester[1].response, app[1].response, 2000);
    check_clean();
}

static void test_request_and_response_overlap_on_one_connection(void)
{
    /* Full duplex: while the ECU still sends a long response the tester already
     * sends the next segmented request.  Flow control frames of the ECU and its
     * consecutive frames then compete for the same hardware object.            */
    setup(FALSE);
    app[0].response_length = 400u;
    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    run(15);                                            /* response is under way */
    UT_CHECK(!tester[0].response_done);
    UT_CHECK(tester[0].response_pos > 0u);

    app[0].response_length = 0u;                        /* second request is not answered */
    {
        int ticks = 0;

        /* Second request, sent by hand so that the reception of the response goes on. */
        tester_t* t = &tester[0];
        uint8 frame[8] = { 0x10u, 0x1Eu, 0xB0u, 0xB1u, 0xB2u, 0xB3u, 0xB4u, 0xB5u };    /* 30 bytes */
        uint8 sn    = 1u;
        uint8 value = 0xB6u;
        int   sent  = 6;

        UT_CHECK_EQ(CanSim_InjectRx(CH_A, ID_A_REQ, frame, 8u), E_OK);
        t->manual = TRUE;
        t->state  = T_WAIT_FC;
        while ((sent < 30) && (ticks < 500)) {
            tick();
            ticks++;
            if (t->state == T_SEND_CF) {                /* flow control seen: send the next frame */
                uint8 i;

                frame[0] = (uint8)(0x20u | sn);
                for (i = 1u; i < 8u; i++) {
                    frame[i] = value++;
                }
                sn = (uint8)((sn + 1u) & 0x0Fu);
                sent += 7;
                if (t->block_left > 0u) {
                    t->block_left--;
                    if (t->block_left == 0u) {
                        t->state = T_WAIT_FC;
                    }
                }
                UT_CHECK_EQ(CanSim_InjectRx(CH_A, ID_A_REQ, frame, 8u), E_OK);
            }
        }
        t->state = T_SENT;
    }
    (void)run_until_response(&tester[0], 1000);

    UT_CHECK(tester[0].response_done);
    UT_CHECK_EQ(tester[0].response_length, 400);
    UT_CHECK_MEM(tester[0].response, app[0].response, 400);
    UT_CHECK_EQ(app[0].requests_done, 2);
    UT_CHECK_EQ(app[0].requests_failed, 0);
    UT_CHECK_EQ(app[0].request_length, 30);
    UT_CHECK_EQ(app[0].request[0], 0xB0);
    UT_CHECK_EQ(app[0].request[29], 0xB0 + 29);
    run(3);
    UT_CHECK_EQ(app[0].responses_done, 1);
    UT_CHECK_EQ(app[0].responses_failed, 0);
    check_clean();
}

static void test_upper_layer_runs_short_of_buffer(void)
{
    setup(FALSE);
    /* The application offers 20 bytes at first and 3 more every time it is asked:
     * the ECU has to hold the tester back with FC(WAIT) before each block.       */
    app[0].room      = 20u;
    app[0].room_step = 3u;
    app[0].response_length = 2u;

    tester_start(&tester[0], ID_A_REQ, request_data, 120u);
    (void)run_until_response(&tester[0], 3000);
    UT_CHECK(tester[0].response_done);
    UT_CHECK(tester[0].fc_wait_seen > 0);
    UT_CHECK_EQ(app[0].requests_done, 1);
    UT_CHECK_EQ(app[0].requests_failed, 0);
    UT_CHECK_MEM(app[0].request, request_data, 120);
    check_clean();
}

static void test_bus_off_during_response(void)
{
    Can_ControllerStateType mode = CAN_CS_UNINIT;
    CanIf_PduModeType       pdu_mode = CANIF_ONLINE;

    setup(FALSE);
    app[0].response_length = 500u;
    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    run(12);
    UT_CHECK(tester[0].response_pos > 0u);
    UT_CHECK_EQ(app[0].responses_failed, 0);

    CanSim_TriggerBusOff(CH_A);
    run(2);
    /* Driver -> CanIf -> CanTp -> application: the response is reported as failed
     * at once, long before any CanTp timeout.                                    */
    UT_CHECK_EQ(busoff_count, 1);
    UT_CHECK_EQ(busoff_controller, 0);
    UT_CHECK_EQ(app[0].responses_failed, 1);
    UT_CHECK_EQ(app[0].responses_done, 0);
    (void)CanIf_GetControllerMode(0u, &mode);
    UT_CHECK_EQ(mode, CAN_CS_STOPPED);
    (void)CanIf_GetPduMode(0u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_TX_OFFLINE);
    run(100);
    UT_CHECK_EQ(app[0].responses_failed, 1);

    /* Recovery as the CAN state manager would do it, then business as usual. */
    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_STARTED), E_OK);
    UT_CHECK_EQ(CanIf_SetPduMode(0u, CANIF_ONLINE), E_OK);
    tester[0].frames_seen = 0;
    app[0].response_length = 40u;
    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    (void)run_until_response(&tester[0], 300);
    UT_CHECK(tester[0].response_done);
    UT_CHECK_EQ(tester[0].response_length, 40);
    UT_CHECK_MEM(tester[0].response, app[0].response, 40);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_TX_RX_NOTIFICATION);
    check_clean();
}

static void test_missing_acknowledge_times_out(void)
{
    setup(FALSE);
    app[0].response_length = 5u;
    CanSim_SetTxConfirmationMode(CH_A, CAN_SIM_TXCONF_DROP);    /* nobody acknowledges our frames */

    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    run(19);
    UT_CHECK_EQ(app[0].responses_failed, 0);
    run(5);
    UT_CHECK_EQ(app[0].responses_failed, 1);            /* N_As = 20 ms */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    {
        Det_LogEntryType entry;

        UT_REQUIRE_EQ(Det_GetLastEntry(&entry), E_OK);
        UT_CHECK_EQ(entry.ModuleId, CANTP_MODULE_ID);
        UT_CHECK_EQ(entry.ErrorId, CANTP_E_TX_COM);
    }
    check_clean();
}

static void test_tester_stops_sending(void)
{
    setup(FALSE);
    app[0].response_length = 5u;

    /* First frame only: the ECU sends its flow control and then waits in vain. */
    tester_start(&tester[0], ID_A_REQ, request_data, 100u);
    run(3);
    UT_CHECK_EQ(tester[0].fc_cts_seen, 1);
    tester[0].state = T_IDLE;                           /* tester falls silent */
    run(60);
    UT_CHECK_EQ(app[0].requests_failed, 1);             /* N_Cr = 50 ms */
    UT_CHECK_EQ(app[0].requests_done, 0);

    /* The connection is usable again. */
    tester_start(&tester[0], ID_A_REQ, request_data, 3u);
    (void)run_until_response(&tester[0], 50);
    UT_CHECK(tester[0].response_done);
    UT_CHECK_EQ(app[0].requests_done, 1);
    check_clean();
}

int main(void)
{
    UT_RUN(test_single_frames);
    UT_RUN(test_segmented_exchange_polled_classic_can);
    UT_RUN(test_segmented_exchange_interrupt_driven_can_fd);
    UT_RUN(test_both_connections_at_the_same_time);
    UT_RUN(test_request_and_response_overlap_on_one_connection);
    UT_RUN(test_upper_layer_runs_short_of_buffer);
    UT_RUN(test_bus_off_during_response);
    UT_RUN(test_missing_acknowledge_times_out);
    UT_RUN(test_tester_stops_sending);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
