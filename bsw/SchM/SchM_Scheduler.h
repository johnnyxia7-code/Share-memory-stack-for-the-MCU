/**
 * @file    SchM_Scheduler.h
 * @brief   BSW Scheduler - configuration of the cyclic BSW tasks.
 *
 * The main functions of the BSW run in OS tasks defined by the integrator.
 * SchM_Start() arms the alarms that activate these tasks, SchM_Deinit()
 * cancels them.  (Kept apart from SchM.h so that BSW modules do not see the
 * OS API through their exclusive-area headers.)
 */
#ifndef SCHM_SCHEDULER_H
#define SCHM_SCHEDULER_H

#include "Os.h"

typedef struct {
    AlarmType alarm;
    TickType  offset;       /**< first activation after SchM_Start [ticks], >= 1 */
    TickType  cycle;        /**< period [ticks]                                  */
} SchM_AlarmType;

typedef struct SchM_ConfigType_s {
    const SchM_AlarmType* alarms;
    uint8                 numAlarms;
} SchM_ConfigType;

#endif /* SCHM_SCHEDULER_H */
