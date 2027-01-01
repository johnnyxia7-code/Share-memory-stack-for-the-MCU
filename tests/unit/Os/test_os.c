/* Unit test of the cooperative kernel and of the SchM on the simulation port. */
#include "Os.h"
#include "Os_Cfg.h"
#include "SchM.h"
#include "SchM_Cfg.h"
#include "Os_Port_Sim.h"
#include "utest.h"

static char trace[64];
static int  ntrace;
static int  n_callback, n_error, n_startup, n_shutdown;
static StatusType last_error;
static EventMaskType seen_events;
static boolean event_task_waits;
static boolean event_during_run;        /* an "interrupt" sets an event while the task runs */
static int  chain_runs;

static void log_char(char c) { if (ntrace < 63) { trace[ntrace++] = c; trace[ntrace] = '\0'; } }

TASK(Low)   { log_char('L'); (void)TerminateTask(); }
TASK(Mid)   { log_char('M'); (void)TerminateTask(); }
TASK(High)  { log_char('H'); (void)TerminateTask(); }
TASK(Event)
{
    EventMaskType ev = 0u;
    (void)GetEvent(TASK_EVENT, &ev);
    (void)ClearEvent(ev);
    seen_events |= ev;
    log_char('E');
    if (event_during_run) {
        event_during_run = FALSE;
        (void)SetEvent(TASK_EVENT, EVENT_B);    /* arrives after the task has read its events */
    }
    if (event_task_waits) { (void)WaitEvent(EVENT_B); } else { (void)TerminateTask(); }
}
TASK(Chain)
{
    log_char('C');
    chain_runs++;
    if (chain_runs < 3) { (void)ChainTask(TASK_CHAIN); } else { (void)ChainTask(TASK_LOW); }
}
TASK(Yield)
{
    log_char('[');
    (void)ActivateTask(TASK_HIGH);      /* more urgent: runs at the preemption point */
    (void)ActivateTask(TASK_LOW);       /* less urgent: runs after this task          */
    (void)Schedule();
    log_char(']');
    (void)TerminateTask();
}
ALARMCALLBACK(Cb) { n_callback++; }

static void startup_hook(void) { n_startup++; }
static void shutdown_hook(StatusType e) { (void)e; n_shutdown++; }
static void error_hook(StatusType e) { n_error++; last_error = e; }

static const Os_TaskConfigType Tasks[] = {
    { OS_TASK_ENTRY(Low),   1u, 1u, FALSE },
    { OS_TASK_ENTRY(Mid),   5u, 2u, FALSE },
    { OS_TASK_ENTRY(High),  9u, 1u, FALSE },
    { OS_TASK_ENTRY(Event), 7u, 1u, FALSE },
    { OS_TASK_ENTRY(Chain), 3u, 1u, FALSE },
    { OS_TASK_ENTRY(Yield), 4u, 1u, FALSE }
};
static const Os_AlarmConfigType Alarms[] = {
    { OS_ALARM_ACTIVATE_TASK, TASK_MID,   0u,      NULL_PTR, FALSE, 0u, 0u },
    { OS_ALARM_SET_EVENT,     TASK_EVENT, EVENT_A, NULL_PTR, FALSE, 0u, 0u },
    { OS_ALARM_CALLBACK,      0u,         0u,      OS_ALARMCALLBACK_ENTRY(Cb), TRUE, 2u, 3u },
    { OS_ALARM_ACTIVATE_TASK, TASK_LOW,   0u,      NULL_PTR, FALSE, 0u, 0u }
};
const Os_ConfigType Os_Config = {
    Tasks, 6u, Alarms, 4u, 0xFFFFu, 1u, 1u, startup_hook, shutdown_hook, error_hook, NULL_PTR, NULL_PTR
};

static const SchM_AlarmType SchMAlarms[] = { { ALARM_SCHM, 1u, 4u } };
const SchM_ConfigType SchM_Config = { SchMAlarms, 1u };

static void setup(void)
{
    ntrace = 0;
    trace[0] = '\0';
    n_callback = n_error = n_startup = n_shutdown = 0;
    seen_events = 0u;
    event_task_waits = FALSE;
    event_during_run = FALSE;
    chain_runs = 0;
    OsSim_Reset();
    StartOS(OSDEFAULTAPPMODE);
}

