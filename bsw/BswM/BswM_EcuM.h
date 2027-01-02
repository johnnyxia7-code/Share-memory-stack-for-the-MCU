/** @file BswM_EcuM.h  @brief BSW Mode Manager - state indications from the EcuM. */
#ifndef BSWM_ECUM_H
#define BSWM_ECUM_H

#include "EcuM_Types.h"

void BswM_EcuM_CurrentState(EcuM_StateType CurrentState);
void BswM_EcuM_CurrentWakeup(EcuM_WakeupSourceType source, EcuM_WakeupStatusType state);
void BswM_EcuM_RequestedState(EcuM_StateType State, EcuM_RunStatusType CurrentState);

#endif /* BSWM_ECUM_H */
