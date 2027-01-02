/**
 * @file    test_cannm.c
 * @brief   Unit tests of the CanNm with stubbed CanIf and Nm callbacks.
 *
 * All times are main-function ticks.  A timer started with N expires in the
 * N-th call of CanNm_MainFunction() after its start.
 */
#include "CanNm.h"
#include "CanIf.h"
#include "Det.h"
#include "utest.h"

#define NET             5u      /* network handle of the channel under test */
#define NET_OTHER       6u      /* second channel, never requested          */
#define TX_PDU          10u
#define TX_CONF_PDU     20u
#define RX_PDU_A        30u
#define RX_PDU_B        31u
#define RX_PDU_OTHER    40u
#define NODE_ID         0x42u

#define T_TIMEOUT       10u
#define T_REPEAT        15u
#define T_WAIT_SLEEP    8u
#define T_CYCLE         5u
#define T_OFFSET        2u
#define T_REDUCED       3u
#define T_MSG_TIMEOUT   4u
#define T_REMOTE_SLEEP  12u

/* ------------------------------------------------------------------------- */
/* Stubs                                                                      */
/* ------------------------------------------------------------------------- */
static int            tx_count;
static PduIdType      tx_pdu_id;
static uint8          tx_data[8];
static PduLengthType  tx_length;
static Std_ReturnType tx_result;
static int            tx_fail_next;        /* number of requests that are refused        */
static boolean        tx_auto_confirm;     /* confirm every accepted request immediately */

static int nm_network_mode, nm_prepare, nm_bus_sleep, nm_start_ind, nm_pdu_rx;
static int nm_remote_sleep, nm_remote_cancel, nm_repeat_ind, nm_tx_timeout;
static int nm_state_changes;
static Nm_StateType nm_prev_state, nm_cur_state;
static NetworkHandleType nm_last_handle;

Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;

    if (tx_fail_next > 0) {
        tx_fail_next--;
        retVal = E_NOT_OK;
    } else if (tx_result != E_OK) {
        retVal = tx_result;
    } else {
        tx_count++;
        tx_pdu_id = TxPduId;
        tx_length = PduInfoPtr->SduLength;
        memcpy(tx_data, PduInfoPtr->SduDataPtr, (PduInfoPtr->SduLength <= 8u) ? PduInfoPtr->SduLength : 8u);
        if (tx_auto_confirm == TRUE) {
            CanNm_TxConfirmation(TX_CONF_PDU, E_OK);
        }
        retVal = E_OK;
    }

    return retVal;
}

void Nm_NetworkStartIndication(NetworkHandleType h)  { nm_start_ind++; nm_last_handle = h; }
void Nm_NetworkMode(NetworkHandleType h)             { nm_network_mode++; nm_last_handle = h; }
void Nm_BusSleepMode(NetworkHandleType h)            { nm_bus_sleep++; nm_last_handle = h; }
void Nm_PrepareBusSleepMode(NetworkHandleType h)     { nm_prepare++; nm_last_handle = h; }
void Nm_RemoteSleepIndication(NetworkHandleType h)   { nm_remote_sleep++; nm_last_handle = h; }
void Nm_RemoteSleepCancellation(NetworkHandleType h) { nm_remote_cancel++; nm_last_handle = h; }
void Nm_PduRxIndication(NetworkHandleType h)         { nm_pdu_rx++; nm_last_handle = h; }
void Nm_TxTimeoutException(NetworkHandleType h)      { nm_tx_timeout++; nm_last_handle = h; }

void Nm_RepeatMessageIndication(NetworkHandleType h, boolean pnLearningBitSet)
{
    (void)pnLearningBitSet;
    nm_repeat_ind++;
    nm_last_handle = h;
}

void Nm_StateChangeNotification(NetworkHandleType h, Nm_StateType prev, Nm_StateType cur)
{
    (void)h;
    nm_state_changes++;
    nm_prev_state = prev;
    nm_cur_state  = cur;
}

/* ------------------------------------------------------------------------- */
/* Configuration (modifiable copy, reset before every test)                   */
/* ------------------------------------------------------------------------- */
static const PduIdType rx_pdus[]       = { RX_PDU_A, RX_PDU_B };
static const PduIdType rx_pdus_other[] = { RX_PDU_OTHER };

static CanNm_ChannelConfigType channel_cfg[2];
static CanNm_ConfigType        config;

