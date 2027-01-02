/*
 * Unit test of the CAN Interface.  The CAN driver and all upper layers are
 * replaced by recording stubs.
 */
#include "CanIf.h"
#include "CanIf_Cbk.h"
#include "Can.h"
#include "Det.h"
#include "utest.h"

/* ------------------------------------------------------------------------- */
/* Upper layer stubs                                                          */
/* ------------------------------------------------------------------------- */

#define MAX_EVENTS 16

static int            conf_count;
static PduIdType      conf_ids[MAX_EVENTS];
static Std_ReturnType conf_results[MAX_EVENTS];
static int            confB_count;

static int            ind_count;
static PduIdType      ind_id;
static uint8          ind_data[64];
static uint16         ind_length;
static boolean        ind_has_meta;
static uint8          ind_meta[4];
static int            indB_count;

static int            busoff_count;
static uint8          busoff_ctrl;
static int            mode_count;
static uint8          mode_ctrl;
static Can_ControllerStateType mode_value;

static int            trigger_count;
static PduIdType      trigger_id;

static void upper_tx_confirmation(PduIdType TxPduId, Std_ReturnType result)
{
    if (conf_count < MAX_EVENTS) {
        conf_ids[conf_count]     = TxPduId;
        conf_results[conf_count] = result;
    }
    conf_count++;
}

static void upper_tx_confirmation_b(PduIdType TxPduId, Std_ReturnType result)
{
    (void)TxPduId;
    (void)result;
    confB_count++;
}

static void upper_rx_indication(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    ind_count++;
    ind_id     = RxPduId;
    ind_length = PduInfoPtr->SduLength;
    memcpy(ind_data, PduInfoPtr->SduDataPtr, PduInfoPtr->SduLength);
    ind_has_meta = (boolean)(PduInfoPtr->MetaDataPtr != NULL_PTR);
    if (ind_has_meta) {
        memcpy(ind_meta, PduInfoPtr->MetaDataPtr, 4u);
    }
}

static void upper_rx_indication_b(PduIdType RxPduId, const PduInfoType* PduInfoPtr)
{
    (void)RxPduId;
    (void)PduInfoPtr;
    indB_count++;
}

static Std_ReturnType upper_trigger_transmit(PduIdType TxPduId, PduInfoType* PduInfoPtr)
{
    trigger_count++;
    trigger_id = TxPduId;
    PduInfoPtr->SduDataPtr[0] = 0x77u;
    PduInfoPtr->SduLength     = 1u;
    return E_OK;
}

static void upper_bus_off(uint8 ControllerId)
{
    busoff_count++;
    busoff_ctrl = ControllerId;
}

