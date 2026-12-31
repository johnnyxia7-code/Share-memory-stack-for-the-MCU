/** @file SchM_PduR.h  @brief Exclusive areas of the PduR. */
#ifndef SCHM_PDUR_H
#define SCHM_PDUR_H

#include "SchM.h"

#define SchM_Enter_PduR_PDUR_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_PduR_PDUR_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_PDUR_H */
