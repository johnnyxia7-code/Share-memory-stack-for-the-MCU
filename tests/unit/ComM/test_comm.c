/**
 * @file    test_comm.c
 * @brief   Unit tests of the ComM with stubbed Nm, BswM, Dcm and bus state manager.
 *
 * Channel 0: CAN, NM variant FULL        Channel 3: CAN, NM variant PASSIVE
 * Channel 1: CAN, NM variant LIGHT       Channel 4: CAN, NM variant SLAVE_ACTIVE
 * Channel 2: internal, NM variant NONE
 */
#include "ComM.h"
#include "Nm.h"
#include "BswM_ComM.h"
#include "Dcm_Cbk.h"
#include "Det.h"
#include "utest.h"

#define NUM_CHANNELS    5
#define NUM_USERS       6

#define CH_FULL         0u
#define CH_LIGHT        1u
#define CH_INTERNAL     2u
#define CH_PASSIVE      3u
#define CH_SLAVE        4u

#define USER_FULL       0u
#define USER_LIGHT      1u
#define USER_INTERNAL   2u
#define USER_BOTH       3u      /* channels 0 and 1 */
#define USER_PASSIVE    4u
#define USER_SLAVE      5u

#define MIN_FULL_COM    5u
#define LIGHT_TIMEOUT   3u

/* ------------------------------------------------------------------------- */
/* Stubs                                                                      */
/* ------------------------------------------------------------------------- */
static int nm_request[NUM_CHANNELS];
static int nm_release[NUM_CHANNELS];
static int nm_passive[NUM_CHANNELS];

static int            bussm_request_count[NUM_CHANNELS];
static ComM_ModeType  bussm_requested[NUM_CHANNELS];
static ComM_ModeType  bussm_current[NUM_CHANNELS];
static Std_ReturnType bussm_result;

static int           bswm_count[NUM_CHANNELS];
static ComM_ModeType bswm_mode[NUM_CHANNELS];
static int           bswm_reset;

static int dcm_full[NUM_CHANNELS];
static int dcm_silent[NUM_CHANNELS];
static int dcm_nocom[NUM_CHANNELS];

static int           user_count[NUM_USERS];
static ComM_ModeType user_mode[NUM_USERS];

Std_ReturnType Nm_NetworkRequest(NetworkHandleType NetworkHandle)
{
    nm_request[NetworkHandle]++;
    return E_OK;
}

Std_ReturnType Nm_NetworkRelease(NetworkHandleType NetworkHandle)
{
    nm_release[NetworkHandle]++;
    return E_OK;
}

Std_ReturnType Nm_PassiveStartUp(NetworkHandleType NetworkHandle)
{
    nm_passive[NetworkHandle]++;
    return E_OK;
}

void BswM_ComM_CurrentMode(NetworkHandleType Network, ComM_ModeType RequestedMode)
{
    bswm_count[Network]++;
    bswm_mode[Network] = RequestedMode;
}

void BswM_ComM_InitiateReset(void)
{
    bswm_reset++;
}

void Dcm_ComM_NoComModeEntered(uint8 NetworkId)     { dcm_nocom[NetworkId]++; }
void Dcm_ComM_SilentComModeEntered(uint8 NetworkId) { dcm_silent[NetworkId]++; }
void Dcm_ComM_FullComModeEntered(uint8 NetworkId)   { dcm_full[NetworkId]++; }

static Std_ReturnType BusSM_RequestComMode(NetworkHandleType Network, ComM_ModeType ComM_Mode)
{
    Std_ReturnType retVal;
    bussm_request_count[Network]++;
    if (bussm_result != E_OK) {
        retVal = bussm_result;
    } else {
        bussm_requested[Network] = ComM_Mode;
        retVal = E_OK;
    }

    return retVal;
}

static Std_ReturnType BusSM_GetCurrentComMode(NetworkHandleType Network, ComM_ModeType* ComM_ModePtr)
{
    *ComM_ModePtr = bussm_current[Network];
    return E_OK;
}

static void UserModeNotification(ComM_UserHandleType User, ComM_ModeType ComMode)
{
    user_count[User]++;
    user_mode[User] = ComMode;
}

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
static const ComM_ChannelConfigType channels[NUM_CHANNELS] = {
    { COMM_BUS_TYPE_CAN,      COMM_NM_VARIANT_FULL,         BusSM_RequestComMode, BusSM_GetCurrentComMode, 0u,           0u,            FALSE, FALSE },
    { COMM_BUS_TYPE_CAN,      COMM_NM_VARIANT_LIGHT,        BusSM_RequestComMode, BusSM_GetCurrentComMode, MIN_FULL_COM, LIGHT_TIMEOUT, FALSE, FALSE },
    { COMM_BUS_TYPE_INTERNAL, COMM_NM_VARIANT_NONE,         NULL_PTR,             NULL_PTR,                2u,           0u,            FALSE, FALSE },
    { COMM_BUS_TYPE_CAN,      COMM_NM_VARIANT_PASSIVE,      BusSM_RequestComMode, BusSM_GetCurrentComMode, 0u,           0u,            FALSE, FALSE },
    { COMM_BUS_TYPE_LIN,      COMM_NM_VARIANT_SLAVE_ACTIVE, BusSM_RequestComMode, BusSM_GetCurrentComMode, 0u,           0u,            FALSE, FALSE }
};

