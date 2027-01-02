/**
 * @file    test_cansm.c
 * @brief   Unit tests of the CanSM with stubbed CanIf, ComM, BswM and Dem.
 *
 * Every call into a neighbour module is appended to a textual call log:
 *   M<controller>:<mode>    CanIf_SetControllerMode   (1 started, 2 stopped, 3 sleep)
 *   P<controller>:<mode>    CanIf_SetPduMode          (1 tx offline, 2 tx offline active, 3 online)
 *   C<network>:<mode>       ComM_BusSM_ModeIndication (0 no, 1 silent, 2 full communication)
 *   B<network>:<state>      BswM_CanSM_CurrentState   (0 no, 1 silent, 2 full communication, 3 bus-off)
 *   D<event>:<status>       Dem_SetEventStatus        (0 passed, 3 pre-failed)
 *
 * Network A: handle 2, controller 0, bus-off event 77, Tx-ensured time
 * Network B: handle 4, controllers 1 and 2, no Dem event, Tx confirmation polling
 */
#include "CanSM.h"
#include "CanIf.h"
#include "ComM_BusSM.h"
#include "BswM_CanSM.h"
#include "Dem.h"
#include "Det.h"
#include "utest.h"

#define NET_A               2u
#define NET_B               4u
#define CTRL_A              0u
#define CTRL_B1             1u
#define CTRL_B2             2u
#define NUM_CONTROLLERS     3

#define EVENT_BUS_OFF_A     77u

#define T_REPEAT            3u
#define REPEAT_MAX          2u
#define A_BOR_L1            5u
#define A_BOR_L2            20u
#define A_TX_ENSURED        8u
#define A_L1_TO_L2          3u
#define B_BOR_L1            4u
#define B_BOR_L2            10u

/* ------------------------------------------------------------------------- */
/* Call log                                                                   */
/* ------------------------------------------------------------------------- */
static char call_log[512];

static void log_call(char kind, unsigned a, unsigned b)
{
    size_t used = strlen(call_log);

    if (used < (sizeof(call_log) - 16u)) {
        (void)sprintf(&call_log[used], "%s%c%u:%u", (used > 0u) ? " " : "", kind, a, b);
    }
}

static void clear_log(void)
{
    call_log[0] = '\0';
}

#define UT_CHECK_LOG(expected) \
    do { ut_checks++; if (strcmp(call_log, (expected)) != 0) { ut_failures++; \
         printf("    FAIL %s:%d: call log\n      got     : %s\n      expected: %s\n", \
                __FILE__, __LINE__, call_log, (expected)); } clear_log(); } while (0)

/* ------------------------------------------------------------------------- */
/* Stubs                                                                      */
/* ------------------------------------------------------------------------- */
typedef enum {
    INDICATE_SYNC,      /* mode reached and indicated inside CanIf_SetControllerMode       */
    INDICATE_DEFERRED,  /* mode reached and indicated when the test calls complete_modes() */
    INDICATE_NEVER      /* mode reached at once, but no indication callback                */
} IndicationKind;

static IndicationKind          indication_kind;
static boolean                 poll_supported;               /* CanIf_GetControllerMode usable */
static Std_ReturnType          set_mode_result;
static Can_ControllerStateType ctrl_mode[NUM_CONTROLLERS];   /* mode of the simulated controllers */
static Can_ControllerStateType ctrl_pending[NUM_CONTROLLERS];
static boolean                 ctrl_pending_valid[NUM_CONTROLLERS];
static CanIf_PduModeType       pdu_mode[NUM_CONTROLLERS];
static CanIf_NotifStatusType   tx_conf_state[NUM_CONTROLLERS];
static uint8                   bus_off_delay;
static int                     bus_off_delay_calls;

