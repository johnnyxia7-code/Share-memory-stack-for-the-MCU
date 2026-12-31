/** @file SchM_Fls.h  @brief Exclusive areas of the Flash Driver. */
#ifndef SCHM_FLS_H
#define SCHM_FLS_H

#include "SchM.h"

#define SchM_Enter_Fls_FLS_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Fls_FLS_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_FLS_H */
