/**
 * @file    Com_PBcfg.c
 * @brief   Com configuration of the demo ECU.
 *
 *   VehicleDynamics  Tx 0x100  periodic 20 ms   VehicleSpeed, EngineRunning, Gear
 *   WheelSpeeds      Tx 0x101  periodic 10 ms   signal group (ComXf + E2E profile 5)
 *   TorqueRequest    Rx 0x200  timeout 100 ms   signal group (ComXf + E2E profile 5)
 *   BodyStatus       Rx 0x201                   IgnitionState, AmbientTemp
 */
#include "Com_Cfg.h"
#include "PduR_Cfg.h"
#include "Rte_Cbk.h"

#define NOUB    COM_NO_UPDATE_BIT
#define NOGRP   COM_NO_SIGNAL_GROUP

static uint8 Com_Buffer_VehicleDynamics[8];
static uint8 Com_Buffer_WheelSpeeds[8];
static uint8 Com_Buffer_TorqueRequest[8];
static uint8 Com_Buffer_BodyStatus[4];

static const sint8 Com_Invalid_AmbientTemp = -128;
static const uint8 Com_Init_IgnitionState  = 0u;

static const Com_SignalType Com_Signals[21u] = {
    [ComConf_ComSignal_VehicleSpeed] = {
        .ipduId = ComConf_ComIPdu_VehicleDynamics, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 16u,
        .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
        .updateBitPosition = NOUB },
    [ComConf_ComSignal_EngineRunning] = {
        .ipduId = ComConf_ComIPdu_VehicleDynamics, .signalGroupId = NOGRP, .bitPosition = 16u, .bitSize = 1u,
        .type = COM_BOOLEAN, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
        .updateBitPosition = NOUB },
    [ComConf_ComSignal_Gear] = {
        .ipduId = ComConf_ComIPdu_VehicleDynamics, .signalGroupId = NOGRP, .bitPosition = 17u, .bitSize = 3u,
        .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .transferProperty = COM_PENDING,
        .updateBitPosition = NOUB },
    [ComConf_ComSignal_IgnitionState] = {
        .ipduId = ComConf_ComIPdu_BodyStatus, .signalGroupId = NOGRP, .bitPosition = 0u, .bitSize = 8u,
        .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB,
        .initValue = &Com_Init_IgnitionState, .notification = Rte_COMCbk_IgnitionState },
    [ComConf_ComSignal_AmbientTemp] = {
        .ipduId = ComConf_ComIPdu_BodyStatus, .signalGroupId = NOGRP, .bitPosition = 8u, .bitSize = 8u,
        .type = COM_SINT8, .endianness = COM_LITTLE_ENDIAN, .updateBitPosition = NOUB,
        .invalidValue = &Com_Invalid_AmbientTemp, .invalidAction = COM_INVALID_ACTION_NOTIFY },

    /* WheelSpeeds array: [0..1] CRC, [2] counter (E2E), [3..4] Front, [5..6] Rear, [7] Quality */
    [ComConf_ComGroupSignal_WheelSpeeds_Front] = {
        .ipduId = ComConf_ComIPdu_WheelSpeeds, .signalGroupId = ComConf_ComSignalGroup_WheelSpeeds,
        .bitPosition = 24u, .bitSize = 16u, .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB },
    [ComConf_ComGroupSignal_WheelSpeeds_Rear] = {
        .ipduId = ComConf_ComIPdu_WheelSpeeds, .signalGroupId = ComConf_ComSignalGroup_WheelSpeeds,
        .bitPosition = 40u, .bitSize = 16u, .type = COM_UINT16, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB },
    [ComConf_ComGroupSignal_WheelSpeeds_Quality] = {
        .ipduId = ComConf_ComIPdu_WheelSpeeds, .signalGroupId = ComConf_ComSignalGroup_WheelSpeeds,
        .bitPosition = 56u, .bitSize = 8u, .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB },

    /* TorqueRequest array: [0..1] CRC, [2] counter (E2E), [3..4] Torque, [5] Mode, [6] bit 0 Enable */
    [ComConf_ComGroupSignal_TorqueRequest_Torque] = {
        .ipduId = ComConf_ComIPdu_TorqueRequest, .signalGroupId = ComConf_ComSignalGroup_TorqueRequest,
        .bitPosition = 24u, .bitSize = 16u, .type = COM_SINT16, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB },
    [ComConf_ComGroupSignal_TorqueRequest_Mode] = {
        .ipduId = ComConf_ComIPdu_TorqueRequest, .signalGroupId = ComConf_ComSignalGroup_TorqueRequest,
        .bitPosition = 40u, .bitSize = 8u, .type = COM_UINT8, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB },
    [ComConf_ComGroupSignal_TorqueRequest_Enable] = {
        .ipduId = ComConf_ComIPdu_TorqueRequest, .signalGroupId = ComConf_ComSignalGroup_TorqueRequest,
        .bitPosition = 48u, .bitSize = 1u, .type = COM_BOOLEAN, .endianness = COM_LITTLE_ENDIAN,
        .updateBitPosition = NOUB }
};