Std_ReturnType CanIf_SetControllerMode(uint8 ControllerId, Can_ControllerStateType ControllerMode)
{
    Std_ReturnType retVal;
    log_call('M', ControllerId, (unsigned)ControllerMode);
    if (set_mode_result != E_OK) {
        retVal = set_mode_result;
    } else {
        switch (indication_kind) {
        case INDICATE_SYNC:
            ctrl_mode[ControllerId] = ControllerMode;
            CanSM_ControllerModeIndication(ControllerId, ControllerMode);
            break;
        case INDICATE_DEFERRED:
            ctrl_pending[ControllerId]       = ControllerMode;
            ctrl_pending_valid[ControllerId] = TRUE;
            break;
        default:
            ctrl_mode[ControllerId] = ControllerMode;
            break;
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanIf_GetControllerMode(uint8 ControllerId, Can_ControllerStateType* ControllerModePtr)
{
    Std_ReturnType retVal;

    if (poll_supported == FALSE) {
        retVal = E_NOT_OK;
    } else {
        *ControllerModePtr = ctrl_mode[ControllerId];
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType CanIf_SetPduMode(uint8 ControllerId, CanIf_PduModeType PduModeRequest)
{
    log_call('P', ControllerId, (unsigned)PduModeRequest);
    pdu_mode[ControllerId] = PduModeRequest;
    return E_OK;
}

CanIf_NotifStatusType CanIf_GetTxConfirmationState(uint8 ControllerId)
{
    return tx_conf_state[ControllerId];
}

void ComM_BusSM_ModeIndication(NetworkHandleType Channel, ComM_ModeType ComMode)
{
    log_call('C', Channel, ComMode);
}

void BswM_CanSM_CurrentState(NetworkHandleType Network, CanSM_BswMCurrentStateType CurrentState)
{
    log_call('B', Network, (unsigned)CurrentState);
}

Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus)
{
    log_call('D', EventId, EventStatus);
    return E_OK;
}

static void GetBusOffDelay(NetworkHandleType network, uint8* delayCyclesPtr)
{
    (void)network;
    bus_off_delay_calls++;
    *delayCyclesPtr = bus_off_delay;
}

/* Completes the deferred controller mode changes. */
static void complete_modes(void)
{
    uint8 c;

    for (c = 0u; c < NUM_CONTROLLERS; c++) {
        if (ctrl_pending_valid[c] == TRUE) {
            ctrl_pending_valid[c] = FALSE;
            ctrl_mode[c]          = ctrl_pending[c];
            CanSM_ControllerModeIndication(c, ctrl_pending[c]);
        }
    }
}

/* A bus-off stops the controller and is reported by the CanIf. */
static void bus_off(uint8 controller)
{
    ctrl_mode[controller] = CAN_CS_STOPPED;
    CanSM_ControllerBusOff(controller);
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
static const uint8 controllers_a[] = { CTRL_A };
static const uint8 controllers_b[] = { CTRL_B1, CTRL_B2 };

static const CanSM_NetworkConfigType networks[2] = {
    { NET_A, controllers_a, 1u, A_BOR_L1, A_BOR_L2, A_TX_ENSURED, A_L1_TO_L2, FALSE, EVENT_BUS_OFF_A },
    { NET_B, controllers_b, 2u, B_BOR_L1, B_BOR_L2, 0u,           1u,         TRUE,  CANSM_NO_DEM_EVENT }
};

static const CanSM_ConfigType config            = { networks, 2u, T_REPEAT, REPEAT_MAX, NULL_PTR };
static const CanSM_ConfigType config_with_delay = { networks, 2u, T_REPEAT, REPEAT_MAX, GetBusOffDelay };
static const CanSM_ConfigType config_only_a     = { networks, 1u, T_REPEAT, REPEAT_MAX, NULL_PTR };

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static void run(unsigned cycles)
{
    unsigned i;

    for (i = 0u; i < cycles; i++) {
        CanSM_MainFunction();
    }
}

static void reset_stubs(void)
{
    uint8 c;

    Det_Init(NULL_PTR);
    clear_log();
    indication_kind     = INDICATE_SYNC;
    poll_supported      = FALSE;
    set_mode_result     = E_OK;
    bus_off_delay       = 0u;
    bus_off_delay_calls = 0;
    for (c = 0u; c < NUM_CONTROLLERS; c++) {
        ctrl_mode[c]          = CAN_CS_STOPPED;       /* state of the controllers after Can_Init */
        ctrl_pending_valid[c] = FALSE;
        pdu_mode[c]           = CANIF_OFFLINE;
        tx_conf_state[c]      = CANIF_NO_NOTIFICATION;
    }
}

/* Initialises the CanSM and lets it finish the initial transition to no communication. */
static void setup_with(const CanSM_ConfigType* cfg)
{
    reset_stubs();
    CanSM_Init(cfg);
    run(1u);
    clear_log();
}

static void setup(void)
{
    setup_with(&config_only_a);
}

static ComM_ModeType mode_of(NetworkHandleType network)
{
    ComM_ModeType mode = 0xFFu;

    (void)CanSM_GetCurrentComMode(network, &mode);
    return mode;
}

static Det_LogEntryType last_det(void)
{
    Det_LogEntryType entry;

    memset(&entry, 0, sizeof(entry));
    (void)Det_GetLastEntry(&entry);
    return entry;
}

/* Network A in full communication, bus-off check passed (S_NO_BUS_OFF). */
static void network_a_full_com(void)
{
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u + A_TX_ENSURED);
    UT_CHECK_LOG("M0:2 M0:1 P0:3 C2:2 B2:2 D77:0");
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_initial_transition(void)
{
    reset_stubs();
    CanSM_Init(&config);

    /* requests are refused until S_NOCOM was reached (SWS_CanSM_00555) */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
    UT_CHECK_LOG("");

    /* S_PRE_NOCOM: controllers stopped, then set to sleep; no indication without a request (SWS_CanSM_00651) */
    run(1u);
    UT_CHECK_LOG("M0:2 M0:3 M1:2 M2:2 M1:3 M2:3");
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_SLEEP);
    UT_CHECK_EQ(ctrl_mode[CTRL_B2], CAN_CS_SLEEP);
    run(10u);
    UT_CHECK_LOG("");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(mode_of(NET_B), COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_full_communication(void)
{
    setup();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    UT_CHECK_LOG("");                                   /* executed by the main function (SWS_CanSM_00428) */
    run(1u);
    /* S_PRE_FULLCOM: stop, start; E_FULL_COM: PDU mode online, ComM, BswM (SWS_CanSM_00539, 00435, 00540) */
    UT_CHECK_LOG("M0:2 M0:1 P0:3 C2:2 B2:2");
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_STARTED);
    UT_CHECK_EQ(pdu_mode[CTRL_A], CANIF_ONLINE);

    /* no bus-off within CanSMBorTimeTxEnsured: event passed (SWS_CanSM_00496, 00498) */
    run(A_TX_ENSURED - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("D77:0");
    run(50u);
    UT_CHECK_LOG("");

    /* a repeated request changes nothing */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(3u);
    UT_CHECK_LOG("");
}

static void test_silent_and_no_communication(void)
{
    setup();
    network_a_full_com();

    /* E_FULL_TO_SILENT_COM: BswM, PDU mode Tx offline, ComM (SWS_CanSM_00434, 00541, 00538) */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_SILENT_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:1 P0:1 C2:1");
    UT_CHECK_EQ(mode_of(NET_A), COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_STARTED);     /* still receiving */
    run(5u);
    UT_CHECK_LOG("");

    /* E_SILENT_TO_FULL_COM equals E_FULL_COM (SWS_CanSM_00550) */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("P0:3 C2:2 B2:2");
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);

    /* silent -> no communication: E_PRE_NOCOM, controllers to sleep, E_NOCOM (SWS_CanSM_00431, 00430, 00651) */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_SILENT_COMMUNICATION), E_OK);
    run(1u);
    clear_log();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:0 M0:2 M0:3 C2:0");
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_SLEEP);

    /* full -> no communication directly (NM variant LIGHT) */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    clear_log();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:0 M0:2 M0:3 C2:0");
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_deferred_mode_indications(void)
{
    reset_stubs();
    indication_kind = INDICATE_DEFERRED;
    CanSM_Init(&config_only_a);

    run(1u);
    UT_CHECK_LOG("M0:2");                               /* S_CC_STOPPED: request, then wait */
    run(1u);
    UT_CHECK_LOG("");
    complete_modes();                                   /* T_CC_STOPPED_INDICATED */
    run(1u);
    UT_CHECK_LOG("M0:3");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_NOT_OK);
    complete_modes();                                   /* T_CC_SLEEP_INDICATED */
    run(1u);
    UT_CHECK_LOG("");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);

    run(1u);
    UT_CHECK_LOG("M0:2");
    complete_modes();
    run(1u);
    UT_CHECK_LOG("M0:1");
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION); /* not yet reached */
    complete_modes();
    run(1u);
    UT_CHECK_LOG("P0:3 C2:2 B2:2");
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_mode_request_repetition(void)
{
    Det_LogEntryType entry;

    reset_stubs();
    indication_kind = INDICATE_DEFERRED;
    CanSM_Init(&config_only_a);

    /* the indication does not arrive: the request is repeated every CanSMModeRequestRepetitionTime */
    run(1u);
    UT_CHECK_LOG("M0:2");
    run(T_REPEAT - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("M0:2");                               /* 1st repetition */
    run(T_REPEAT);
    UT_CHECK_LOG("M0:2");                               /* 2nd repetition */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    run(T_REPEAT);
    UT_CHECK_LOG("M0:2");                               /* more than CanSMModeRequestRepetitionMax (SWS_CanSM_00385) */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
    entry = last_det();
    UT_CHECK_EQ(entry.ModuleId, CANSM_MODULE_ID);
    UT_CHECK_EQ(entry.ErrorId, CANSM_E_MODE_REQUEST_TIMEOUT);

    /* the state machine never gives up; the late indication is accepted */
    run(T_REPEAT);
    UT_CHECK_LOG("M0:2");
    complete_modes();
    run(1u);
    UT_CHECK_LOG("M0:3");
    complete_modes();
    run(1u);
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);
}

static void test_refused_mode_request(void)
{
    reset_stubs();
    set_mode_result = E_NOT_OK;                         /* guard G_CC_STOPPED_E_OK not passed */
    CanSM_Init(&config_only_a);

    run(1u);
    UT_CHECK_LOG("M0:2");
    run(1u);
    UT_CHECK_LOG("M0:2");                               /* repeated in every cycle */
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    run(1u);
    UT_CHECK_LOG("M0:2");
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 1);

    set_mode_result = E_OK;
    run(1u);
    UT_CHECK_LOG("M0:2 M0:3");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
}

