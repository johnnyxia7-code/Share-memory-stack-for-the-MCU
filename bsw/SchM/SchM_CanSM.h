/**
 * @file    SchM_CanSM.h
 * @brief   Exclusive areas of the CanSM module.
 */
#ifndef SCHM_CANSM_H
#define SCHM_CANSM_H

#include "SchM.h"

#define SchM_Enter_CanSM_CANSM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_CanSM_CANSM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_CANSM_H */
