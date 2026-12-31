/** @file BswM_ComM.h  @brief BSW Mode Manager - mode indications from the ComM. */
#ifndef BSWM_COMM_H
#define BSWM_COMM_H

#include "ComM_Types.h"

void BswM_ComM_CurrentMode(NetworkHandleType Network, ComM_ModeType RequestedMode);
void BswM_ComM_InitiateReset(void);

#endif /* BSWM_COMM_H */
