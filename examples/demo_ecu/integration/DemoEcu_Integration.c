/**
 * @file    DemoEcu_Integration.c
 * @brief   Integration code of the demo ECU.
 *
 * Contains what an integrator writes (or a configuration tool generates) to
 * turn the BSW modules into one ECU: the OS objects, the BSW tasks, the EcuM
 * callouts and the BswM rules that sequence start-up, communication control
 * and shutdown.
 *
 * Start-up sequence
 *   EcuM_Init           Det, Dem pre-init, Mcu, Can, Fls
 *   StartOS             OsTask_Init runs EcuM_StartupTwo: SchM, BswM
 *   BswM rule Startup   Fee, NvM, NvM_ReadAll                (EcuM state STARTUP_TWO)
 *   BswM rule ReadAll   CanIf ... Dcm, transformers, RTE     (ReadAll finished)
 *   BswM rule ComOn     Com I-PDU groups                     (ComM and CanSM in full communication)
 *
 * Shutdown (UDS ECU reset)
 *   Dcm callout -> BswM rule Reset: Dem_Shutdown, NvM_WriteAll
 *   BswM rule GoDown (WriteAll finished): EcuM_GoDownHaltPoll -> ShutdownOS -> EcuM_Shutdown -> Mcu_PerformReset
 */
#include "DemoEcu_Integration.h"

#include "Os_Cfg.h"
#include "SchM.h"
#include "SchM_Cfg.h"
#include "EcuM_Cfg.h"
#include "BswM_Cfg.h"
#include "BswM_NvM.h"
#include "Mcu_Cfg.h"
#include "Det.h"

#include "Can_Cfg.h"
#include "CanIf_Cfg.h"
#include "CanTp_Cfg.h"
#include "CanSM_Cfg.h"
#include "CanNm_Cfg.h"
#include "Nm_Cfg.h"
#include "ComM_Cfg.h"
#include "ComM_EcuMBswM.h"
#include "PduR_Cfg.h"
#include "Com_Cfg.h"
#include "LdCom_Cfg.h"
#include "CddShm_Cfg.h"
#include "Dcm_Cfg.h"
#include "Dem_Cfg.h"
#include "FiM_Cfg.h"
#include "Fls_Cfg.h"
#include "Fee_Cfg.h"
#include "NvM_Cfg.h"
#include "ComXf_Cfg.h"
#include "SomeIpXf_Cfg.h"
#include "E2EXf_Cfg.h"
#include "Rte_Main.h"
#include "IoHwAb.h"

static boolean DemoEcu_MemStackReady = FALSE;
static boolean DemoEcu_ComStackReady = FALSE;

boolean DemoEcu_IsRunning(void)
{
    return DemoEcu_ComStackReady;
}

/* ========================================================================= */
/* OS: tasks and alarms                                                       */
/* ========================================================================= */

TASK(OsTask_Init)
{
    EcuM_StartupTwo();
    (void)TerminateTask();
}

/* 1 ms: everything with tight latency requirements */
TASK(OsTask_BswFast)
{
    Can_MainFunction_Read();
    if (DemoEcu_ComStackReady == TRUE) {
        CanTp_MainFunction();
        CddShm_MainFunction();
    }
    Can_MainFunction_Write();
    (void)TerminateTask();
}

/* 10 ms: communication, diagnostics and mode management */
TASK(OsTask_Bsw)
{
    if (DemoEcu_ComStackReady == TRUE) {
        Can_MainFunction_BusOff();
        Can_MainFunction_Mode();
        CanSM_MainFunction();
        CanNm_MainFunction();
        Nm_MainFunction();
        ComM_MainFunction(ComMConf_ComMChannel_Can0);
        Com_MainFunctionRx();
        Com_MainFunctionRouteSignals();
        Com_MainFunctionTx();
        Dcm_MainFunction();
        Dem_MainFunction();
        FiM_MainFunction();
    }
    EcuM_MainFunction();
    BswM_MainFunction();
    (void)TerminateTask();
}

/* 5 ms: memory stack; the three main functions must not preempt each other */
TASK(OsTask_Mem)
{
    if (DemoEcu_MemStackReady == TRUE) {
        NvM_MainFunction();
        Fee_MainFunction();
        Fls_MainFunction();
    }
    (void)TerminateTask();
}

/* The application tasks OsTask_App and OsTask_AppEvent are part of the RTE (Rte.c). */

static void DemoEcu_ShutdownHook(StatusType Error)
{
    (void)Error;
    EcuM_Shutdown();
}