static const Com_SignalIdType Com_GroupSignals_WheelSpeeds[] = {
    ComConf_ComGroupSignal_WheelSpeeds_Front, ComConf_ComGroupSignal_WheelSpeeds_Rear,
    ComConf_ComGroupSignal_WheelSpeeds_Quality
};
static const Com_SignalIdType Com_GroupSignals_TorqueRequest[] = {
    ComConf_ComGroupSignal_TorqueRequest_Torque, ComConf_ComGroupSignal_TorqueRequest_Mode,
    ComConf_ComGroupSignal_TorqueRequest_Enable
};

static const Com_SignalGroupType Com_SignalGroups[2u] = {
    [ComConf_ComSignalGroup_WheelSpeeds] = {
        .ipduId = ComConf_ComIPdu_WheelSpeeds, .groupSignals = Com_GroupSignals_WheelSpeeds,
        .numGroupSignals = 3u, .transferProperty = COM_PENDING, .updateBitPosition = NOUB,
        .arrayAccess = TRUE, .arrayStartByte = 0u, .arrayLength = COM_SIGNALGROUP_ARRAY_LENGTH_WheelSpeeds },
    [ComConf_ComSignalGroup_TorqueRequest] = {
        .ipduId = ComConf_ComIPdu_TorqueRequest, .groupSignals = Com_GroupSignals_TorqueRequest,
        .numGroupSignals = 3u, .updateBitPosition = NOUB,
        .arrayAccess = TRUE, .arrayStartByte = 0u, .arrayLength = COM_SIGNALGROUP_ARRAY_LENGTH_TorqueRequest,
        .firstTimeout = COM_MS_TO_TICKS(500u), .timeout = COM_MS_TO_TICKS(100u),
        .notification = Rte_COMCbk_TorqueRequest, .timeoutNotification = Rte_COMCbkRxTOut_TorqueRequest }
};

static const Com_SignalIdType Com_Signals_VehicleDynamics[] = {
    ComConf_ComSignal_VehicleSpeed, ComConf_ComSignal_EngineRunning, ComConf_ComSignal_Gear
};
static const Com_SignalIdType Com_Signals_BodyStatus[] = {
    ComConf_ComSignal_IgnitionState, ComConf_ComSignal_AmbientTemp
};
static const Com_SignalGroupIdType Com_Groups_WheelSpeeds[]   = { ComConf_ComSignalGroup_WheelSpeeds };
static const Com_SignalGroupIdType Com_Groups_TorqueRequest[] = { ComConf_ComSignalGroup_TorqueRequest };
static const Com_IpduGroupIdType   Com_InTxGroup[] = { ComConf_ComIPduGroup_Tx };
static const Com_IpduGroupIdType   Com_InRxGroup[] = { ComConf_ComIPduGroup_Rx };

static const Com_IpduType Com_Ipdus[4u] = {
    [ComConf_ComIPdu_VehicleDynamics] = {
        .direction = COM_SEND, .length = 8u, .buffer = Com_Buffer_VehicleDynamics,
        .pduRHandleId = PduRConf_PduRSrcPdu_Com_VehicleDynamics,
        .signals = Com_Signals_VehicleDynamics, .numSignals = 3u,
        .ipduGroups = Com_InTxGroup, .numIpduGroups = 1u,
        .txModeTrue = { COM_TX_MODE_PERIODIC, 0u, 0u, COM_MS_TO_TICKS(10u), COM_MS_TO_TICKS(20u) },
        .unusedAreasDefault = 0xFFu },
    [ComConf_ComIPdu_WheelSpeeds] = {
        .direction = COM_SEND, .length = 8u, .buffer = Com_Buffer_WheelSpeeds,
        .pduRHandleId = PduRConf_PduRSrcPdu_Com_WheelSpeeds,
        .signalGroups = Com_Groups_WheelSpeeds, .numSignalGroups = 1u,
        .ipduGroups = Com_InTxGroup, .numIpduGroups = 1u,
        .txModeTrue = { COM_TX_MODE_PERIODIC, 0u, 0u, COM_MS_TO_TICKS(10u), COM_MS_TO_TICKS(10u) },
        .unusedAreasDefault = 0xFFu },
    [ComConf_ComIPdu_TorqueRequest] = {
        .direction = COM_RECEIVE, .length = 8u, .buffer = Com_Buffer_TorqueRequest,
        .signalGroups = Com_Groups_TorqueRequest, .numSignalGroups = 1u,
        .ipduGroups = Com_InRxGroup, .numIpduGroups = 1u, .signalProcessing = COM_DEFERRED },
    [ComConf_ComIPdu_BodyStatus] = {
        .direction = COM_RECEIVE, .length = 4u, .buffer = Com_Buffer_BodyStatus,
        .signals = Com_Signals_BodyStatus, .numSignals = 2u,
        .ipduGroups = Com_InRxGroup, .numIpduGroups = 1u, .signalProcessing = COM_DEFERRED }
};

const Com_ConfigType Com_Config = {
    .ipdus = Com_Ipdus, .numIpdus = 4u,
    .signals = Com_Signals, .numSignals = 11u,
    .signalGroups = Com_SignalGroups, .numSignalGroups = 2u,
    .numIpduGroups = 2u,
    .enableMdtForCyclicTransmission = FALSE
};
