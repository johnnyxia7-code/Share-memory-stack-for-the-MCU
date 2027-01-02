/**
 * @file    SchM_ComM.h
 * @brief   Exclusive areas of the ComM module.
 */
#ifndef SCHM_COMM_H
#define SCHM_COMM_H

#include "SchM.h"

#define SchM_Enter_ComM_COMM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_ComM_COMM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_COMM_H */
