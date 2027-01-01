/** @file CanTp_PBcfg.c  @brief ISO 15765-2 connection of the diagnostic tester (0x7E0 / 0x7DF -> 0x7E8). */
#include "CanTp_Cfg.h"
#include "CanIf_Cfg.h"
#include "PduR_Cfg.h"

static const CanTp_RxNSduConfigType CanTp_RxNSdus[2u] = {
    [CanTpConf_CanTpRxNSdu_DiagPhys] = {
        CanTpConf_CanTpRxNPdu_DiagPhys, CanIfConf_CanIfTxPduCfg_DiagFlowControl,
        CanTpConf_CanTpTxConfirmation_DiagFlowControl, PduRConf_PduRSrcPdu_CanTp_DiagPhys,
        CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL, 0u,
        8u,                         /* block size announced to the tester */
        0u,                         /* STmin                              */
        5u,                         /* N_WFTmax                           */
        TRUE,
        CANTP_CFG_MS(100u), CANTP_CFG_MS(50u), CANTP_CFG_MS(150u) },
    [CanTpConf_CanTpRxNSdu_DiagFunc] = {
        CanTpConf_CanTpRxNPdu_DiagFunc, PDU_ID_INVALID, PDU_ID_INVALID, PduRConf_PduRSrcPdu_CanTp_DiagFunc,
        CANTP_STANDARD, 0u, 0u, CANTP_FUNCTIONAL, 0u, 0u, 0u, 0u, TRUE,
        CANTP_CFG_MS(100u), CANTP_CFG_MS(50u), CANTP_CFG_MS(150u) }
};

static const CanTp_TxNSduConfigType CanTp_TxNSdus[1u] = {
    [CanTpConf_CanTpTxNSdu_DiagResponse] = {
        CanIfConf_CanIfTxPduCfg_DiagResponse, CanTpConf_CanTpTxConfirmation_DiagResponse,
        CanTpConf_CanTpRxNPdu_DiagPhys, PduRConf_PduRDestPdu_CanTp_DiagResponse,
        CANTP_STANDARD, 0u, 0u, CANTP_PHYSICAL, 0u, 8u, TRUE,
        CANTP_CFG_MS(100u), CANTP_CFG_MS(150u), CANTP_CFG_MS(100u) }
};

const CanTp_ConfigType CanTp_Config = {
    CanTp_RxNSdus, 2u, CanTp_TxNSdus, 1u, NULL_PTR, 0u, 1000u, 0xCCu
};
