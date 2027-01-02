/**
 * @file    test_nm.c
 * @brief   Unit tests of the Nm interface with a stubbed bus NM, ComM and BswM.
 */
#include "Nm.h"
#include "ComM_Nm.h"
#include "BswM_Nm.h"
#include "Det.h"
#include "utest.h"

#define NET_A   3u      /* full bus NM       */
#define NET_B   7u      /* bus NM without optional services */

/* ------------------------------------------------------------------------- */
/* Stubbed bus NM                                                             */
/* ------------------------------------------------------------------------- */
static int               busnm_calls;
static NetworkHandleType busnm_handle;
static const char*       busnm_service;
static Std_ReturnType    busnm_result;
static const uint8*      busnm_in_ptr;

static Std_ReturnType record(NetworkHandleType handle, const char* service)
{
    busnm_calls++;
    busnm_handle  = handle;
    busnm_service = service;
    return busnm_result;
}

static Std_ReturnType BusNm_PassiveStartUp(NetworkHandleType h)       { return record(h, "PassiveStartUp"); }
static Std_ReturnType BusNm_NetworkRequest(NetworkHandleType h)       { return record(h, "NetworkRequest"); }
static Std_ReturnType BusNm_NetworkRelease(NetworkHandleType h)       { return record(h, "NetworkRelease"); }
static Std_ReturnType BusNm_DisableCommunication(NetworkHandleType h) { return record(h, "DisableCommunication"); }
static Std_ReturnType BusNm_EnableCommunication(NetworkHandleType h)  { return record(h, "EnableCommunication"); }
static Std_ReturnType BusNm_RepeatMessageRequest(NetworkHandleType h) { return record(h, "RepeatMessageRequest"); }

static Std_ReturnType BusNm_SetUserData(NetworkHandleType h, const uint8* data)
{
    busnm_in_ptr = data;
    return record(h, "SetUserData");
}

static Std_ReturnType BusNm_GetUserData(NetworkHandleType h, uint8* data)
{
    data[0] = 0x11u;
    return record(h, "GetUserData");
}

static Std_ReturnType BusNm_GetPduData(NetworkHandleType h, uint8* data)
{
    data[0] = 0x22u;
    return record(h, "GetPduData");
}

static Std_ReturnType BusNm_GetNodeIdentifier(NetworkHandleType h, uint8* id)
{
    *id = 0x33u;
    return record(h, "GetNodeIdentifier");
}

static Std_ReturnType BusNm_GetLocalNodeIdentifier(NetworkHandleType h, uint8* id)
{
    *id = 0x44u;
    return record(h, "GetLocalNodeIdentifier");
}

static Std_ReturnType BusNm_CheckRemoteSleepIndication(NetworkHandleType h, boolean* ind)
{
    *ind = TRUE;
    return record(h, "CheckRemoteSleepIndication");
}

static Std_ReturnType BusNm_GetState(NetworkHandleType h, Nm_StateType* state, Nm_ModeType* mode)
{
    *state = NM_STATE_NORMAL_OPERATION;
    *mode  = NM_MODE_NETWORK;
    return record(h, "GetState");
}

static const Nm_BusNmApiType full_api = {
    BusNm_PassiveStartUp, BusNm_NetworkRequest, BusNm_NetworkRelease, BusNm_DisableCommunication,
    BusNm_EnableCommunication, BusNm_SetUserData, BusNm_GetUserData, BusNm_GetPduData,
    BusNm_RepeatMessageRequest, BusNm_GetNodeIdentifier, BusNm_GetLocalNodeIdentifier,
    BusNm_CheckRemoteSleepIndication, BusNm_GetState
};

/* a passive bus NM: only start-up and state query */
static const Nm_BusNmApiType minimal_api = {
    BusNm_PassiveStartUp, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, BusNm_GetState
};

/* ------------------------------------------------------------------------- */
/* Stubbed ComM, BswM and callouts                                            */
/* ------------------------------------------------------------------------- */
static int comm_start_ind, comm_network_mode, comm_prepare, comm_bus_sleep;
static NetworkHandleType comm_channel;
static int bswm_car_wakeup;
static int co_pdu_rx, co_state_change, co_remote_sleep, co_remote_cancel, co_repeat, co_tx_timeout, co_car_wakeup;
static Nm_StateType co_prev, co_cur;
static boolean co_pn_learning;