static const Os_TaskConfigType Os_Tasks[OS_MAX_TASKS] = {
    [OsTask_Init]     = { OS_TASK_ENTRY(OsTask_Init),     10u, 1u, TRUE  },
    [OsTask_BswFast]  = { OS_TASK_ENTRY(OsTask_BswFast),   8u, 1u, FALSE },
    [OsTask_AppEvent] = { OS_TASK_ENTRY(OsTask_AppEvent),  7u, 1u, FALSE },
    [OsTask_Bsw]      = { OS_TASK_ENTRY(OsTask_Bsw),       6u, 1u, FALSE },
    [OsTask_App]      = { OS_TASK_ENTRY(OsTask_App),       5u, 1u, FALSE },
    [OsTask_Mem]      = { OS_TASK_ENTRY(OsTask_Mem),       4u, 1u, FALSE }
};

static const Os_AlarmConfigType Os_Alarms[OS_MAX_ALARMS] = {
    [OsAlarm_BswFast] = { OS_ALARM_ACTIVATE_TASK, OsTask_BswFast, 0u, NULL_PTR, FALSE, 0u, 0u },
    [OsAlarm_Bsw]     = { OS_ALARM_ACTIVATE_TASK, OsTask_Bsw,     0u, NULL_PTR, FALSE, 0u, 0u },
    [OsAlarm_App]     = { OS_ALARM_ACTIVATE_TASK, OsTask_App,     0u, NULL_PTR, FALSE, 0u, 0u },
    [OsAlarm_Mem]     = { OS_ALARM_ACTIVATE_TASK, OsTask_Mem,     0u, NULL_PTR, FALSE, 0u, 0u }
};

const Os_ConfigType Os_Config = {
    .tasks = Os_Tasks, .numTasks = 6u,
    .alarms = Os_Alarms, .numAlarms = 4u,
    .maxAllowedValue = 0xFFFFFFFEu, .ticksPerBase = 1u, .minCycle = 1u,
    .shutdownHook = DemoEcu_ShutdownHook
};

/* The BSW tasks are released by SchM_Start; the offsets spread the load. */
static const SchM_AlarmType SchM_Alarms[] = {
    { OsAlarm_BswFast, 1u, 1u },
    { OsAlarm_Bsw,     2u, 10u },
    { OsAlarm_Mem,     3u, 5u }
};
const SchM_ConfigType SchM_Config = { SchM_Alarms, 3u };

/* ========================================================================= */
/* EcuM callouts                                                              */
/* ========================================================================= */

static void DemoEcu_DriverInitZero(void)
{
    Det_Init(NULL_PTR);
    Det_Start();
    Dem_PreInit();
    DemoEcu_MemStackReady = FALSE;
    DemoEcu_ComStackReady = FALSE;
}

static void DemoEcu_DriverInitOne(void)
{
    Mcu_Init(&Mcu_Config);
    (void)Mcu_InitClock(0u);
    (void)Mcu_DistributePllClock();
    Can_Init(&Can_Config);
    Fls_Init(&Fls_Config);
    IoHwAb_Init();
}

static void DemoEcu_DriverInitTwo(void)
{
    BswM_Init(&BswM_Config);
}

static void DemoEcu_OnGoOffOne(void)
{
    (void)Rte_Stop();
    DemoEcu_ComStackReady = FALSE;
    DemoEcu_MemStackReady = FALSE;
    Com_DeInit();
    BswM_Deinit();
}

static void DemoEcu_Reset(EcuM_ShutdownModeType mode)
{
    (void)mode;
    Mcu_PerformReset();
}

const EcuM_ConfigType EcuM_Config = {
    .defaultAppMode        = OSDEFAULTAPPMODE,
    .defaultShutdownTarget = ECUM_SHUTDOWN_TARGET_OFF,
    .defaultShutdownMode   = 0u,
    .validationRequired    = 0u,
    .validationTimeout     = 0u,
    .driverInitZero        = DemoEcu_DriverInitZero,
    .driverInitOne         = DemoEcu_DriverInitOne,
    .driverInitTwo         = DemoEcu_DriverInitTwo,
    .onGoOffOne            = DemoEcu_OnGoOffOne,
    .reset                 = DemoEcu_Reset
};

const Mcu_ConfigType Mcu_Config = { 1u, 1u };

/* ========================================================================= */
/* BswM: mode request ports, rules and actions                                */
/* ========================================================================= */

enum {
    PORT_ECUM_STATE, PORT_NVM_READ_ALL, PORT_NVM_WRITE_ALL, PORT_COMM, PORT_CANSM, PORT_DCM_COM_MODE,
    PORT_ECU_RESET, PORT_COUNT
};