static const NetworkHandleType user0_channels[] = { CH_FULL };
static const NetworkHandleType user1_channels[] = { CH_LIGHT };
static const NetworkHandleType user2_channels[] = { CH_INTERNAL };
static const NetworkHandleType user3_channels[] = { CH_FULL, CH_LIGHT };
static const NetworkHandleType user4_channels[] = { CH_PASSIVE };
static const NetworkHandleType user5_channels[] = { CH_SLAVE };

static const ComM_UserConfigType users[NUM_USERS] = {
    { user0_channels, 1u, UserModeNotification },
    { user1_channels, 1u, UserModeNotification },
    { user2_channels, 1u, UserModeNotification },
    { user3_channels, 2u, UserModeNotification },
    { user4_channels, 1u, NULL_PTR },
    { user5_channels, 1u, UserModeNotification }
};

/* default: inhibition features enabled, ECU takes part in both inhibition kinds */
static const ComM_ConfigType config = {
    channels, NUM_CHANNELS, users, NUM_USERS, TRUE, TRUE, FALSE, FALSE,
    (ComM_InhibitionStatusType)(COMM_INHIBITION_WAKEUP | COMM_INHIBITION_LIMIT_TO_NO_COM)
};

static const ComM_ConfigType config_sync_wakeup_reset = {
    channels, NUM_CHANNELS, users, NUM_USERS, TRUE, TRUE, TRUE, TRUE,
    (ComM_InhibitionStatusType)(COMM_INHIBITION_WAKEUP | COMM_INHIBITION_LIMIT_TO_NO_COM)
};

static const ComM_ConfigType config_no_inhibition = {
    channels, NUM_CHANNELS, users, NUM_USERS, FALSE, FALSE, FALSE, FALSE, 0u
};

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */
static void setup_with(const ComM_ConfigType* cfg)
{
    Det_Init(NULL_PTR);
    memset(nm_request, 0, sizeof(nm_request));
    memset(nm_release, 0, sizeof(nm_release));
    memset(nm_passive, 0, sizeof(nm_passive));
    memset(bussm_request_count, 0, sizeof(bussm_request_count));
    memset(bussm_requested, 0, sizeof(bussm_requested));
    memset(bussm_current, 0, sizeof(bussm_current));
    memset(bswm_count, 0, sizeof(bswm_count));
    memset(bswm_mode, 0, sizeof(bswm_mode));
    memset(dcm_full, 0, sizeof(dcm_full));
    memset(dcm_silent, 0, sizeof(dcm_silent));
    memset(dcm_nocom, 0, sizeof(dcm_nocom));
    memset(user_count, 0, sizeof(user_count));
    memset(user_mode, 0, sizeof(user_mode));
    bussm_result = E_OK;
    bswm_reset   = 0;
    ComM_Init(cfg);
}

static void setup(void)
{
    uint8 ch;

    setup_with(&config);
    for (ch = 0u; ch < NUM_CHANNELS; ch++) {
        ComM_CommunicationAllowed(ch, TRUE);
    }
}

static ComM_StateType state_of(NetworkHandleType channel)
{
    ComM_StateType state = 0xFFu;

    (void)ComM_GetState(channel, &state);
    return state;
}

static void run(NetworkHandleType channel, unsigned cycles)
{
    unsigned i;

    for (i = 0u; i < cycles; i++) {
        ComM_MainFunction(channel);
    }
}

/* The bus state manager reaches the mode and indicates it. */
static void indicate(NetworkHandleType channel, ComM_ModeType mode)
{
    bussm_current[channel] = mode;
    ComM_BusSM_ModeIndication(channel, mode);
}

static Det_LogEntryType last_det(void)
{
    Det_LogEntryType entry;

    memset(&entry, 0, sizeof(entry));
    (void)Det_GetLastEntry(&entry);
    return entry;
}

/* Brings the FULL-NM channel into FULL_COM / NETWORK_REQUESTED by a user request. */
static void full_channel_up(void)
{
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    indicate(CH_FULL, COMM_FULL_COMMUNICATION);
}

/* ------------------------------------------------------------------------- */
/* Tests                                                                      */
/* ------------------------------------------------------------------------- */
static void test_init_state(void)
{
    ComM_InitStatusType status = COMM_UNINIT;
    ComM_ModeType mode = COMM_FULL_COMMUNICATION;
    uint8 ch;

    setup();
    UT_CHECK_EQ(ComM_GetStatus(&status), E_OK);
    UT_CHECK_EQ(status, COMM_INIT);
    for (ch = 0u; ch < NUM_CHANNELS; ch++) {
        UT_CHECK_EQ(state_of(ch), COMM_NO_COM_NO_PENDING_REQUEST);
        run(ch, 3u);
        UT_CHECK_EQ(state_of(ch), COMM_NO_COM_NO_PENDING_REQUEST);
        /* the default state is not indicated (SWS_ComM_00313) */
        UT_CHECK_EQ(bswm_count[ch], 0);
        UT_CHECK_EQ(bussm_request_count[ch], 0);
    }
    UT_CHECK_EQ(ComM_GetRequestedComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_uninit_is_reported(void)
{
    ComM_ModeType mode;
    ComM_StateType state;
    ComM_InitStatusType status = COMM_INIT;

    Det_Init(NULL_PTR);
    ComM_Init(NULL_PTR);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_PARAM_POINTER);
    UT_CHECK_EQ(ComM_GetStatus(&status), E_OK);
    UT_CHECK_EQ(status, COMM_UNINIT);

    UT_CHECK_EQ(ComM_RequestComMode(0u, COMM_FULL_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_REQUEST_COM_MODE);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_UNINIT);
    UT_CHECK_EQ(ComM_GetCurrentComMode(0u, &mode), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetState(0u, &state), E_NOT_OK);
    UT_CHECK_EQ(ComM_LimitECUToNoComMode(TRUE), E_NOT_OK);
    ComM_BusSM_ModeIndication(0u, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_BUSSM_MODE_INDICATION);
    ComM_Nm_BusSleepMode(0u);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_NM_BUS_SLEEP_MODE);
    ComM_DCM_ActiveDiagnostic(0u);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_DCM_ACTIVE_DIAGNOSTIC);
    ComM_DeInit();
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_DEINIT);

    /* the main function returns silently */
    {
        uint32 before = Det_GetCount(DET_KIND_DEVELOPMENT);
        ComM_MainFunction(0u);
        UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), before);
    }
}

