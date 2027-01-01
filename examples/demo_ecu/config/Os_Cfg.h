#ifndef OS_CFG_H
#define OS_CFG_H

#include "Os.h"

#define OS_MAX_TASKS                    6u
#define OS_MAX_ALARMS                   4u

#define OS_TICK_PERIOD_MS               1u      /* system counter resolution */

/* Tasks (most urgent first) */
#define OsTask_Init                     0u      /* autostart: EcuM_StartupTwo          */
#define OsTask_BswFast                  1u      /* 1 ms:  CAN, CanTp, shared memory    */
#define OsTask_AppEvent                 2u      /* data received / operation invoked   */
#define OsTask_Bsw                      3u      /* 10 ms: communication, diagnostics, modes */
#define OsTask_App                      4u      /* 10 ms: runnables of the SWCs        */
#define OsTask_Mem                      5u      /* 5 ms:  NvM, Fee, Fls                */

#define OsAlarm_BswFast                 0u
#define OsAlarm_Bsw                     1u
#define OsAlarm_App                     2u
#define OsAlarm_Mem                     3u

/* Events of OsTask_AppEvent */
#define OsEvent_DriverCommand           ((EventMaskType)0x01u)
#define OsEvent_SetLimitRequest         ((EventMaskType)0x02u)

/* Task functions: defined with TASK() in the integration code and in the RTE. */
extern TASK(OsTask_Init);
extern TASK(OsTask_BswFast);
extern TASK(OsTask_AppEvent);
extern TASK(OsTask_Bsw);
extern TASK(OsTask_App);
extern TASK(OsTask_Mem);

extern const Os_ConfigType Os_Config;

#endif /* OS_CFG_H */
