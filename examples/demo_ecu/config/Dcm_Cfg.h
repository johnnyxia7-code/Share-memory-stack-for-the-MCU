#ifndef DCM_CFG_H
#define DCM_CFG_H

#include "Dcm.h"

#define DCM_DEV_ERROR_DETECT                    STD_ON
#define DCM_RX_BUFFER_SIZE                      64u
#define DCM_TX_BUFFER_SIZE                      128u
#define DCM_MAX_NUMBER_OF_CONNECTIONS           1u
#define DCM_MAX_NUMBER_OF_SECURITY_LEVELS       1u

#define DCM_MAIN_FUNCTION_PERIOD_MS             10u
#define DCM_MS_TO_TICKS(ms)                     ((uint16)(ms) / (uint16)(DCM_MAIN_FUNCTION_PERIOD_MS))

/* PDU handles (see PduR_PBcfg.c) */
#define DcmConf_DcmDslProtocolRx_Physical       0u
#define DcmConf_DcmDslProtocolRx_Functional     1u
#define DcmConf_DcmDslProtocolTx_Confirmation   0u

#define DcmConf_DcmDspSessionRow_Default        0u
#define DcmConf_DcmDspSessionRow_Programming    1u
#define DcmConf_DcmDspSessionRow_Extended       2u

#define DCM_SECURITY_LEVEL_SERVICE              1u      /* requestSeed 0x01, sendKey 0x02 */
#define DcmConf_DcmDspSecurityRow_Service       0u      /* row of that level in the security table */

/* Data identifiers and routines */
#define DCM_DID_VEHICLE_SPEED                   0x0100u
#define DCM_DID_TORQUE_LIMIT                    0x0101u
#define DCM_DID_ACTIVE_SESSION                  0xF186u
#define DCM_DID_VIN                             0xF190u
#define DCM_RID_SELF_TEST                       0x0203u

extern const Dcm_ConfigType Dcm_Config;

#endif /* DCM_CFG_H */