static void upper_mode_indication(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    mode_count++;
    mode_ctrl  = ControllerId;
    mode_value = ControllerMode;
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */

#define CAN_CTRL_A      5u      /* driver controller behind CanIf controller 0 */
#define CAN_CTRL_B      7u      /* driver controller behind CanIf controller 1 */

#define HRH_A           0u
#define HRH_A_EXT       1u
#define HTH_A           2u
#define HTH_A2          3u
#define HRH_B           4u
#define HTH_B           9u

enum { TX_PLAIN, TX_BUF_EXT, TX_BUF_100, TX_BUF_080_TRUNC, TX_DYNAMIC, TX_FD, TX_CTRL_B, TX_TRIGGER, TX_COUNT };

static const CanIf_ControllerConfigType controllers[] = { { CAN_CTRL_A }, { CAN_CTRL_B } };

static const CanIf_TxPduConfigType tx_pdus[TX_COUNT] = {
    /* CanId                              Hth     Ctrl DL   Trunc  Dyn    Buffer              Upper Confirmation             TriggerTransmit */
    { 0x123u,                             HTH_A,  0u,  8u,  FALSE, FALSE, CANIF_NO_TX_BUFFER, 10u,  upper_tx_confirmation,   NULL_PTR },
    /* 29 bit identifier whose 11 most significant bits equal the standard identifier 0x080 */
    { CAN_ID_EXTENDED_FLAG | 0x02000000u, HTH_A,  0u,  8u,  FALSE, FALSE, 3u,                 17u,  upper_tx_confirmation,   NULL_PTR },
    { 0x100u,                             HTH_A,  0u,  8u,  FALSE, FALSE, 0u,                 11u,  upper_tx_confirmation,   NULL_PTR },
    { 0x080u,                             HTH_A,  0u,  4u,  TRUE,  FALSE, 1u,                 12u,  upper_tx_confirmation,   NULL_PTR },
    { CAN_ID_EXTENDED_FLAG | 0x18DA00F1u, HTH_A2, 0u,  8u,  FALSE, TRUE,  CANIF_NO_TX_BUFFER, 13u,  NULL_PTR,                NULL_PTR },
    { CAN_ID_FD_FLAG | 0x300u,            HTH_A,  0u,  64u, FALSE, FALSE, CANIF_NO_TX_BUFFER, 14u,  upper_tx_confirmation,   NULL_PTR },
    { 0x555u,                             HTH_B,  1u,  8u,  FALSE, FALSE, CANIF_NO_TX_BUFFER, 15u,  upper_tx_confirmation_b, NULL_PTR },
    { 0x400u,                             HTH_A,  0u,  8u,  FALSE, FALSE, 2u,                 16u,  upper_tx_confirmation,   upper_trigger_transmit }
};

static const CanIf_RxPduConfigType rx_pdus[] = {
    /* Filter                 CanId                              Mask                    Upper    Hrh        DL  Check  Meta   Upper Indication */
    { CANIF_RX_FILTER_MASK,  0x200u,                             CANIF_CANID_MASK_EXACT, 0u,      HRH_A,     4u, TRUE,  FALSE, 20u,  upper_rx_indication },
    { CANIF_RX_FILTER_MASK,  0x700u,                             0x7F0u,                 0u,      HRH_A,     0u, FALSE, FALSE, 21u,  upper_rx_indication },
    { CANIF_RX_FILTER_RANGE, 0x600u,                             0u,                     0x67Fu,  HRH_A,     0u, FALSE, TRUE,  22u,  upper_rx_indication },
    { CANIF_RX_FILTER_MASK,  CAN_ID_EXTENDED_FLAG | 0x18DAF100u, CANIF_CANID_MASK_EXACT, 0u,      HRH_A_EXT, 0u, FALSE, FALSE, 23u,  upper_rx_indication },
    { CANIF_RX_FILTER_MASK,  0x200u,                             CANIF_CANID_MASK_EXACT, 0u,      HRH_B,     0u, FALSE, FALSE, 24u,  upper_rx_indication_b }
};

static const CanIf_ConfigType config = {
    controllers, 2u, tx_pdus, TX_COUNT, rx_pdus, 5u, upper_bus_off, upper_mode_indication
};

/* ------------------------------------------------------------------------- */
/* CAN driver stubs                                                           */
/* ------------------------------------------------------------------------- */

typedef struct {
    Can_HwHandleType hth;
    PduIdType        handle;
    Can_IdType       id;
    uint8            length;
    boolean          has_data;
    uint8            data[64];
} write_record;

static write_record   writes[MAX_EVENTS];
static int            write_count;
static Std_ReturnType write_result;
static boolean        write_busy_once;          /* hardware object becomes free right after a CAN_BUSY */
static int            setmode_count;
static uint8          setmode_ctrl;
static Can_ControllerStateType setmode_value;
static Std_ReturnType setmode_result;
static boolean        setmode_indicates;        /* driver reaches the mode at once */
static uint8          baud_ctrl;
static uint16         baud_id;

Std_ReturnType Can_Write(Can_HwHandleType Hth, const Can_PduType* PduInfo)
{
    Std_ReturnType retVal;

    if (write_count < MAX_EVENTS) {
        write_record* record = &writes[write_count];

        record->hth      = Hth;
        record->handle   = PduInfo->swPduHandle;
        record->id       = PduInfo->id;
        record->length   = PduInfo->length;
        record->has_data = (boolean)(PduInfo->sdu != NULL_PTR);
        if (record->has_data) {
            memcpy(record->data, PduInfo->sdu, PduInfo->length);
        }
    }
    write_count++;
    if (write_busy_once) {
        write_busy_once = FALSE;
        retVal = CAN_BUSY;
    } else {
        retVal = write_result;
    }

    return retVal;
}

Std_ReturnType Can_SetControllerMode(uint8 Controller, Can_ControllerStateType Transition)
{
    setmode_count++;
    setmode_ctrl  = Controller;
    setmode_value = Transition;
    if ((setmode_result == E_OK) && setmode_indicates) {
        CanIf_ControllerModeIndication(Controller, Transition);
    }
    return setmode_result;
}

Std_ReturnType Can_GetControllerMode(uint8 Controller, Can_ControllerStateType* ControllerModePtr)
{
    *ControllerModePtr = (Controller == CAN_CTRL_A) ? CAN_CS_SLEEP : CAN_CS_STOPPED;
    return E_OK;
}

Std_ReturnType Can_GetControllerErrorState(uint8 ControllerId, Can_ErrorStateType* ErrorStatePtr)
{
    *ErrorStatePtr = (ControllerId == CAN_CTRL_B) ? CAN_ERRORSTATE_PASSIVE : CAN_ERRORSTATE_ACTIVE;
    return E_OK;
}

Std_ReturnType Can_SetBaudrate(uint8 Controller, uint16 BaudRateConfigID)
{
    baud_ctrl = Controller;
    baud_id   = BaudRateConfigID;
    return E_OK;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static void reset_stubs(void)
{
    conf_count = 0; confB_count = 0; ind_count = 0; indB_count = 0; ind_id = 0xFFFFu; ind_length = 0u;
    ind_has_meta = FALSE; busoff_count = 0; busoff_ctrl = 0xFFu; mode_count = 0; mode_ctrl = 0xFFu;
    mode_value = CAN_CS_UNINIT; trigger_count = 0; trigger_id = 0xFFFFu;
    write_count = 0; write_result = E_OK; write_busy_once = FALSE; setmode_count = 0; setmode_result = E_OK;
    setmode_indicates = TRUE; baud_ctrl = 0xFFu; baud_id = 0xFFFFu;
    memset(writes, 0, sizeof(writes));
}

/* Initialised CanIf; with online == TRUE both controllers are started and online. */
static void setup(boolean online)
{
    Det_Init(NULL_PTR);
    reset_stubs();
    CanIf_Init(&config);
    if (online) {
        (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
        (void)CanIf_SetControllerMode(1u, CAN_CS_STARTED);
        (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
        (void)CanIf_SetPduMode(1u, CANIF_ONLINE);
        reset_stubs();
    }
}

static Std_ReturnType transmit(PduIdType id, const uint8* data, PduLengthType length)
{
    PduInfoType info;
    uint8       copy[64];

    if (data != NULL_PTR) {
        memcpy(copy, data, length);
    }
    info.SduDataPtr  = (data != NULL_PTR) ? copy : NULL_PTR;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = length;
    return CanIf_Transmit(id, &info);
}

static void receive(uint8 can_controller, Can_HwHandleType hrh, Can_IdType id, const uint8* data, PduLengthType length)
{
    Can_HwType  mailbox;
    PduInfoType info;
    uint8       copy[64];

    memcpy(copy, data, length);
    mailbox.CanId        = id;
    mailbox.Hoh          = hrh;
    mailbox.ControllerId = can_controller;
    info.SduDataPtr      = copy;
    info.MetaDataPtr     = NULL_PTR;
    info.SduLength       = length;
    CanIf_RxIndication(&mailbox, &info);
}

static uint8 last_error(Det_ErrorKindType kind)
{
    uint8 retVal;
    Det_LogEntryType entry;

    if ((Det_GetLastEntry(&entry) == E_OK) && (entry.Kind == kind) && (entry.ModuleId == CANIF_MODULE_ID)) {
        retVal = entry.ErrorId;
    } else {
        retVal = 0u;
    }

    return retVal;
}

static const uint8 payload[8] = { 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u, 0x77u, 0x88u };

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */

static void test_uninitialised_and_bad_configuration(void)
{
    static const CanIf_ConfigType no_controllers = { controllers, 0u, tx_pdus, TX_COUNT, rx_pdus, 5u, NULL_PTR, NULL_PTR };
    static const CanIf_ConfigType too_many_tx    = { controllers, 2u, tx_pdus, 9u, rx_pdus, 5u, NULL_PTR, NULL_PTR };
    static const CanIf_TxPduConfigType bad_buffer[1] = {
        { 0x123u, HTH_A, 0u, 8u, FALSE, FALSE, 4u, 10u, NULL_PTR, NULL_PTR }       /* buffer slot does not exist */
    };
    static const CanIf_TxPduConfigType bad_length[1] = {
        { 0x123u, HTH_A, 0u, 12u, FALSE, FALSE, CANIF_NO_TX_BUFFER, 10u, NULL_PTR, NULL_PTR }  /* classic CAN, 12 bytes */
    };
    static const CanIf_RxPduConfigType bad_rx[1] = {
        { CANIF_RX_FILTER_MASK, 0x200u, CANIF_CANID_MASK_EXACT, 0u, HRH_A, 0u, FALSE, FALSE, 20u, NULL_PTR }
    };
    static const CanIf_ConfigType cfg_bad_buffer = { controllers, 2u, bad_buffer, 1u, rx_pdus, 5u, NULL_PTR, NULL_PTR };
    static const CanIf_ConfigType cfg_bad_length = { controllers, 2u, bad_length, 1u, rx_pdus, 5u, NULL_PTR, NULL_PTR };
    static const CanIf_ConfigType cfg_bad_rx     = { controllers, 2u, tx_pdus, TX_COUNT, bad_rx, 1u, NULL_PTR, NULL_PTR };
    Can_ControllerStateType ctrl_mode;
    Can_ErrorStateType      error;
    PduInfoType             info = { NULL_PTR, NULL_PTR, 0u };
    CanIf_PduModeType mode;

    setup(FALSE);
    CanIf_DeInit();
    Det_Init(NULL_PTR);

    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_UNINIT);
    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_STARTED), E_NOT_OK);
    UT_CHECK_EQ(CanIf_SetPduMode(0u, CANIF_ONLINE), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetPduMode(0u, &mode), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_NO_NOTIFICATION);
    CanIf_TxConfirmation(0u);
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 8u);
    CanIf_ControllerBusOff(CAN_CTRL_A);
    CanIf_ControllerModeIndication(CAN_CTRL_A, CAN_CS_STARTED);
    CanIf_SetDynamicTxId(TX_DYNAMIC, 0x1u);
    CanIf_DeInit();
    UT_CHECK_EQ(CanIf_GetControllerMode(0u, &ctrl_mode), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetControllerErrorState(0u, &error), E_NOT_OK);
    UT_CHECK_EQ(CanIf_SetBaudrate(0u, 0u), E_NOT_OK);
    UT_CHECK_EQ(CanIf_TriggerTransmit(TX_TRIGGER, &info), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 15);
    UT_CHECK_EQ(write_count, 0);
    UT_CHECK_EQ(ind_count, 0);

    Det_Init(NULL_PTR);
    CanIf_Init(NULL_PTR);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_INIT_FAILED);
    CanIf_Init(&no_controllers);
    CanIf_Init(&too_many_tx);
    CanIf_Init(&cfg_bad_buffer);
    CanIf_Init(&cfg_bad_length);
    CanIf_Init(&cfg_bad_rx);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 6);
    UT_CHECK_EQ(CanIf_GetPduMode(0u, &mode), E_NOT_OK);     /* still uninitialised */
}

