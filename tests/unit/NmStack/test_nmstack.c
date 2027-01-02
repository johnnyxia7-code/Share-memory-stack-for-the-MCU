/**
 * @file    test_nmstack.c
 * @brief   ComM + CanSM + Nm + CanNm working together on one CAN network.
 *
 * The CanIf (with a simulated controller), BswM, Dcm and Dem are stubbed.  One
 * call of cycle() is one 10 ms period of the BSW task:
 * CanSM_MainFunction, CanNm_MainFunction, Nm_MainFunction, ComM_MainFunction.
 */
#include "NmStack_Cfg.h"
#include "CanIf.h"
#include "BswM_ComM.h"
#include "BswM_CanSM.h"
#include "BswM_Nm.h"
#include "Dcm_Cbk.h"
#include "Dem.h"
#include "Det.h"
#include "utest.h"

/* ------------------------------------------------------------------------- */
/* Simulated CanIf / CAN controller                                           */
/* ------------------------------------------------------------------------- */
static Can_ControllerStateType can_mode;
static CanIf_PduModeType       can_pdu_mode;
static boolean                 can_confirm;         /* frames are acknowledged on the bus */
static int                     can_start_requests;
static int                     can_stop_requests;
static int                     can_sleep_requests;
static int                     nm_frames;           /* NM PDUs that went onto the bus */
static int                     nm_frames_refused;   /* transmit requests while offline */
static uint8                   nm_frame[8];

Std_ReturnType CanIf_SetControllerMode(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;

    switch (ControllerMode) {
    case CAN_CS_STARTED:
        if (can_mode != CAN_CS_STOPPED) {
            retVal = E_NOT_OK;                        /* only possible from STOPPED */
            retDone = TRUE;
        } else {
            can_start_requests++;
        }
        break;
    case CAN_CS_STOPPED:
        can_stop_requests++;
        can_pdu_mode = CANIF_TX_OFFLINE;
        break;
    default:
        if (can_mode == CAN_CS_STARTED) {
            retVal = E_NOT_OK;
            retDone = TRUE;
        } else {
            can_sleep_requests++;
            can_pdu_mode = CANIF_OFFLINE;
        }
        break;
    }
    if (retDone == FALSE) {
        can_mode = ControllerMode;
        CanSM_ControllerModeIndication(ControllerId, ControllerMode);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanIf_GetControllerMode(uint8 ControllerId, Can_ControllerStateType* ControllerModePtr)
{
    (void)ControllerId;
    *ControllerModePtr = can_mode;
    return E_OK;
}

Std_ReturnType CanIf_SetPduMode(uint8 ControllerId, CanIf_PduModeType PduModeRequest)
{
    Std_ReturnType retVal;
    (void)ControllerId;
    if (can_mode != CAN_CS_STARTED) {
        retVal = E_NOT_OK;
    } else {
        can_pdu_mode = PduModeRequest;
        retVal = E_OK;
    }

    return retVal;
}

CanIf_NotifStatusType CanIf_GetTxConfirmationState(uint8 ControllerId)
{
    (void)ControllerId;
    return CANIF_NO_NOTIFICATION;
}

Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr)
{
    Std_ReturnType retVal;

    if ((TxPduId != NMSTACK_CANIF_TX_NM_PDU) || (can_mode != CAN_CS_STARTED) || (can_pdu_mode != CANIF_ONLINE)) {
        nm_frames_refused++;
        retVal = E_NOT_OK;
    } else {
        nm_frames++;
        memcpy(nm_frame, PduInfoPtr->SduDataPtr, 8u);
        if (can_confirm == TRUE) {
            CanNm_TxConfirmation(NMSTACK_CANNM_TX_CONFIRMATION, E_OK);
        }
        retVal = E_OK;
    }

    return retVal;
}

/* An NM PDU of another node arrives (only seen while the controller receives). */
static void remote_nm_pdu(uint8 nodeId, uint8 cbv)
{
    uint8 data[8] = { 0u };
    PduInfoType info;

    if ((can_mode == CAN_CS_STARTED) && (can_pdu_mode != CANIF_OFFLINE)) {
        data[0] = nodeId;
        data[1] = cbv;
        info.SduDataPtr  = data;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = 8u;
        CanNm_RxIndication(NMSTACK_CANNM_RX_PDU, &info);
    }
}

static void can_bus_off(void)
{
    can_mode     = CAN_CS_STOPPED;
    can_pdu_mode = CANIF_TX_OFFLINE;
    CanSM_ControllerBusOff(NMSTACK_CAN_CONTROLLER);
}

/* ------------------------------------------------------------------------- */
/* Stubbed BswM, Dcm, Dem, application                                        */
/* ------------------------------------------------------------------------- */
static int                        bswm_comm_count;
static ComM_ModeType              bswm_comm_mode;
static int                        bswm_cansm_count;
static CanSM_BswMCurrentStateType bswm_cansm_state;
static int                        bswm_bus_off_count;
static int                        dcm_full, dcm_silent, dcm_nocom;
static int                        dem_prefailed, dem_passed;
static int                        user_notifications;
static ComM_ModeType              user_mode;

void BswM_ComM_CurrentMode(NetworkHandleType Network, ComM_ModeType RequestedMode)
{
    (void)Network;
    bswm_comm_count++;
    bswm_comm_mode = RequestedMode;
}

void BswM_ComM_InitiateReset(void) { }

void BswM_CanSM_CurrentState(NetworkHandleType Network, CanSM_BswMCurrentStateType CurrentState)
{
    (void)Network;
    bswm_cansm_count++;
    bswm_cansm_state = CurrentState;
    if (CurrentState == CANSM_BSWM_BUS_OFF) {
        bswm_bus_off_count++;
    }
}

void BswM_Nm_CarWakeUpIndication(NetworkHandleType Network) { (void)Network; }

void Dcm_ComM_NoComModeEntered(uint8 NetworkId)     { (void)NetworkId; dcm_nocom++; }
void Dcm_ComM_SilentComModeEntered(uint8 NetworkId) { (void)NetworkId; dcm_silent++; }
void Dcm_ComM_FullComModeEntered(uint8 NetworkId)   { (void)NetworkId; dcm_full++; }

Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus)
{
    if (EventId == NMSTACK_DEM_EVENT_BUS_OFF) {
        if (EventStatus == DEM_EVENT_STATUS_PREFAILED) {
            dem_prefailed++;
        } else if (EventStatus == DEM_EVENT_STATUS_PASSED) {
            dem_passed++;
        } else {
            /* not used by the CanSM */
        }
    }
    return E_OK;
}

