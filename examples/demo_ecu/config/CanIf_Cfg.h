#ifndef CANIF_CFG_H
#define CANIF_CFG_H

#include "CanIf.h"

#define CANIF_DEV_ERROR_DETECT                      STD_ON
#define CANIF_MAX_CONTROLLERS                       1u
#define CANIF_MAX_TX_PDUS                           5u
#define CANIF_MAX_TX_BUFFERS                        5u
#define CANIF_TX_BUFFER_DATA_LENGTH                 8u

#define CanIfConf_CanIfCtrlCfg_Can0                 0u

/* Transmit L-PDUs */
#define CanIfConf_CanIfTxPduCfg_VehicleDynamics     0u      /* 0x100 */
#define CanIfConf_CanIfTxPduCfg_WheelSpeeds         1u      /* 0x101 */
#define CanIfConf_CanIfTxPduCfg_DiagResponse        2u      /* 0x7E8, SF / FF / CF */
#define CanIfConf_CanIfTxPduCfg_DiagFlowControl     3u      /* 0x7E8, FC           */
#define CanIfConf_CanIfTxPduCfg_Nm                  4u      /* 0x521               */

/* CAN identifiers */
#define CANIF_CANID_VEHICLE_DYNAMICS                0x100u
#define CANIF_CANID_WHEEL_SPEEDS                    0x101u
#define CANIF_CANID_TORQUE_REQUEST                  0x200u
#define CANIF_CANID_BODY_STATUS                     0x201u
#define CANIF_CANID_DIAG_REQUEST_PHYS               0x7E0u
#define CANIF_CANID_DIAG_REQUEST_FUNC               0x7DFu
#define CANIF_CANID_DIAG_RESPONSE                   0x7E8u
#define CANIF_CANID_NM_BASE                         0x500u
#define CANIF_CANID_NM_OWN                          0x521u

extern const CanIf_ConfigType CanIf_Config;

#endif /* CANIF_CFG_H */
