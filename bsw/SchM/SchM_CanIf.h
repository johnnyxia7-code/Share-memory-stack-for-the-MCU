/** @file SchM_CanIf.h  @brief Exclusive areas of the CAN Interface. */
#ifndef SCHM_CANIF_H
#define SCHM_CANIF_H

#include "SchM.h"

#define SchM_Enter_CanIf_CANIF_EXCLUSIVE_AREA_0() SchM_EnterCritical()
#define SchM_Exit_CanIf_CANIF_EXCLUSIVE_AREA_0()  SchM_ExitCritical()

#endif /* SCHM_CANIF_H */