static void default_config(void)
{
    CanNm_ChannelConfigType* ch = &channel_cfg[0];

    memset(channel_cfg, 0, sizeof(channel_cfg));
    ch->NetworkHandle            = NET;
    ch->TxPduId                  = TX_PDU;
    ch->TxConfirmationPduId      = TX_CONF_PDU;
    ch->RxPduIds                 = rx_pdus;
    ch->NumRxPdus                = 2u;
    ch->PduLength                = 8u;
    ch->NidPosition              = CANNM_PDU_BYTE_0;
    ch->CbvPosition              = CANNM_PDU_BYTE_1;
    ch->NodeId                   = NODE_ID;
    ch->TimeoutTime              = T_TIMEOUT;
    ch->RepeatMessageTime        = T_REPEAT;
    ch->WaitBusSleepTime         = T_WAIT_SLEEP;
    ch->MsgCycleTime             = T_CYCLE;
    ch->MsgCycleOffset           = T_OFFSET;
    ch->MsgReducedTime           = T_REDUCED;
    ch->MsgTimeoutTime           = T_MSG_TIMEOUT;
    ch->RemoteSleepIndTime       = T_REMOTE_SLEEP;
    ch->ImmediateNmCycleTime     = 2u;
    ch->ImmediateNmTransmissions = 0u;
    ch->NodeDetectionEnabled     = TRUE;
    ch->RepeatMsgIndEnabled      = TRUE;
    ch->ActiveWakeupBitEnabled   = TRUE;
    ch->ImmediateRestartEnabled  = FALSE;
    ch->BusLoadReductionActive   = FALSE;
    ch->StayInPbsEnabled         = FALSE;

    channel_cfg[1]                     = channel_cfg[0];
    channel_cfg[1].NetworkHandle       = NET_OTHER;
    channel_cfg[1].TxPduId             = 11u;
    channel_cfg[1].TxConfirmationPduId = 21u;
    channel_cfg[1].RxPduIds            = rx_pdus_other;
    channel_cfg[1].NumRxPdus           = 1u;

    memset(&config, 0, sizeof(config));
    config.Channels                  = channel_cfg;
    config.NumChannels               = 2u;
    config.PassiveModeEnabled        = FALSE;
    config.ImmediateTxConfEnabled    = FALSE;
    config.UserDataEnabled           = TRUE;
    config.ComControlEnabled         = TRUE;
    config.BusSynchronizationEnabled = TRUE;
    config.RemoteSleepIndEnabled     = TRUE;
    config.PduRxIndicationEnabled    = TRUE;
    config.StateChangeIndEnabled     = TRUE;
    config.CoordinatorSyncSupport    = TRUE;
}

static void reset_stubs(void)
{
    Det_Init(NULL_PTR);
    tx_count = 0;
    tx_pdu_id = 0u;
    tx_length = 0u;
    tx_result = E_OK;
    tx_fail_next = 0;
    tx_auto_confirm = TRUE;
    memset(tx_data, 0, sizeof(tx_data));
    nm_network_mode = nm_prepare = nm_bus_sleep = nm_start_ind = nm_pdu_rx = 0;
    nm_remote_sleep = nm_remote_cancel = nm_repeat_ind = nm_tx_timeout = 0;
    nm_state_changes = 0;
    nm_last_handle = 0xFFu;
}

/* default_config(); <modify config>; start(); */
static void start(void)
{
    reset_stubs();
    CanNm_Init(&config);
}

static void setup(void)
{
    default_config();
    start();
}

static void tick(unsigned cycles)
{
    unsigned i;

    for (i = 0u; i < cycles; i++) {
        CanNm_MainFunction();
    }
}

static Nm_StateType state_of(NetworkHandleType handle)
{
    Nm_StateType state = NM_STATE_UNINIT;
    Nm_ModeType mode;

    (void)CanNm_GetState(handle, &state, &mode);
    return state;
}

static Nm_ModeType mode_of(NetworkHandleType handle)
{
    Nm_StateType state;
    Nm_ModeType mode = NM_MODE_SYNCHRONIZE;

    (void)CanNm_GetState(handle, &state, &mode);
    return mode;
}

/* Number of main-function calls until the state is reached (limit: max). */
static unsigned ticks_until_state(Nm_StateType state, unsigned max)
{
    unsigned n = 0u;

    while ((state_of(NET) != state) && (n < max)) {
        CanNm_MainFunction();
        n++;
    }
    return n;
}

/* Number of main-function calls until the next NM PDU is requested (limit: max). */
static unsigned ticks_until_tx(unsigned max)
{
    int before = tx_count;
    unsigned n = 0u;

    while ((tx_count == before) && (n < max)) {
        CanNm_MainFunction();
        n++;
    }
    return n;
}

static void receive(PduIdType rxPduId, uint8 nodeId, uint8 cbv, uint8 fill)
{
    uint8 data[8];
    PduInfoType info;

    memset(data, fill, sizeof(data));
    data[0] = nodeId;
    data[1] = cbv;
    info.SduDataPtr  = data;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength   = 8u;
    CanNm_RxIndication(rxPduId, &info);
}

static Det_LogEntryType last_det(void)
{
    Det_LogEntryType entry;

    memset(&entry, 0, sizeof(entry));
    (void)Det_GetLastEntry(&entry);
    return entry;
}

/* Request the network and run through Repeat Message into Normal Operation. */
static void to_normal_operation(void)
{
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u), T_REPEAT);
}

