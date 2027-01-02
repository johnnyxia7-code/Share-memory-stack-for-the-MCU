/**
 * @file    Os.c
 * @brief   Cooperative OSEK-style kernel: tasks, events, alarms, interrupt locks.
 */
#include "Os.h"
#include "Os_Port.h"
#include "Os_Cfg.h"

#define OS_ARRAY_SIZE(n)        (((n) > 0u) ? (n) : 1u)
#define OS_MAX_NESTING          8u

typedef struct {
    TaskStateType state;
    uint8         activations;      /* pending activations including the running one */
    EventMaskType events;
    EventMaskType waitMask;         /* events that make a waiting task ready          */
    uint32        sequence;         /* order of becoming ready (FIFO within priority) */
    boolean       eventWhileRunning;/* an event was set during the current run        */
} Os_TaskRamType;

typedef struct {
    boolean  active;
    TickType expiry;                /* counter value at which the alarm expires */
    TickType cycle;
} Os_AlarmRamType;

static Os_TaskRamType  Os_TaskRam[OS_ARRAY_SIZE(OS_MAX_TASKS)];
static Os_AlarmRamType Os_AlarmRam[OS_ARRAY_SIZE(OS_MAX_ALARMS)];
static TickType        Os_Counter;
static uint32          Os_Sequence;
static TaskType        Os_RunningTask = INVALID_TASK;
static uint8           Os_DispatchDepth;
static AppModeType     Os_AppMode;
static boolean         Os_Started;
static boolean         Os_ShutdownRequested;

/* Interrupt lock nesting (SuspendAllInterrupts / SuspendOSInterrupts) */
static uint32          Os_SuspendAllState;
static uint8           Os_SuspendAllDepth;
static uint32          Os_SuspendOsState;
static uint8           Os_SuspendOsDepth;
static uint32          Os_DisableAllState;

static void Os_Error(StatusType error)
{
    if (Os_Config.errorHook != NULL_PTR) {
        Os_Config.errorHook(error);
    }
}

/* Marks a task ready; the caller holds the interrupt lock. */
static void Os_MakeReady(TaskType task)
{
    if (Os_TaskRam[task].state != RUNNING) {
        if (Os_TaskRam[task].state != READY) {
            Os_TaskRam[task].sequence = Os_Sequence;
            Os_Sequence++;
        }
        Os_TaskRam[task].state = READY;
    }
}

static StatusType Os_ActivateInternal(TaskType task)
{
    StatusType retVal;

    if (task >= Os_Config.numTasks) {
        retVal = E_OS_ID;
    } else {
        StatusType result = E_OK;
        uint32 lock;

        lock = Os_Port_DisableInterrupts();
        if (Os_TaskRam[task].activations >= Os_Config.tasks[task].maxActivations) {
            result = E_OS_LIMIT;
        } else {
            Os_TaskRam[task].activations++;
            if (Os_TaskRam[task].state == SUSPENDED) {
                Os_TaskRam[task].events   = 0u;
                Os_TaskRam[task].waitMask = 0u;
                Os_MakeReady(task);
            }
        }
        Os_Port_RestoreInterrupts(lock);
        retVal = result;
    }

    return retVal;
}

static StatusType Os_SetEventInternal(TaskType task, EventMaskType mask)
{
    StatusType retVal;

    if (task >= Os_Config.numTasks) {
        retVal = E_OS_ID;
    } else {
        uint32 lock;

        lock = Os_Port_DisableInterrupts();
        Os_TaskRam[task].events |= mask;
        if (Os_TaskRam[task].state == SUSPENDED) {
            /* Event driven task that is not running: the event activates it. */
            Os_TaskRam[task].activations = 1u;
            Os_MakeReady(task);
        } else if ((Os_TaskRam[task].state == WAITING) && ((Os_TaskRam[task].events & Os_TaskRam[task].waitMask) != 0u)) {
            Os_MakeReady(task);
        } else if (Os_TaskRam[task].state == RUNNING) {
            /* The task may have read its events already: checked again when it returns. */
            Os_TaskRam[task].eventWhileRunning = TRUE;
        } else {
            /* ready: the task sees the event when it reads its events */
        }
        Os_Port_RestoreInterrupts(lock);
        retVal = E_OK;
    }

    return retVal;
}