void ComM_Nm_NetworkStartIndication(NetworkHandleType Channel) { comm_start_ind++; comm_channel = Channel; }
void ComM_Nm_NetworkMode(NetworkHandleType Channel)            { comm_network_mode++; comm_channel = Channel; }
void ComM_Nm_PrepareBusSleepMode(NetworkHandleType Channel)    { comm_prepare++; comm_channel = Channel; }
void ComM_Nm_BusSleepMode(NetworkHandleType Channel)           { comm_bus_sleep++; comm_channel = Channel; }
void BswM_Nm_CarWakeUpIndication(NetworkHandleType Network)    { bswm_car_wakeup++; (void)Network; }

static void Co_PduRxIndication(NetworkHandleType h)         { (void)h; co_pdu_rx++; }
static void Co_RemoteSleepIndication(NetworkHandleType h)   { (void)h; co_remote_sleep++; }
static void Co_RemoteSleepCancellation(NetworkHandleType h) { (void)h; co_remote_cancel++; }
static void Co_TxTimeoutException(NetworkHandleType h)      { (void)h; co_tx_timeout++; }
static void Co_CarWakeUpIndication(NetworkHandleType h)     { (void)h; co_car_wakeup++; }

static void Co_StateChangeNotification(NetworkHandleType h, Nm_StateType prev, Nm_StateType cur)
{
    (void)h;
    co_state_change++;
    co_prev = prev;
    co_cur  = cur;
}

static void Co_RepeatMessageIndication(NetworkHandleType h, boolean pnLearningBitSet)
{
    (void)h;
    co_repeat++;
    co_pn_learning = pnLearningBitSet;
}

static const Nm_ChannelConfigType nm_channels[2] = {
    { NET_A, NM_BUSNM_CANNM,     &full_api },
    { NET_B, NM_BUSNM_GENERICNM, &minimal_api }
};

static const Nm_CalloutConfigType nm_callouts = {
    Co_PduRxIndication, Co_StateChangeNotification, Co_RemoteSleepIndication, Co_RemoteSleepCancellation,
    Co_RepeatMessageIndication, Co_TxTimeoutException, Co_CarWakeUpIndication
};

static const Nm_ConfigType nm_config             = { nm_channels, 2u, &nm_callouts };
static const Nm_ConfigType nm_config_no_callouts = { nm_channels, 2u, NULL_PTR };

static void setup_with(const Nm_ConfigType* cfg)
{
    Det_Init(NULL_PTR);
    busnm_calls   = 0;
    busnm_service = "";
    busnm_result  = E_OK;
    busnm_in_ptr  = NULL_PTR;
    comm_start_ind = comm_network_mode = comm_prepare = comm_bus_sleep = 0;
    bswm_car_wakeup = 0;
    co_pdu_rx = co_state_change = co_remote_sleep = co_remote_cancel = co_repeat = co_tx_timeout = co_car_wakeup = 0;
    Nm_Init(cfg);
}