/* Passive start-up and run through Repeat Message into Ready Sleep. */
static void to_ready_sleep(void)
{
    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_OK);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_init_state(void)
{
    uint8 id = 0u;

    setup();
    UT_CHECK_EQ(state_of(NET), NM_STATE_BUS_SLEEP);            /* SWS_CanNm_00141 */
    UT_CHECK_EQ(mode_of(NET), NM_MODE_BUS_SLEEP);
    UT_CHECK_EQ(state_of(NET_OTHER), NM_STATE_BUS_SLEEP);
    tick(50u);
    UT_CHECK_EQ(tx_count, 0);                                   /* SWS_CanNm_00033 */
    UT_CHECK_EQ(nm_state_changes, 0);
    UT_CHECK_EQ(nm_bus_sleep, 0);                               /* not notified at initialisation */
    UT_CHECK_EQ(CanNm_GetLocalNodeIdentifier(NET, &id), E_OK);
    UT_CHECK_EQ(id, NODE_ID);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_active_startup(void)
{
    static const uint8 expected_first[8]  = { NODE_ID, CANNM_CBV_ACTIVE_WAKEUP, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

    setup();
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);

    /* Network Mode is entered at once in Repeat Message State (SWS_CanNm_00129, 00314) */
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(mode_of(NET), NM_MODE_NETWORK);
    UT_CHECK_EQ(nm_network_mode, 1);                            /* SWS_CanNm_00097 */
    UT_CHECK_EQ(nm_last_handle, NET);
    UT_CHECK_EQ(nm_state_changes, 1);
    UT_CHECK_EQ(nm_prev_state, NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(nm_cur_state, NM_STATE_REPEAT_MESSAGE);

    /* first NM PDU after the message cycle offset (SWS_CanNm_00005), then every cycle time */
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(tx_pdu_id, TX_PDU);
    UT_CHECK_EQ(tx_length, 8);
    UT_CHECK_MEM(tx_data, expected_first, 8);                   /* SWS_CanNm_00013, 00401, 00025 */
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
    UT_CHECK_EQ(tx_count, 3);

    /* Repeat Message State lasts CanNmRepeatMessageTime, then Normal Operation (SWS_CanNm_00102, 00103) */
    UT_CHECK_EQ(ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u), T_REPEAT - (T_OFFSET + 2u * T_CYCLE));
    UT_CHECK_EQ(nm_state_changes, 2);
    UT_CHECK_EQ(nm_prev_state, NM_STATE_REPEAT_MESSAGE);

    /* cyclic transmission continues unchanged in Normal Operation */
    UT_CHECK_EQ(ticks_until_tx(100u), (T_OFFSET + 3u * T_CYCLE) - T_REPEAT);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
    tick(200u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(nm_network_mode, 1);
    UT_CHECK_EQ(nm_prepare, 0);
    UT_CHECK_EQ(nm_tx_timeout, 0);

    /* the other channel is not affected */
    UT_CHECK_EQ(state_of(NET_OTHER), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_shutdown_sequence(void)
{
    setup();
    to_normal_operation();
    /* run until an NM PDU was sent and its confirmation was evaluated: NM-Timeout restarted */
    (void)ticks_until_tx(100u);
    tick(1u);

    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);          /* SWS_CanNm_00118 */
    {
        int sent = tx_count;

        /* Ready Sleep: no NM PDUs (SWS_CanNm_00108); NM-Timeout leads to Prepare Bus-Sleep (SWS_CanNm_00109) */
        UT_CHECK_EQ(ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u), T_TIMEOUT);
        UT_CHECK_EQ(tx_count, sent);
    }
    UT_CHECK_EQ(mode_of(NET), NM_MODE_PREPARE_BUS_SLEEP);
    UT_CHECK_EQ(nm_prepare, 1);                                 /* SWS_CanNm_00114 */
    UT_CHECK_EQ(nm_bus_sleep, 0);

    /* Bus-Sleep after CanNmWaitBusSleepTime (SWS_CanNm_00115, 00126) */
    UT_CHECK_EQ(ticks_until_state(NM_STATE_BUS_SLEEP, 100u), T_WAIT_SLEEP);
    UT_CHECK_EQ(mode_of(NET), NM_MODE_BUS_SLEEP);
    UT_CHECK_EQ(nm_bus_sleep, 1);
    UT_CHECK_EQ(nm_last_handle, NET);
    UT_CHECK_EQ(nm_cur_state, NM_STATE_BUS_SLEEP);
    tick(50u);
    UT_CHECK_EQ(nm_bus_sleep, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* a passive start-up afterwards does not carry the Active Wakeup Bit any more (SWS_CanNm_00402) */
    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_OK);
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_data[1], 0x00);
}

static void test_passive_startup(void)
{
    setup();
    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_OK);              /* SWS_CanNm_00128 */
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_network_mode, 1);
    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_NOT_OK);          /* SWS_CanNm_00147 */

    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(tx_data[1], 0x00);                              /* no active wake-up */

    /* network released: Ready Sleep after Repeat Message (SWS_CanNm_00106) */
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT - T_OFFSET);
    UT_CHECK_EQ(tx_count, 3);                                   /* at ticks 2, 7 and 12 */

    /* the last PDU (tick 12) was confirmed at tick 13, i.e. two ticks before Ready Sleep */
    UT_CHECK_EQ(ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u), T_TIMEOUT - 2u);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_BUS_SLEEP, 100u), T_WAIT_SLEEP);
    UT_CHECK_EQ(tx_count, 3);
}

static void test_request_and_release_in_network_mode(void)
{
    setup();
    to_ready_sleep();

    /* request in Ready Sleep: Normal Operation, transmission restarts immediately (SWS_CanNm_00110, 00006) */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
    UT_CHECK_EQ(nm_network_mode, 1);                            /* still the same Network Mode */

    /* release during Repeat Message takes effect when the state is left */
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT);
}

