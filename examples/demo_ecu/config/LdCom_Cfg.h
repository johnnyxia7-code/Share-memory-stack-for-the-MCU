#ifndef LDCOM_CFG_H
#define LDCOM_CFG_H

#include "LdCom.h"

#define LDCOM_DEV_ERROR_DETECT                  STD_ON

#define LdComConf_LdComIPdu_VehicleStatus       0u      /* Tx: SOME/IP + E2E P04 event            */
#define LdComConf_LdComIPdu_DriverCommand       1u      /* Rx: SOME/IP + E2E P04 event            */
#define LdComConf_LdComIPdu_SetLimitRequest     2u      /* Rx: SOME/IP request of CalibrationService */
#define LdComConf_LdComIPdu_SetLimitResponse    3u      /* Tx: SOME/IP response                   */

extern const LdCom_ConfigType LdCom_Config;

#endif /* LDCOM_CFG_H */
