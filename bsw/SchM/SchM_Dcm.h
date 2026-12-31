/**
 * @file    SchM_Dcm.h
 * @brief   Exclusive areas of the Dcm module.
 */
#ifndef SCHM_DCM_H
#define SCHM_DCM_H

#include "SchM.h"

#define SchM_Enter_Dcm_DCM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Dcm_DCM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_DCM_H */