/* ---- actions ---- */

static void Action_InitMemoryStack(void)
{
    Fee_Init(&Fee_Config);
    NvM_Init(&NvM_Config);
    DemoEcu_MemStackReady = TRUE;
    NvM_ReadAll();
}

static void Action_InitCommunicationStack(void)
{
    /* interfaces and transport */
    CanIf_Init(&CanIf_Config);
    CanTp_Init(&CanTp_Config);
    CddShm_Init(&CddShm_Config);
    PduR_Init(&PduR_Config);
    /* signal and large data communication, transformers */
    Com_Init(&Com_Config);
    LdCom_Init(&LdCom_Config);
    ComXf_Init(NULL_PTR);
    SomeIpXf_Init(&SomeIpXf_Config);
    E2EXf_Init(&E2EXf_Config);
    /* mode and network management */
    CanSM_Init(&CanSM_Config);
    CanNm_Init(&CanNm_Config);
    Nm_Init(&Nm_Config);
    ComM_Init(&ComM_Config);
    /* diagnostics: the event memory was restored by NvM_ReadAll */
    FiM_Init(&FiM_Config);
    Dem_Init(&Dem_Config);
    Dcm_Init(&Dcm_Config);

    DemoEcu_ComStackReady = TRUE;
    ComM_CommunicationAllowed(ComMConf_ComMChannel_Can0, TRUE);
    (void)Rte_Start();
    EcuM_SetState(ECUM_STATE_RUN);
}

static void Action_StartRxPdus(void)
{
    Com_IpduGroupStart(ComConf_ComIPduGroup_Rx, TRUE);
    Com_EnableReceptionDM(ComConf_ComIPduGroup_Rx);
}

static void Action_StopAllPdus(void)
{
    Com_DisableReceptionDM(ComConf_ComIPduGroup_Rx);
    Com_IpduGroupStop(ComConf_ComIPduGroup_Rx);
    Com_IpduGroupStop(ComConf_ComIPduGroup_Tx);
}

static void Action_StartTxPdus(void)
{
    Com_IpduGroupStart(ComConf_ComIPduGroup_Tx, FALSE);
}

static void Action_StopTxPdus(void)
{
    Com_IpduGroupStop(ComConf_ComIPduGroup_Tx);
}

static void Action_PrepareReset(void)
{
    (void)EcuM_SelectShutdownTarget(ECUM_SHUTDOWN_TARGET_RESET, ECUM_RESET_MCU);
    (void)EcuM_SelectShutdownCause(ECUM_CAUSE_DCM);
    Dem_Shutdown();
    /* The GoDown rule waits for the result of this WriteAll, not of an earlier one. */
    BswM_NvM_CurrentJobMode(NVM_WRITE_ALL, NVM_REQ_PENDING);
    NvM_WriteAll();
}

static void Action_GoDown(void)
{
    (void)EcuM_GoDownHaltPoll(0u);
}

/* ---- configuration ---- */

static const BswM_PortType BswM_Ports[PORT_COUNT] = {
    [PORT_ECUM_STATE]    = { BSWM_SOURCE_ECUM_STATE,   0u, ECUM_STATE_STARTUP_ONE, BSWM_IMMEDIATE },
    [PORT_NVM_READ_ALL]  = { BSWM_SOURCE_NVM_JOB,      NVM_READ_ALL,  NVM_REQ_PENDING, BSWM_DEFERRED },
    [PORT_NVM_WRITE_ALL] = { BSWM_SOURCE_NVM_JOB,      NVM_WRITE_ALL, NVM_REQ_PENDING, BSWM_DEFERRED },
    [PORT_COMM]          = { BSWM_SOURCE_COMM,         ComMConf_ComMChannel_Can0, COMM_NO_COMMUNICATION, BSWM_IMMEDIATE },
    [PORT_CANSM]         = { BSWM_SOURCE_CANSM,        ComMConf_ComMChannel_Can0, CANSM_BSWM_NO_COMMUNICATION, BSWM_IMMEDIATE },
    [PORT_DCM_COM_MODE]  = { BSWM_SOURCE_DCM_COM_MODE, ComMConf_ComMChannel_Can0, DCM_ENABLE_RX_TX_NORM, BSWM_IMMEDIATE },
    [PORT_ECU_RESET]     = { BSWM_SOURCE_GENERIC,      BswMConf_BswMUser_EcuReset, 0u, BSWM_DEFERRED }
};

