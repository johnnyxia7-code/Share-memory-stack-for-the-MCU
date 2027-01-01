#ifndef CANSM_CFG_H
#define CANSM_CFG_H

#include "CanSM.h"

#define CANSM_DEV_ERROR_DETECT              STD_ON
#define CANSM_DEM_EVENT_REPORTING           STD_ON
#define CANSM_MAX_NETWORKS                  1u
#define CANSM_MAX_CONTROLLERS_PER_NETWORK   1u

#define CANSM_MAIN_FUNCTION_PERIOD_MS       10u
#define CANSM_MS_TO_TICKS(ms)               ((uint16)(ms) / (uint16)(CANSM_MAIN_FUNCTION_PERIOD_MS))

extern const CanSM_ConfigType CanSM_Config;

#endif /* CANSM_CFG_H */
