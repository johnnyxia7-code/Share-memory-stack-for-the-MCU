/** @file SchM_Com.h  @brief Exclusive areas of Com. */
#ifndef SCHM_COM_H
#define SCHM_COM_H

#include "SchM.h"

#define SchM_Enter_Com_COM_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Com_COM_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_COM_H */
