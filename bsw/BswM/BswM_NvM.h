/** @file BswM_NvM.h  @brief BSW Mode Manager - job indications from the NvM. */
#ifndef BSWM_NVM_H
#define BSWM_NVM_H

#include "NvM.h"

void BswM_NvM_CurrentBlockMode(NvM_BlockIdType Block, NvM_RequestResultType CurrentBlockMode);
void BswM_NvM_CurrentJobMode(NvM_MultiBlockRequestType MultiBlockRequest, NvM_RequestResultType CurrentJobMode);

#endif /* BSWM_NVM_H */
