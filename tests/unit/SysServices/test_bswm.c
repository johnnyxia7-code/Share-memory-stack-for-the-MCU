/* Unit test of the BSW Mode Manager. */
#include "BswM.h"
#include "BswM_ComM.h"
#include "BswM_CanSM.h"
#include "BswM_Dcm.h"
#include "BswM_EcuM.h"
#include "BswM_NvM.h"
#include "Det.h"
#include "utest.h"

enum { PORT_COMM0, PORT_CANSM0, PORT_USER5, PORT_ECUM, PORT_NVM_READALL, PORT_WAKEUP, PORT_DCM, NUM_PORTS };

static char trace[64];
static int  ntrace;
static void log_char(char c) { if (ntrace < 63) { trace[ntrace++] = c; trace[ntrace] = '\0'; } }

static void act_start_pdus(void)  { log_char('S'); }
static void act_stop_pdus(void)   { log_char('s'); }
static void act_run(void)         { log_char('R'); }
static void act_every(void)       { log_char('e'); }
static void act_readall(void)     { log_char('N'); BswM_NvM_CurrentJobMode(NVM_READ_ALL, NVM_REQ_OK); }  /* nested indication */
static void act_initdone(void)    { log_char('I'); }
static void act_wake(void)        { log_char('W'); }
static void act_dcm(void)         { log_char('D'); }

static const BswM_PortType Ports[NUM_PORTS] = {
    { BSWM_SOURCE_COMM,        0u, COMM_NO_COMMUNICATION,       BSWM_IMMEDIATE },
    { BSWM_SOURCE_CANSM,       0u, CANSM_BSWM_NO_COMMUNICATION, BSWM_IMMEDIATE },
    { BSWM_SOURCE_GENERIC,     5u, 0u,                          BSWM_DEFERRED  },
    { BSWM_SOURCE_ECUM_STATE,  0u, ECUM_STATE_STARTUP_ONE,      BSWM_IMMEDIATE },
    { BSWM_SOURCE_NVM_JOB,     NVM_READ_ALL, NVM_REQ_PENDING,   BSWM_IMMEDIATE },
    { BSWM_SOURCE_ECUM_WAKEUP, 0x30u, ECUM_WKSTATUS_NONE,       BSWM_IMMEDIATE },
    { BSWM_SOURCE_DCM_COM_MODE, 0u, DCM_ENABLE_RX_TX_NORM,      BSWM_IMMEDIATE }
};

static const BswM_ConditionType CondFullCom[] = {
    { PORT_COMM0,  BSWM_EQUALS, COMM_FULL_COMMUNICATION },
    { PORT_CANSM0, BSWM_EQUALS, CANSM_BSWM_FULL_COMMUNICATION }
};
static const BswM_ConditionType CondUser[]    = { { PORT_USER5, BSWM_NOT_EQUALS, 0u } };
static const BswM_ConditionType CondStartup[] = { { PORT_ECUM, BSWM_EQUALS, ECUM_STATE_STARTUP_TWO } };
static const BswM_ConditionType CondNvm[]     = { { PORT_NVM_READALL, BSWM_EQUALS, NVM_REQ_OK } };
static const BswM_ConditionType CondWake[]    = { { PORT_WAKEUP, BSWM_EQUALS, ECUM_WKSTATUS_VALIDATED },
                                                  { PORT_USER5, BSWM_EQUALS, 9u } };
static const BswM_ConditionType CondDcm[]     = { { PORT_DCM, BSWM_EQUALS, DCM_DISABLE_RX_TX_NORMAL } };

static const BswM_ActionType ActStart[]   = { act_start_pdus };
static const BswM_ActionType ActStop[]    = { act_stop_pdus };
static const BswM_ActionType ActUser[]    = { act_run, act_every };
static const BswM_ActionType ActReadAll[] = { act_readall };
static const BswM_ActionType ActInit[]    = { act_initdone };
static const BswM_ActionType ActWake[]    = { act_wake };
static const BswM_ActionType ActDcm[]     = { act_dcm };

