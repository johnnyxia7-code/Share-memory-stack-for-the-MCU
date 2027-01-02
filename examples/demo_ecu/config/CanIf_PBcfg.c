/** @file CanIf_PBcfg.c  @brief CAN interface configuration: L-PDUs of the demo ECU and their upper layers. */
#include "CanIf_Cfg.h"
#include "Can_Cfg.h"
#include "PduR_Cfg.h"
#include "PduR_CanIf.h"
#include "CanTp_Cfg.h"
#include "CanNm_Cfg.h"
#include "CanNm_Cbk.h"
#include "CanSM_CanIf.h"

static const CanIf_ControllerConfigType CanIf_Controllers[] = { { CanConf_CanController_Can0 } };

#define HTH CanConf_CanHardwareObject_Tx
#define HRH CanConf_CanHardwareObject_Rx

static const CanIf_TxPduConfigType CanIf_TxPdus[5u] = {
    [CanIfConf_CanIfTxPduCfg_VehicleDynamics] = {
        CANIF_CANID_VEHICLE_DYNAMICS, HTH, 0u, 8u, FALSE, FALSE, 0u,
        PduRConf_PduRDestPdu_CanIf_VehicleDynamics, PduR_CanIfTxConfirmation, NULL_PTR },
    [CanIfConf_CanIfTxPduCfg_WheelSpeeds] = {
        CANIF_CANID_WHEEL_SPEEDS, HTH, 0u, 8u, FALSE, FALSE, 1u,
        PduRConf_PduRDestPdu_CanIf_WheelSpeeds, PduR_CanIfTxConfirmation, NULL_PTR },
    [CanIfConf_CanIfTxPduCfg_DiagResponse] = {
        CANIF_CANID_DIAG_RESPONSE, HTH, 0u, 8u, FALSE, FALSE, 2u,
        CanTpConf_CanTpTxConfirmation_DiagResponse, CanTp_TxConfirmation, NULL_PTR },
    [CanIfConf_CanIfTxPduCfg_DiagFlowControl] = {
        CANIF_CANID_DIAG_RESPONSE, HTH, 0u, 8u, FALSE, FALSE, 3u,
        CanTpConf_CanTpTxConfirmation_DiagFlowControl, CanTp_TxConfirmation, NULL_PTR },
    [CanIfConf_CanIfTxPduCfg_Nm] = {
        CANIF_CANID_NM_OWN, HTH, 0u, 8u, FALSE, FALSE, 4u,
        CanNmConf_CanNmTxConfirmation_Nm, CanNm_TxConfirmation, NULL_PTR }
};

static const CanIf_RxPduConfigType CanIf_RxPdus[] = {
    { CANIF_RX_FILTER_MASK, CANIF_CANID_TORQUE_REQUEST, CANIF_CANID_MASK_EXACT, 0u, HRH, 8u, TRUE, FALSE,
      PduRConf_PduRSrcPdu_CanIf_TorqueRequest, PduR_CanIfRxIndication },
    { CANIF_RX_FILTER_MASK, CANIF_CANID_BODY_STATUS, CANIF_CANID_MASK_EXACT, 0u, HRH, 2u, TRUE, FALSE,
      PduRConf_PduRSrcPdu_CanIf_BodyStatus, PduR_CanIfRxIndication },
    { CANIF_RX_FILTER_MASK, CANIF_CANID_DIAG_REQUEST_PHYS, CANIF_CANID_MASK_EXACT, 0u, HRH, 0u, FALSE, FALSE,
      CanTpConf_CanTpRxNPdu_DiagPhys, CanTp_RxIndication },
    { CANIF_RX_FILTER_MASK, CANIF_CANID_DIAG_REQUEST_FUNC, CANIF_CANID_MASK_EXACT, 0u, HRH, 0u, FALSE, FALSE,
      CanTpConf_CanTpRxNPdu_DiagFunc, CanTp_RxIndication },
    /* NM PDUs of all nodes of the cluster: 0x500 .. 0x53F */
    { CANIF_RX_FILTER_RANGE, CANIF_CANID_NM_BASE, 0u, CANIF_CANID_NM_BASE + 0x3Fu, HRH, 0u, FALSE, FALSE,
      CanNmConf_CanNmRxPdu_Nm, CanNm_RxIndication }
};

const CanIf_ConfigType CanIf_Config = {
    CanIf_Controllers, 1u, CanIf_TxPdus, 5u, CanIf_RxPdus, 5u,
    CanSM_ControllerBusOff, CanSM_ControllerModeIndication
};
