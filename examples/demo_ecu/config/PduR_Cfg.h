#ifndef PDUR_CFG_H
#define PDUR_CFG_H

#include "PduR.h"

#define PDUR_DEV_ERROR_DETECT                       STD_ON
#define PDUR_MAX_ROUTING_PATHS                      16u
#define PDUR_MAX_ROUTING_PATH_GROUPS                1u
#define PDUR_MAX_QUEUES                             1u

/* Source PDU handles: the value a module passes to its PduR_<Module>... function */
#define PduRConf_PduRSrcPdu_Com_VehicleDynamics     0u
#define PduRConf_PduRSrcPdu_Com_WheelSpeeds         1u
#define PduRConf_PduRSrcPdu_LdCom_VehicleStatus     0u
#define PduRConf_PduRSrcPdu_LdCom_SetLimitResponse  1u
#define PduRConf_PduRSrcPdu_Dcm_Response            0u
#define PduRConf_PduRSrcPdu_CanIf_TorqueRequest     0u
#define PduRConf_PduRSrcPdu_CanIf_BodyStatus        1u
#define PduRConf_PduRSrcPdu_CanTp_DiagPhys          0u
#define PduRConf_PduRSrcPdu_CanTp_DiagFunc          1u
#define PduRConf_PduRSrcPdu_CddShm_DriverCommand    0u
#define PduRConf_PduRSrcPdu_CddShm_SetLimitRequest  1u

/* Destination PDU handles: the value a lower layer passes back with a confirmation */
#define PduRConf_PduRDestPdu_CanIf_VehicleDynamics  0u
#define PduRConf_PduRDestPdu_CanIf_WheelSpeeds      1u
#define PduRConf_PduRDestPdu_CanTp_DiagResponse     0u
#define PduRConf_PduRDestPdu_CddShm_VehicleStatus   0u
#define PduRConf_PduRDestPdu_CddShm_SetLimitResponse 1u
#define PduRConf_PduRDestPdu_CddShm_BodyStatusGw    2u

extern const PduR_PBConfigType PduR_Config;

#endif /* PDUR_CFG_H */