static void test_init_rejects_invalid_configuration(void)
{
    static const ComM_ChannelConfigType no_bussm[1] = {
        { COMM_BUS_TYPE_CAN, COMM_NM_VARIANT_FULL, NULL_PTR, NULL_PTR, 0u, 0u, FALSE, FALSE }
    };
    static const ComM_ConfigType cfg_no_bussm = { no_bussm, 1u, NULL_PTR, 0u, FALSE, FALSE, FALSE, FALSE, 0u };
    static const ComM_ConfigType cfg_too_many = { channels, (uint8)(NUM_CHANNELS + 1), users, NUM_USERS, FALSE, FALSE, FALSE, FALSE, 0u };
    static const NetworkHandleType bad_channel[] = { 9u };
    static const ComM_UserConfigType bad_user[1] = { { bad_channel, 1u, NULL_PTR } };
    static const ComM_ConfigType cfg_bad_user = { channels, NUM_CHANNELS, bad_user, 1u, FALSE, FALSE, FALSE, FALSE, 0u };
    ComM_InitStatusType status = COMM_INIT;

    Det_Init(NULL_PTR);
    ComM_Init(&cfg_no_bussm);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_INIT_FAILED);
    (void)ComM_GetStatus(&status);
    UT_CHECK_EQ(status, COMM_UNINIT);

    ComM_Init(&cfg_too_many);
    (void)ComM_GetStatus(&status);
    UT_CHECK_EQ(status, COMM_UNINIT);

    ComM_Init(&cfg_bad_user);
    (void)ComM_GetStatus(&status);
    UT_CHECK_EQ(status, COMM_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
}

