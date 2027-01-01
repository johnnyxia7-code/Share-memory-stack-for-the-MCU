#ifndef CANNM_CFG_H
#define CANNM_CFG_H

#include "CanNm.h"

#define CANNM_DEV_ERROR_DETECT              STD_ON
#define CANNM_MAX_CHANNELS                  1u
#define CANNM_MAX_PDU_LENGTH                8u

#define CANNM_MAIN_FUNCTION_PERIOD_MS       10u
#define CANNM_MS_TO_TICKS(ms)               ((uint16)(ms) / (uint16)(CANNM_MAIN_FUNCTION_PERIOD_MS))

#define CANNM_NODE_ID                       0x21u

/* Handles used by the CanIf towards CanNm */
#define CanNmConf_CanNmRxPdu_Nm             0u
#define CanNmConf_CanNmTxConfirmation_Nm    0u

extern const CanNm_ConfigType CanNm_Config;

#endif /* CANNM_CFG_H */