void NmStack_UserModeNotification(ComM_UserHandleType User, ComM_ModeType ComMode)
{
    (void)User;
    user_notifications++;
    user_mode = ComMode;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static void cycle(unsigned count)
{
    unsigned i;

    for (i = 0u; i < count; i++) {
        CanSM_MainFunction();
        CanNm_MainFunction();
        Nm_MainFunction();
        ComM_MainFunction(NMSTACK_NETWORK);
    }
}

static ComM_StateType comm_state(void)
{
    ComM_StateType state = 0xFFu;

    (void)ComM_GetState(NMSTACK_NETWORK, &state);
    return state;
}

static Nm_StateType nm_state(void)
{
    Nm_StateType state = NM_STATE_UNINIT;
    Nm_ModeType mode;

    (void)Nm_GetState(NMSTACK_NETWORK, &state, &mode);
    return state;
}

static ComM_ModeType current_mode(void)
{
    ComM_ModeType mode = 0xFFu;

    (void)ComM_GetCurrentComMode(NMSTACK_USER_APPLICATION, &mode);
    return mode;
}

/* Cycles until the application user was told the given mode (limit: max). */
static unsigned cycles_until_user_mode(ComM_ModeType mode, unsigned max)
{
    unsigned n = 0u;

    while ((user_mode != mode) && (n < max)) {
        cycle(1u);
        n++;
    }
    return n;
}

static unsigned cycles_until_nm_state(Nm_StateType state, unsigned max)
{
    unsigned n = 0u;

    while ((nm_state() != state) && (n < max)) {
        cycle(1u);
        n++;
    }
    return n;
}

static unsigned cycles_until_comm_state(ComM_StateType state, unsigned max)
{
    unsigned n = 0u;

    while ((comm_state() != state) && (n < max)) {
        cycle(1u);
        n++;
    }
    return n;
}

/* Start-up of the modules as done by EcuM / BswM. */
static void init_modules(void)
{
    Det_Init(NULL_PTR);
    can_mode           = CAN_CS_STOPPED;
    can_pdu_mode       = CANIF_OFFLINE;
    can_confirm        = TRUE;
    can_start_requests = can_stop_requests = can_sleep_requests = 0;
    nm_frames = nm_frames_refused = 0;
    memset(nm_frame, 0, sizeof(nm_frame));
    bswm_comm_count = bswm_cansm_count = bswm_bus_off_count = 0;
    bswm_comm_mode   = COMM_NO_COMMUNICATION;
    bswm_cansm_state = CANSM_BSWM_NO_COMMUNICATION;
    dcm_full = dcm_silent = dcm_nocom = 0;
    dem_prefailed = dem_passed = 0;
    user_notifications = 0;
    user_mode = COMM_NO_COMMUNICATION;

    CanSM_Init(&CanSM_Config);
    CanNm_Init(&CanNm_Config);
    Nm_Init(&Nm_Config);
    ComM_Init(&ComM_Config);
    ComM_CommunicationAllowed(NMSTACK_NETWORK, TRUE);
}

static void setup(void)
{
    init_modules();
    cycle(2u);
}

/* The application requests the bus and the network runs in Normal Operation. */
static void network_up(void)
{
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_FULL_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_nm_state(NM_STATE_NORMAL_OPERATION, 500u) < 500u);
    UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_startup_leaves_the_bus_asleep(void)
{
    setup();
    cycle(300u);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(nm_state(), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(can_mode, CAN_CS_SLEEP);
    UT_CHECK_EQ(current_mode(), COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(nm_frames, 0);
    UT_CHECK_EQ(nm_frames_refused, 0);
    UT_CHECK_EQ(user_notifications, 0);
    UT_CHECK_EQ(bswm_comm_count, 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_user_request_starts_the_network(void)
{
    static const uint8 expected[8] = { NMSTACK_NODE_ID, CANNM_CBV_ACTIVE_WAKEUP, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    int frames;

    setup();
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_FULL_COMMUNICATION), E_OK);

    /* ComM -> CanSM (controller started, PDU mode online) and ComM -> Nm -> CanNm (Repeat Message) */
    UT_CHECK(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 10u) <= 2u);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
    UT_CHECK_EQ(current_mode(), COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(bswm_comm_mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(bswm_cansm_state, CANSM_BSWM_FULL_COMMUNICATION);
    UT_CHECK_EQ(dcm_full, 1);
    UT_CHECK_EQ(user_notifications, 1);

    /* three immediate NM PDUs announce the active wake-up, none of them was lost */
    cycle(10u);
    UT_CHECK_EQ(nm_frames, 3);
    UT_CHECK_EQ(nm_frames_refused, 0);
    UT_CHECK_MEM(nm_frame, expected, 8);

    /* Repeat Message -> Normal Operation, NM PDUs once per message cycle */
    UT_CHECK(cycles_until_nm_state(NM_STATE_NORMAL_OPERATION, 500u) <= NMSTACK_NM_REPEAT_MESSAGE);
    frames = nm_frames;
    cycle(10u * NMSTACK_NM_MSG_CYCLE);
    UT_CHECK_EQ(nm_frames, frames + 10);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_NORMAL_OPERATION);

    /* bus-off check passed, nothing else happened */
    UT_CHECK_EQ(dem_passed, 1);
    UT_CHECK_EQ(dem_prefailed, 0);
    UT_CHECK_EQ(can_start_requests, 1);
    UT_CHECK_EQ(user_notifications, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_release_shuts_the_network_down(void)
{
    int frames;
    unsigned n;

    setup();
    network_up();
    frames = nm_frames;

    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    cycle(1u);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_state(), NM_STATE_READY_SLEEP);

    /* Ready Sleep: no more NM PDUs; after the NM-Timeout Prepare Bus-Sleep -> silent communication */
    n = cycles_until_user_mode(COMM_SILENT_COMMUNICATION, 500u);
    UT_CHECK(n <= (NMSTACK_NM_TIMEOUT + 3u));
    UT_CHECK(n >= (NMSTACK_NM_TIMEOUT - NMSTACK_NM_MSG_CYCLE));
    UT_CHECK_EQ(nm_frames, frames);
    UT_CHECK_EQ(nm_state(), NM_STATE_PREPARE_BUS_SLEEP);
    UT_CHECK_EQ(comm_state(), COMM_SILENT_COM);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);              /* still listening */
    UT_CHECK_EQ(can_pdu_mode, CANIF_TX_OFFLINE);
    UT_CHECK_EQ(bswm_cansm_state, CANSM_BSWM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(dcm_silent, 1);

    /* Bus-Sleep after the wait time -> no communication, controller asleep */
    n = cycles_until_user_mode(COMM_NO_COMMUNICATION, 500u);
    UT_CHECK(n <= (NMSTACK_NM_WAIT_BUS_SLEEP + 3u));
    UT_CHECK(n >= (NMSTACK_NM_WAIT_BUS_SLEEP - 3u));
    UT_CHECK_EQ(nm_state(), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(can_mode, CAN_CS_SLEEP);
    UT_CHECK_EQ(current_mode(), COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(bswm_comm_mode, COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(bswm_cansm_state, CANSM_BSWM_NO_COMMUNICATION);
    UT_CHECK_EQ(dcm_nocom, 1);
    UT_CHECK_EQ(user_notifications, 3);                 /* full, silent, no communication */

    cycle(300u);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(nm_frames, frames);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);

    /* and the network can be started again */
    network_up();
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    UT_CHECK_EQ(user_notifications, 4);
}

static void test_second_user_keeps_the_network_up(void)
{
    setup();
    network_up();
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_GATEWAY, COMM_FULL_COMMUNICATION), E_OK);
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    cycle(500u);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);

    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_GATEWAY, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 500u) < 500u);
}

static void test_remote_node_keeps_the_bus_awake(void)
{
    setup();
    network_up();
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    cycle(1u);
    UT_REQUIRE_EQ(nm_state(), NM_STATE_READY_SLEEP);

    /* another node still needs the bus: this node stays in Ready Sleep without sending */
    {
        unsigned i;
        int frames = nm_frames;

        for (i = 0u; i < 20u; i++) {
            cycle(NMSTACK_NM_MSG_CYCLE);
            remote_nm_pdu(0x35u, 0x00u);
        }
        UT_CHECK_EQ(nm_state(), NM_STATE_READY_SLEEP);
        UT_CHECK_EQ(comm_state(), COMM_FULL_COM_READY_SLEEP);
        UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);
        UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
        UT_CHECK_EQ(nm_frames, frames);
    }

    /* the other node stops as well: coordinated shutdown */
    UT_CHECK(cycles_until_user_mode(COMM_SILENT_COMMUNICATION, 500u) <= (NMSTACK_NM_TIMEOUT + 3u));

    /* it changes its mind during Prepare Bus-Sleep: back to Network Mode, ready to sleep */
    cycle(10u);
    remote_nm_pdu(0x35u, 0x00u);
    cycle(3u);
    UT_CHECK_EQ(nm_state(), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);

    /* nobody needs the bus any more */
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);
    UT_CHECK_EQ(can_mode, CAN_CS_SLEEP);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_passive_wakeup_by_ecum(void)
{
    unsigned i;

    setup();

    /* EcuM validated a wake-up on the CAN channel */
    ComM_EcuM_WakeUpIndication(NMSTACK_NETWORK);
    UT_CHECK(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 10u) <= 2u);
    UT_CHECK_EQ(nm_state(), NM_STATE_REPEAT_MESSAGE);
    cycle(10u);
    UT_CHECK(nm_frames >= 1);
    UT_CHECK_EQ(nm_frame[1], 0x00);                     /* passive start-up: no Active Wakeup Bit */

    /* no local request: Ready Sleep after Repeat Message, awake as long as the remote node sends */
    for (i = 0u; i < 10u; i++) {
        cycle(NMSTACK_NM_MSG_CYCLE);
        remote_nm_pdu(0x35u, 0x00u);
    }
    UT_CHECK_EQ(nm_state(), NM_STATE_READY_SLEEP);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_READY_SLEEP);

    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_wakeup_validation_and_network_start_indication(void)
{
    Det_LogEntryType entry;

    setup();

    /* EcuM starts the wake-up source for validation: the controller listens */
    UT_CHECK_EQ(CanSM_StartWakeupSource(NMSTACK_NETWORK), E_OK);
    cycle(2u);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);

    /* an NM PDU in Bus-Sleep Mode: CanNm -> Nm -> ComM, which starts the channel passively */
    remote_nm_pdu(0x35u, 0x00u);
    UT_CHECK(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 10u) <= 3u);
    UT_CHECK_EQ(nm_state(), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    memset(&entry, 0, sizeof(entry));
    (void)Det_GetLastEntry(&entry);
    UT_CHECK_EQ(entry.ModuleId, CANNM_MODULE_ID);
    UT_CHECK_EQ(entry.ErrorId, CANNM_E_NET_START_IND);

    UT_CHECK(cycles_until_comm_state(COMM_FULL_COM_READY_SLEEP, 10u) < 10u);
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);
}

