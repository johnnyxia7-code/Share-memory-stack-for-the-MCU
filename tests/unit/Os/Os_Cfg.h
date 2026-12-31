#ifndef OS_CFG_H
#define OS_CFG_H

#include "Os.h"

#define OS_MAX_TASKS       6u
#define OS_MAX_ALARMS      4u

enum { TASK_LOW, TASK_MID, TASK_HIGH, TASK_EVENT, TASK_CHAIN, TASK_YIELD };
enum { ALARM_MID, ALARM_EVENT, ALARM_CALLBACK, ALARM_SCHM };

#define EVENT_A            ((EventMaskType)0x01u)
#define EVENT_B            ((EventMaskType)0x02u)

extern const Os_ConfigType Os_Config;

#endif /* OS_CFG_H */
