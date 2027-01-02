/** @file SchM_CanTp.h  @brief Exclusive areas of the CAN Transport Layer. */
#ifndef SCHM_CANTP_H
#define SCHM_CANTP_H

#include "SchM.h"

#define SchM_Enter_CanTp_CANTP_EXCLUSIVE_AREA_0() SchM_EnterCritical()
#define SchM_Exit_CanTp_CANTP_EXCLUSIVE_AREA_0()  SchM_ExitCritical()

#endif /* SCHM_CANTP_H */