static void test_reception_keeps_network_awake(void)
{
    unsigned i;

    setup();
    to_ready_sleep();

    /* another node keeps sending: the NM-Timeout is restarted by every PDU (SWS_CanNm_00098) */
    receive(RX_PDU_A, 0x11u, 0x00u, 0xA5u);
    tick(1u);
    for (i = 0u; i < 10u; i++) {
        tick(T_TIMEOUT - 1u);
        receive(RX_PDU_A, 0x11u, 0x00u, 0xA5u);
        UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);
    }
    /* a PDU evaluated in the cycle in which the timer would expire still counts */
    tick(T_TIMEOUT - 1u);
    receive(RX_PDU_B, 0x11u, 0x00u, 0xA5u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);
    UT_CHECK_EQ(nm_pdu_rx, 12);                                 /* SWS_CanNm_00037 */
    UT_CHECK_EQ(tx_count, 3);                                   /* only the Repeat Message PDUs */

    UT_CHECK_EQ(ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u), T_TIMEOUT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_reception_in_bus_sleep(void)
{
    Det_LogEntryType entry;

    setup();
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    UT_CHECK_EQ(nm_start_ind, 0);                               /* evaluated by the main function */
    tick(1u);
    /* the upper layer decides about the wake-up (SWS_CanNm_00127, 00336) */
    UT_CHECK_EQ(nm_start_ind, 1);
    UT_CHECK_EQ(nm_last_handle, NET);
    UT_CHECK_EQ(state_of(NET), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(nm_network_mode, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    entry = last_det();
    UT_CHECK_EQ(entry.ModuleId, CANNM_MODULE_ID);
    UT_CHECK_EQ(entry.ErrorId, CANNM_E_NET_START_IND);
    tick(5u);
    UT_CHECK_EQ(nm_start_ind, 1);
}

static void test_restart_from_prepare_bus_sleep(void)
{
    setup();
    to_ready_sleep();
    (void)ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u);
    UT_CHECK_EQ(nm_prepare, 1);

    /* an NM PDU in Prepare Bus-Sleep restarts the Network Mode (SWS_CanNm_00124) */
    tick(3u);
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_network_mode, 2);
    UT_CHECK_EQ(nm_bus_sleep, 0);
    /* the Repeat Message State was entered in that cycle, the PDU follows after the offset */
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(tx_data[1], 0x00);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT - T_OFFSET);
    (void)ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u);

    /* a network request restarts it as active wake-up (SWS_CanNm_00123, 00401) */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_network_mode, 3);
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(tx_data[1], CANNM_CBV_ACTIVE_WAKEUP);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u), T_REPEAT - T_OFFSET);
}

static void test_immediate_restart(void)
{
    default_config();
    channel_cfg[0].ImmediateRestartEnabled = TRUE;
    start();
    to_ready_sleep();
    (void)ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u);

    /* SWS_CanNm_00122: one NM PDU at once, the cyclic transmission starts after the offset */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET - 1u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);

    /* not applied when the network is requested in Bus-Sleep Mode */
    default_config();
    channel_cfg[0].ImmediateRestartEnabled = TRUE;
    start();
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
}

static void test_immediate_transmissions(void)
{
    default_config();
    channel_cfg[0].ImmediateNmTransmissions = 3u;      /* cycle time 2 */
    start();

    /* SWS_CanNm_00334: first PDU as soon as possible, no offset, fast cycle */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(ticks_until_tx(100u), 2u);
    UT_CHECK_EQ(ticks_until_tx(100u), 2u);
    /* SWS_CanNm_00335: afterwards the normal message cycle */
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);

    /* a refused immediate request is repeated in the next main function and still counts */
    default_config();
    channel_cfg[0].ImmediateNmTransmissions = 3u;
    start();
    tx_fail_next = 2;
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 3u);
    UT_CHECK_EQ(ticks_until_tx(100u), 2u);
    UT_CHECK_EQ(ticks_until_tx(100u), 2u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);

    /* a passive start-up uses the offset (SWS_CanNm_00005) */
    default_config();
    channel_cfg[0].ImmediateNmTransmissions = 3u;
    start();
    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
}

static void test_network_timeout_error(void)
{
    Det_LogEntryType entry;

    setup();
    tx_auto_confirm = FALSE;                            /* PDUs are never confirmed, e.g. bus-off */
    channel_cfg[0].MsgTimeoutTime = 0u;                 /* no Tx supervision in this test         */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);

    /* SWS_CanNm_00101, 00193: timer restarted and error reported in Repeat Message State */
    tick(T_TIMEOUT - 1u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    tick(1u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    entry = last_det();
    UT_CHECK_EQ(entry.ErrorId, CANNM_E_NETWORK_TIMEOUT);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);

    /* SWS_CanNm_00117, 00194: the same in Normal Operation State */
    tick(T_TIMEOUT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 2);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
    tick(T_TIMEOUT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 3);
    UT_CHECK_EQ(nm_prepare, 0);

    /* received NM PDUs keep the timer from expiring */
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(T_TIMEOUT - 1u);
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(T_TIMEOUT - 1u);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 3);
}

static void test_tx_supervision(void)
{
    setup();
    tx_auto_confirm = FALSE;
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);

    /* no confirmation within CanNmMsgTimeoutTime (SWS_CanNm_00066) */
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    tick(T_MSG_TIMEOUT - 1u);
    UT_CHECK_EQ(nm_tx_timeout, 0);
    tick(1u);
    UT_CHECK_EQ(nm_tx_timeout, 1);
    UT_CHECK_EQ(nm_last_handle, NET);

    /* a confirmation in time stops the supervision */
    (void)ticks_until_tx(100u);
    CanNm_TxConfirmation(TX_CONF_PDU, E_OK);
    tick(T_MSG_TIMEOUT);
    UT_CHECK_EQ(nm_tx_timeout, 1);

    /* a negative confirmation is reported at once */
    (void)ticks_until_tx(100u);
    CanNm_TxConfirmation(TX_CONF_PDU, E_NOT_OK);
    tick(1u);
    UT_CHECK_EQ(nm_tx_timeout, 2);
    tick(T_MSG_TIMEOUT);
    UT_CHECK(nm_tx_timeout >= 2);
}