static void test_bus_off_recovery(void)
{
    setup();
    network_up();
    cycle(NMSTACK_BOR_TIME_TX_ENSURED);
    UT_CHECK_EQ(dem_passed, 1);

    can_bus_off();
    cycle(1u);
    /* CanSM: bus-off reported, Tx off, controller restarted; ComM tells BswM, Dcm and the user "silent" */
    UT_CHECK_EQ(bswm_bus_off_count, 1);
    UT_CHECK_EQ(dem_prefailed, 1);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    UT_CHECK_EQ(can_pdu_mode, CANIF_TX_OFFLINE);
    UT_CHECK_EQ(user_mode, COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(bswm_comm_mode, COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(dcm_silent, 1);
    UT_CHECK_EQ(current_mode(), COMM_SILENT_COMMUNICATION);
    /* the request of the user is untouched */
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_NORMAL_OPERATION);

    /* Tx is switched on again after the level 1 recovery time */
    UT_CHECK_EQ(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 500u), NMSTACK_BOR_TIME_L1);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
    UT_CHECK_EQ(bswm_cansm_state, CANSM_BSWM_FULL_COMMUNICATION);
    UT_CHECK_EQ(dcm_full, 2);

    /* NM PDUs flow again and the event heals */
    {
        int frames = nm_frames;

        cycle(3u * NMSTACK_NM_MSG_CYCLE);
        UT_CHECK(nm_frames >= (frames + 2));
    }
    UT_CHECK_EQ(dem_passed, 2);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_shutdown_request_during_bus_off(void)
{
    setup();
    network_up();
    can_bus_off();
    cycle(2u);
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);
    UT_CHECK_EQ(can_mode, CAN_CS_SLEEP);
    UT_CHECK_EQ(nm_state(), NM_STATE_BUS_SLEEP);
    UT_CHECK_EQ(comm_state(), COMM_NO_COM_NO_PENDING_REQUEST);
}