static void test_parameter_checks(void)
{
    ComM_ModeType mode;
    ComM_InhibitionStatusType inhibition;
    Std_VersionInfoType version;

    setup();
    UT_CHECK_EQ(ComM_RequestComMode(NUM_USERS, COMM_FULL_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_WRONG_PARAMETERS);
    /* SILENT is not a valid user request (SWS_ComM_00151) */
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_SILENT_COMMUNICATION), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_WRONG_PARAMETERS);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_FULL, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_PARAM_POINTER);
    UT_CHECK_EQ(ComM_GetMaxComMode(USER_FULL, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetRequestedComMode(USER_FULL, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetRequestedComMode(NUM_USERS, &mode), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetState(NUM_CHANNELS, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetState(CH_FULL, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetInhibitionStatus(NUM_CHANNELS, &inhibition), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetInhibitionStatus(CH_FULL, NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_PreventWakeUp(NUM_CHANNELS, TRUE), E_NOT_OK);
    UT_CHECK_EQ(ComM_LimitChannelToNoComMode(NUM_CHANNELS, TRUE), E_NOT_OK);
    UT_CHECK_EQ(ComM_ReadInhibitCounter(NULL_PTR), E_NOT_OK);
    UT_CHECK_EQ(ComM_GetStatus(NULL_PTR), E_NOT_OK);
    ComM_BusSM_ModeIndication(NUM_CHANNELS, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_WRONG_PARAMETERS);
    ComM_BusSM_ModeIndication(CH_FULL, 7u);
    UT_CHECK_EQ(last_det().ErrorId, COMM_E_WRONG_PARAMETERS);
    UT_CHECK_EQ(bswm_count[CH_FULL], 0);
    ComM_MainFunction(NUM_CHANNELS);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_MAIN_FUNCTION);

    ComM_GetVersionInfo(NULL_PTR);
    UT_CHECK_EQ(last_det().ApiId, COMM_SID_GET_VERSION_INFO);
    ComM_GetVersionInfo(&version);
    UT_CHECK_EQ(version.moduleID, COMM_MODULE_ID);
}

static void test_request_waits_for_communication_allowed(void)
{
    setup_with(&config);       /* CommunicationAllowed is FALSE after init (SWS_ComM_00884) */

    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 3u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_REQUEST_PENDING);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 0);
    UT_CHECK_EQ(nm_request[CH_FULL], 0);

    /* request withdrawn: back to the default sub-state (SWS_ComM_00897) */
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);

    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_REQUEST_PENDING);
    ComM_CommunicationAllowed(CH_FULL, TRUE);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);

    /* forbidding communication has no effect outside REQUEST_PENDING (SWS_ComM_00896) */
    ComM_CommunicationAllowed(CH_FULL, FALSE);
    run(CH_FULL, 2u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_full_nm_startup_and_shutdown(void)
{
    ComM_ModeType mode = COMM_NO_COMMUNICATION;

    setup();

    /* user request: NO_COM -> FULL_COM / NETWORK_REQUESTED in one cycle */
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);   /* executed by the main function only */
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 1);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(nm_request[CH_FULL], 1);
    UT_CHECK_EQ(nm_passive[CH_FULL], 0);
    UT_CHECK_EQ(ComM_GetRequestedComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);

    /* nothing is indicated before the bus state manager reached the mode */
    UT_CHECK_EQ(bswm_count[CH_FULL], 0);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);

    indicate(CH_FULL, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(bswm_count[CH_FULL], 1);
    UT_CHECK_EQ(bswm_mode[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(dcm_full[CH_FULL], 1);
    UT_CHECK_EQ(user_count[USER_FULL], 1);
    UT_CHECK_EQ(user_mode[USER_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);

    /* a repeated indication of the same mode is not forwarded again */
    indicate(CH_FULL, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(bswm_count[CH_FULL], 1);
    UT_CHECK_EQ(dcm_full[CH_FULL], 1);

    /* the Nm reporting Network Mode changes nothing while the network is requested */
    ComM_Nm_NetworkMode(CH_FULL);
    run(CH_FULL, 5u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 1);
    UT_CHECK_EQ(nm_request[CH_FULL], 1);

    /* release: READY_SLEEP, network released (SWS_ComM_00888, 00133) */
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 1);
    run(CH_FULL, 10u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);        /* waits for the Nm */

    /* Prepare Bus-Sleep: SILENT_COM (SWS_ComM_00826, 00071) */
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_SILENT_COM);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 2);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_SILENT_COMMUNICATION);
    indicate(CH_FULL, COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(bswm_mode[CH_FULL], COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(dcm_silent[CH_FULL], 1);
    UT_CHECK_EQ(user_mode[USER_FULL], COMM_SILENT_COMMUNICATION);

    /* Bus-Sleep: NO_COM (SWS_ComM_00295, 00073) */
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 3);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);                              /* already released */
    indicate(CH_FULL, COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(bswm_count[CH_FULL], 3);
    UT_CHECK_EQ(bswm_mode[CH_FULL], COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(dcm_nocom[CH_FULL], 1);
    UT_CHECK_EQ(user_count[USER_FULL], 3);
    UT_CHECK_EQ(user_mode[USER_FULL], COMM_NO_COMMUNICATION);

    /* the other channels were never touched */
    UT_CHECK_EQ(bussm_request_count[CH_LIGHT], 0);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

static void test_silent_com_leaves_on_network_mode_or_request(void)
{
    setup();
    full_channel_up();
    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_SILENT_COM);

    /* another node restarted the network: FULL_COM / READY_SLEEP (SWS_ComM_00296) */
    ComM_Nm_NetworkMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(nm_request[CH_FULL], 1);              /* no new network request */
    UT_CHECK_EQ(nm_passive[CH_FULL], 0);

    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_SILENT_COM);

    /* a user request in SILENT_COM restarts the network (SWS_ComM_00877) */
    (void)ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(nm_request[CH_FULL], 2);
}

static void test_events_are_processed_in_order(void)
{
    setup();
    full_channel_up();
    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);

    /* Prepare Bus-Sleep followed by Network Mode within one cycle ends in READY_SLEEP ... */
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    ComM_Nm_NetworkMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);

    /* ... and Prepare Bus-Sleep followed by Bus-Sleep in NO_COM */
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_NO_COMMUNICATION);
}

static void test_ready_sleep_back_to_network_requested(void)
{
    setup();
    full_channel_up();
    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);

    (void)ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);   /* SWS_ComM_00882 */
    UT_CHECK_EQ(nm_request[CH_FULL], 2);                                /* SWS_ComM_00869 */
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 1);                       /* still full communication */
}

static void test_bus_sleep_while_network_requested_restarts(void)
{
    setup();
    full_channel_up();

    /* the cluster went to sleep although this node still needs the bus (SWS_ComM_00637) */
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    /* NO_COM was passed and, as the request is still present, the channel restarts */
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 3);       /* FULL, NO_COM, FULL */
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);                /* SWS_ComM_00288 */
    UT_CHECK_EQ(nm_request[CH_FULL], 2);
}

static void test_passive_wakeup(void)
{
    setup();

    ComM_EcuM_WakeUpIndication(CH_FULL);
    run(CH_FULL, 1u);
    /* passive start-up of the Nm, no network request (SWS_ComM_00665); without
     * any request the channel immediately is ready to sleep (SWS_ComM_00888) */
    UT_CHECK_EQ(nm_passive[CH_FULL], 1);
    UT_CHECK_EQ(nm_request[CH_FULL], 0);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);
    /* only the indicated channel woke up */
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_NO_COM_NO_PENDING_REQUEST);

    /* the wake-up reason is consumed: after the shutdown the channel stays down */
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 2u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);

    /* restart and network start indications of the Nm act the same way */
    ComM_Nm_RestartIndication(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(nm_passive[CH_FULL], 2);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);

    ComM_Nm_NetworkStartIndication(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(nm_passive[CH_FULL], 3);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);

    /* wake-up indications are ignored while the channel is awake */
    ComM_EcuM_WakeUpIndication(CH_FULL);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 2u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
}