static void test_immediate_tx_confirmation(void)
{
    default_config();
    config.ImmediateTxConfEnabled = TRUE;
    start();
    tx_auto_confirm = FALSE;

    /* the request counts as confirmation: no time-out error, no Tx supervision (SWS_CanNm_00071, 00073) */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    tick(100u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(nm_tx_timeout, 0);

    /* a late negative confirmation is ignored */
    CanNm_TxConfirmation(TX_CONF_PDU, E_NOT_OK);
    tick(1u);
    UT_CHECK_EQ(nm_tx_timeout, 0);
}

static void test_repeat_message_request(void)
{
    setup();
    /* SWS_CanNm_00137: rejected outside Normal Operation / Ready Sleep */
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_NOT_OK);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_NOT_OK);
    (void)ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u);
    {
        int changes = nm_state_changes;

        /* SWS_CanNm_00120, 00121: Repeat Message State with the request bit in the CBV */
        UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_OK);
        UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
        UT_CHECK_EQ(nm_state_changes, changes + 1);
        UT_CHECK_EQ(nm_network_mode, 1);                        /* Network Mode was not left */
    }
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    UT_CHECK_EQ(tx_data[1], CANNM_CBV_ACTIVE_WAKEUP | CANNM_CBV_REPEAT_MESSAGE_REQUEST);

    /* SWS_CanNm_00107: the bit is cleared when the state is left */
    UT_CHECK_EQ(ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u), T_REPEAT - T_OFFSET);
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_data[1], CANNM_CBV_ACTIVE_WAKEUP);

    /* SWS_CanNm_00112: also from Ready Sleep */
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT);
}

static void test_repeat_message_bit_received(void)
{
    setup();
    to_normal_operation();

    /* SWS_CanNm_00119 and SWS_CanNm_00014 */
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_repeat_ind, 1);
    UT_CHECK_EQ(nm_last_handle, NET);
    /* the requester keeps sending the bit: indicated only once, state not restarted */
    tick(4u);
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(nm_repeat_ind, 1);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u), T_REPEAT - 5u);
    /* the own PDUs do not carry the request bit */
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_data[1] & CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0);

    /* SWS_CanNm_00111: from Ready Sleep, indicated again after the state was left */
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_repeat_ind, 2);

    /* node detection disabled: bit and service are ignored */
    default_config();
    channel_cfg[0].NodeDetectionEnabled = FALSE;
    start();
    to_normal_operation();
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(nm_repeat_ind, 0);
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_NOT_OK);
}

static void test_remote_sleep_indication(void)
{
    boolean remote = TRUE;

    setup();
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, &remote), E_NOT_OK);     /* SWS_CanNm_00154 */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, &remote), E_NOT_OK);
    (void)ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u);
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, &remote), E_OK);
    UT_CHECK_EQ(remote, FALSE);

    /* no NM PDU of another node for CanNmRemoteSleepIndTime (SWS_CanNm_00150) */
    tick(T_REMOTE_SLEEP - 1u);
    UT_CHECK_EQ(nm_remote_sleep, 0);
    tick(1u);
    UT_CHECK_EQ(nm_remote_sleep, 1);
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, &remote), E_OK);
    UT_CHECK_EQ(remote, TRUE);
    tick(50u);
    UT_CHECK_EQ(nm_remote_sleep, 1);

    /* a PDU of another node cancels it (SWS_CanNm_00151) and restarts the detection */
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(1u);
    UT_CHECK_EQ(nm_remote_cancel, 1);
    (void)CanNm_CheckRemoteSleepIndication(NET, &remote);
    UT_CHECK_EQ(remote, FALSE);
    tick(T_REMOTE_SLEEP - 1u);
    UT_CHECK_EQ(nm_remote_sleep, 1);
    tick(1u);
    UT_CHECK_EQ(nm_remote_sleep, 2);

    /* entering Repeat Message State cancels it as well (SWS_CanNm_00152) */
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(NET), E_OK);
    UT_CHECK_EQ(nm_remote_cancel, 2);

    /* periodic reception prevents the indication */
    (void)ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u);
    {
        unsigned i;

        for (i = 0u; i < 5u; i++) {
            tick(T_REMOTE_SLEEP - 1u);
            receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
        }
    }
    UT_CHECK_EQ(nm_remote_sleep, 2);

    /* feature disabled */
    default_config();
    config.RemoteSleepIndEnabled = FALSE;
    start();
    to_normal_operation();
    tick(100u);
    UT_CHECK_EQ(nm_remote_sleep, 0);
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, &remote), E_NOT_OK);
}

