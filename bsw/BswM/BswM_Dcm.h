/** @file BswM_Dcm.h  @brief BSW Mode Manager - mode indications from the Dcm. */
#ifndef BSWM_DCM_H
#define BSWM_DCM_H

#include "Dcm_Types.h"

void BswM_Dcm_CommunicationMode_CurrentState(NetworkHandleType Network, Dcm_CommunicationModeType RequestedMode);
void BswM_Dcm_ApplicationUpdated(void);

#endif /* BSWM_DCM_H */