static void test_priority_order_and_queued_activation(void)
{
    TaskStateType state = RUNNING;
    TaskType id = 0u;

    setup();
    UT_CHECK_EQ(n_startup, 1);
    UT_CHECK_EQ(GetActiveApplicationMode(), OSDEFAULTAPPMODE);
    UT_CHECK_EQ(ActivateTask(TASK_LOW), E_OK);
    UT_CHECK_EQ(ActivateTask(TASK_MID), E_OK);
    UT_CHECK_EQ(ActivateTask(TASK_MID), E_OK);          /* second activation is queued */
    UT_CHECK_EQ(ActivateTask(TASK_HIGH), E_OK);
    UT_CHECK_EQ(GetTaskState(TASK_MID, &state), E_OK);
    UT_CHECK_EQ(state, READY);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "HMML") == 0);
    UT_CHECK_EQ(GetTaskState(TASK_MID, &state), E_OK);
    UT_CHECK_EQ(state, SUSPENDED);
    UT_CHECK_EQ(GetTaskID(&id), E_OK);
    UT_CHECK_EQ(id, INVALID_TASK);

    UT_CHECK_EQ(ActivateTask(TASK_LOW), E_OK);
    UT_CHECK_EQ(ActivateTask(TASK_LOW), E_OS_LIMIT);    /* only one activation allowed */
    UT_CHECK_EQ(ActivateTask(40u), E_OS_ID);
    UT_CHECK_EQ(n_error, 2);
    UT_CHECK_EQ(last_error, E_OS_ID);
    UT_CHECK_EQ(TerminateTask(), E_OS_CALLEVEL);        /* not called from a task */
}

static void test_alarms_and_counter(void)
{
    TickType tick = 0u, elapsed = 0u;
    AlarmBaseType base;

    setup();
    UT_CHECK_EQ(SetRelAlarm(ALARM_MID, 3u, 2u), E_OK);
    UT_CHECK_EQ(SetRelAlarm(ALARM_MID, 3u, 2u), E_OS_STATE);    /* already running */
    UT_CHECK_EQ(SetRelAlarm(ALARM_EVENT, 0u, 0u), E_OS_VALUE);
    UT_CHECK_EQ(GetAlarm(ALARM_MID, &tick), E_OK);
    UT_CHECK_EQ(tick, 3);
    OsSim_Run(2u);
    UT_CHECK(strcmp(trace, "") == 0);
    UT_CHECK_EQ(n_callback, 1);                         /* autostart alarm: first after 2 ticks */
    OsSim_Run(1u);
    UT_CHECK(strcmp(trace, "M") == 0);
    OsSim_Run(4u);
    UT_CHECK(strcmp(trace, "MMM") == 0);                /* every 2 ticks */
    UT_CHECK_EQ(n_callback, 2);                         /* every 3 ticks: 2, 5 */
    UT_CHECK_EQ(CancelAlarm(ALARM_MID), E_OK);
    UT_CHECK_EQ(CancelAlarm(ALARM_MID), E_OS_NOFUNC);
    OsSim_Run(4u);
    UT_CHECK(strcmp(trace, "MMM") == 0);

    UT_CHECK_EQ(GetCounterValue(OS_SYSTEM_COUNTER, &tick), E_OK);
    UT_CHECK_EQ(tick, 11);
    UT_CHECK_EQ(IncrementCounter(OS_SYSTEM_COUNTER), E_OK);
    tick = 10u;
    UT_CHECK_EQ(GetElapsedValue(OS_SYSTEM_COUNTER, &tick, &elapsed), E_OK);
    UT_CHECK_EQ(elapsed, 2);
    UT_CHECK_EQ(tick, 12);
    UT_CHECK_EQ(GetAlarmBase(ALARM_MID, &base), E_OK);
    UT_CHECK_EQ(base.maxallowedvalue, 0xFFFF);

    UT_CHECK_EQ(SetAbsAlarm(ALARM_MID, 14u, 0u), E_OK); /* one shot at counter value 14 */
    OsSim_Run(1u);
    UT_CHECK(strcmp(trace, "MMM") == 0);
    OsSim_Run(1u);
    UT_CHECK(strcmp(trace, "MMMM") == 0);
    UT_CHECK_EQ(GetAlarm(ALARM_MID, &tick), E_OS_NOFUNC);
}

