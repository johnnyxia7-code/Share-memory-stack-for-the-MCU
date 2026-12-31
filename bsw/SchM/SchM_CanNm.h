/**
 * @file    SchM_CanNm.h
 * @brief   Exclusive areas of the CanNm module.
 */
#ifndef SCHM_CANNM_H
#define SCHM_CANNM_H

#include "SchM.h"

#define SchM_Enter_CanNm_CANNM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_CanNm_CANNM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_CANNM_H */