static void test_controller_and_pdu_modes(void)
{
    CanIf_PduModeType       pdu_mode = CANIF_ONLINE;
    Can_ControllerStateType mode     = CAN_CS_UNINIT;
    Can_ErrorStateType      error    = CAN_ERRORSTATE_BUSOFF;

    setup(FALSE);
    UT_CHECK_EQ(CanIf_GetPduMode(0u, &pdu_mode), E_OK);
    UT_CHECK_EQ(pdu_mode, CANIF_OFFLINE);                   /* after initialisation */
    UT_CHECK_EQ(CanIf_SetPduMode(0u, CANIF_ONLINE), E_NOT_OK);  /* controller not started */

    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_STARTED), E_OK);
    UT_CHECK_EQ(setmode_ctrl, CAN_CTRL_A);                  /* translated to the driver's id */
    UT_CHECK_EQ(setmode_value, CAN_CS_STARTED);
    UT_CHECK_EQ(mode_count, 1);
    UT_CHECK_EQ(mode_ctrl, 0);                              /* user sees the CanIf id */
    UT_CHECK_EQ(mode_value, CAN_CS_STARTED);
    UT_CHECK_EQ(CanIf_SetPduMode(0u, CANIF_ONLINE), E_OK);
    (void)CanIf_GetPduMode(0u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_ONLINE);

    /* Stop: transmit path goes offline; sleep: everything offline. */
    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_STOPPED), E_OK);
    (void)CanIf_GetPduMode(0u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_TX_OFFLINE);
    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_SLEEP), E_OK);
    (void)CanIf_GetPduMode(0u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_OFFLINE);

    /* A request the driver rejects changes nothing. */
    (void)CanIf_SetControllerMode(1u, CAN_CS_STARTED);
    (void)CanIf_SetPduMode(1u, CANIF_ONLINE);
    setmode_result = E_NOT_OK;
    UT_CHECK_EQ(CanIf_SetControllerMode(1u, CAN_CS_STOPPED), E_NOT_OK);
    (void)CanIf_GetPduMode(1u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_ONLINE);
    setmode_result = E_OK;

    /* Queries are forwarded to the driver of the right controller. */
    UT_CHECK_EQ(CanIf_GetControllerMode(0u, &mode), E_OK);
    UT_CHECK_EQ(mode, CAN_CS_SLEEP);
    UT_CHECK_EQ(CanIf_GetControllerErrorState(1u, &error), E_OK);
    UT_CHECK_EQ(error, CAN_ERRORSTATE_PASSIVE);
    UT_CHECK_EQ(CanIf_SetBaudrate(1u, 3u), E_OK);
    UT_CHECK_EQ(baud_ctrl, CAN_CTRL_B);
    UT_CHECK_EQ(baud_id, 3);

    /* Parameter checks */
    Det_Init(NULL_PTR);
    UT_CHECK_EQ(CanIf_SetControllerMode(2u, CAN_CS_STARTED), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CONTROLLERID);
    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_UNINIT), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CTRLMODE);
    UT_CHECK_EQ(CanIf_SetPduMode(2u, CANIF_ONLINE), E_NOT_OK);
    UT_CHECK_EQ(CanIf_SetPduMode(1u, (CanIf_PduModeType)9), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_PDU_MODE);
    UT_CHECK_EQ(CanIf_GetPduMode(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);
    UT_CHECK_EQ(CanIf_GetPduMode(2u, &pdu_mode), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CONTROLLERID);
    UT_CHECK_EQ(CanIf_GetControllerMode(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetControllerMode(3u, &mode), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetControllerErrorState(0u, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetControllerErrorState(3u, &error), E_NOT_OK);
    UT_CHECK_EQ(CanIf_SetBaudrate(3u, 0u), E_NOT_OK);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(3u), CANIF_NO_NOTIFICATION);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 12);
}

