#ifndef CANTP_CFG_H
#define CANTP_CFG_H

#include "CanTp.h"

#define CANTP_DEV_ERROR_DETECT                          STD_ON
#define CANTP_MAX_RX_NSDUS                              2u
#define CANTP_MAX_TX_NSDUS                              1u

#define CANTP_MAIN_FUNCTION_PERIOD_MS                   1u
#define CANTP_CFG_MS(ms)                           ((uint16)(ms) / (uint16)(CANTP_MAIN_FUNCTION_PERIOD_MS))

/* N-SDUs */
#define CanTpConf_CanTpRxNSdu_DiagPhys                  0u
#define CanTpConf_CanTpRxNSdu_DiagFunc                  1u
#define CanTpConf_CanTpTxNSdu_DiagResponse              0u

/* N-PDU handles used by the CanIf towards CanTp */
#define CanTpConf_CanTpRxNPdu_DiagPhys                  0u
#define CanTpConf_CanTpRxNPdu_DiagFunc                  1u
#define CanTpConf_CanTpTxConfirmation_DiagResponse      0u
#define CanTpConf_CanTpTxConfirmation_DiagFlowControl   1u

extern const CanTp_ConfigType CanTp_Config;

#endif /* CANTP_CFG_H */
