/** @file SchM_Fee.h  @brief Exclusive areas of the Flash EEPROM Emulation. */
#ifndef SCHM_FEE_H
#define SCHM_FEE_H

#include "SchM.h"

#define SchM_Enter_Fee_FEE_EXCLUSIVE_AREA_0()   SchM_EnterCritical()
#define SchM_Exit_Fee_FEE_EXCLUSIVE_AREA_0()    SchM_ExitCritical()

#endif /* SCHM_FEE_H */
