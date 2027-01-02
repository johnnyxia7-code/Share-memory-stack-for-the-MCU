#ifndef COM_CFG_H
#define COM_CFG_H

#include "Com.h"

#define COM_DEV_ERROR_DETECT                STD_ON
#define COM_MAX_IPDUS                       4u
#define COM_MAX_SIGNALS                     12u
#define COM_MAX_SIGNAL_GROUPS               2u
#define COM_MAX_IPDU_GROUPS                 2u

/* Com_MainFunctionRx / Com_MainFunctionTx period */
#define COM_MAIN_FUNCTION_PERIOD_MS         10u
#define COM_MS_TO_TICKS(ms)                 ((uint16)(ms) / (uint16)(COM_MAIN_FUNCTION_PERIOD_MS))

/* I-PDUs */
#define ComConf_ComIPdu_VehicleDynamics     0u      /* Tx, CAN 0x100 */
#define ComConf_ComIPdu_WheelSpeeds         1u      /* Tx, CAN 0x101 */
#define ComConf_ComIPdu_TorqueRequest       2u      /* Rx, CAN 0x200 */
#define ComConf_ComIPdu_BodyStatus          3u      /* Rx, CAN 0x201 */

/* I-PDU groups */
#define ComConf_ComIPduGroup_Tx             0u
#define ComConf_ComIPduGroup_Rx             1u

/* Signals and group signals */
#define ComConf_ComSignal_VehicleSpeed      0u
#define ComConf_ComSignal_EngineRunning     1u
#define ComConf_ComSignal_Gear              2u
#define ComConf_ComSignal_IgnitionState     3u
#define ComConf_ComSignal_AmbientTemp       4u
#define ComConf_ComGroupSignal_WheelSpeeds_Front    5u
#define ComConf_ComGroupSignal_WheelSpeeds_Rear     6u
#define ComConf_ComGroupSignal_WheelSpeeds_Quality  7u
#define ComConf_ComGroupSignal_TorqueRequest_Torque 8u
#define ComConf_ComGroupSignal_TorqueRequest_Mode   9u
#define ComConf_ComGroupSignal_TorqueRequest_Enable 10u

/* Signal groups (uint8-array access, handled by the COM based transformer) */
#define ComConf_ComSignalGroup_WheelSpeeds          0u
#define ComConf_ComSignalGroup_TorqueRequest        1u
#define COM_SIGNALGROUP_ARRAY_LENGTH_WheelSpeeds    8u
#define COM_SIGNALGROUP_ARRAY_LENGTH_TorqueRequest  8u

extern const Com_ConfigType Com_Config;

#endif /* COM_CFG_H */
