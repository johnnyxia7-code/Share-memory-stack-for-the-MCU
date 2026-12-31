/* FiM configuration of the FiM unit test. */
#ifndef FIM_CFG_H
#define FIM_CFG_H

#include "FiM.h"

#define FIM_DEV_ERROR_DETECT          STD_ON
#define FIM_MAX_NUMBER_OF_FIDS        4u

#define FiMConf_FiMFID_FuelPump       0u
#define FiMConf_FiMFID_Heater         1u
#define FiMConf_FiMFID_SelfTest       2u
#define FiMConf_FiMFID_Unrestricted   3u

extern const FiM_ConfigType FiM_Config;

#endif /* FIM_CFG_H */