static const BswM_ConditionType Cond_Startup[]     = { { PORT_ECUM_STATE, BSWM_EQUALS, ECUM_STATE_STARTUP_TWO } };
static const BswM_ConditionType Cond_ReadAllDone[] = { { PORT_NVM_READ_ALL, BSWM_NOT_EQUALS, NVM_REQ_PENDING } };
static const BswM_ConditionType Cond_FullCom[]     = {
    { PORT_COMM,  BSWM_EQUALS, COMM_FULL_COMMUNICATION },
    { PORT_CANSM, BSWM_EQUALS, CANSM_BSWM_FULL_COMMUNICATION }
};
/* Transmission is on in full communication unless UDS CommunicationControl disabled it. */
static const BswM_ConditionType Cond_TxEnabled[]   = {
    { PORT_COMM,         BSWM_EQUALS,     COMM_FULL_COMMUNICATION },
    { PORT_CANSM,        BSWM_EQUALS,     CANSM_BSWM_FULL_COMMUNICATION },
    { PORT_DCM_COM_MODE, BSWM_NOT_EQUALS, DCM_ENABLE_RX_DISABLE_TX_NORM },
    { PORT_DCM_COM_MODE, BSWM_NOT_EQUALS, DCM_DISABLE_RX_TX_NORMAL },
    { PORT_DCM_COM_MODE, BSWM_NOT_EQUALS, DCM_ENABLE_RX_DISABLE_TX_NORM_NM },
    { PORT_DCM_COM_MODE, BSWM_NOT_EQUALS, DCM_DISABLE_RX_TX_NORM_NM }
};
static const BswM_ConditionType Cond_Reset[]       = { { PORT_ECU_RESET, BSWM_EQUALS, 1u } };
static const BswM_ConditionType Cond_GoDown[]      = {
    { PORT_ECU_RESET,     BSWM_EQUALS,     1u },
    { PORT_NVM_WRITE_ALL, BSWM_NOT_EQUALS, NVM_REQ_PENDING }
};

static const BswM_ActionType Actions_Startup[]  = { Action_InitMemoryStack };
static const BswM_ActionType Actions_ReadAll[]  = { Action_InitCommunicationStack };
static const BswM_ActionType Actions_ComOn[]    = { Action_StartRxPdus };
static const BswM_ActionType Actions_ComOff[]   = { Action_StopAllPdus };
static const BswM_ActionType Actions_TxOn[]     = { Action_StartTxPdus };
static const BswM_ActionType Actions_TxOff[]    = { Action_StopTxPdus };
static const BswM_ActionType Actions_Reset[]    = { Action_PrepareReset };
static const BswM_ActionType Actions_GoDown[]   = { Action_GoDown };

static const BswM_ActionListType List_Startup = { Actions_Startup, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_ReadAll = { Actions_ReadAll, 1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_ComOn   = { Actions_ComOn,   1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_ComOff  = { Actions_ComOff,  1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_TxOn    = { Actions_TxOn,    1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_TxOff   = { Actions_TxOff,   1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_Reset   = { Actions_Reset,   1u, BSWM_ON_TRIGGER };
static const BswM_ActionListType List_GoDown  = { Actions_GoDown,  1u, BSWM_ON_TRIGGER };

/* Rules that share a port are evaluated in this order. */
static const BswM_RuleType BswM_Rules[] = {
    { Cond_Startup,     1u, BSWM_AND, BSWM_RULE_FALSE, &List_Startup, NULL_PTR },
    { Cond_ReadAllDone, 1u, BSWM_AND, BSWM_RULE_FALSE, &List_ReadAll, NULL_PTR },
    { Cond_FullCom,     2u, BSWM_AND, BSWM_RULE_FALSE, &List_ComOn,   &List_ComOff },
    { Cond_TxEnabled,   6u, BSWM_AND, BSWM_RULE_FALSE, &List_TxOn,    &List_TxOff },
    { Cond_Reset,       1u, BSWM_AND, BSWM_RULE_FALSE, &List_Reset,   NULL_PTR },
    { Cond_GoDown,      2u, BSWM_AND, BSWM_RULE_FALSE, &List_GoDown,  NULL_PTR }
};

const BswM_ConfigType BswM_Config = { BswM_Ports, PORT_COUNT, BswM_Rules, 6u };

/* ========================================================================= */
/* Callouts of other modules                                                  */
/* ========================================================================= */

void DemoEcu_DcmEcuResetExecute(uint8 ResetType)
{
    (void)ResetType;
    BswM_RequestMode(BswMConf_BswMUser_EcuReset, 1u);
}
