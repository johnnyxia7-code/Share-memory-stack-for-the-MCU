/* Dcm configuration of the diagnostic stack test. */
#ifndef DCM_CFG_H
#define DCM_CFG_H

#include "Dcm.h"

#define DCM_DEV_ERROR_DETECT                  STD_ON

#define DCM_RX_BUFFER_SIZE                    32u
#define DCM_TX_BUFFER_SIZE                    64u
#define DCM_MAX_NUMBER_OF_CONNECTIONS         1u
#define DCM_MAX_NUMBER_OF_SECURITY_LEVELS     1u

#define DcmConf_DcmDslProtocolRx_Phys         0u
#define DcmConf_DcmDslProtocolRx_Func         1u
#define DcmConf_DcmDslProtocolTx              0u
#define DcmConf_DcmDspSessionRow_Default      0u
#define DcmConf_DcmDspSessionRow_Extended     1u

extern const Dcm_ConfigType Dcm_Config;

#endif /* DCM_CFG_H */
