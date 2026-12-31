#ifndef BSWM_CFG_H
#define BSWM_CFG_H

#include "BswM.h"

#define BSWM_DEV_ERROR_DETECT           STD_ON
#define BSWM_MAX_PORTS                  8u
#define BSWM_MAX_RULES                  8u

/* Generic mode request users (BswM_RequestMode) */
#define BswMConf_BswMUser_EcuReset      1u      /* 1 = reset requested by the Dcm */

extern const BswM_ConfigType BswM_Config;

#endif /* BSWM_CFG_H */