static void test_events(void)
{
    TaskStateType state = SUSPENDED;

    setup();
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_A), E_OK);   /* event activates the suspended task */
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "E") == 0);
    UT_CHECK_EQ(seen_events, EVENT_A);
    (void)GetTaskState(TASK_EVENT, &state);
    UT_CHECK_EQ(state, SUSPENDED);

    event_task_waits = TRUE;                            /* extended-task style: stays alive, waits for B */
    seen_events = 0u;
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_A), E_OK);
    Os_RunUntilIdle();
    (void)GetTaskState(TASK_EVENT, &state);
    UT_CHECK_EQ(state, WAITING);
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_A), E_OK);   /* not the awaited event */
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "EE") == 0);
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_B), E_OK);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "EEE") == 0);
    UT_CHECK_EQ(seen_events, EVENT_A | EVENT_B);

    UT_CHECK_EQ(SetRelAlarm(ALARM_EVENT, 1u, 0u), E_OK);
    event_task_waits = FALSE;
    OsSim_Run(1u);
    UT_CHECK(strcmp(trace, "EEE") == 0);                /* still waiting for B, alarm sets A */
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_B), E_OK);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "EEEE") == 0);
    (void)GetTaskState(TASK_EVENT, &state);
    UT_CHECK_EQ(state, SUSPENDED);
}

/* An event that is set while the task is running (by an interrupt) must not
 * wait for the next event: the task runs once more.                          */
static void test_event_set_while_the_task_runs(void)
{
    TaskStateType state = RUNNING;

    setup();
    UT_CHECK(Os_IsIdle() == TRUE);
    event_during_run = TRUE;
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_A), E_OK);
    UT_CHECK(Os_IsIdle() == FALSE);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "EE") == 0);
    UT_CHECK_EQ(seen_events, EVENT_A | EVENT_B);
    (void)GetTaskState(TASK_EVENT, &state);
    UT_CHECK_EQ(state, SUSPENDED);
    UT_CHECK(Os_IsIdle() == TRUE);

    /* An event the task has consumed itself does not cause another run. */
    UT_CHECK_EQ(SetEvent(TASK_EVENT, EVENT_A), E_OK);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "EEE") == 0);
    UT_CHECK_EQ(n_error, 0);
}

static void test_chain_and_schedule(void)
{
    setup();
    UT_CHECK_EQ(ActivateTask(TASK_CHAIN), E_OK);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "CCCL") == 0);

    ntrace = 0;
    UT_CHECK_EQ(ActivateTask(TASK_YIELD), E_OK);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "[H]L") == 0);
}

static void test_interrupt_locks_and_schm(void)
{
    setup();
    SuspendAllInterrupts();
    SuspendAllInterrupts();
    UT_CHECK_EQ(OsSim_InterruptLockDepth(), 2);
    ResumeAllInterrupts();
    UT_CHECK(OsSim_InterruptLockDepth() > 0);       /* still locked: only the outermost call restores */
    ResumeAllInterrupts();
    UT_CHECK_EQ(OsSim_InterruptLockDepth(), 0);

    SchM_Init();
    SchM_EnterCritical();
    UT_CHECK(OsSim_InterruptLockDepth() > 0);
    SchM_ExitCritical();
    UT_CHECK_EQ(OsSim_InterruptLockDepth(), 0);

    SchM_Start();                                   /* arms the BSW task alarm: offset 1, cycle 4 */
    OsSim_Run(9u);
    UT_CHECK(strcmp(trace, "LLL") == 0);
    SchM_Deinit();
    OsSim_Run(8u);
    UT_CHECK(strcmp(trace, "LLL") == 0);
}

static void test_shutdown(void)
{
    setup();
    UT_CHECK_EQ(ActivateTask(TASK_LOW), E_OK);
    ShutdownOS(E_OS_STATE);
    UT_CHECK_EQ(n_shutdown, 1);
    UT_CHECK_EQ(OsSim_ShutdownCount(), 1);
    UT_CHECK_EQ(OsSim_LastShutdownError(), E_OS_STATE);
    UT_CHECK_EQ(Os_IsShutdown(), TRUE);
    Os_RunUntilIdle();
    UT_CHECK(strcmp(trace, "") == 0);               /* nothing runs after shutdown */
    ShutdownOS(E_OK);
    UT_CHECK_EQ(n_shutdown, 1);
}

int main(void)
{
    UT_RUN(test_priority_order_and_queued_activation);
    UT_RUN(test_alarms_and_counter);
    UT_RUN(test_events);
    UT_RUN(test_event_set_while_the_task_runs);
    UT_RUN(test_chain_and_schedule);
    UT_RUN(test_interrupt_locks_and_schm);
    UT_RUN(test_shutdown);
    return UT_RESULT();
}
