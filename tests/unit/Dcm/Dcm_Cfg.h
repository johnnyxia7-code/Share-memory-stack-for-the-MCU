/* Dcm configuration of the Dcm unit test. */
#ifndef DCM_CFG_H
#define DCM_CFG_H

#include "Dcm.h"

#define DCM_DEV_ERROR_DETECT                  STD_ON

#define DCM_RX_BUFFER_SIZE                    64u
#define DCM_TX_BUFFER_SIZE                    128u
#define DCM_MAX_NUMBER_OF_CONNECTIONS         2u
#define DCM_MAX_NUMBER_OF_SECURITY_LEVELS     2u

/* Dcm PDU handles (used by the PduR towards the Dcm) */
#define DcmConf_DcmDslProtocolRx_Tester0_Phys     0u
#define DcmConf_DcmDslProtocolRx_Tester0_Func     1u
#define DcmConf_DcmDslProtocolRx_Tester1_Phys     2u
#define DcmConf_DcmDslProtocolTx_Tester0          0u
#define DcmConf_DcmDslProtocolTx_Tester1          1u

/* Session and security rows */
#define DcmConf_DcmDspSessionRow_Default          0u
#define DcmConf_DcmDspSessionRow_Programming      1u
#define DcmConf_DcmDspSessionRow_Extended         2u
#define DcmConf_DcmDspSecurityRow_Level1          0u
#define DcmConf_DcmDspSecurityRow_Level2          1u

extern const Dcm_ConfigType Dcm_Config;

#endif /* DCM_CFG_H */