static void test_transmit_follows_the_pdu_mode(void)
{
    setup(FALSE);

    /* Controller stopped */
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);
    UT_CHECK_EQ(write_count, 0);

    /* Started but offline: rejected with a runtime error */
    (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANIF_E_STOPPED);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);

    /* Transmit path offline: rejected silently */
    (void)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    UT_CHECK_EQ(write_count, 0);

    /* Offline active: confirmed at once, nothing reaches the driver */
    (void)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE_ACTIVE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    UT_CHECK_EQ(write_count, 0);
    UT_CHECK_EQ(conf_count, 1);
    UT_CHECK_EQ(conf_ids[0], 10);
    UT_CHECK_EQ(conf_results[0], E_OK);

    /* Online: handed to the driver */
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    UT_REQUIRE_EQ(write_count, 1);
    UT_CHECK_EQ(writes[0].hth, HTH_A);
    UT_CHECK_EQ(writes[0].handle, TX_PLAIN);
    UT_CHECK_EQ(writes[0].id, 0x123);
    UT_CHECK_EQ(writes[0].length, 8);
    UT_CHECK_MEM(writes[0].data, payload, 8);
    UT_CHECK_EQ(conf_count, 1);

    /* The driver confirms: the user is told with its own id. */
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_NO_NOTIFICATION);
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(conf_count, 2);
    UT_CHECK_EQ(conf_ids[1], 10);
    UT_CHECK_EQ(conf_results[1], E_OK);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_TX_RX_NOTIFICATION);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(1u), CANIF_NO_NOTIFICATION);

    /* The driver refuses the frame */
    write_result = E_NOT_OK;
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);
}

