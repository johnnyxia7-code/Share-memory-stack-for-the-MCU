/** @file SchM_CddShm.h  @brief Exclusive areas of the shared-memory CDD. */
#ifndef SCHM_CDDSHM_H
#define SCHM_CDDSHM_H

#include "SchM.h"

#define SchM_Enter_CddShm_CDDSHM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_CddShm_CDDSHM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_CDDSHM_H */
