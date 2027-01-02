/** @file LdCom_PBcfg.c  @brief LdCom configuration: serialized I-PDUs exchanged with the application core. */
#include "LdCom_Cfg.h"
#include "PduR_Cfg.h"
#include "Rte_Cbk.h"

static const LdCom_IpduType LdCom_Ipdus[4u] = {
    [LdComConf_LdComIPdu_VehicleStatus] = {
        .direction = LDCOM_SEND, .apiType = LDCOM_IF,
        .pduRHandleId = PduRConf_PduRSrcPdu_LdCom_VehicleStatus,
        .txConfirmation = Rte_LdComCbkTxConfirmation_VehicleStatus },
    [LdComConf_LdComIPdu_DriverCommand] = {
        .direction = LDCOM_RECEIVE, .apiType = LDCOM_IF,
        .rxIndication = Rte_LdComCbkRxIndication_DriverCommand },
    [LdComConf_LdComIPdu_SetLimitRequest] = {
        .direction = LDCOM_RECEIVE, .apiType = LDCOM_IF,
        .rxIndication = Rte_LdComCbkRxIndication_SetLimitRequest },
    [LdComConf_LdComIPdu_SetLimitResponse] = {
        .direction = LDCOM_SEND, .apiType = LDCOM_IF,
        .pduRHandleId = PduRConf_PduRSrcPdu_LdCom_SetLimitResponse }
};

const LdCom_ConfigType LdCom_Config = { LdCom_Ipdus, 4u };