static const BswM_ActionListType ListStart   = { ActStart, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType ListStop    = { ActStop, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType ListUser    = { ActUser, 2u, BSWM_ON_CONDITION };
static const BswM_ActionListType ListReadAll = { ActReadAll, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType ListInit    = { ActInit, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType ListWake    = { ActWake, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType ListDcm     = { ActDcm, 1u, BSWM_ON_TRIGGER };

static const BswM_RuleType Rules[] = {
    { CondFullCom, 2u, BSWM_AND, BSWM_RULE_FALSE,     &ListStart,   &ListStop },
    { CondUser,    1u, BSWM_AND, BSWM_RULE_UNDEFINED, &ListUser,    NULL_PTR  },
    { CondStartup, 1u, BSWM_AND, BSWM_RULE_FALSE,     &ListReadAll, NULL_PTR  },
    { CondNvm,     1u, BSWM_AND, BSWM_RULE_FALSE,     &ListInit,    NULL_PTR  },
    { CondWake,    2u, BSWM_OR,  BSWM_RULE_FALSE,     &ListWake,    NULL_PTR  },
    { CondDcm,     1u, BSWM_AND, BSWM_RULE_FALSE,     &ListDcm,     NULL_PTR  }
};
static const BswM_ConfigType Config = { Ports, NUM_PORTS, Rules, 6u };

static void setup(void)
{
    Det_Init(NULL_PTR);
    ntrace = 0;
    trace[0] = '\0';
    BswM_Init(&Config);
}

static void test_and_rule_with_trigger_lists(void)
{
    setup();
    BswM_ComM_CurrentMode(0u, COMM_FULL_COMMUNICATION);
    UT_CHECK(strcmp(trace, "") == 0);                       /* rule still false, state unchanged */
    BswM_CanSM_CurrentState(0u, CANSM_BSWM_FULL_COMMUNICATION);
    UT_CHECK(strcmp(trace, "S") == 0);
    BswM_CanSM_CurrentState(0u, CANSM_BSWM_FULL_COMMUNICATION);
    UT_CHECK(strcmp(trace, "S") == 0);                      /* no change: trigger list not repeated */
    BswM_CanSM_CurrentState(0u, CANSM_BSWM_BUS_OFF);
    UT_CHECK(strcmp(trace, "Ss") == 0);
    BswM_ComM_CurrentMode(1u, COMM_FULL_COMMUNICATION);     /* other channel: no port */
    UT_CHECK(strcmp(trace, "Ss") == 0);
    UT_CHECK_EQ(BswM_GetPortValue(PORT_CANSM0), CANSM_BSWM_BUS_OFF);
}

static void test_deferred_port_and_condition_list(void)
{
    setup();
    BswM_RequestMode(5u, 3u);
    UT_CHECK(strcmp(trace, "") == 0);                       /* deferred */
    BswM_MainFunction();
    UT_CHECK(strcmp(trace, "Re") == 0);
    BswM_MainFunction();
    UT_CHECK(strcmp(trace, "Re") == 0);                     /* nothing new requested */
    BswM_RequestMode(5u, 4u);
    BswM_MainFunction();
    UT_CHECK(strcmp(trace, "ReRe") == 0);                   /* condition list runs on every evaluation */
    BswM_RequestMode(6u, 1u);                               /* unknown user is ignored */
    BswM_MainFunction();
    UT_CHECK(strcmp(trace, "ReRe") == 0);
}

static void test_nested_indication_from_action(void)
{
    setup();
    BswM_EcuM_CurrentState(ECUM_STATE_STARTUP_TWO);
    /* the action reports the NvM job result; its rule runs after the first one finished */
    UT_CHECK(strcmp(trace, "NI") == 0);
}

static void test_or_rule_wakeup_mask_and_dcm(void)
{
    setup();
    BswM_EcuM_CurrentWakeup(0x10u, ECUM_WKSTATUS_VALIDATED);    /* one of the sources of the port */
    UT_CHECK(strcmp(trace, "W") == 0);
    BswM_EcuM_CurrentWakeup(0x01u, ECUM_WKSTATUS_VALIDATED);    /* not in the mask */
    UT_CHECK(strcmp(trace, "W") == 0);
    BswM_Dcm_CommunicationMode_CurrentState(0u, DCM_DISABLE_RX_TX_NORMAL);
    UT_CHECK(strcmp(trace, "WD") == 0);
}

/* The last action of a shutdown sequence may de-initialise the BswM itself. */
static int  n_after_deinit;
static void act_deinit(void) { BswM_Deinit(); }
static void act_after(void)  { n_after_deinit++; }

static void test_deinit_from_an_action(void)
{
    static const BswM_PortType ports[] = {
        { BSWM_SOURCE_GENERIC, 1u, 0u, BSWM_IMMEDIATE },
        { BSWM_SOURCE_GENERIC, 2u, 0u, BSWM_IMMEDIATE }
    };
    static const BswM_ConditionType c0[] = { { 0u, BSWM_EQUALS, 1u } };
    static const BswM_ConditionType c1[] = { { 0u, BSWM_EQUALS, 1u }, { 1u, BSWM_EQUALS, 0u } };
    static const BswM_ActionType a0[] = { act_deinit, act_after };
    static const BswM_ActionType a1[] = { act_after };
    static const BswM_ActionListType l0 = { a0, 2u, BSWM_ON_TRIGGER };
    static const BswM_ActionListType l1 = { a1, 1u, BSWM_ON_TRIGGER };
    static const BswM_RuleType rules[] = {
        { c0, 1u, BSWM_AND, BSWM_RULE_FALSE, &l0, NULL_PTR },
        { c1, 2u, BSWM_AND, BSWM_RULE_FALSE, &l1, NULL_PTR }
    };
    static const BswM_ConfigType config = { ports, 2u, rules, 2u };

    Det_Init(NULL_PTR);
    n_after_deinit = 0;
    BswM_Init(&config);
    BswM_RequestMode(1u, 1u);
    UT_CHECK_EQ(n_after_deinit, 1);             /* the running action list completes, later rules do not run */
    BswM_MainFunction();
    BswM_Init(&config);                         /* usable again after a new initialisation */
    BswM_RequestMode(2u, 5u);
    UT_CHECK_EQ(BswM_GetPortValue(1u), 5);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

static void test_errors(void)
{
    static const BswM_ConditionType BadCond[] = { { 20u, BSWM_EQUALS, 0u } };
    static const BswM_RuleType BadRules[] = { { BadCond, 1u, BSWM_AND, BSWM_RULE_FALSE, NULL_PTR, NULL_PTR } };
    static const BswM_ConfigType BadConfig = { Ports, NUM_PORTS, BadRules, 1u };
    Std_VersionInfoType v;

    Det_Init(NULL_PTR);
    BswM_Deinit();
    BswM_RequestMode(5u, 1u);
    BswM_MainFunction();
    BswM_Init(NULL_PTR);
    BswM_Init(&BadConfig);
    UT_CHECK_EQ(Det_GetCount(DET_KIND_DEVELOPMENT), 3);
    BswM_Init(&Config);
    BswM_GetVersionInfo(&v);
    UT_CHECK_EQ(v.moduleID, 42);
    UT_CHECK_EQ(utest_schm_depth(), 0);
}

int main(void)
{
    UT_RUN(test_and_rule_with_trigger_lists);
    UT_RUN(test_deferred_port_and_condition_list);
    UT_RUN(test_nested_indication_from_action);
    UT_RUN(test_or_rule_wakeup_mask_and_dcm);
    UT_RUN(test_deinit_from_an_action);
    UT_RUN(test_errors);
    return UT_RESULT();
}