static void test_transmit_parameter_and_length_checks(void)
{
    static const uint8 big[64] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u };
    PduInfoType info;

    setup(TRUE);

    UT_CHECK_EQ(transmit(TX_COUNT, payload, 8u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_INVALID_TXPDUID);
    UT_CHECK_EQ(CanIf_Transmit(TX_PLAIN, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);
    UT_CHECK_EQ(transmit(TX_PLAIN, NULL_PTR, 4u), E_NOT_OK);       /* no trigger transmit configured */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
    UT_CHECK_EQ(write_count, 0);

    /* Zero length frame without data pointer is fine. */
    info.SduDataPtr = NULL_PTR; info.MetaDataPtr = NULL_PTR; info.SduLength = 0u;
    UT_CHECK_EQ(CanIf_Transmit(TX_PLAIN, &info), E_OK);
    UT_CHECK_EQ(writes[0].length, 0);

    /* Longer than the configured PDU, truncation disabled */
    UT_CHECK_EQ(transmit(TX_PLAIN, big, 9u), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANIF_E_TXPDU_LENGTH_EXCEEDED);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 2);         /* plus CANIF_E_DATA_LENGTH_MISMATCH: > 8 on classic CAN */
    UT_CHECK_EQ(write_count, 1);

    /* Longer than the configured PDU, truncation enabled */
    UT_CHECK_EQ(transmit(TX_BUF_080_TRUNC, payload, 8u), E_OK);
    UT_REQUIRE_EQ(write_count, 2);
    UT_CHECK_EQ(writes[1].length, 4);
    UT_CHECK_MEM(writes[1].data, payload, 4);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 2);

    /* CAN FD PDU takes up to 64 bytes */
    UT_CHECK_EQ(transmit(TX_FD, big, 64u), E_OK);
    UT_REQUIRE_EQ(write_count, 3);
    UT_CHECK_EQ(writes[2].length, 64);
    UT_CHECK(writes[2].id == (CAN_ID_FD_FLAG | 0x300u));
    UT_CHECK_MEM(writes[2].data, big, 64);
}

static void test_dynamic_transmit_identifier(void)
{
    setup(TRUE);

    UT_CHECK_EQ(transmit(TX_DYNAMIC, payload, 2u), E_OK);
    UT_CHECK(writes[0].id == (CAN_ID_EXTENDED_FLAG | 0x18DA00F1u));    /* configured start value */
    UT_CHECK_EQ(writes[0].hth, HTH_A2);

    CanIf_SetDynamicTxId(TX_DYNAMIC, 0x7A1u);
    UT_CHECK_EQ(transmit(TX_DYNAMIC, payload, 2u), E_OK);
    UT_CHECK_EQ(writes[1].id, 0x7A1);

    CanIf_SetDynamicTxId(TX_PLAIN, 0x7A1u);                 /* not a dynamic PDU */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_INVALID_TXPDUID);
    CanIf_SetDynamicTxId(TX_COUNT, 0x7A1u);
    CanIf_SetDynamicTxId(TX_DYNAMIC, 0x800u);               /* 12 bit standard identifier */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CANID);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
    UT_CHECK_EQ(transmit(TX_DYNAMIC, payload, 2u), E_OK);
    UT_CHECK_EQ(writes[2].id, 0x7A1);

    /* No confirmation function configured: nothing happens on confirmation. */
    CanIf_TxConfirmation(TX_DYNAMIC);
    UT_CHECK_EQ(conf_count, 0);

    /* A re-initialisation restores the configured identifier. */
    setup(TRUE);
    UT_CHECK_EQ(transmit(TX_DYNAMIC, payload, 2u), E_OK);
    UT_CHECK(writes[0].id == (CAN_ID_EXTENDED_FLAG | 0x18DA00F1u));
}