static void test_missing_tx_confirmation_restarts_the_controller(void)
{
    setup();
    can_confirm = FALSE;                                /* nobody acknowledges the NM PDUs */
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_FULL_COMMUNICATION), E_OK);
    cycle(5u);
    UT_CHECK_EQ(can_start_requests, 1);
    UT_CHECK(nm_frames >= 1);

    /* CanNm: Tx time-out -> Nm callout -> CanSM_TxTimeoutException: controller stopped and started again */
    cycle(NMSTACK_MS_TO_TICKS(100u) + 5u);
    UT_CHECK(can_start_requests >= 2);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
    UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(bswm_bus_off_count, 0);
}

static void test_restart_during_prepare_bus_sleep(void)
{
    int sleeps;

    setup();
    network_up();
    sleeps = can_sleep_requests;
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_comm_state(COMM_SILENT_COM, 500u) < 500u);
    cycle(5u);

    /* the application needs the bus again before Bus-Sleep was reached */
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_FULL_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 10u) <= 2u);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(can_pdu_mode, CANIF_ONLINE);
    cycle(5u);
    UT_CHECK_EQ(nm_frame[1], CANNM_CBV_ACTIVE_WAKEUP);
    UT_CHECK(cycles_until_nm_state(NM_STATE_NORMAL_OPERATION, 500u) < 500u);
    UT_CHECK_EQ(can_sleep_requests, sleeps);            /* the controller never went to sleep */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_active_diagnostic_keeps_the_network_up(void)
{
    setup();
    ComM_DCM_ActiveDiagnostic(NMSTACK_NETWORK);
    UT_CHECK(cycles_until_nm_state(NM_STATE_NORMAL_OPERATION, 500u) < 500u);
    UT_CHECK_EQ(dcm_full, 1);
    cycle(500u);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_state(), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(user_mode, COMM_FULL_COMMUNICATION);

    ComM_DCM_InactiveDiagnostic(NMSTACK_NETWORK);
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);
    UT_CHECK_EQ(dcm_nocom, 1);
}

