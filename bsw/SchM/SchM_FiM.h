/**
 * @file    SchM_FiM.h
 * @brief   Exclusive areas of the FiM module.
 */
#ifndef SCHM_FIM_H
#define SCHM_FIM_H

#include "SchM.h"

#define SchM_Enter_FiM_FIM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_FiM_FIM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_FIM_H */