static void test_passive_wakeup_waits_for_communication_allowed(void)
{
    setup_with(&config);

    ComM_Nm_NetworkStartIndication(CH_FULL);
    run(CH_FULL, 3u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_REQUEST_PENDING);
    UT_CHECK_EQ(nm_passive[CH_FULL], 0);
    ComM_CommunicationAllowed(CH_FULL, TRUE);          /* SWS_ComM_00583 */
    run(CH_FULL, 1u);
    UT_CHECK_EQ(nm_passive[CH_FULL], 1);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
}

static void test_synchronous_wakeup(void)
{
    uint8 ch;

    setup_with(&config_sync_wakeup_reset);
    for (ch = 0u; ch < NUM_CHANNELS; ch++) {
        ComM_CommunicationAllowed(ch, TRUE);
    }
    ComM_EcuM_WakeUpIndication(CH_LIGHT);              /* SWS_ComM_00694 */
    for (ch = 0u; ch < NUM_CHANNELS; ch++) {
        run(ch, 1u);
        UT_CHECK(state_of(ch) != COMM_NO_COM_NO_PENDING_REQUEST);
    }
    UT_CHECK_EQ(nm_passive[CH_FULL], 1);
    UT_CHECK_EQ(nm_passive[CH_PASSIVE], 1);
    UT_CHECK_EQ(bussm_requested[CH_LIGHT], COMM_FULL_COMMUNICATION);
}

static void test_active_diagnostic(void)
{
    setup();

    /* diagnostics counts as a full communication request (SWS_ComM_00876, 00870) */
    ComM_DCM_ActiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_FULL], 1);
    run(CH_FULL, 20u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);

    ComM_DCM_InactiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);

    /* back to NETWORK_REQUESTED from READY_SLEEP (SWS_ComM_00883) and from SILENT_COM (SWS_ComM_00878) */
    ComM_DCM_ActiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_FULL], 2);
    ComM_DCM_InactiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_SILENT_COM);
    ComM_DCM_ActiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_FULL], 3);

    /* a passive channel is not kept awake by diagnostics (SWS_ComM_00866) */
    ComM_DCM_ActiveDiagnostic(CH_PASSIVE);
    run(CH_PASSIVE, 2u);
    UT_CHECK_EQ(state_of(CH_PASSIVE), COMM_NO_COM_NO_PENDING_REQUEST);
}

static void test_light_variant_timers(void)
{
    unsigned i;

    setup();
    UT_CHECK_EQ(ComM_RequestComMode(USER_LIGHT, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_LIGHT], 0);              /* SWS_ComM_00667 */
    UT_CHECK_EQ(nm_passive[CH_LIGHT], 0);
    indicate(CH_LIGHT, COMM_FULL_COMMUNICATION);

    /* released at once: the minimum full communication duration still applies (SWS_ComM_00889) */
    (void)ComM_RequestComMode(USER_LIGHT, COMM_NO_COMMUNICATION);
    for (i = 0u; i < (MIN_FULL_COM - 1u); i++) {
        run(CH_LIGHT, 1u);
        UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);
    }
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_READY_SLEEP);

    /* a new request cancels the light timeout (SWS_ComM_00892) */
    run(CH_LIGHT, LIGHT_TIMEOUT - 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_READY_SLEEP);
    (void)ComM_RequestComMode(USER_LIGHT, COMM_FULL_COMMUNICATION);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);
    run(CH_LIGHT, 20u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);

    /* released after the minimum duration: READY_SLEEP at once, NO_COM after the light timeout (SWS_ComM_00610) */
    (void)ComM_RequestComMode(USER_LIGHT, COMM_NO_COMMUNICATION);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_READY_SLEEP);
    run(CH_LIGHT, LIGHT_TIMEOUT - 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(bussm_request_count[CH_LIGHT], 1);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bussm_request_count[CH_LIGHT], 2);
    UT_CHECK_EQ(bussm_requested[CH_LIGHT], COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(nm_release[CH_LIGHT], 0);
}