static void test_nm_communication_control(void)
{
    int frames;

    setup();
    network_up();

    /* UDS CommunicationControl for NM messages goes through the Nm interface */
    UT_CHECK_EQ(Nm_DisableCommunication(NMSTACK_NETWORK), E_OK);
    frames = nm_frames;
    cycle(5u * NMSTACK_NM_MSG_CYCLE);
    UT_CHECK_EQ(nm_frames, frames);
    UT_CHECK_EQ(nm_state(), NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(Nm_EnableCommunication(NMSTACK_NETWORK), E_OK);
    cycle(2u);
    UT_CHECK_EQ(nm_frames, frames + 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_request_before_cansm_is_ready(void)
{
    init_modules();
    /* the request reaches the CanSM before its initial transition is finished: it is refused and repeated */
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_FULL_COMMUNICATION), E_OK);
    ComM_MainFunction(NMSTACK_NETWORK);
    UT_CHECK_EQ(comm_state(), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(user_mode, COMM_NO_COMMUNICATION);
    UT_CHECK(cycles_until_user_mode(COMM_FULL_COMMUNICATION, 10u) <= 3u);
    UT_CHECK_EQ(can_mode, CAN_CS_STARTED);
    cycle(10u);
    UT_CHECK(nm_frames_refused >= 1);                   /* the controller was not yet online ...     */
    UT_CHECK_EQ(nm_frames, 3);                          /* ... the refused immediate PDU was repeated */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_deinit_after_shutdown(void)
{
    ComM_InitStatusType status = COMM_INIT;

    setup();
    network_up();
    UT_CHECK_EQ(ComM_RequestComMode(NMSTACK_USER_APPLICATION, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK(cycles_until_user_mode(COMM_NO_COMMUNICATION, 1000u) < 1000u);

    ComM_DeInit();
    CanNm_DeInit();
    CanSM_DeInit();
    UT_CHECK_EQ(ComM_GetStatus(&status), E_OK);
    UT_CHECK_EQ(status, COMM_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

int main(void)
{
    UT_RUN(test_startup_leaves_the_bus_asleep);
    UT_RUN(test_user_request_starts_the_network);
    UT_RUN(test_release_shuts_the_network_down);
    UT_RUN(test_second_user_keeps_the_network_up);
    UT_RUN(test_remote_node_keeps_the_bus_awake);
    UT_RUN(test_passive_wakeup_by_ecum);
    UT_RUN(test_wakeup_validation_and_network_start_indication);
    UT_RUN(test_bus_off_recovery);
    UT_RUN(test_shutdown_request_during_bus_off);
    UT_RUN(test_missing_tx_confirmation_restarts_the_controller);
    UT_RUN(test_restart_during_prepare_bus_sleep);
    UT_RUN(test_active_diagnostic_keeps_the_network_up);
    UT_RUN(test_nm_communication_control);
    UT_RUN(test_request_before_cansm_is_ready);
    UT_RUN(test_deinit_after_shutdown);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
