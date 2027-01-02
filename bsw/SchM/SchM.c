/**
 * @file    SchM.c
 * @brief   BSW Scheduler on top of the OS.
 */
#include "SchM.h"
#include "SchM_Scheduler.h"
#include "SchM_Cfg.h"

static boolean SchM_Running = FALSE;

void SchM_EnterCritical(void)
{
    SuspendAllInterrupts();
}

void SchM_ExitCritical(void)
{
    ResumeAllInterrupts();
}

void SchM_Init(void)
{
    SchM_Running = FALSE;
}

void SchM_Start(void)
{
    if (SchM_Running == TRUE) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < SchM_Config.numAlarms; i++) {
            (void)SetRelAlarm(SchM_Config.alarms[i].alarm, SchM_Config.alarms[i].offset, SchM_Config.alarms[i].cycle);
        }
        SchM_Running = TRUE;
    }
}

void SchM_Deinit(void)
{
    if (SchM_Running == FALSE) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < SchM_Config.numAlarms; i++) {
            (void)CancelAlarm(SchM_Config.alarms[i].alarm);
        }
        SchM_Running = FALSE;
    }
}
