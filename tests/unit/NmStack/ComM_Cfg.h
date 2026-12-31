/** @file ComM_Cfg.h  @brief ComM pre-compile configuration of the NM stack integration test. */
#ifndef COMM_CFG_H
#define COMM_CFG_H

#include "Std_Types.h"

#define COMM_DEV_ERROR_DETECT           STD_ON
#define COMM_MAX_CHANNELS               1u
#define COMM_MAX_USERS                  2u

/* Symbolic names */
#define ComMConf_ComMChannel_Can0       0u
#define ComMConf_ComMUser_Application   0u
#define ComMConf_ComMUser_Gateway       1u

#endif /* COMM_CFG_H */
