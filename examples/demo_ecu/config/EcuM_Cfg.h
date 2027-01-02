#ifndef ECUM_CFG_H
#define ECUM_CFG_H

#include "EcuM.h"

#define ECUM_DEV_ERROR_DETECT           STD_ON

#define EcuMConf_EcuMWakeupSource_Can0  ((EcuM_WakeupSourceType)0x00000020u)

extern const EcuM_ConfigType EcuM_Config;

#endif /* ECUM_CFG_H */