static Det_LogEntryType last_det(void)
{
    Det_LogEntryType entry;

    memset(&entry, 0, sizeof(entry));
    (void)Det_GetLastEntry(&entry);
    return entry;
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_services_are_forwarded(void)
{
    uint8 buffer[8] = { 0u };
    uint8 id = 0u;
    boolean remote = FALSE;
    Nm_StateType state = NM_STATE_UNINIT;
    Nm_ModeType mode = NM_MODE_BUS_SLEEP;

    setup_with(&nm_config);

    UT_CHECK_EQ(Nm_PassiveStartUp(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "PassiveStartUp") == 0);
    UT_CHECK_EQ(busnm_handle, NET_A);
    UT_CHECK_EQ(Nm_NetworkRequest(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "NetworkRequest") == 0);
    UT_CHECK_EQ(Nm_NetworkRelease(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "NetworkRelease") == 0);
    UT_CHECK_EQ(Nm_DisableCommunication(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "DisableCommunication") == 0);
    UT_CHECK_EQ(Nm_EnableCommunication(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "EnableCommunication") == 0);
    UT_CHECK_EQ(Nm_RepeatMessageRequest(NET_A), E_OK);
    UT_CHECK(strcmp(busnm_service, "RepeatMessageRequest") == 0);

    UT_CHECK_EQ(Nm_SetUserData(NET_A, buffer), E_OK);
    UT_CHECK(busnm_in_ptr == buffer);
    UT_CHECK_EQ(Nm_GetUserData(NET_A, buffer), E_OK);
    UT_CHECK_EQ(buffer[0], 0x11);
    UT_CHECK_EQ(Nm_GetPduData(NET_A, buffer), E_OK);
    UT_CHECK_EQ(buffer[0], 0x22);
    UT_CHECK_EQ(Nm_GetNodeIdentifier(NET_A, &id), E_OK);
    UT_CHECK_EQ(id, 0x33);
    UT_CHECK_EQ(Nm_GetLocalNodeIdentifier(NET_A, &id), E_OK);
    UT_CHECK_EQ(id, 0x44);
    UT_CHECK_EQ(Nm_CheckRemoteSleepIndication(NET_A, &remote), E_OK);
    UT_CHECK_EQ(remote, TRUE);
    UT_CHECK_EQ(Nm_GetState(NET_A, &state, &mode), E_OK);
    UT_CHECK_EQ(state, NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(mode, NM_MODE_NETWORK);
    UT_CHECK_EQ(busnm_calls, 13);

    /* the result of the bus NM is passed on */
    busnm_result = E_NOT_OK;
    UT_CHECK_EQ(Nm_NetworkRequest(NET_A), E_NOT_OK);
    UT_CHECK_EQ(busnm_calls, 14);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);

    Nm_MainFunction();
}

static void test_missing_bus_nm_services(void)
{
    uint8 buffer[8];
    Nm_StateType state;
    Nm_ModeType mode;

    setup_with(&nm_config);
    UT_CHECK_EQ(Nm_PassiveStartUp(NET_B), E_OK);
    UT_CHECK_EQ(busnm_handle, NET_B);
    UT_CHECK_EQ(Nm_GetState(NET_B, &state, &mode), E_OK);
    UT_CHECK_EQ(busnm_calls, 2);

    UT_CHECK_EQ(Nm_NetworkRequest(NET_B), E_NOT_OK);
    UT_CHECK_EQ(Nm_NetworkRelease(NET_B), E_NOT_OK);
    UT_CHECK_EQ(Nm_DisableCommunication(NET_B), E_NOT_OK);
    UT_CHECK_EQ(Nm_EnableCommunication(NET_B), E_NOT_OK);
    UT_CHECK_EQ(Nm_SetUserData(NET_B, buffer), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetUserData(NET_B, buffer), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetPduData(NET_B, buffer), E_NOT_OK);
    UT_CHECK_EQ(Nm_RepeatMessageRequest(NET_B), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetNodeIdentifier(NET_B, buffer), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetLocalNodeIdentifier(NET_B, buffer), E_NOT_OK);
    {
        boolean remoteSleep = FALSE;
        UT_CHECK_EQ(Nm_CheckRemoteSleepIndication(NET_B, &remoteSleep), E_NOT_OK);
    }
    UT_CHECK_EQ(busnm_calls, 2);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_mode_indications_reach_comm(void)
{
    setup_with(&nm_config);

    Nm_NetworkStartIndication(NET_A);
    UT_CHECK_EQ(comm_start_ind, 1);
    UT_CHECK_EQ(comm_channel, NET_A);
    Nm_NetworkMode(NET_B);
    UT_CHECK_EQ(comm_network_mode, 1);
    UT_CHECK_EQ(comm_channel, NET_B);
    Nm_PrepareBusSleepMode(NET_A);
    UT_CHECK_EQ(comm_prepare, 1);
    Nm_BusSleepMode(NET_A);
    UT_CHECK_EQ(comm_bus_sleep, 1);
    UT_CHECK_EQ(comm_channel, NET_A);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_other_indications_reach_callouts(void)
{
    setup_with(&nm_config);

    Nm_PduRxIndication(NET_A);
    Nm_RemoteSleepIndication(NET_A);
    Nm_RemoteSleepCancellation(NET_A);
    Nm_TxTimeoutException(NET_A);
    Nm_StateChangeNotification(NET_A, NM_STATE_REPEAT_MESSAGE, NM_STATE_NORMAL_OPERATION);
    Nm_RepeatMessageIndication(NET_A, TRUE);
    Nm_CarWakeUpIndication(NET_A);
    Nm_SynchronizationPoint(NET_A);
    UT_CHECK_EQ(co_pdu_rx, 1);
    UT_CHECK_EQ(co_remote_sleep, 1);
    UT_CHECK_EQ(co_remote_cancel, 1);
    UT_CHECK_EQ(co_tx_timeout, 1);
    UT_CHECK_EQ(co_state_change, 1);
    UT_CHECK_EQ(co_prev, NM_STATE_REPEAT_MESSAGE);
    UT_CHECK_EQ(co_cur, NM_STATE_NORMAL_OPERATION);
    UT_CHECK_EQ(co_repeat, 1);
    UT_CHECK_EQ(co_pn_learning, TRUE);
    UT_CHECK_EQ(co_car_wakeup, 1);
    UT_CHECK_EQ(bswm_car_wakeup, 0);

    /* without callouts the indications are dropped; car wake-up goes to the BswM (SWS_Nm_00285) */
    setup_with(&nm_config_no_callouts);
    Nm_PduRxIndication(NET_A);
    Nm_RemoteSleepIndication(NET_A);
    Nm_RemoteSleepCancellation(NET_A);
    Nm_TxTimeoutException(NET_A);
    Nm_StateChangeNotification(NET_A, NM_STATE_BUS_SLEEP, NM_STATE_REPEAT_MESSAGE);
    Nm_RepeatMessageIndication(NET_A, FALSE);
    Nm_CarWakeUpIndication(NET_A);
    UT_CHECK_EQ(co_pdu_rx + co_remote_sleep + co_remote_cancel + co_tx_timeout + co_state_change + co_repeat + co_car_wakeup, 0);
    UT_CHECK_EQ(bswm_car_wakeup, 1);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_development_errors(void)
{
    uint8 buffer[8];
    Nm_StateType state;
    Nm_ModeType mode;
    Std_VersionInfoType version;

    /* not initialised */
    Det_Init(NULL_PTR);
    Nm_Init(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_INIT);
    UT_CHECK_EQ(last_det().ErrorId, NM_E_PARAM_POINTER);
    UT_CHECK_EQ(Nm_NetworkRequest(NET_A), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_NETWORK_REQUEST);
    UT_CHECK_EQ(last_det().ErrorId, NM_E_UNINIT);
    comm_network_mode = 0;
    Nm_NetworkMode(NET_A);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_NETWORK_MODE);
    UT_CHECK_EQ(comm_network_mode, 0);

    /* unknown channel */
    setup_with(&nm_config);
    UT_CHECK_EQ(Nm_PassiveStartUp(0u), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_PASSIVE_START_UP);
    UT_CHECK_EQ(last_det().ErrorId, NM_E_INVALID_CHANNEL);
    UT_CHECK_EQ(Nm_GetState(0u, &state, &mode), E_NOT_OK);
    Nm_BusSleepMode(0u);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_BUS_SLEEP_MODE);
    UT_CHECK_EQ(comm_bus_sleep, 0);
    UT_CHECK_EQ(busnm_calls, 0);

    /* NULL pointers */
    UT_CHECK_EQ(Nm_SetUserData(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, NM_E_PARAM_POINTER);
    UT_CHECK_EQ(Nm_GetUserData(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetPduData(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetNodeIdentifier(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetLocalNodeIdentifier(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Nm_CheckRemoteSleepIndication(NET_A, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetState(NET_A, NULL_PTR, &mode), E_NOT_OK);
    UT_CHECK_EQ(Nm_GetState(NET_A, &state, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_GET_STATE);
    UT_CHECK_EQ(busnm_calls, 0);
    (void)buffer;

    Nm_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, NM_SID_GET_VERSION_INFO);
    Nm_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, NM_MODULE_ID);
}

static void test_init_rejects_channel_without_bus_nm(void)
{
    static const Nm_ChannelConfigType broken[1] = { { NET_A, NM_BUSNM_CANNM, NULL_PTR } };
    static const Nm_ConfigType broken_config = { broken, 1u, NULL_PTR };

    Det_Init(NULL_PTR);
    Nm_Init(&broken_config);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 1);
    UT_CHECK_EQ(Nm_PassiveStartUp(NET_A), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, NM_E_UNINIT);
}

int main(void)
{
    UT_RUN(test_services_are_forwarded);
    UT_RUN(test_missing_bus_nm_services);
    UT_RUN(test_mode_indications_reach_comm);
    UT_RUN(test_other_indications_reach_callouts);
    UT_RUN(test_development_errors);
    UT_RUN(test_init_rejects_channel_without_bus_nm);
    return UT_RESULT();
}
