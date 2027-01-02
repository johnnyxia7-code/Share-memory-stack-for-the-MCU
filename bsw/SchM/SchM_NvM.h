/** @file SchM_NvM.h  @brief Exclusive areas of the NVRAM Manager. */
#ifndef SCHM_NVM_H
#define SCHM_NVM_H

#include "SchM.h"

#define SchM_Enter_NvM_NVM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_NvM_NVM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_NVM_H */