static void test_controller_mode_polling(void)
{
    /* a CanIf that never calls CanSM_ControllerModeIndication: the mode is read back */
    reset_stubs();
    indication_kind = INDICATE_NEVER;
    poll_supported  = TRUE;
    CanSM_Init(&config_only_a);
    run(1u);
    UT_CHECK_LOG("M0:2 M0:3");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:2 M0:1 P0:3 C2:2 B2:2");
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
}

static void test_bus_off_recovery(void)
{
    unsigned i;

    setup();
    network_a_full_com();

    /* E_BUS_OFF: BswM, ComM, Dem (SWS_CanSM_00508, 00521, 00522); S_RESTART_CC restarts the controller */
    bus_off(CTRL_A);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1");
    UT_CHECK_EQ(mode_of(NET_A), COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_STARTED);

    /* E_TX_ON after CanSMBorTimeL1: PDU mode, BswM, ComM (SWS_CanSM_00514, 00516, 00517, 00518) */
    run(A_BOR_L1 - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("P0:3 B2:2 C2:2");
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);

    /* no further bus-off: the event is passed after CanSMBorTimeTxEnsured */
    run(A_TX_ENSURED - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("D77:0");

    /* bus-off again and again before the Tx-ensured time elapsed: level 1 for
     * CanSMBorCounterL1ToL2 recoveries, level 2 timing afterwards (SWS_CanSM_00515) */
    for (i = 0u; i < A_L1_TO_L2; i++) {
        bus_off(CTRL_A);
        run(1u);
        UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1");
        run(A_BOR_L1 - 1u);
        UT_CHECK_LOG("");
        run(1u);
        UT_CHECK_LOG("P0:3 B2:2 C2:2");
    }
    bus_off(CTRL_A);
    run(1u);
    UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1");
    run(A_BOR_L2 - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("P0:3 B2:2 C2:2");

    /* successful recovery resets the level */
    run(A_TX_ENSURED);
    UT_CHECK_LOG("D77:0");
    bus_off(CTRL_A);
    run(1u);
    clear_log();
    run(A_BOR_L1);
    UT_CHECK_LOG("P0:3 B2:2 C2:2");
    UT_CHECK_EQ(Det_GetCount(DET_KIND_RUNTIME), 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_bus_off_restart_waits_for_indication(void)
{
    setup();
    network_a_full_com();

    indication_kind = INDICATE_DEFERRED;
    bus_off(CTRL_A);
    run(1u);
    UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1");
    /* the controller restart takes longer than CanSMBorTimeL1: Tx stays off until it is indicated */
    run(T_REPEAT - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("M0:1");                               /* T_RESTART_CC_TIMEOUT: request repeated */
    run(A_BOR_L1);
    UT_CHECK_EQ(mode_of(NET_A), COMM_SILENT_COMMUNICATION);
    clear_log();
    complete_modes();
    run(1u);
    UT_CHECK_LOG("P0:3 B2:2 C2:2");
}

static void test_bus_off_two_controllers_with_tx_confirmation_polling(void)
{
    setup_with(&config);
    UT_CHECK_EQ(CanSM_RequestComMode(NET_B, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M1:2 M2:2 M1:1 M2:1 P1:3 P2:3 C4:2 B4:2");

    /* G_BUS_OFF_PASSIVE needs a Tx confirmation on every controller (SWS_CanSM_00497) */
    tx_conf_state[CTRL_B1] = CANIF_TX_RX_NOTIFICATION;
    run(20u);
    bus_off(CTRL_B1);
    run(1u);
    /* still in S_BUS_OFF_CHECK: level 1; the second controller is stopped as well (SWS_CanSM_00653) */
    UT_CHECK_LOG("B4:3 C4:1 M2:2 M1:1 M2:1");
    run(B_BOR_L1 - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("P1:3 P2:3 B4:2 C4:2");

    /* CanSMBorCounterL1ToL2 = 1: the next bus-off without passed check uses level 2 */
    bus_off(CTRL_B2);
    run(1u);
    UT_CHECK_LOG("B4:3 C4:1 M1:2 M1:1 M2:1");
    run(B_BOR_L2 - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("P1:3 P2:3 B4:2 C4:2");

    /* both controllers confirmed a transmission: recovery successful, level 1 again */
    tx_conf_state[CTRL_B2] = CANIF_TX_RX_NOTIFICATION;
    run(1u);
    UT_CHECK_LOG("");                                   /* no Dem event configured for this network */
    bus_off(CTRL_B1);
    run(1u);
    clear_log();
    run(B_BOR_L1);
    UT_CHECK_LOG("P1:3 P2:3 B4:2 C4:2");

    /* network A was not involved */
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
}

static void test_bus_off_delay(void)
{
    setup_with(&config_with_delay);
    network_a_full_com();

    bus_off_delay = 3u;                                 /* SWS_CanSM_00636 */
    bus_off(CTRL_A);
    run(1u);
    UT_CHECK_EQ(bus_off_delay_calls, 1);
    clear_log();
    run(A_BOR_L1 + 3u - 1u);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("P0:3 B2:2 C2:2");
}

static void test_bus_off_in_silent_communication(void)
{
    setup();
    network_a_full_com();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_SILENT_COMMUNICATION), E_OK);
    run(1u);
    clear_log();

    /* S_SILENTCOM_BOR: event pre-failed, controller restarted, no mode change (SWS_CanSM_00605, 00604) */
    bus_off(CTRL_A);
    run(1u);
    UT_CHECK_LOG("D77:3 M0:1");
    UT_CHECK_EQ(mode_of(NET_A), COMM_SILENT_COMMUNICATION);
    run(30u);
    UT_CHECK_LOG("");

    /* and back to full communication */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("P0:3 C2:2 B2:2");
}

static void test_mode_requests_during_bus_off_recovery(void)
{
    /* silent communication requested while the controller is being restarted */
    setup();
    network_a_full_com();
    indication_kind = INDICATE_DEFERRED;
    bus_off(CTRL_A);
    run(1u);
    UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_SILENT_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:1 P0:1 C2:1 M0:1");                /* the restart is finished in S_SILENTCOM_BOR */
    complete_modes();
    run(A_BOR_L2 + 5u);
    UT_CHECK_LOG("");                                   /* no E_TX_ON in silent communication */
    UT_CHECK_EQ(mode_of(NET_A), COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_STARTED);

    /* silent communication requested while Tx is still switched off (controller already restarted) */
    setup();
    network_a_full_com();
    bus_off(CTRL_A);
    run(2u);
    clear_log();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_SILENT_COMMUNICATION), E_OK);
    run(A_BOR_L2);
    UT_CHECK_LOG("B2:1 P0:1 C2:1");

    /* no communication requested during the recovery */
    setup();
    network_a_full_com();
    bus_off(CTRL_A);
    run(2u);
    clear_log();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(A_BOR_L2);
    UT_CHECK_LOG("B2:0 M0:2 M0:3 C2:0");
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
}

static void test_bus_off_outside_full_communication_is_ignored(void)
{
    setup();
    bus_off(CTRL_A);
    run(3u);
    UT_CHECK_LOG("");
    /* the stored controller mode is still considered when communication starts */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:1 P0:3 C2:2 B2:2");
}

static void test_tx_timeout_exception(void)
{
    setup();
    network_a_full_com();

    /* controllers restarted, Tx path switched on again, no mode change (SWS_CanSM_00584, 00655) */
    CanSM_TxTimeoutException(NET_A);
    UT_CHECK_LOG("");
    run(1u);
    UT_CHECK_LOG("M0:2 M0:1 P0:3");
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);
    run(20u);
    UT_CHECK_LOG("");

    /* ignored outside full communication */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    clear_log();
    CanSM_TxTimeoutException(NET_A);
    run(3u);
    UT_CHECK_LOG("");
}

static void test_wakeup_validation(void)
{
    setup();

    /* CANSM_BSM_WUVALIDATION: the controller is started to validate the wake-up (SWS_CanSM_00607) */
    UT_CHECK_EQ(CanSM_StartWakeupSource(NET_A), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:2 M0:1");
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
    run(5u);
    UT_CHECK_LOG("");

    /* validation failed: back to sleep (SWS_CanSM_00608) */
    UT_CHECK_EQ(CanSM_StopWakeupSource(NET_A), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:0 M0:2 M0:3");
    UT_CHECK_EQ(ctrl_mode[CTRL_A], CAN_CS_SLEEP);

    /* validation successful: the ComM requests full communication */
    UT_CHECK_EQ(CanSM_StartWakeupSource(NET_A), E_OK);
    run(1u);
    clear_log();
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:2 M0:1 P0:3 C2:2 B2:2");

    /* a stop request without validation running has no effect */
    UT_CHECK_EQ(CanSM_StopWakeupSource(NET_A), E_OK);
    run(2u);
    UT_CHECK_LOG("");
}

static void test_pre_fullcom_aborted_by_no_com_request(void)
{
    setup();
    indication_kind = INDICATE_DEFERRED;
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:2");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("B2:0 M0:2");
    complete_modes();
    run(1u);
    UT_CHECK_LOG("M0:3");
    complete_modes();
    run(1u);
    UT_CHECK_LOG("C2:0");
    UT_CHECK_EQ(mode_of(NET_A), COMM_NO_COMMUNICATION);
}

static void test_ecu_passive(void)
{
    setup();
    network_a_full_com();

    /* SWS_CanSM_00649: online channels become "Tx offline active" */
    UT_CHECK_EQ(CanSM_SetEcuPassive(TRUE), E_OK);
    UT_CHECK_LOG("P0:2");

    /* SWS_CanSM_00648: E_TX_ON in passive mode */
    bus_off(CTRL_A);
    run(1u + A_BOR_L1);
    UT_CHECK_LOG("B2:3 C2:1 D77:3 M0:1 P0:2 B2:2 C2:2");

    UT_CHECK_EQ(CanSM_SetEcuPassive(FALSE), E_OK);
    UT_CHECK_LOG("P0:3");

    /* SWS_CanSM_00647: E_FULL_COM in passive mode; nothing to switch while not in full communication */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    clear_log();
    UT_CHECK_EQ(CanSM_SetEcuPassive(TRUE), E_OK);
    UT_CHECK_LOG("");
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    UT_CHECK_LOG("M0:2 M0:1 P0:2 C2:2 B2:2");
}

static void test_development_errors(void)
{
    ComM_ModeType mode = COMM_FULL_COMMUNICATION;
    Std_VersionInfoType version;

    /* not initialised (SWS_CanSM_00184, 00188, 00190, 00398, 00611, 00618) */
    reset_stubs();
    CanSM_Init(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_INIT);
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_REQUEST_COM_MODE);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_UNINIT);
    UT_CHECK_EQ(CanSM_GetCurrentComMode(NET_A, &mode), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_GET_CURRENT_COM_MODE);
    CanSM_ControllerBusOff(CTRL_A);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_CONTROLLER_BUS_OFF);
    CanSM_ControllerModeIndication(CTRL_A, CAN_CS_STARTED);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_CONTROLLER_MODE_INDICATION);
    UT_CHECK_EQ(CanSM_StartWakeupSource(NET_A), E_NOT_OK);
    UT_CHECK_EQ(CanSM_StopWakeupSource(NET_A), E_NOT_OK);
    UT_CHECK_EQ(CanSM_SetEcuPassive(TRUE), E_NOT_OK);
    CanSM_TxTimeoutException(NET_A);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_TX_TIMEOUT_EXCEPTION);
    CanSM_DeInit();
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_DEINIT);
    CanSM_MainFunction();
    UT_CHECK_LOG("");

    /* wrong parameters (SWS_CanSM_00183, 00187, 00360, 00189, 00397, 00613, 00621) */
    setup();
    UT_CHECK_EQ(CanSM_RequestComMode(9u, COMM_FULL_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_INVALID_NETWORK_HANDLE);
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, 5u), E_NOT_OK);
    UT_CHECK_EQ(CanSM_GetCurrentComMode(9u, &mode), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_INVALID_NETWORK_HANDLE);
    UT_CHECK_EQ(CanSM_GetCurrentComMode(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_PARAM_POINTER);
    CanSM_ControllerBusOff(9u);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_PARAM_CONTROLLER);
    CanSM_ControllerModeIndication(9u, CAN_CS_STARTED);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_CONTROLLER_MODE_INDICATION);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_PARAM_CONTROLLER);
    UT_CHECK_EQ(CanSM_StartWakeupSource(9u), E_NOT_OK);
    UT_CHECK_EQ(CanSM_StopWakeupSource(9u), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_INVALID_NETWORK_HANDLE);
    run(2u);
    UT_CHECK_LOG("");

    CanSM_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, CANSM_SID_GET_VERSION_INFO);
    CanSM_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, CANSM_MODULE_ID);

    /* de-initialisation only with all networks in no communication */
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_FULL_COMMUNICATION), E_OK);
    run(1u);
    CanSM_DeInit();
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_NOT_IN_NO_COM);
    UT_CHECK_EQ(mode_of(NET_A), COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(CanSM_RequestComMode(NET_A, COMM_NO_COMMUNICATION), E_OK);
    run(1u);
    {
        uint32 before = Det_GetCount(DET_KIND_DEVELOPMENT);

        CanSM_DeInit();
        UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), before);
    }
    UT_CHECK_EQ(CanSM_GetCurrentComMode(NET_A, &mode), E_NOT_OK);
}

