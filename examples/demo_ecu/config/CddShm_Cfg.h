#ifndef CDDSHM_CFG_H
#define CDDSHM_CFG_H

#include "CddShm.h"

#define CDDSHM_DEV_ERROR_DETECT                     STD_ON
#define CDDSHM_MAX_TX_PDUS                          3u

/* Transmit PDU handles */
#define CddShmConf_CddShmTxPdu_VehicleStatus        0u
#define CddShmConf_CddShmTxPdu_SetLimitResponse     1u
#define CddShmConf_CddShmTxPdu_BodyStatusGw         2u

/* Identifiers on the channel, shared with the application core */
#define CDDSHM_WIRE_ID_VEHICLE_STATUS               0x0010u
#define CDDSHM_WIRE_ID_DRIVER_COMMAND               0x0011u
#define CDDSHM_WIRE_ID_SET_LIMIT_REQUEST            0x0012u
#define CDDSHM_WIRE_ID_SET_LIMIT_RESPONSE           0x0013u
#define CDDSHM_WIRE_ID_BODY_STATUS                  0x0020u

/* The shared region.  On a target it is placed by the linker in RAM that both
 * cores map; the MCU core is side 0 and formats it during start-up.          */
#define CDDSHM_REGION_SIZE                          2048u
extern uint64 CddShm_SharedRegion[CDDSHM_REGION_SIZE / 8u];

extern const CddShm_ConfigType CddShm_Config;

#endif /* CDDSHM_CFG_H */
