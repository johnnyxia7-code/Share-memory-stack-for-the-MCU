#ifndef CAN_CFG_H
#define CAN_CFG_H

#include "Can.h"

#define CAN_DEV_ERROR_DETECT                STD_ON
#define CAN_MAX_CONTROLLERS                 1u
#define CAN_MAX_HARDWARE_OBJECTS            2u

#define CanConf_CanController_Can0          0u
#define CanConf_CanHardwareObject_Rx        0u
#define CanConf_CanHardwareObject_Tx        1u

extern const Can_ConfigType Can_Config;

#endif /* CAN_CFG_H */
