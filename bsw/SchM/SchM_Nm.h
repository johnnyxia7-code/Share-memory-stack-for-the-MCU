/**
 * @file    SchM_Nm.h
 * @brief   Exclusive areas of the Nm module.
 */
#ifndef SCHM_NM_H
#define SCHM_NM_H

#include "SchM.h"

#define SchM_Enter_Nm_NM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Nm_NM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_NM_H */