static void test_transmit_buffering(void)
{
    static const uint8 newer[8] = { 0xA1u, 0xA2u, 0xA3u, 0xA4u, 0xA5u, 0xA6u, 0xA7u, 0xA8u };

    setup(TRUE);

    /* Frame in the mailbox, then the hardware object is busy. */
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK);         /* unbuffered PDU */
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 8u), E_OK);           /* buffered */
    UT_CHECK_EQ(transmit(TX_BUF_080_TRUNC, payload, 3u), E_OK);     /* buffered */
    UT_CHECK_EQ(transmit(TX_BUF_100, newer, 6u), E_OK);             /* replaces the older instance */
    write_count = 0;

    /* The confirmation frees the mailbox: the most urgent identifier goes first. */
    write_result = E_OK;
    CanIf_TxConfirmation(TX_PLAIN);
    UT_REQUIRE_EQ(write_count, 1);
    UT_CHECK_EQ(writes[0].handle, TX_BUF_080_TRUNC);
    UT_CHECK_EQ(writes[0].id, 0x080);
    UT_CHECK_EQ(writes[0].length, 3);
    UT_CHECK_MEM(writes[0].data, payload, 3);
    UT_CHECK_EQ(conf_count, 1);
    UT_CHECK_EQ(conf_ids[0], 10);

    CanIf_TxConfirmation(TX_BUF_080_TRUNC);
    UT_REQUIRE_EQ(write_count, 2);
    UT_CHECK_EQ(writes[1].handle, TX_BUF_100);
    UT_CHECK_EQ(writes[1].length, 6);
    UT_CHECK_MEM(writes[1].data, newer, 6);
    UT_CHECK_EQ(conf_ids[1], 12);

    CanIf_TxConfirmation(TX_BUF_100);
    UT_CHECK_EQ(write_count, 2);                            /* buffer is empty */
    UT_CHECK_EQ(conf_count, 3);
    UT_CHECK_EQ(conf_ids[2], 11);

    /* Still busy when the buffer is flushed: the request stays buffered. */
    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 8u), E_OK);
    write_count = 0;
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(write_count, 1);
    write_result = E_OK;
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(write_count, 2);
    UT_CHECK_EQ(writes[1].handle, TX_BUF_100);
    UT_CHECK_MEM(writes[1].data, payload, 8);
    write_count = 0;
    CanIf_TxConfirmation(TX_BUF_100);
    UT_CHECK_EQ(write_count, 0);

    /* The hardware object is released in the very moment the request is buffered
     * (its confirmation has already been processed): the request must not get stuck. */
    write_busy_once = TRUE;
    UT_CHECK_EQ(transmit(TX_BUF_100, newer, 5u), E_OK);
    UT_REQUIRE_EQ(write_count, 2);
    UT_CHECK_EQ(writes[1].handle, TX_BUF_100);
    UT_CHECK_EQ(writes[1].length, 5);
    UT_CHECK_MEM(writes[1].data, newer, 5);
    write_count = 0;
    CanIf_TxConfirmation(TX_BUF_100);
    UT_CHECK_EQ(write_count, 0);

    /* Arbitration order across identifier types: a standard frame wins against an
     * extended frame with the same base identifier, both win against 0x100.     */
    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 1u), E_OK);
    UT_CHECK_EQ(transmit(TX_BUF_EXT, payload, 2u), E_OK);
    UT_CHECK_EQ(transmit(TX_BUF_080_TRUNC, payload, 3u), E_OK);
    write_result = E_OK;
    write_count  = 0;
    CanIf_TxConfirmation(TX_PLAIN);
    CanIf_TxConfirmation(TX_BUF_080_TRUNC);
    CanIf_TxConfirmation(TX_BUF_EXT);
    UT_REQUIRE_EQ(write_count, 3);
    UT_CHECK_EQ(writes[0].handle, TX_BUF_080_TRUNC);
    UT_CHECK_EQ(writes[1].handle, TX_BUF_EXT);
    UT_CHECK(writes[1].id == (CAN_ID_EXTENDED_FLAG | 0x02000000u));
    UT_CHECK_EQ(writes[2].handle, TX_BUF_100);
}

static void test_buffers_are_cleared_when_the_channel_goes_offline(void)
{
    setup(TRUE);

    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 8u), E_OK);
    UT_CHECK_EQ(CanIf_SetPduMode(0u, CANIF_TX_OFFLINE), E_OK);
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    write_result = E_OK;
    write_count  = 0;
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(write_count, 0);

    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 8u), E_OK);
    (void)CanIf_SetControllerMode(0u, CAN_CS_STOPPED);
    (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    write_result = E_OK;
    write_count  = 0;
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(write_count, 0);
}

