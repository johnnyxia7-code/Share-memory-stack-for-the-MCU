/**
 * @file    PduR_PBcfg.c
 * @brief   Routing table of the demo ECU.
 *
 *   Com    VehicleDynamics, WheelSpeeds       -> CanIf
 *   CanIf  TorqueRequest                      -> Com
 *   CanIf  BodyStatus                         -> Com and (gateway, FIFO) CddShm
 *   LdCom  VehicleStatus, SetLimitResponse    -> CddShm
 *   CddShm DriverCommand, SetLimitRequest     -> LdCom
 *   CanTp  diagnostic requests                -> Dcm
 *   Dcm    diagnostic response                -> CanTp
 */
#include "PduR_Cfg.h"
#include "Com_Cfg.h"
#include "Com_Cbk.h"
#include "LdCom_Cfg.h"
#include "LdCom_Cbk.h"
#include "Dcm_Cfg.h"
#include "Dcm_Cbk.h"
#include "CanIf_Cfg.h"
#include "CanTp_Cfg.h"
#include "CddShm_Cfg.h"

#define NOGRP   PDUR_NO_ROUTING_PATH_GROUP
#define NOQ     PDUR_NO_QUEUE

static const PduR_ModuleApiType PduR_ComApi = {
    .RxIndication = Com_RxIndication, .TxConfirmation = Com_TxConfirmation, .TriggerTransmit = Com_TriggerTransmit
};
static const PduR_ModuleApiType PduR_LdComApi = {
    .RxIndication = LdCom_RxIndication, .TxConfirmation = LdCom_TxConfirmation,
    .TriggerTransmit = LdCom_TriggerTransmit, .StartOfReception = LdCom_StartOfReception,
    .CopyRxData = LdCom_CopyRxData, .TpRxIndication = LdCom_TpRxIndication,
    .CopyTxData = LdCom_CopyTxData, .TpTxConfirmation = LdCom_TpTxConfirmation
};
static const PduR_ModuleApiType PduR_DcmApi = {
    .StartOfReception = Dcm_StartOfReception, .CopyRxData = Dcm_CopyRxData,
    .TpRxIndication = Dcm_TpRxIndication, .CopyTxData = Dcm_CopyTxData,
    .TpTxConfirmation = Dcm_TpTxConfirmation
};
static const PduR_ModuleApiType PduR_CanIfApi = { .Transmit = CanIf_Transmit };
static const PduR_ModuleApiType PduR_CanTpApi = {
    .Transmit = CanTp_Transmit, .CancelTransmit = CanTp_CancelTransmit, .CancelReceive = CanTp_CancelReceive
};
static const PduR_ModuleApiType PduR_CddShmApi = { .Transmit = CddShm_Transmit };

