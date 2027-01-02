/**
 * @file    SchM.h
 * @brief   BSW Scheduler: exclusive areas and main-function scheduling.
 *
 * Every BSW module protects its shared data through the exclusive-area macros
 * of its own SchM_<Module>.h header.  All of them map onto the two functions
 * below, which nest and are implemented on top of the OS interrupt services
 * (SuspendAllInterrupts/ResumeAllInterrupts).
 */
#ifndef SCHM_H
#define SCHM_H

#include "Std_Types.h"

#define SCHM_MODULE_ID                130u

void SchM_EnterCritical(void);
void SchM_ExitCritical(void);

/** Initialises the BSW scheduler (called by EcuM_StartupTwo). */
void SchM_Init(void);
/** Starts the cyclic activation of the BSW main-function tasks. */
void SchM_Start(void);
/** Stops the cyclic activation of the BSW main-function tasks. */
void SchM_Deinit(void);

#endif /* SCHM_H */