static void test_user_data_and_pdu_access(void)
{
    static const uint8 user_tx[6] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 };
    static const uint8 expected_tx[8] = { NODE_ID, CANNM_CBV_ACTIVE_WAKEUP, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06 };
    static const uint8 expected_rx[8] = { 0x77, 0x00, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xC3 };
    uint8 buffer[8];
    uint8 id = 0u;

    setup();
    UT_CHECK_EQ(CanNm_SetUserData(NET, user_tx), E_OK);         /* SWS_CanNm_00159 */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    (void)ticks_until_tx(100u);
    UT_CHECK_MEM(tx_data, expected_tx, 8);

    receive(RX_PDU_B, 0x77u, 0x00u, 0xC3u);
    memset(buffer, 0, sizeof(buffer));
    UT_CHECK_EQ(CanNm_GetPduData(NET, buffer), E_OK);           /* SWS_CanNm_00138 */
    UT_CHECK_MEM(buffer, expected_rx, 8);
    memset(buffer, 0, sizeof(buffer));
    UT_CHECK_EQ(CanNm_GetUserData(NET, buffer), E_OK);          /* SWS_CanNm_00160 */
    UT_CHECK_MEM(buffer, &expected_rx[2], 6);
    UT_CHECK_EQ(buffer[6], 0);                                  /* only the user data bytes are written */
    UT_CHECK_EQ(CanNm_GetNodeIdentifier(NET, &id), E_OK);       /* SWS_CanNm_00132 */
    UT_CHECK_EQ(id, 0x77);

    /* user data disabled */
    default_config();
    config.UserDataEnabled = FALSE;
    start();
    UT_CHECK_EQ(CanNm_SetUserData(NET, user_tx), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetUserData(NET, buffer), E_NOT_OK);
}

static void test_pdu_layout_without_system_bytes(void)
{
    static const uint8 user_tx[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
    uint8 id;

    default_config();
    channel_cfg[0].NidPosition = CANNM_PDU_OFF;
    channel_cfg[0].CbvPosition = CANNM_PDU_OFF;
    channel_cfg[0].PduLength   = 4u;
    start();
    UT_CHECK_EQ(CanNm_SetUserData(NET, user_tx), E_OK);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_length, 4);
    UT_CHECK_MEM(tx_data, user_tx, 4);                          /* SWS_CanNm_00074, 00075 */
    UT_CHECK_EQ(CanNm_GetNodeIdentifier(NET, &id), E_NOT_OK);

    /* a received byte 1 is user data here, not a control bit vector */
    (void)ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u);
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);

    /* CBV in byte 0, node identifier in byte 1 */
    default_config();
    channel_cfg[0].NidPosition = CANNM_PDU_BYTE_1;
    channel_cfg[0].CbvPosition = CANNM_PDU_BYTE_0;
    start();
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_data[0], CANNM_CBV_ACTIVE_WAKEUP);
    UT_CHECK_EQ(tx_data[1], NODE_ID);
}

static void test_communication_control(void)
{
    setup();
    UT_CHECK_EQ(CanNm_DisableCommunication(NET), E_NOT_OK);     /* SWS_CanNm_00172 */
    UT_CHECK_EQ(CanNm_EnableCommunication(NET), E_NOT_OK);      /* SWS_CanNm_00295 */
    to_normal_operation();
    UT_CHECK_EQ(CanNm_EnableCommunication(NET), E_NOT_OK);      /* SWS_CanNm_00177 */

    UT_CHECK_EQ(CanNm_DisableCommunication(NET), E_OK);         /* SWS_CanNm_00170 */
    {
        int sent = tx_count;

        /* no NM PDUs (SWS_CanNm_00173), NM-Timeout and remote sleep detection stopped (SWS_CanNm_00174, 00175) */
        tick(100u);
        UT_CHECK_EQ(tx_count, sent);
        UT_CHECK_EQ(state_of(NET), NM_STATE_NORMAL_OPERATION);
        UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
        UT_CHECK_EQ(nm_remote_sleep, 0);
        UT_CHECK_EQ(CanNm_RequestBusSynchronization(NET), E_NOT_OK);   /* SWS_CanNm_00181 */

        /* released while disabled: the node stays awake */
        UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
        tick(100u);
        UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);
        UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);

        UT_CHECK_EQ(CanNm_EnableCommunication(NET), E_OK);      /* SWS_CanNm_00176 */
        UT_CHECK_EQ(ticks_until_tx(100u), 1u);                  /* SWS_CanNm_00178 */
        UT_CHECK_EQ(tx_count, sent + 1);
    }
    /* the NM-Timeout runs again (SWS_CanNm_00179); the confirmation of the PDU
     * just sent restarts it in the first cycle after the release */
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_OK);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u), T_TIMEOUT + 1u);

    /* feature disabled */
    default_config();
    config.ComControlEnabled = FALSE;
    start();
    to_normal_operation();
    UT_CHECK_EQ(CanNm_DisableCommunication(NET), E_NOT_OK);
}

