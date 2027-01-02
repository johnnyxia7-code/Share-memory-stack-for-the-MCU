#ifndef COMM_CFG_H
#define COMM_CFG_H

#include "ComM.h"

#define COMM_DEV_ERROR_DETECT               STD_ON
#define COMM_MAX_CHANNELS                   1u
#define COMM_MAX_USERS                      1u

#define ComMConf_ComMChannel_Can0           0u      /* = network handle of CanSM, Nm, CanNm */
#define ComMConf_ComMUser_Application       0u

extern const ComM_ConfigType ComM_Config;

#endif /* COMM_CFG_H */
