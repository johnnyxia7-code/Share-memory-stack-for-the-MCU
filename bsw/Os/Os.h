/**
 * @file    Os.h
 * @brief   OSEK/AUTOSAR OS API on a small cooperative kernel.
 *
 * The BSW and the RTE only need tasks, alarms and interrupt locks from the
 * operating system.  This kernel provides exactly that with run-to-completion
 * tasks on a single stack:
 *
 *  - Tasks have static priorities.  The dispatcher always runs the ready task
 *    with the highest priority; a running task is not preempted by another
 *    task.  Schedule() is a cooperative preemption point.
 *  - A task function returns when it is done (TerminateTask() is accepted and
 *    only marks the end).  Events are supported in the same model: SetEvent
 *    makes the task ready, the task reads and clears its events when it runs.
 *    WaitEvent never blocks; it defines which events make the task ready
 *    again after it returned.
 *  - Alarms are driven by the system counter, which advances with Os_Tick()
 *    (called from the system timer interrupt or from a simulation loop).
 *
 * For a preemptive scheduling policy, replace this module by a full OSEK OS:
 * the stack uses only the standard API declared here.
 */
#ifndef OS_H
#define OS_H

#include "Std_Types.h"

#define OS_VENDOR_ID                  STD_VENDOR_ID
#define OS_MODULE_ID                  1u
#define OS_SW_MAJOR_VERSION           1u
#define OS_SW_MINOR_VERSION           0u
#define OS_SW_PATCH_VERSION           0u

/* StatusType values (E_OK comes from Std_Types.h) */
#define E_OS_ACCESS                   1u
#define E_OS_CALLEVEL                 2u
#define E_OS_ID                       3u
#define E_OS_LIMIT                    4u
#define E_OS_NOFUNC                   5u
#define E_OS_RESOURCE                 6u
#define E_OS_STATE                    7u
#define E_OS_VALUE                    8u

typedef uint8          TaskType;
typedef TaskType*      TaskRefType;
typedef uint8          TaskStateType;
typedef TaskStateType* TaskStateRefType;
typedef uint32         EventMaskType;
typedef EventMaskType* EventMaskRefType;
typedef uint8          AlarmType;
typedef uint32         TickType;
typedef TickType*      TickRefType;
typedef uint8          CounterType;
typedef uint8          ResourceType;
typedef uint8          AppModeType;

typedef struct {
    TickType maxallowedvalue;
    TickType ticksperbase;
    TickType mincycle;
} AlarmBaseType;
typedef AlarmBaseType* AlarmBaseRefType;

#define SUSPENDED                     ((TaskStateType)0u)
#define READY                         ((TaskStateType)1u)
#define RUNNING                       ((TaskStateType)2u)
#define WAITING                       ((TaskStateType)3u)

#define INVALID_TASK                  ((TaskType)0xFFu)
#define OSDEFAULTAPPMODE              ((AppModeType)0u)
#define RES_SCHEDULER                 ((ResourceType)0u)
#define OS_SYSTEM_COUNTER             ((CounterType)0u)

#define TASK(name)                    void Os_Task_##name(void)
#define OS_TASK_ENTRY(name)           Os_Task_##name
#define ALARMCALLBACK(name)           void Os_AlarmCallback_##name(void)
#define OS_ALARMCALLBACK_ENTRY(name)  Os_AlarmCallback_##name

/* ---- configuration -------------------------------------------------------- */

typedef struct {
    void (*entry)(void);
    uint8   priority;           /**< larger value = more urgent                  */
    uint8   maxActivations;     /**< activations that may be queued (>= 1)       */
    boolean autostart;
} Os_TaskConfigType;

typedef enum {
    OS_ALARM_ACTIVATE_TASK = 0,
    OS_ALARM_SET_EVENT,
    OS_ALARM_CALLBACK
} Os_AlarmActionType;

typedef struct {
    Os_AlarmActionType action;
    TaskType           task;
    EventMaskType      event;
    void (*callback)(void);
    boolean            autostart;
    TickType           startTicks;      /**< autostart: first expiry [ticks]       */
    TickType           cycleTicks;      /**< autostart: period, 0 = one shot       */
} Os_AlarmConfigType;

typedef struct Os_ConfigType_s {
    const Os_TaskConfigType*  tasks;
    uint8                     numTasks;
    const Os_AlarmConfigType* alarms;
    uint8                     numAlarms;
    TickType                  maxAllowedValue;  /**< of the system counter             */
    TickType                  ticksPerBase;
    TickType                  minCycle;
    void (*startupHook)(void);
    void (*shutdownHook)(StatusType Error);
    void (*errorHook)(StatusType Error);
    void (*preTaskHook)(void);
    void (*postTaskHook)(void);
} Os_ConfigType;

/* ---- standard API ---------------------------------------------------------- */

void StartOS(AppModeType Mode);
void ShutdownOS(StatusType Error);
AppModeType GetActiveApplicationMode(void);

StatusType ActivateTask(TaskType TaskID);
StatusType TerminateTask(void);
StatusType ChainTask(TaskType TaskID);
StatusType Schedule(void);
StatusType GetTaskID(TaskRefType TaskID);
StatusType GetTaskState(TaskType TaskID, TaskStateRefType State);

StatusType SetEvent(TaskType TaskID, EventMaskType Mask);
StatusType ClearEvent(EventMaskType Mask);
StatusType GetEvent(TaskType TaskID, EventMaskRefType Event);
StatusType WaitEvent(EventMaskType Mask);

StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info);
StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick);
StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle);
StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle);
StatusType CancelAlarm(AlarmType AlarmID);

StatusType IncrementCounter(CounterType CounterID);
StatusType GetCounterValue(CounterType CounterID, TickRefType Value);
StatusType GetElapsedValue(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue);

StatusType GetResource(ResourceType ResID);
StatusType ReleaseResource(ResourceType ResID);

void DisableAllInterrupts(void);
void EnableAllInterrupts(void);
void SuspendAllInterrupts(void);
void ResumeAllInterrupts(void);
void SuspendOSInterrupts(void);
void ResumeOSInterrupts(void);

/* ---- kernel entry points for the port and for simulations ------------------ */

/** Initialises the kernel and performs the autostart; StartOS = Os_Init + Os_Port_StartScheduler. */
void Os_Init(AppModeType Mode);
/** Advances the system counter by one tick and processes expired alarms (interrupt safe). */
void Os_Tick(void);
/** Runs the ready task with the highest priority, if any.  Returns TRUE if a task ran. */
boolean Os_Dispatch(void);
/** Runs tasks until none is ready any more. */
void Os_RunUntilIdle(void);
/** TRUE after ShutdownOS was called. */
boolean Os_IsShutdown(void);
/** TRUE if no task is ready.  For the idle loop of a port: call it with interrupts
 *  disabled before going to sleep, so that a task activated by an interrupt is not missed. */
boolean Os_IsIdle(void);

#endif /* OS_H */