static void test_bus_synchronization_and_sleep_ready_bit(void)
{
    setup();
    UT_CHECK_EQ(CanNm_RequestBusSynchronization(NET), E_NOT_OK);   /* SWS_CanNm_00187 */
    to_normal_operation();
    (void)ticks_until_tx(100u);

    /* SWS_CanNm_00130: one additional NM PDU, the cycle is not shifted */
    UT_CHECK_EQ(CanNm_RequestBusSynchronization(NET), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE - 1u);

    /* SWS_CanNm_00342: the coordinator sleep ready bit triggers a single PDU */
    UT_CHECK_EQ(CanNm_SetSleepReadyBit(NET, TRUE), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(tx_data[1], CANNM_CBV_ACTIVE_WAKEUP | CANNM_CBV_NM_COORDINATOR_SLEEP_READY);
    UT_CHECK_EQ(CanNm_SetSleepReadyBit(NET, FALSE), E_OK);
    UT_CHECK_EQ(ticks_until_tx(100u), 1u);
    UT_CHECK_EQ(tx_data[1], CANNM_CBV_ACTIVE_WAKEUP);

    default_config();
    config.BusSynchronizationEnabled = FALSE;
    config.CoordinatorSyncSupport    = FALSE;
    start();
    to_normal_operation();
    UT_CHECK_EQ(CanNm_RequestBusSynchronization(NET), E_NOT_OK);
    UT_CHECK_EQ(CanNm_SetSleepReadyBit(NET, TRUE), E_NOT_OK);
}

static void test_bus_load_reduction(void)
{
    default_config();
    channel_cfg[0].BusLoadReductionActive = TRUE;
    start();
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);

    /* not applied in Repeat Message State (SWS_CanNm_00156) */
    UT_CHECK_EQ(ticks_until_tx(100u), T_OFFSET);
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);

    /* Normal Operation: a received NM PDU reloads the cycle with the reduced time (SWS_CanNm_00157, 00069) */
    (void)ticks_until_state(NM_STATE_NORMAL_OPERATION, 100u);
    (void)ticks_until_tx(100u);
    tick(1u);
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(1u);                                           /* reception evaluated: timer = reduced time */
    UT_CHECK_EQ(ticks_until_tx(100u), T_REDUCED);
    /* own transmission: normal cycle time again */
    UT_CHECK_EQ(ticks_until_tx(100u), T_CYCLE);
}

static void test_stay_in_prepare_bus_sleep(void)
{
    default_config();
    channel_cfg[0].StayInPbsEnabled = TRUE;
    start();
    to_ready_sleep();
    (void)ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u);
    tick(500u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_PREPARE_BUS_SLEEP);
    UT_CHECK_EQ(nm_bus_sleep, 0);
    /* a restart still is possible */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
}

static void test_passive_mode(void)
{
    static const uint8 user_tx[6] = { 0u };

    default_config();
    config.PassiveModeEnabled = TRUE;
    start();

    /* SWS_CanNm_00072, 00161: the node only listens */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_NOT_OK);
    UT_CHECK_EQ(CanNm_NetworkRelease(NET), E_NOT_OK);
    UT_CHECK_EQ(CanNm_SetUserData(NET, user_tx), E_NOT_OK);
    UT_CHECK_EQ(state_of(NET), NM_STATE_BUS_SLEEP);

    UT_CHECK_EQ(CanNm_PassiveStartUp(NET), E_OK);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_READY_SLEEP, 100u), T_REPEAT);
    UT_CHECK_EQ(CanNm_DisableCommunication(NET), E_NOT_OK);
    UT_CHECK_EQ(CanNm_RequestBusSynchronization(NET), E_NOT_OK);

    /* kept awake by the other nodes only */
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(T_TIMEOUT);
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(T_TIMEOUT);
    UT_CHECK_EQ(state_of(NET), NM_STATE_READY_SLEEP);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_PREPARE_BUS_SLEEP, 100u), 1u);
    UT_CHECK_EQ(ticks_until_state(NM_STATE_BUS_SLEEP, 100u), T_WAIT_SLEEP);
    UT_CHECK_EQ(nm_prepare, 1);
    UT_CHECK_EQ(nm_bus_sleep, 1);
    UT_CHECK_EQ(tx_count, 0);
    UT_CHECK_EQ(nm_tx_timeout, 0);
}

static void test_notifications_can_be_disabled(void)
{
    default_config();
    config.StateChangeIndEnabled  = FALSE;
    config.PduRxIndicationEnabled = FALSE;
    channel_cfg[0].RepeatMsgIndEnabled = FALSE;
    start();
    to_normal_operation();
    receive(RX_PDU_A, 0x11u, CANNM_CBV_REPEAT_MESSAGE_REQUEST, 0x00u);
    tick(1u);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(nm_state_changes, 0);
    UT_CHECK_EQ(nm_pdu_rx, 0);
    UT_CHECK_EQ(nm_repeat_ind, 0);
    UT_CHECK_EQ(nm_network_mode, 1);                    /* mode callbacks are always given */
}