/* Destinations */
static const PduR_DestPduType Dest_VehicleDynamics[] = {
    { PDUR_MODULE_CANIF, CanIfConf_CanIfTxPduCfg_VehicleDynamics, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_WheelSpeeds[] = {
    { PDUR_MODULE_CANIF, CanIfConf_CanIfTxPduCfg_WheelSpeeds, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_TorqueRequest[] = {
    { PDUR_MODULE_COM, ComConf_ComIPdu_TorqueRequest, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_BodyStatus[] = {
    { PDUR_MODULE_COM, ComConf_ComIPdu_BodyStatus, FALSE, NOGRP, NOQ, PDUR_DIRECT },
    { PDUR_MODULE_CDDSHM, CddShmConf_CddShmTxPdu_BodyStatusGw, TRUE, 0u, 0u, PDUR_DIRECT } };
static const PduR_DestPduType Dest_VehicleStatus[] = {
    { PDUR_MODULE_CDDSHM, CddShmConf_CddShmTxPdu_VehicleStatus, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_SetLimitResponse[] = {
    { PDUR_MODULE_CDDSHM, CddShmConf_CddShmTxPdu_SetLimitResponse, TRUE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_DriverCommand[] = {
    { PDUR_MODULE_LDCOM, LdComConf_LdComIPdu_DriverCommand, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_SetLimitRequest[] = {
    { PDUR_MODULE_LDCOM, LdComConf_LdComIPdu_SetLimitRequest, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_DiagPhys[] = {
    { PDUR_MODULE_DCM, DcmConf_DcmDslProtocolRx_Physical, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_DiagFunc[] = {
    { PDUR_MODULE_DCM, DcmConf_DcmDslProtocolRx_Functional, FALSE, NOGRP, NOQ, PDUR_DIRECT } };
static const PduR_DestPduType Dest_DiagResponse[] = {
    { PDUR_MODULE_CANTP, CanTpConf_CanTpTxNSdu_DiagResponse, TRUE, NOGRP, NOQ, PDUR_DIRECT } };

enum {
    PATH_VEHICLE_DYNAMICS, PATH_WHEEL_SPEEDS, PATH_TORQUE_REQUEST, PATH_BODY_STATUS, PATH_VEHICLE_STATUS,
    PATH_SET_LIMIT_RESPONSE, PATH_DRIVER_COMMAND, PATH_SET_LIMIT_REQUEST, PATH_DIAG_PHYS, PATH_DIAG_FUNC,
    PATH_DIAG_RESPONSE, PATH_COUNT
};

static const PduR_RoutingPathType PduR_Paths[PATH_COUNT] = {
    [PATH_VEHICLE_DYNAMICS]   = { PDUR_MODULE_COM,    ComConf_ComIPdu_VehicleDynamics,       1u, Dest_VehicleDynamics },
    [PATH_WHEEL_SPEEDS]       = { PDUR_MODULE_COM,    ComConf_ComIPdu_WheelSpeeds,           1u, Dest_WheelSpeeds },
    [PATH_TORQUE_REQUEST]     = { PDUR_MODULE_CANIF,  0u,                                    1u, Dest_TorqueRequest },
    [PATH_BODY_STATUS]        = { PDUR_MODULE_CANIF,  0u,                                    2u, Dest_BodyStatus },
    [PATH_VEHICLE_STATUS]     = { PDUR_MODULE_LDCOM,  LdComConf_LdComIPdu_VehicleStatus,     1u, Dest_VehicleStatus },
    [PATH_SET_LIMIT_RESPONSE] = { PDUR_MODULE_LDCOM,  LdComConf_LdComIPdu_SetLimitResponse,  1u, Dest_SetLimitResponse },
    [PATH_DRIVER_COMMAND]     = { PDUR_MODULE_CDDSHM, 0u,                                    1u, Dest_DriverCommand },
    [PATH_SET_LIMIT_REQUEST]  = { PDUR_MODULE_CDDSHM, 0u,                                    1u, Dest_SetLimitRequest },
    [PATH_DIAG_PHYS]          = { PDUR_MODULE_CANTP,  CanTpConf_CanTpRxNSdu_DiagPhys,        1u, Dest_DiagPhys },
    [PATH_DIAG_FUNC]          = { PDUR_MODULE_CANTP,  CanTpConf_CanTpRxNSdu_DiagFunc,        1u, Dest_DiagFunc },
    [PATH_DIAG_RESPONSE]      = { PDUR_MODULE_DCM,    DcmConf_DcmDslProtocolTx_Confirmation, 1u, Dest_DiagResponse }
};

/* [source PDU handle] -> routing path */
static const uint16 Src_Com[]    = { PATH_VEHICLE_DYNAMICS, PATH_WHEEL_SPEEDS };
static const uint16 Src_LdCom[]  = { PATH_VEHICLE_STATUS, PATH_SET_LIMIT_RESPONSE };
static const uint16 Src_Dcm[]    = { PATH_DIAG_RESPONSE };
static const uint16 Src_CanIf[]  = { PATH_TORQUE_REQUEST, PATH_BODY_STATUS };
static const uint16 Src_CanTp[]  = { PATH_DIAG_PHYS, PATH_DIAG_FUNC };
static const uint16 Src_CddShm[] = { PATH_DRIVER_COMMAND, PATH_SET_LIMIT_REQUEST };

/* [destination PDU handle] -> (routing path, destination index) */
static const PduR_DestRefType Ref_CanIf[]  = { { PATH_VEHICLE_DYNAMICS, 0u }, { PATH_WHEEL_SPEEDS, 0u } };
static const PduR_DestRefType Ref_CanTp[]  = { { PATH_DIAG_RESPONSE, 0u } };
static const PduR_DestRefType Ref_CddShm[] = { { PATH_VEHICLE_STATUS, 0u }, { PATH_SET_LIMIT_RESPONSE, 0u },
                                               { PATH_BODY_STATUS, 1u } };

/* FIFO of the CAN -> shared memory gateway */
static uint8         PduR_GwStorage[4u * 8u];
static PduLengthType PduR_GwLengths[4];
static const PduR_QueueCfgType PduR_Queues[] = { { PduR_GwStorage, PduR_GwLengths, 4u, 8u } };
static const boolean PduR_GroupEnabledAtInit[] = { TRUE };

const PduR_PBConfigType PduR_Config = {
    .configId = 1u,
    .paths = PduR_Paths, .numPaths = PATH_COUNT,
    .modules = {
        [PDUR_MODULE_COM]    = { &PduR_ComApi,    Src_Com,    2u, NULL_PTR,   0u },
        [PDUR_MODULE_LDCOM]  = { &PduR_LdComApi,  Src_LdCom,  2u, NULL_PTR,   0u },
        [PDUR_MODULE_DCM]    = { &PduR_DcmApi,    Src_Dcm,    1u, NULL_PTR,   0u },
        [PDUR_MODULE_CANIF]  = { &PduR_CanIfApi,  Src_CanIf,  2u, Ref_CanIf,  2u },
        [PDUR_MODULE_CANTP]  = { &PduR_CanTpApi,  Src_CanTp,  2u, Ref_CanTp,  1u },
        [PDUR_MODULE_CDDSHM] = { &PduR_CddShmApi, Src_CddShm, 2u, Ref_CddShm, 3u }
    },
    .queues = PduR_Queues, .numQueues = 1u,
    .groupEnabledAtInit = PduR_GroupEnabledAtInit, .numGroups = 1u
};