static void test_internal_channel(void)
{
    ComM_ModeType mode = COMM_NO_COMMUNICATION;

    setup();
    UT_CHECK_EQ(ComM_RequestComMode(USER_INTERNAL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_INTERNAL, 1u);
    UT_CHECK_EQ(state_of(CH_INTERNAL), COMM_FULL_COM_NETWORK_REQUESTED);
    /* no bus state manager: the mode is reached and indicated at once (SWS_ComM_00664) */
    UT_CHECK_EQ(bussm_request_count[CH_INTERNAL], 0);
    UT_CHECK_EQ(bswm_count[CH_INTERNAL], 1);
    UT_CHECK_EQ(bswm_mode[CH_INTERNAL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(user_mode[USER_INTERNAL], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_INTERNAL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);

    run(CH_INTERNAL, 5u);
    (void)ComM_RequestComMode(USER_INTERNAL, COMM_NO_COMMUNICATION);
    run(CH_INTERNAL, 1u);
    /* READY_SLEEP is left immediately on an internal channel (SWS_ComM_00671) */
    UT_CHECK_EQ(state_of(CH_INTERNAL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bswm_count[CH_INTERNAL], 2);
    UT_CHECK_EQ(bswm_mode[CH_INTERNAL], COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(dcm_nocom[CH_INTERNAL], 1);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_INTERNAL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
}

static void test_passive_variant(void)
{
    setup();

    ComM_EcuM_WakeUpIndication(CH_PASSIVE);
    run(CH_PASSIVE, 1u);
    /* SWS_ComM_00915: a passive channel never stays in NETWORK_REQUESTED */
    UT_CHECK_EQ(state_of(CH_PASSIVE), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_passive[CH_PASSIVE], 1);
    UT_CHECK_EQ(nm_request[CH_PASSIVE], 0);
    UT_CHECK_EQ(nm_release[CH_PASSIVE], 0);
    UT_CHECK_EQ(bussm_requested[CH_PASSIVE], COMM_FULL_COMMUNICATION);

    /* a user request cannot keep the bus awake */
    (void)ComM_RequestComMode(USER_PASSIVE, COMM_FULL_COMMUNICATION);
    run(CH_PASSIVE, 5u);
    UT_CHECK_EQ(state_of(CH_PASSIVE), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_request[CH_PASSIVE], 0);
    (void)ComM_RequestComMode(USER_PASSIVE, COMM_NO_COMMUNICATION);

    ComM_Nm_PrepareBusSleepMode(CH_PASSIVE);
    run(CH_PASSIVE, 1u);
    UT_CHECK_EQ(state_of(CH_PASSIVE), COMM_SILENT_COM);
    ComM_Nm_BusSleepMode(CH_PASSIVE);
    run(CH_PASSIVE, 1u);
    UT_CHECK_EQ(state_of(CH_PASSIVE), COMM_NO_COM_NO_PENDING_REQUEST);
}

static void test_slave_variant(void)
{
    setup();
    (void)ComM_RequestComMode(USER_SLAVE, COMM_FULL_COMMUNICATION);
    run(CH_SLAVE, 1u);
    UT_CHECK_EQ(state_of(CH_SLAVE), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_SLAVE], 0);
    UT_CHECK_EQ(nm_passive[CH_SLAVE], 0);

    /* an Nm prepare-bus-sleep indication is not relevant for a slave channel */
    ComM_Nm_PrepareBusSleepMode(CH_SLAVE);
    run(CH_SLAVE, 1u);
    UT_CHECK_EQ(state_of(CH_SLAVE), COMM_FULL_COM_NETWORK_REQUESTED);

    (void)ComM_RequestComMode(USER_SLAVE, COMM_NO_COMMUNICATION);
    run(CH_SLAVE, 1u);
    UT_CHECK_EQ(state_of(CH_SLAVE), COMM_FULL_COM_READY_SLEEP);      /* SWS_ComM_01017 */
    run(CH_SLAVE, 5u);
    UT_CHECK_EQ(state_of(CH_SLAVE), COMM_FULL_COM_READY_SLEEP);

    ComM_BusSM_BusSleepMode(CH_SLAVE);                               /* SWS_ComM_01018 */
    run(CH_SLAVE, 1u);
    UT_CHECK_EQ(state_of(CH_SLAVE), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bussm_requested[CH_SLAVE], COMM_NO_COMMUNICATION);

    /* the bus sleep indication of a bus state manager is ignored on NM channels */
    full_channel_up();
    ComM_BusSM_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_refused_bus_request_is_repeated(void)
{
    setup();
    bussm_result = E_NOT_OK;
    (void)ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 1);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_NO_COMMUNICATION);     /* not accepted */
    run(CH_FULL, 2u);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 3);

    bussm_result = E_OK;
    run(CH_FULL, 1u);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 4);
    UT_CHECK_EQ(bussm_requested[CH_FULL], COMM_FULL_COMMUNICATION);
    run(CH_FULL, 3u);
    UT_CHECK_EQ(bussm_request_count[CH_FULL], 4);                     /* accepted: no further repetition */
    UT_CHECK_EQ(nm_request[CH_FULL], 1);
}

static void test_limit_to_no_com(void)
{
    ComM_InhibitionStatusType inhibition = 0u;
    ComM_ModeType mode = COMM_FULL_COMMUNICATION;
    uint16 counter = 0xFFFFu;

    setup();
    full_channel_up();

    /* SWS_ComM_00303: the limitation forces the channel towards NO_COM */
    UT_CHECK_EQ(ComM_LimitChannelToNoComMode(CH_FULL, TRUE), E_OK);
    UT_CHECK_EQ(ComM_GetInhibitionStatus(CH_FULL, &inhibition), E_OK);
    UT_CHECK_EQ(inhibition, COMM_INHIBITION_LIMIT_TO_NO_COM);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(nm_release[CH_FULL], 1);

    /* the still pending user request does not bring the channel back (SWS_ComM_00215) */
    run(CH_FULL, 3u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    UT_CHECK_EQ(ComM_GetMaxComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    UT_CHECK_EQ(ComM_ReadInhibitCounter(&counter), E_OK);
    UT_CHECK_EQ(counter, 1);
    UT_CHECK_EQ(ComM_RequestComMode(USER_BOTH, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    (void)ComM_ReadInhibitCounter(&counter);
    UT_CHECK_EQ(counter, 2);
    UT_CHECK_EQ(ComM_ResetInhibitCounter(), E_OK);
    (void)ComM_ReadInhibitCounter(&counter);
    UT_CHECK_EQ(counter, 0);
    (void)ComM_RequestComMode(USER_BOTH, COMM_NO_COMMUNICATION);

    /* shutdown: the user request that was overruled is cleared (SWS_ComM_00582) */
    ComM_Nm_PrepareBusSleepMode(CH_FULL);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(ComM_GetRequestedComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
    UT_CHECK_EQ(bswm_reset, 0);                         /* ComMResetAfterForcingNoComm is FALSE */

    /* limitation removed: requests are granted again */
    UT_CHECK_EQ(ComM_LimitChannelToNoComMode(CH_FULL, FALSE), E_OK);
    UT_CHECK_EQ(ComM_GetMaxComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_limit_to_no_com_requests_stay_stored(void)
{
    ComM_ModeType mode = COMM_NO_COMMUNICATION;

    setup();
    UT_CHECK_EQ(ComM_LimitECUToNoComMode(TRUE), E_OK);
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    UT_CHECK_EQ(ComM_RequestComMode(USER_LIGHT, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    run(CH_FULL, 3u);
    run(CH_LIGHT, 3u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_NO_COM_NO_PENDING_REQUEST);
    /* the request is stored (SWS_ComM_00839) and granted once the limitation is gone (SWS_ComM_00840) */
    UT_CHECK_EQ(ComM_GetRequestedComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ComM_LimitECUToNoComMode(FALSE), E_OK);
    run(CH_FULL, 1u);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_limit_to_no_com_not_during_diagnostics_and_reset(void)
{
    uint8 ch;

    setup_with(&config_sync_wakeup_reset);              /* ComMResetAfterForcingNoComm TRUE */
    for (ch = 0u; ch < NUM_CHANNELS; ch++) {
        ComM_CommunicationAllowed(ch, TRUE);
    }
    full_channel_up();
    ComM_DCM_ActiveDiagnostic(CH_FULL);
    UT_CHECK_EQ(ComM_LimitChannelToNoComMode(CH_FULL, TRUE), E_OK);
    run(CH_FULL, 3u);
    /* the inhibition is inactive during an active diagnostic session (SWS_ComM_00182) */
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);

    ComM_DCM_InactiveDiagnostic(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(bswm_reset, 1);                         /* SWS_ComM_00355 */
}

static void test_wakeup_inhibition(void)
{
    ComM_InhibitionStatusType inhibition = 0u;
    ComM_ModeType mode = COMM_FULL_COMMUNICATION;

    setup();
    UT_CHECK_EQ(ComM_PreventWakeUp(CH_FULL, TRUE), E_OK);
    UT_CHECK_EQ(ComM_GetInhibitionStatus(CH_FULL, &inhibition), E_OK);
    UT_CHECK_EQ(inhibition, COMM_INHIBITION_WAKEUP);

    /* SWS_ComM_00218/00302: a user cannot wake the bus */
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    UT_CHECK_EQ(ComM_GetMaxComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
    run(CH_FULL, 3u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);

    /* SWS_ComM_00066: the passive wake-up is never inhibited */
    ComM_EcuM_WakeUpIndication(CH_FULL);
    run(CH_FULL, 1u);
    /* SWS_ComM_00219: with the bus awake the stored request is effective */
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(nm_request[CH_FULL], 1);
    UT_CHECK_EQ(ComM_GetMaxComMode(USER_FULL, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);

    /* removing the inhibition */
    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    UT_REQUIRE_EQ(state_of(CH_FULL), COMM_NO_COM_NO_PENDING_REQUEST);
    UT_CHECK_EQ(ComM_PreventWakeUp(CH_FULL, FALSE), E_OK);
    UT_CHECK_EQ(ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_inhibition_configuration(void)
{
    static const ComM_ChannelConfigType inhibited_channels[1] = {
        { COMM_BUS_TYPE_CAN, COMM_NM_VARIANT_FULL, BusSM_RequestComMode, BusSM_GetCurrentComMode, 0u, 0u, TRUE, TRUE }
    };
    static const ComM_ConfigType inhibited = {
        inhibited_channels, 1u, users, 1u, TRUE, TRUE, FALSE, FALSE,
        (ComM_InhibitionStatusType)(COMM_INHIBITION_WAKEUP | COMM_INHIBITION_LIMIT_TO_NO_COM)
    };
    ComM_InhibitionStatusType inhibition = 0u;

    /* features disabled by configuration */
    setup_with(&config_no_inhibition);
    UT_CHECK_EQ(ComM_PreventWakeUp(CH_FULL, TRUE), E_NOT_OK);
    UT_CHECK_EQ(ComM_LimitChannelToNoComMode(CH_FULL, TRUE), E_NOT_OK);
    UT_CHECK_EQ(ComM_LimitECUToNoComMode(TRUE), E_NOT_OK);

    /* ComMNoCom / ComMNoWakeup preset the inhibition status */
    setup_with(&inhibited);
    ComM_CommunicationAllowed(0u, TRUE);
    UT_CHECK_EQ(ComM_GetInhibitionStatus(0u, &inhibition), E_OK);
    UT_CHECK_EQ(inhibition, COMM_INHIBITION_WAKEUP | COMM_INHIBITION_LIMIT_TO_NO_COM);
    UT_CHECK_EQ(ComM_RequestComMode(0u, COMM_FULL_COMMUNICATION), COMM_E_MODE_LIMITATION);
    run(0u, 2u);
    UT_CHECK_EQ(state_of(0u), COMM_NO_COM_NO_PENDING_REQUEST);

    /* an ECU that is not part of the inhibition groups ignores the status */
    UT_CHECK_EQ(ComM_SetECUGroupClassification(0u), E_OK);
    UT_CHECK_EQ(ComM_RequestComMode(0u, COMM_FULL_COMMUNICATION), E_OK);
    run(0u, 1u);
    UT_CHECK_EQ(state_of(0u), COMM_FULL_COM_NETWORK_REQUESTED);
}

static void test_user_on_two_channels(void)
{
    ComM_ModeType mode = COMM_FULL_COMMUNICATION;

    setup();
    UT_CHECK_EQ(ComM_RequestComMode(USER_BOTH, COMM_FULL_COMMUNICATION), E_OK);
    run(CH_FULL, 1u);
    run(CH_LIGHT, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    UT_CHECK_EQ(state_of(CH_LIGHT), COMM_FULL_COM_NETWORK_REQUESTED);

    /* the user sees the lowest mode of its channels (SWS_ComM_00663, 00176) */
    indicate(CH_FULL, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(user_count[USER_BOTH], 0);
    UT_CHECK_EQ(user_count[USER_FULL], 1);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_BOTH, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_NO_COMMUNICATION);
    indicate(CH_LIGHT, COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(user_count[USER_BOTH], 1);
    UT_CHECK_EQ(user_mode[USER_BOTH], COMM_FULL_COMMUNICATION);
    UT_CHECK_EQ(user_count[USER_LIGHT], 1);
    UT_CHECK_EQ(ComM_GetCurrentComMode(USER_BOTH, &mode), E_OK);
    UT_CHECK_EQ(mode, COMM_FULL_COMMUNICATION);

    /* "highest wins": the channel stays up as long as one of its users needs it (SWS_ComM_00686) */
    (void)ComM_RequestComMode(USER_FULL, COMM_FULL_COMMUNICATION);
    (void)ComM_RequestComMode(USER_BOTH, COMM_NO_COMMUNICATION);
    run(CH_FULL, 2u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_NETWORK_REQUESTED);
    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    UT_CHECK_EQ(state_of(CH_FULL), COMM_FULL_COM_READY_SLEEP);

    indicate(CH_FULL, COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(user_count[USER_BOTH], 2);
    UT_CHECK_EQ(user_mode[USER_BOTH], COMM_SILENT_COMMUNICATION);
    UT_CHECK_EQ(user_count[USER_LIGHT], 1);
}

static void test_deinit_requires_no_communication(void)
{
    ComM_InitStatusType status = COMM_UNINIT;

    setup();
    full_channel_up();
    ComM_DeInit();
    (void)ComM_GetStatus(&status);
    UT_CHECK_EQ(status, COMM_INIT);                     /* SWS_ComM_00794 */

    (void)ComM_RequestComMode(USER_FULL, COMM_NO_COMMUNICATION);
    run(CH_FULL, 1u);
    ComM_Nm_BusSleepMode(CH_FULL);
    run(CH_FULL, 1u);
    ComM_DeInit();
    (void)ComM_GetStatus(&status);
    UT_CHECK_EQ(status, COMM_UNINIT);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 0);
}

int main(void)
{
    UT_RUN(test_init_state);
    UT_RUN(test_uninit_is_reported);
    UT_RUN(test_init_rejects_invalid_configuration);
    UT_RUN(test_parameter_checks);
    UT_RUN(test_request_waits_for_communication_allowed);
    UT_RUN(test_full_nm_startup_and_shutdown);
    UT_RUN(test_silent_com_leaves_on_network_mode_or_request);
    UT_RUN(test_events_are_processed_in_order);
    UT_RUN(test_ready_sleep_back_to_network_requested);
    UT_RUN(test_bus_sleep_while_network_requested_restarts);
    UT_RUN(test_passive_wakeup);
    UT_RUN(test_passive_wakeup_waits_for_communication_allowed);
    UT_RUN(test_synchronous_wakeup);
    UT_RUN(test_active_diagnostic);
    UT_RUN(test_light_variant_timers);
    UT_RUN(test_internal_channel);
    UT_RUN(test_passive_variant);
    UT_RUN(test_slave_variant);
    UT_RUN(test_refused_bus_request_is_repeated);
    UT_RUN(test_limit_to_no_com);
    UT_RUN(test_limit_to_no_com_requests_stay_stored);
    UT_RUN(test_limit_to_no_com_not_during_diagnostics_and_reset);
    UT_RUN(test_wakeup_inhibition);
    UT_RUN(test_inhibition_configuration);
    UT_RUN(test_user_on_two_channels);
    UT_RUN(test_deinit_requires_no_communication);
    UT_CHECK_EQ(utest_schm_depth(), 0);
    UT_CHECK_EQ(utest_schm_underflows(), 0);
    return UT_RESULT();
}