static void test_init_rejects_invalid_configuration(void)
{
    static const uint8 three_controllers[] = { 0u, 1u, 2u };
    static const CanSM_NetworkConfigType too_many_controllers[1] = {
        { NET_A, three_controllers, 3u, 1u, 1u, 1u, 1u, FALSE, CANSM_NO_DEM_EVENT }
    };
    static const CanSM_ConfigType bad_controllers = { too_many_controllers, 1u, T_REPEAT, REPEAT_MAX, NULL_PTR };
    static const CanSM_ConfigType bad_networks    = { networks, 3u, T_REPEAT, REPEAT_MAX, NULL_PTR };

    reset_stubs();
    CanSM_Init(&bad_controllers);
    UT_CHECK_EQ(last_det().ErrorId, CANSM_E_INIT_FAILED);
    CanSM_Init(&bad_networks);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 2);
    run(2u);
    UT_CHECK_LOG("");
}

int main(void)
{
    UT_RUN(test_initial_transition);
    UT_RUN(test_full_communication);
    UT_RUN(test_silent_and_no_communication);
    UT_RUN(test_deferred_mode_indications);
    UT_RUN(test_mode_request_repetition);
    UT_RUN(test_refused_mode_request);
    UT_RUN(test_controller_mode_polling);
    UT_RUN(test_bus_off_recovery);
    UT_RUN(test_bus_off_restart_waits_for_indication);
    UT_RUN(test_bus_off_two_controllers_with_tx_confirmation_polling);
    UT_RUN(test_bus_off_delay);
    UT_RUN(test_bus_off_in_silent_communication);
    UT_RUN(test_mode_requests_during_bus_off_recovery);
    UT_RUN(test_bus_off_outside_full_communication_is_ignored);
    UT_RUN(test_tx_timeout_exception);
    UT_RUN(test_wakeup_validation);
    UT_RUN(test_pre_fullcom_aborted_by_no_com_request);
    UT_RUN(test_ecu_passive);
    UT_RUN(test_development_errors);
    UT_RUN(test_init_rejects_invalid_configuration);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