static void test_second_channel_is_independent(void)
{
    setup();
    UT_CHECK_EQ(CanNm_NetworkRequest(NET_OTHER), E_OK);
    UT_CHECK_EQ(state_of(NET_OTHER), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(state_of(NET), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(nm_last_handle, NET_OTHER);
    (void)ticks_until_tx(100u);
    UT_CHECK_EQ(tx_pdu_id, 11u);

    /* reception is assigned by the Rx PDU handle */
    receive(RX_PDU_A, 0x11u, 0x00u, 0x00u);
    tick(1u);
    UT_CHECK_EQ(nm_start_ind, 1);
    UT_CHECK_EQ(nm_last_handle, NET);
    receive(RX_PDU_OTHER, 0x12u, 0x00u, 0x00u);
    tick(1u);
    UT_CHECK_EQ(nm_start_ind, 1);
    UT_CHECK_EQ(nm_pdu_rx, 2);
}

static void test_development_errors(void)
{
    uint8 buffer[8];
    Nm_StateType state;
    Nm_ModeType mode;
    boolean flag;
    PduInfoType info;
    Std_VersionInfoType version;

    /* not initialised */
    reset_stubs();
    CanNm_Init(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_INIT);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_PARAM_POINTER);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_NETWORK_REQUEST);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_UNINIT);
    UT_CHECK_EQ(CanNm_GetState(NET, &state, &mode), E_NOT_OK);
    info.SduDataPtr = buffer;
    info.MetaDataPtr = NULL_PTR;
    info.SduLength = 8u;
    CanNm_RxIndication(RX_PDU_A, &info);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_RX_INDICATION);
    CanNm_TxConfirmation(TX_CONF_PDU, E_OK);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_TX_CONFIRMATION);
    CanNm_DeInit();
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_DEINIT);
    {
        uint32 before = Det_GetCount(DET_KIND_DEVELOPMENT);
        CanNm_MainFunction();
        UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), before);
    }

    /* invalid channel, NULL pointers, unknown PDUs */
    setup();
    UT_CHECK_EQ(CanNm_PassiveStartUp(99u), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_PASSIVE_START_UP);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INVALID_CHANNEL);
    UT_CHECK_EQ(CanNm_NetworkRelease(99u), E_NOT_OK);
    UT_CHECK_EQ(CanNm_RepeatMessageRequest(99u), E_NOT_OK);
    UT_CHECK_EQ(CanNm_SetUserData(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_PARAM_POINTER);
    UT_CHECK_EQ(CanNm_GetUserData(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetPduData(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetNodeIdentifier(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetLocalNodeIdentifier(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetState(NET, NULL_PTR, &mode), E_NOT_OK);
    UT_CHECK_EQ(CanNm_GetState(NET, &state, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(CanNm_CheckRemoteSleepIndication(NET, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_CHECK_REMOTE_SLEEP_INDICATION);
    (void)flag;

    CanNm_RxIndication(99u, &info);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INVALID_PDUID);
    CanNm_RxIndication(RX_PDU_A, NULL_PTR);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_PARAM_POINTER);
    CanNm_TxConfirmation(99u, E_OK);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_TX_CONFIRMATION);
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INVALID_PDUID);
    tick(2u);
    UT_CHECK_EQ(nm_start_ind, 0);

    CanNm_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, CANNM_SID_GET_VERSION_INFO);
    CanNm_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, CANNM_MODULE_ID);

    /* de-initialisation only in Bus-Sleep Mode */
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_OK);
    CanNm_DeInit();
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_NOT_IN_BUS_SLEEP);
    UT_CHECK_EQ(state_of(NET), NM_STATE_REPEAT_MESSAGE);

    setup();
    CanNm_DeInit();
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_NOT_OK);
}

static void test_init_rejects_invalid_configuration(void)
{
    default_config();
    channel_cfg[0].PduLength = 9u;                      /* > CANNM_MAX_PDU_LENGTH */
    start();
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INIT_FAILED);
    UT_CHECK_EQ(CanNm_NetworkRequest(NET), E_NOT_OK);

    default_config();
    channel_cfg[0].PduLength = 1u;                      /* shorter than the system bytes */
    start();
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INIT_FAILED);

    default_config();
    channel_cfg[0].CbvPosition = CANNM_PDU_BYTE_0;      /* same position as the node identifier */
    start();
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INIT_FAILED);

    default_config();
    config.NumChannels = 3u;                            /* > CANNM_MAX_CHANNELS */
    start();
    UT_CHECK_EQ(last_det().ErrorId, CANNM_E_INIT_FAILED);
}

static void test_bus_nm_api_table(void)
{
    Nm_StateType state = NM_STATE_UNINIT;
    Nm_ModeType mode = NM_MODE_BUS_SLEEP;

    setup();
    UT_CHECK(CanNm_BusNmApi.NetworkRequest == CanNm_NetworkRequest);
    UT_CHECK(CanNm_BusNmApi.PassiveStartUp == CanNm_PassiveStartUp);
    UT_CHECK_EQ(CanNm_BusNmApi.NetworkRequest(NET), E_OK);
    UT_CHECK_EQ(CanNm_BusNmApi.GetState(NET, &state, &mode), E_OK);
    UT_CHECK_EQ(state, NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(mode, NM_MODE_NETWORK);
}

int main(void)
{
    UT_RUN(test_init_state);
    UT_RUN(test_active_startup);
    UT_RUN(test_shutdown_sequence);
    UT_RUN(test_passive_startup);
    UT_RUN(test_request_and_release_in_network_mode);
    UT_RUN(test_reception_keeps_network_awake);
    UT_RUN(test_reception_in_bus_sleep);
    UT_RUN(test_restart_from_prepare_bus_sleep);
    UT_RUN(test_immediate_restart);
    UT_RUN(test_immediate_transmissions);
    UT_RUN(test_network_timeout_error);
    UT_RUN(test_tx_supervision);
    UT_RUN(test_immediate_tx_confirmation);
    UT_RUN(test_repeat_message_request);
    UT_RUN(test_repeat_message_bit_received);
    UT_RUN(test_remote_sleep_indication);
    UT_RUN(test_user_data_and_pdu_access);
    UT_RUN(test_pdu_layout_without_system_bytes);
    UT_RUN(test_communication_control);
    UT_RUN(test_bus_synchronization_and_sleep_ready_bit);
    UT_RUN(test_bus_load_reduction);
    UT_RUN(test_stay_in_prepare_bus_sleep);
    UT_RUN(test_passive_mode);
    UT_RUN(test_notifications_can_be_disabled);
    UT_RUN(test_second_channel_is_independent);
    UT_RUN(test_development_errors);
    UT_RUN(test_init_rejects_invalid_configuration);
    UT_RUN(test_bus_nm_api_table);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