/* Ready task with the highest priority above `floor`; INVALID_TASK if none. */
static TaskType Os_SelectTask(sint16 floor)
{
    TaskType best = INVALID_TASK;
    uint8    i;

    for (i = 0u; i < Os_Config.numTasks; i++) {
        if ((Os_TaskRam[i].state == READY) && ((sint16)Os_Config.tasks[i].priority > floor)) {
            if ((best == INVALID_TASK) ||
                (Os_Config.tasks[i].priority > Os_Config.tasks[best].priority) ||
                ((Os_Config.tasks[i].priority == Os_Config.tasks[best].priority) &&
                 (((Os_TaskRam[i].sequence - Os_TaskRam[best].sequence) & 0x80000000u) != 0u))) {
                best = i;
            }
        }
    }
    return best;
}

/* Runs one ready task with a priority above `floor`. */
static boolean Os_DispatchAbove(sint16 floor)
{
    boolean retVal;

    if ((Os_Started == FALSE) || (Os_ShutdownRequested == TRUE) || (Os_DispatchDepth >= OS_MAX_NESTING)) {
        retVal = FALSE;
    } else {
        TaskType task;
        uint32 lock;

        lock = Os_Port_DisableInterrupts();
        task = Os_SelectTask(floor);
        if (task != INVALID_TASK) {
            Os_TaskRam[task].state             = RUNNING;
            Os_TaskRam[task].eventWhileRunning = FALSE;
        }
        Os_Port_RestoreInterrupts(lock);
        if (task == INVALID_TASK) {
            retVal = FALSE;
        } else {
            TaskType previous;

            previous       = Os_RunningTask;
            Os_RunningTask = task;
            Os_DispatchDepth++;
            if (Os_Config.preTaskHook != NULL_PTR) {
                Os_Config.preTaskHook();
            }
            Os_Config.tasks[task].entry();
            if (Os_Config.postTaskHook != NULL_PTR) {
                Os_Config.postTaskHook();
            }
            Os_DispatchDepth--;
            Os_RunningTask = previous;

            lock = Os_Port_DisableInterrupts();
            if (Os_TaskRam[task].waitMask != 0u) {
                /* The task called WaitEvent: it stays alive and continues with the next matching event. */
                if ((Os_TaskRam[task].events & Os_TaskRam[task].waitMask) != 0u) {
                    Os_TaskRam[task].state    = READY;
                    Os_TaskRam[task].sequence = Os_Sequence;
                    Os_Sequence++;
                } else {
                    Os_TaskRam[task].state = WAITING;
                }
            } else {
                if (Os_TaskRam[task].activations > 0u) {
                    Os_TaskRam[task].activations--;
                }
                if ((Os_TaskRam[task].activations == 0u) && (Os_TaskRam[task].eventWhileRunning == TRUE) &&
                    (Os_TaskRam[task].events != 0u)) {
                    /* An event arrived after the task had read its events: it runs once more for it. */
                    Os_TaskRam[task].activations = 1u;
                }
                if (Os_TaskRam[task].activations > 0u) {
                    Os_TaskRam[task].state    = READY;
                    Os_TaskRam[task].sequence = Os_Sequence;
                    Os_Sequence++;
                } else {
                    Os_TaskRam[task].state = SUSPENDED;
                }
            }
            Os_Port_RestoreInterrupts(lock);
            retVal = TRUE;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Kernel control                                                             */
/* ------------------------------------------------------------------------- */

void Os_Init(AppModeType Mode)
{
    Os_Started           = FALSE;
    Os_ShutdownRequested = FALSE;
    Os_AppMode           = Mode;
    Os_Counter           = 0u;
    Os_Sequence          = 0u;
    Os_RunningTask       = INVALID_TASK;
    Os_DispatchDepth     = 0u;
    Os_SuspendAllDepth   = 0u;
    Os_SuspendOsDepth    = 0u;

    if ((Os_Config.numTasks > OS_MAX_TASKS) || (Os_Config.numAlarms > OS_MAX_ALARMS)) {
        Os_Error(E_OS_LIMIT);
    } else {
        uint8 i;

        for (i = 0u; i < Os_Config.numTasks; i++) {
            Os_TaskRam[i].state       = SUSPENDED;
            Os_TaskRam[i].activations = 0u;
            Os_TaskRam[i].events      = 0u;
            Os_TaskRam[i].waitMask    = 0u;
            Os_TaskRam[i].sequence    = 0u;
            Os_TaskRam[i].eventWhileRunning = FALSE;
        }
        for (i = 0u; i < Os_Config.numAlarms; i++) {
            Os_AlarmRam[i].active = FALSE;
        }
        Os_Started = TRUE;

        if (Os_Config.startupHook != NULL_PTR) {
            Os_Config.startupHook();
        }
        for (i = 0u; i < Os_Config.numTasks; i++) {
            if (Os_Config.tasks[i].autostart == TRUE) {
                (void)Os_ActivateInternal(i);
            }
        }
        for (i = 0u; i < Os_Config.numAlarms; i++) {
            if (Os_Config.alarms[i].autostart == TRUE) {
                (void)SetRelAlarm(i, Os_Config.alarms[i].startTicks, Os_Config.alarms[i].cycleTicks);
            }
        }
    }
}

void StartOS(AppModeType Mode)
{
    Os_Init(Mode);
    Os_Port_StartScheduler();
}

void ShutdownOS(StatusType Error)
{
    if (Os_ShutdownRequested == TRUE) {
        /* nothing to do */
    } else {
        Os_ShutdownRequested = TRUE;
        if (Os_Config.shutdownHook != NULL_PTR) {
            Os_Config.shutdownHook(Error);
        }
        Os_Port_Shutdown(Error);
    }
}

boolean Os_IsShutdown(void)
{
    return Os_ShutdownRequested;
}

AppModeType GetActiveApplicationMode(void)
{
    return Os_AppMode;
}

boolean Os_Dispatch(void)
{
    /* From the idle level every ready task is eligible; a nested call (from a
     * task) only lets more urgent tasks run.                                 */
    sint16 floor = (Os_RunningTask == INVALID_TASK) ? (sint16)-1 : (sint16)Os_Config.tasks[Os_RunningTask].priority;

    return Os_DispatchAbove(floor);
}

boolean Os_IsIdle(void)
{
    TaskType task;
    uint32   lock = Os_Port_DisableInterrupts();

    task = Os_SelectTask((sint16)-1);
    Os_Port_RestoreInterrupts(lock);
    return (boolean)(task == INVALID_TASK);
}

void Os_RunUntilIdle(void)
{
    while (Os_Dispatch() == TRUE) {
        /* keep going */
    }
}

void Os_Tick(void)
{
    if (Os_Started == FALSE) {
        /* nothing to do */
    } else {
        uint32 lock;
        uint8 i;

        lock = Os_Port_DisableInterrupts();
        Os_Counter = (Os_Counter >= Os_Config.maxAllowedValue) ? 0u : (Os_Counter + 1u);
        Os_Port_RestoreInterrupts(lock);

        for (i = 0u; i < Os_Config.numAlarms; i++) {
            const Os_AlarmConfigType* alarm   = &Os_Config.alarms[i];
            boolean                   expired = FALSE;

            lock = Os_Port_DisableInterrupts();
            if ((Os_AlarmRam[i].active == TRUE) && (Os_AlarmRam[i].expiry == Os_Counter)) {
                expired = TRUE;
                if (Os_AlarmRam[i].cycle > 0u) {
                    Os_AlarmRam[i].expiry = (Os_Counter + Os_AlarmRam[i].cycle) % (Os_Config.maxAllowedValue + 1u);
                } else {
                    Os_AlarmRam[i].active = FALSE;
                }
            }
            Os_Port_RestoreInterrupts(lock);

            if (expired == TRUE) {
                switch (alarm->action) {
                    case OS_ALARM_ACTIVATE_TASK:
                        if (Os_ActivateInternal(alarm->task) != E_OK) {
                            Os_Error(E_OS_LIMIT);           /* the task did not finish in time */
                        }
                        break;
                    case OS_ALARM_SET_EVENT:
                        (void)Os_SetEventInternal(alarm->task, alarm->event);
                        break;
                    case OS_ALARM_CALLBACK:
                    default:
                        if (alarm->callback != NULL_PTR) {
                            alarm->callback();
                        }
                        break;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Tasks                                                                      */
/* ------------------------------------------------------------------------- */

StatusType ActivateTask(TaskType TaskID)
{
    StatusType result = Os_ActivateInternal(TaskID);

    if (result != E_OK) {
        Os_Error(result);
    }
    return result;
}

StatusType TerminateTask(void)
{
    StatusType retVal;
    /* Run-to-completion model: the task ends when its function returns. */
    if (Os_RunningTask == INVALID_TASK) {
        Os_Error(E_OS_CALLEVEL);
        retVal = E_OS_CALLEVEL;
    } else {
        Os_TaskRam[Os_RunningTask].waitMask = 0u;
        retVal = E_OK;
    }

    return retVal;
}

StatusType ChainTask(TaskType TaskID)
{
    StatusType retVal;

    if (Os_RunningTask == INVALID_TASK) {
        Os_Error(E_OS_CALLEVEL);
        retVal = E_OS_CALLEVEL;
    } else {
        StatusType result;

        if (TaskID == Os_RunningTask) {
            /* Chaining to itself: one more run after this one. */
            uint32 lock = Os_Port_DisableInterrupts();

            if (Os_TaskRam[TaskID].activations < 0xFFu) {
                Os_TaskRam[TaskID].activations++;
            }
            Os_Port_RestoreInterrupts(lock);
            result = E_OK;
        } else {
            result = Os_ActivateInternal(TaskID);
        }
        if (result != E_OK) {
            Os_Error(result);
        } else {
            Os_TaskRam[Os_RunningTask].waitMask = 0u;
        }
        retVal = result;
    }

    return retVal;
}

StatusType Schedule(void)
{
    StatusType retVal;

    if (Os_RunningTask == INVALID_TASK) {
        Os_Error(E_OS_CALLEVEL);
        retVal = E_OS_CALLEVEL;
    } else {
        while (Os_DispatchAbove((sint16)Os_Config.tasks[Os_RunningTask].priority) == TRUE) {
            /* run every more urgent task that is ready */
        }
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetTaskID(TaskRefType TaskID)
{
    StatusType retVal;

    if (TaskID == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        *TaskID = Os_RunningTask;
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetTaskState(TaskType TaskID, TaskStateRefType State)
{
    StatusType retVal;

    if (TaskID >= Os_Config.numTasks) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if (State == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        *State = Os_TaskRam[TaskID].state;
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Events                                                                     */
/* ------------------------------------------------------------------------- */

StatusType SetEvent(TaskType TaskID, EventMaskType Mask)
{
    StatusType result = Os_SetEventInternal(TaskID, Mask);

    if (result != E_OK) {
        Os_Error(result);
    }
    return result;
}

StatusType ClearEvent(EventMaskType Mask)
{
    StatusType retVal;

    if (Os_RunningTask == INVALID_TASK) {
        Os_Error(E_OS_CALLEVEL);
        retVal = E_OS_CALLEVEL;
    } else {
        uint32 lock;

        lock = Os_Port_DisableInterrupts();
        Os_TaskRam[Os_RunningTask].events &= ~Mask;
        Os_Port_RestoreInterrupts(lock);
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetEvent(TaskType TaskID, EventMaskRefType Event)
{
    StatusType retVal;

    if (TaskID >= Os_Config.numTasks) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if (Event == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        *Event = Os_TaskRam[TaskID].events;
        retVal = E_OK;
    }

    return retVal;
}

StatusType WaitEvent(EventMaskType Mask)
{
    StatusType retVal;

    if (Os_RunningTask == INVALID_TASK) {
        Os_Error(E_OS_CALLEVEL);
        retVal = E_OS_CALLEVEL;
    } else {
        /* Does not block: the task has to return; it runs again with a matching event. */
        Os_TaskRam[Os_RunningTask].waitMask = Mask;
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Alarms and counter                                                         */
/* ------------------------------------------------------------------------- */

StatusType GetAlarmBase(AlarmType AlarmID, AlarmBaseRefType Info)
{
    StatusType retVal;

    if (AlarmID >= Os_Config.numAlarms) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if (Info == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        Info->maxallowedvalue = Os_Config.maxAllowedValue;
        Info->ticksperbase    = Os_Config.ticksPerBase;
        Info->mincycle        = Os_Config.minCycle;
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetAlarm(AlarmType AlarmID, TickRefType Tick)
{
    StatusType retVal;
    StatusType result = E_OK;
    uint32     lock;

    if (AlarmID >= Os_Config.numAlarms) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if (Tick == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        lock = Os_Port_DisableInterrupts();
        if (Os_AlarmRam[AlarmID].active == FALSE) {
            result = E_OS_NOFUNC;
        } else if (Os_AlarmRam[AlarmID].expiry >= Os_Counter) {
            *Tick = Os_AlarmRam[AlarmID].expiry - Os_Counter;
        } else {
            *Tick = (Os_Config.maxAllowedValue - Os_Counter) + Os_AlarmRam[AlarmID].expiry + 1u;
        }
        Os_Port_RestoreInterrupts(lock);
        retVal = result;
    }

    return retVal;
}

/* Starts an alarm at the absolute counter value `value` or, with `relative`,
 * `value` ticks from now.  The counter is read inside the interrupt lock: a
 * tick between reading it and storing the expiry would make the alarm miss
 * its first expiry by a whole counter cycle.                                 */
static StatusType Os_SetAlarm(AlarmType AlarmID, TickType value, TickType cycle, boolean relative)
{
    StatusType result = E_OK;
    uint32     lock;

    lock = Os_Port_DisableInterrupts();
    if (Os_AlarmRam[AlarmID].active == TRUE) {
        result = E_OS_STATE;
    } else {
        Os_AlarmRam[AlarmID].active = TRUE;
        Os_AlarmRam[AlarmID].expiry = (relative == TRUE)
                                          ? ((Os_Counter + value) % (Os_Config.maxAllowedValue + 1u)) : value;
        Os_AlarmRam[AlarmID].cycle  = cycle;
    }
    Os_Port_RestoreInterrupts(lock);
    if (result != E_OK) {
        Os_Error(result);
    }
    return result;
}

StatusType SetRelAlarm(AlarmType AlarmID, TickType increment, TickType cycle)
{
    StatusType retVal;

    if (AlarmID >= Os_Config.numAlarms) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if ((increment == 0u) || (increment > Os_Config.maxAllowedValue) ||
        ((cycle != 0u) && ((cycle < Os_Config.minCycle) || (cycle > Os_Config.maxAllowedValue)))) {
        Os_Error(E_OS_VALUE);
        retVal = E_OS_VALUE;
    } else {
        retVal = Os_SetAlarm(AlarmID, increment, cycle, TRUE);
    }

    return retVal;
}

StatusType SetAbsAlarm(AlarmType AlarmID, TickType start, TickType cycle)
{
    StatusType retVal;

    if (AlarmID >= Os_Config.numAlarms) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if ((start > Os_Config.maxAllowedValue) ||
        ((cycle != 0u) && ((cycle < Os_Config.minCycle) || (cycle > Os_Config.maxAllowedValue)))) {
        Os_Error(E_OS_VALUE);
        retVal = E_OS_VALUE;
    } else {
        retVal = Os_SetAlarm(AlarmID, start, cycle, FALSE);
    }

    return retVal;
}

StatusType CancelAlarm(AlarmType AlarmID)
{
    StatusType retVal;

    if (AlarmID >= Os_Config.numAlarms) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else {
        StatusType result = E_OK;
        uint32 lock;

        lock = Os_Port_DisableInterrupts();
        if (Os_AlarmRam[AlarmID].active == FALSE) {
            result = E_OS_NOFUNC;
        } else {
            Os_AlarmRam[AlarmID].active = FALSE;
        }
        Os_Port_RestoreInterrupts(lock);
        retVal = result;
    }

    return retVal;
}

StatusType IncrementCounter(CounterType CounterID)
{
    StatusType retVal;

    if (CounterID != OS_SYSTEM_COUNTER) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else {
        Os_Tick();
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetCounterValue(CounterType CounterID, TickRefType Value)
{
    StatusType retVal;

    if (CounterID != OS_SYSTEM_COUNTER) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if (Value == NULL_PTR) {
        retVal = E_OS_VALUE;
    } else {
        *Value = Os_Counter;
        retVal = E_OK;
    }

    return retVal;
}

StatusType GetElapsedValue(CounterType CounterID, TickRefType Value, TickRefType ElapsedValue)
{
    StatusType retVal;
    TickType now;

    if (CounterID != OS_SYSTEM_COUNTER) {
        Os_Error(E_OS_ID);
        retVal = E_OS_ID;
    } else if ((Value == NULL_PTR) || (ElapsedValue == NULL_PTR)) {
        retVal = E_OS_VALUE;
    } else {
        now = Os_Counter;
        *ElapsedValue = (now >= *Value) ? (now - *Value) : ((Os_Config.maxAllowedValue - *Value) + now + 1u);
        *Value        = now;
        retVal = E_OK;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Resources and interrupt locks                                              */
/* ------------------------------------------------------------------------- */

StatusType GetResource(ResourceType ResID)
{
    /* Tasks never preempt each other, so a resource shared between tasks is
     * free by construction.  Data shared with interrupts needs an interrupt lock. */
    (void)ResID;
    return E_OK;
}

StatusType ReleaseResource(ResourceType ResID)
{
    (void)ResID;
    return E_OK;
}

void DisableAllInterrupts(void)
{
    Os_DisableAllState = Os_Port_DisableInterrupts();
}

void EnableAllInterrupts(void)
{
    Os_Port_RestoreInterrupts(Os_DisableAllState);
}

void SuspendAllInterrupts(void)
{
    uint32 state = Os_Port_DisableInterrupts();

    if (Os_SuspendAllDepth == 0u) {
        Os_SuspendAllState = state;
    }
    Os_SuspendAllDepth++;
}

void ResumeAllInterrupts(void)
{
    if (Os_SuspendAllDepth > 0u) {
        Os_SuspendAllDepth--;
        if (Os_SuspendAllDepth == 0u) {
            Os_Port_RestoreInterrupts(Os_SuspendAllState);
        }
    }
}

void SuspendOSInterrupts(void)
{
    uint32 state = Os_Port_DisableInterrupts();

    if (Os_SuspendOsDepth == 0u) {
        Os_SuspendOsState = state;
    }
    Os_SuspendOsDepth++;
}

void ResumeOSInterrupts(void)
{
    if (Os_SuspendOsDepth > 0u) {
        Os_SuspendOsDepth--;
        if (Os_SuspendOsDepth == 0u) {
            Os_Port_RestoreInterrupts(Os_SuspendOsState);
        }
    }
}
