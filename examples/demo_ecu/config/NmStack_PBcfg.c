/**
 * @file    NmStack_PBcfg.c
 * @brief   Communication mode and network management of the CAN channel:
 *          ComM (one channel, full NM), CanSM, Nm and CanNm.
 */
#include "ComM_Cfg.h"
#include "CanSM_Cfg.h"
#include "CanSM_ComM.h"
#include "Nm_Cfg.h"
#include "CanNm_Cfg.h"
#include "CanIf_Cfg.h"
#include "Dem_Cfg.h"
#include "Rte_Cbk.h"

/* ---- ComM ---- */
static const ComM_ChannelConfigType ComM_Channels[] = {
    { COMM_BUS_TYPE_CAN, COMM_NM_VARIANT_FULL, CanSM_RequestComMode, CanSM_GetCurrentComMode,
      0u, 0u, FALSE, FALSE }
};
static const NetworkHandleType ComM_UserChannels[] = { ComMConf_ComMChannel_Can0 };
static const ComM_UserConfigType ComM_Users[] = {
    { ComM_UserChannels, 1u, Rte_ComMCbk_UserModeNotification }
};
const ComM_ConfigType ComM_Config = {
    ComM_Channels, 1u, ComM_Users, 1u,
    FALSE, FALSE, FALSE, FALSE, (ComM_InhibitionStatusType)0u
};

/* ---- CanSM ---- */
static const uint8 CanSM_Controllers[] = { CanIfConf_CanIfCtrlCfg_Can0 };
static const CanSM_NetworkConfigType CanSM_Networks[] = {
    { ComMConf_ComMChannel_Can0, CanSM_Controllers, 1u,
      CANSM_MS_TO_TICKS(50u),               /* bus-off recovery time, level 1 */
      CANSM_MS_TO_TICKS(500u),              /* ... level 2                    */
      CANSM_MS_TO_TICKS(100u),              /* time until bus-off counts as recovered */
      5u, FALSE, DemConf_DemEventParameter_CanBusOff }
};
const CanSM_ConfigType CanSM_Config = { CanSM_Networks, 1u, CANSM_MS_TO_TICKS(50u), 5u, NULL_PTR };

/* ---- Nm ---- */
static const Nm_ChannelConfigType Nm_Channels[] = {
    { ComMConf_ComMChannel_Can0, NM_BUSNM_CANNM, &CanNm_BusNmApi }
};
static const Nm_CalloutConfigType Nm_Callouts = {
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR, CanSM_TxTimeoutException, NULL_PTR
};
const Nm_ConfigType Nm_Config = { Nm_Channels, 1u, &Nm_Callouts };

/* ---- CanNm ---- */
static const PduIdType CanNm_RxPdus[] = { CanNmConf_CanNmRxPdu_Nm };
static const CanNm_ChannelConfigType CanNm_Channels[] = {
    { ComMConf_ComMChannel_Can0, CanIfConf_CanIfTxPduCfg_Nm, CanNmConf_CanNmTxConfirmation_Nm,
      CanNm_RxPdus, 1u, 8u, CANNM_PDU_BYTE_0, CANNM_PDU_BYTE_1, CANNM_NODE_ID,
      CANNM_MS_TO_TICKS(1000u),             /* NM timeout            */
      CANNM_MS_TO_TICKS(400u),              /* repeat message time   */
      CANNM_MS_TO_TICKS(500u),              /* wait bus sleep time   */
      CANNM_MS_TO_TICKS(100u),              /* message cycle time    */
      CANNM_MS_TO_TICKS(10u),               /* message cycle offset  */
      0u,
      CANNM_MS_TO_TICKS(50u),               /* message timeout       */
      0u,
      CANNM_MS_TO_TICKS(20u), 0u,           /* immediate NM transmissions: none */
      TRUE, FALSE, TRUE, FALSE, FALSE, FALSE }
};
const CanNm_ConfigType CanNm_Config = {
    CanNm_Channels, 1u, FALSE, FALSE, TRUE, TRUE, FALSE, FALSE, FALSE, FALSE, FALSE
};