static void test_trigger_transmit(void)
{
    PduInfoType info;
    uint8       buffer[8] = { 0u };

    setup(TRUE);

    /* A request without data is passed down as such ... */
    UT_CHECK_EQ(transmit(TX_TRIGGER, NULL_PTR, 8u), E_OK);
    UT_REQUIRE_EQ(write_count, 1);
    UT_CHECK(!writes[0].has_data);
    UT_CHECK_EQ(writes[0].length, 8);

    /* ... and the driver fetches the data through the CanIf. */
    info.SduDataPtr = buffer; info.MetaDataPtr = NULL_PTR; info.SduLength = 8u;
    UT_CHECK_EQ(CanIf_TriggerTransmit(TX_TRIGGER, &info), E_OK);
    UT_CHECK_EQ(trigger_count, 1);
    UT_CHECK_EQ(trigger_id, 16);
    UT_CHECK_EQ(buffer[0], 0x77);
    UT_CHECK_EQ(info.SduLength, 1);

    UT_CHECK_EQ(CanIf_TriggerTransmit(TX_PLAIN, &info), E_NOT_OK);     /* not configured */
    UT_CHECK_EQ(CanIf_TriggerTransmit(TX_COUNT, &info), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_INVALID_TXPDUID);
    UT_CHECK_EQ(CanIf_TriggerTransmit(TX_TRIGGER, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);

    /* A buffered transmit request stays a request without data. */
    write_result = CAN_BUSY;
    UT_CHECK_EQ(transmit(TX_TRIGGER, NULL_PTR, 8u), E_OK);
    write_result = E_OK;
    write_count  = 0;
    CanIf_TxConfirmation(TX_TRIGGER);
    UT_REQUIRE_EQ(write_count, 1);
    UT_CHECK(!writes[0].has_data);
    UT_CHECK_EQ(writes[0].handle, TX_TRIGGER);
}

static void test_receive_dispatch(void)
{
    setup(TRUE);

    /* Exact identifier */
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 1);
    UT_CHECK_EQ(ind_id, 20);
    UT_CHECK_EQ(ind_length, 8);
    UT_CHECK_MEM(ind_data, payload, 8);
    UT_CHECK(!ind_has_meta);

    /* Masked identifiers 0x700..0x70F */
    receive(CAN_CTRL_A, HRH_A, 0x70Au, payload, 1u);
    UT_CHECK_EQ(ind_id, 21);
    receive(CAN_CTRL_A, HRH_A, 0x710u, payload, 1u);
    UT_CHECK_EQ(ind_count, 2);

    /* Range 0x600..0x67F, identifier delivered as meta data */
    receive(CAN_CTRL_A, HRH_A, 0x600u, payload, 2u);
    UT_CHECK_EQ(ind_id, 22);
    receive(CAN_CTRL_A, HRH_A, 0x67Fu, payload, 2u);
    UT_CHECK_EQ(ind_count, 4);
    UT_CHECK(ind_has_meta);
    UT_CHECK_EQ(ind_meta[0], 0x7F);
    UT_CHECK_EQ(ind_meta[1], 0x06);
    UT_CHECK_EQ(ind_meta[3], 0x00);
    receive(CAN_CTRL_A, HRH_A, 0x680u, payload, 2u);
    receive(CAN_CTRL_A, HRH_A, 0x5FFu, payload, 2u);
    UT_CHECK_EQ(ind_count, 4);

    /* Extended identifier: the same numeric value as standard frame does not match. */
    receive(CAN_CTRL_A, HRH_A_EXT, CAN_ID_EXTENDED_FLAG | 0x18DAF100u, payload, 3u);
    UT_CHECK_EQ(ind_count, 5);
    UT_CHECK_EQ(ind_id, 23);
    receive(CAN_CTRL_A, HRH_A_EXT, CAN_ID_EXTENDED_FLAG | 0x200u, payload, 8u);
    receive(CAN_CTRL_A, HRH_A, CAN_ID_EXTENDED_FLAG | 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 5);
    /* CAN FD flag does not take part in the comparison. */
    receive(CAN_CTRL_A, HRH_A, CAN_ID_FD_FLAG | 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 6);
    UT_CHECK_EQ(ind_id, 20);

    /* Wrong hardware object / other controller */
    receive(CAN_CTRL_A, HRH_A_EXT, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 6);
    receive(CAN_CTRL_B, HRH_B, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 6);
    UT_CHECK_EQ(indB_count, 1);

    /* Data length check */
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 3u);
    UT_CHECK_EQ(ind_count, 6);
    UT_CHECK_EQ(last_error(DET_KIND_RUNTIME), CANIF_E_INVALID_DATA_LENGTH);
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 4u);
    UT_CHECK_EQ(ind_count, 7);
    UT_CHECK_EQ(ind_length, 4);
}

