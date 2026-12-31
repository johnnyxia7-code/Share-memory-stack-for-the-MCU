/** @file SchM_Can.h  @brief Exclusive areas of the CAN Driver. */
#ifndef SCHM_CAN_H
#define SCHM_CAN_H

#include "SchM.h"

#define SchM_Enter_Can_CAN_EXCLUSIVE_AREA_0()     SchM_EnterCritical()
#define SchM_Exit_Can_CAN_EXCLUSIVE_AREA_0()      SchM_ExitCritical()

#endif /* SCHM_CAN_H */
