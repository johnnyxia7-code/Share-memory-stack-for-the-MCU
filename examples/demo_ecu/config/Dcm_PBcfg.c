/**
 * @file    Dcm_PBcfg.c
 * @brief   UDS configuration of the demo ECU: one tester connection on CAN
 *          (0x7E0 physical, 0x7DF functional, 0x7E8 response).
 */
#include "Dcm_Cfg.h"
#include "PduR_Cfg.h"
#include "ComM_Cfg.h"
#include "Dem_Cfg.h"
#include "Rte_SwcDiag.h"
#include "DemoEcu_Integration.h"

#define SES_DEFAULT     DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Default)
#define SES_PROGRAMMING DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Programming)
#define SES_EXTENDED    DCM_SESSION_BIT(DcmConf_DcmDspSessionRow_Extended)
#define SES_NON_DEFAULT (SES_PROGRAMMING | SES_EXTENDED)
#define SEC_UNLOCKED    DCM_SECURITY_BIT(DcmConf_DcmDspSecurityRow_Service)

static const Dcm_ConnectionCfgType Dcm_Connections[] = {
    { DcmConf_DcmDslProtocolRx_Physical, DcmConf_DcmDslProtocolRx_Functional,
      PduRConf_PduRSrcPdu_Dcm_Response, DcmConf_DcmDslProtocolTx_Confirmation,
      ComMConf_ComMChannel_Can0, 0x00F1u }
};

static const Dcm_SessionCfgType Dcm_Sessions[] = {
    { DCM_DEFAULT_SESSION,             DCM_MS_TO_TICKS(50u), DCM_MS_TO_TICKS(5000u), 50u, 500u },
    { DCM_PROGRAMMING_SESSION,         DCM_MS_TO_TICKS(50u), DCM_MS_TO_TICKS(5000u), 50u, 500u },
    { DCM_EXTENDED_DIAGNOSTIC_SESSION, DCM_MS_TO_TICKS(50u), DCM_MS_TO_TICKS(5000u), 50u, 500u }
};

static const Dcm_SecurityCfgType Dcm_SecurityLevels[] = {
    { DCM_SECURITY_LEVEL_SERVICE, 4u, 4u, 0u, 2u, DCM_MS_TO_TICKS(1000u), 0u, SES_NON_DEFAULT,
      SwcDiag_GetSeed, SwcDiag_CompareKey }
};

static const Dcm_ServiceCfgType Dcm_Services[] = {
    { 0x10u, TRUE,  DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_DiagnosticSessionControl,   NULL_PTR, 0u },
    { 0x11u, TRUE,  DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_EcuReset,                   NULL_PTR, 0u },
    { 0x14u, FALSE, DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ClearDiagnosticInformation, NULL_PTR, 0u },
    { 0x19u, TRUE,  DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ReadDTCInformation,         NULL_PTR, 0u },
    { 0x22u, FALSE, DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_ReadDataByIdentifier,       NULL_PTR, 0u },
    { 0x27u, TRUE,  DCM_ADDR_PHYSICAL, SES_NON_DEFAULT,      DCM_SECURITY_MASK_ALL, Dcm_Dsp_SecurityAccess,             NULL_PTR, 0u },
    { 0x28u, TRUE,  DCM_ADDR_BOTH,     SES_EXTENDED,         DCM_SECURITY_MASK_ALL, Dcm_Dsp_CommunicationControl,       NULL_PTR, 0u },
    { 0x2Eu, FALSE, DCM_ADDR_PHYSICAL, SES_NON_DEFAULT,      DCM_SECURITY_MASK_ALL, Dcm_Dsp_WriteDataByIdentifier,      NULL_PTR, 0u },
    { 0x31u, TRUE,  DCM_ADDR_PHYSICAL, SES_NON_DEFAULT,      DCM_SECURITY_MASK_ALL, Dcm_Dsp_RoutineControl,             NULL_PTR, 0u },
    { 0x3Eu, TRUE,  DCM_ADDR_BOTH,     DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, Dcm_Dsp_TesterPresent,              NULL_PTR, 0u },
    { 0x85u, TRUE,  DCM_ADDR_BOTH,     SES_EXTENDED,         DCM_SECURITY_MASK_ALL, Dcm_Dsp_ControlDTCSetting,          NULL_PTR, 0u }
};

static const Dcm_DidCfgType Dcm_Dids[] = {
    { DCM_DID_VEHICLE_SPEED, 2u, NULL_PTR, NULL_PTR, SwcDiag_ReadVehicleSpeed, NULL_PTR,
      DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, 0u, 0u },
    { DCM_DID_TORQUE_LIMIT, 2u, NULL_PTR, NULL_PTR, SwcDiag_ReadTorqueLimit, SwcDiag_WriteTorqueLimit,
      DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, SES_EXTENDED, SEC_UNLOCKED },
    { DCM_DID_ACTIVE_SESSION, 1u, NULL_PTR, NULL_PTR, SwcDiag_ReadActiveSession, NULL_PTR,
      DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, 0u, 0u },
    { DCM_DID_VIN, 17u, NULL_PTR, NULL_PTR, SwcDiag_ReadVin, SwcDiag_WriteVin,
      DCM_SESSION_MASK_ALL, DCM_SECURITY_MASK_ALL, SES_EXTENDED, SEC_UNLOCKED }
};

static const Dcm_RoutineCfgType Dcm_Routines[] = {
    { DCM_RID_SELF_TEST, SwcDiag_SelfTestStart, NULL_PTR, SwcDiag_SelfTestResults, SES_EXTENDED, DCM_SECURITY_MASK_ALL }
};

static const uint8 Dcm_EcuResetTypes[] = { 0x01u, 0x03u };              /* hard reset, soft reset */
static const NetworkHandleType Dcm_ComCtrlChannels[] = { ComMConf_ComMChannel_Can0 };

const Dcm_ConfigType Dcm_Config = {
    Dcm_Connections, 1u,
    Dcm_Sessions, 3u,
    Dcm_SecurityLevels, 1u,
    Dcm_Services, (uint8)(sizeof(Dcm_Services) / sizeof(Dcm_Services[0])),
    Dcm_Dids, (uint16)(sizeof(Dcm_Dids) / sizeof(Dcm_Dids[0])),
    Dcm_Routines, 1u,
    Dcm_EcuResetTypes, 2u,
    Dcm_ComCtrlChannels, 1u,
    DCM_MS_TO_TICKS(5000u),                 /* S3Server */
    8u,
    4u,
    FALSE,
    DemConf_DemClient_Dcm,
    NULL_PTR, NULL_PTR, NULL_PTR, NULL_PTR,
    NULL_PTR,
    DemoEcu_DcmEcuResetExecute,             /* runs after the positive response was confirmed */
    NULL_PTR, NULL_PTR
};
