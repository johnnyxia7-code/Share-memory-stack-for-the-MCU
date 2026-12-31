/** @file FiM_PBcfg.c  @brief Torque control is inhibited while one of its input monitors reports a fault. */
#include "FiM_Cfg.h"
#include "Dem_Cfg.h"

static const FiM_InhibitionCfgType FiM_Inhibit_TorqueControl[] = {
    { DemConf_DemEventParameter_WheelSpeedImplausible, FIM_LAST_FAILED },
    { DemConf_DemEventParameter_TorqueRequestE2E,      FIM_LAST_FAILED },
    { DemConf_DemEventParameter_TorqueRequestTimeout,  FIM_LAST_FAILED }
};

static const FiM_FidCfgType FiM_Fids[] = { { FiM_Inhibit_TorqueControl, 3u } };

const FiM_ConfigType FiM_Config = { FiM_Fids, 1u, TRUE };