static void test_receive_follows_the_pdu_mode(void)
{
    Can_HwType  mailbox = { 0x200u, HRH_A, CAN_CTRL_A };
    PduInfoType info;
    uint8       data[8] = { 0u };

    setup(TRUE);

    (void)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE);           /* reception stays enabled */
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 1);
    (void)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE_ACTIVE);
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 2);
    (void)CanIf_SetPduMode(0u, CANIF_OFFLINE);
    receive(CAN_CTRL_A, HRH_A, 0x200u, payload, 8u);
    UT_CHECK_EQ(ind_count, 2);

    /* Parameter checks */
    Det_Init(NULL_PTR);
    info.SduDataPtr = data; info.MetaDataPtr = NULL_PTR; info.SduLength = 8u;
    CanIf_RxIndication(NULL_PTR, &info);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);
    CanIf_RxIndication(&mailbox, NULL_PTR);
    mailbox.CanId = 0x800u;                                 /* standard frame with 12 bit identifier */
    CanIf_RxIndication(&mailbox, &info);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CANID);
    mailbox.CanId = 0x200u;
    mailbox.ControllerId = 3u;                              /* unknown driver controller */
    CanIf_RxIndication(&mailbox, &info);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CONTROLLERID);
    CanIf_TxConfirmation(TX_COUNT);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_LPDU);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 5);
}

static void test_bus_off(void)
{
    CanIf_PduModeType pdu_mode = CANIF_ONLINE;

    setup(TRUE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);     /* in the mailbox */
    UT_CHECK_EQ(transmit(TX_CTRL_B, payload, 8u), E_OK);    /* other controller */
    CanIf_TxConfirmation(TX_TRIGGER);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_TX_RX_NOTIFICATION);
    conf_count = 0;

    CanIf_ControllerBusOff(CAN_CTRL_A);
    UT_CHECK_EQ(busoff_count, 1);
    UT_CHECK_EQ(busoff_ctrl, 0);
    (void)CanIf_GetPduMode(0u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_TX_OFFLINE);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_NO_NOTIFICATION);
    /* The frame that was lost in the mailbox is reported as failed, once. */
    UT_REQUIRE_EQ(conf_count, 1);
    UT_CHECK_EQ(conf_ids[0], 10);
    UT_CHECK_EQ(conf_results[0], E_NOT_OK);
    UT_CHECK_EQ(confB_count, 0);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_NOT_OK); /* controller is stopped */

    /* The other controller keeps working. */
    (void)CanIf_GetPduMode(1u, &pdu_mode);
    UT_CHECK_EQ(pdu_mode, CANIF_ONLINE);
    CanIf_TxConfirmation(TX_CTRL_B);
    UT_CHECK_EQ(confB_count, 1);

    /* Restart: confirmation state starts from scratch. */
    (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_NO_NOTIFICATION);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(CanIf_GetTxConfirmationState(0u), CANIF_TX_RX_NOTIFICATION);
    UT_CHECK_EQ(conf_count, 2);
    UT_CHECK_EQ(conf_results[1], E_OK);

    Det_Init(NULL_PTR);
    CanIf_ControllerBusOff(1u);                             /* not a driver controller id */
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_CONTROLLERID);
    CanIf_ControllerModeIndication(1u, CAN_CS_STARTED);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
}

static void test_stop_fails_outstanding_transmissions(void)
{
    setup(TRUE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    UT_CHECK_EQ(transmit(TX_BUF_100, payload, 8u), E_OK);

    UT_CHECK_EQ(CanIf_SetControllerMode(0u, CAN_CS_STOPPED), E_OK);
    UT_CHECK_EQ(mode_value, CAN_CS_STOPPED);
    UT_REQUIRE_EQ(conf_count, 2);
    UT_CHECK_EQ(conf_ids[0], 10);
    UT_CHECK_EQ(conf_results[0], E_NOT_OK);
    UT_CHECK_EQ(conf_ids[1], 11);
    UT_CHECK_EQ(conf_results[1], E_NOT_OK);

    /* A confirmation that arrives while the transmit path is offline is not forwarded. */
    (void)CanIf_SetControllerMode(0u, CAN_CS_STARTED);
    (void)CanIf_SetPduMode(0u, CANIF_ONLINE);
    UT_CHECK_EQ(transmit(TX_PLAIN, payload, 8u), E_OK);
    (void)CanIf_SetPduMode(0u, CANIF_TX_OFFLINE);
    CanIf_TxConfirmation(TX_PLAIN);
    UT_CHECK_EQ(conf_count, 2);
}

static void test_version_info(void)
{
    Std_VersionInfoType version;

    setup(FALSE);
    CanIf_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, CANIF_MODULE_ID);
    CanIf_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_error(DET_KIND_DEVELOPMENT), CANIF_E_PARAM_POINTER);
}

int main(void)
{
    UT_RUN(test_uninitialised_and_bad_configuration);
    UT_RUN(test_controller_and_pdu_modes);
    UT_RUN(test_transmit_follows_the_pdu_mode);
    UT_RUN(test_transmit_parameter_and_length_checks);
    UT_RUN(test_dynamic_transmit_identifier);
    UT_RUN(test_transmit_buffering);
    UT_RUN(test_buffers_are_cleared_when_the_channel_goes_offline);
    UT_RUN(test_trigger_transmit);
    UT_RUN(test_receive_dispatch);
    UT_RUN(test_receive_follows_the_pdu_mode);
    UT_RUN(test_bus_off);
    UT_RUN(test_stop_fails_outstanding_transmissions);
    UT_RUN(test_version_info);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
