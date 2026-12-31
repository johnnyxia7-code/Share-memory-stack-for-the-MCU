/**
 * @file    Dcm.h
 * @brief   Diagnostic Communication Manager (SWS_DiagnosticCommunicationManager) - public API.
 *
 * UDS server on top of the PduR transport protocol interface.
 *   DSL  connections, request/response buffers, P2 / P2* / S3 timing, NRC 0x78
 *   DSD  configurable service table, session / security / addressing checks
 *   DSP  services 0x10, 0x11, 0x14, 0x19, 0x22, 0x27, 0x28, 0x2E, 0x31, 0x3E, 0x85
 *
 * One request is processed at a time.  Application code is reached through
 * the function pointers of the configuration; callouts follow the AUTOSAR
 * asynchronous conventions (Dcm_OpStatusType, DCM_E_PENDING).
 */
#ifndef DCM_H
#define DCM_H

#include "Dcm_Types.h"
#include "Dcm_Cbk.h"

#define DCM_VENDOR_ID                 STD_VENDOR_ID
#define DCM_MODULE_ID                 53u
#define DCM_SW_MAJOR_VERSION          1u
#define DCM_SW_MINOR_VERSION          0u
#define DCM_SW_PATCH_VERSION          0u

/* Service IDs */
#define DCM_SID_INIT                          0x01u
#define DCM_SID_GETSESCTRLTYPE                0x06u
#define DCM_SID_GETSECURITYLEVEL              0x0Du
#define DCM_SID_GETACTIVEPROTOCOL             0x0Fu
#define DCM_SID_COMM_NOCOMMODEENTERED         0x21u
#define DCM_SID_COMM_SILENTCOMMODEENTERED     0x22u
#define DCM_SID_COMM_FULLCOMMODEENTERED       0x23u
#define DCM_SID_GETVERSIONINFO                0x24u
#define DCM_SID_MAINFUNCTION                  0x25u
#define DCM_SID_RESETTODEFAULTSESSION         0x2Au
#define DCM_SID_DEMTRIGGERONDTCSTATUS         0x2Bu
#define DCM_SID_TXCONFIRMATION                0x40u
#define DCM_SID_COPYTXDATA                    0x43u
#define DCM_SID_COPYRXDATA                    0x44u
#define DCM_SID_TPRXINDICATION                0x45u
#define DCM_SID_STARTOFRECEPTION              0x46u
#define DCM_SID_TPTXCONFIRMATION              0x48u
#define DCM_SID_SETACTIVEDIAGNOSTIC           0x56u

/* Development errors */
#define DCM_E_UNINIT                          0x05u
#define DCM_E_PARAM                           0x06u
#define DCM_E_PARAM_POINTER                   0x07u
#define DCM_E_INIT_FAILED                     0x08u
/* Runtime errors */
#define DCM_E_INTERFACE_TIMEOUT               0x01u
#define DCM_E_INTERFACE_RETURN_VALUE          0x02u
#define DCM_E_INTERFACE_BUFFER_OVERFLOW       0x03u

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */
/* Access masks: bit n of a session mask refers to row n of the session table;
 * bit 0 of a security mask means "locked", bit n+1 refers to row n of the
 * security table.                                                            */
#define DCM_SESSION_MASK_ALL                  0xFFFFFFFFu
#define DCM_SESSION_BIT(row)                  ((uint32)1u << (row))
#define DCM_SECURITY_MASK_ALL                 0xFFFFFFFFu
#define DCM_SECURITY_BIT_LOCKED               ((uint32)1u)
#define DCM_SECURITY_BIT(row)                 ((uint32)2u << (row))

#define DCM_ADDR_PHYSICAL                     0x01u
#define DCM_ADDR_FUNCTIONAL                   0x02u
#define DCM_ADDR_BOTH                         0x03u

#define DCM_MAX_RESP_PEND_UNLIMITED           0xFFu

/** DcmDslConnection: one tester connection. */
typedef struct {
    PduIdType         RxPduIdPhysical;      /* id used by the PduR in Dcm_StartOfReception() etc.  */
    PduIdType         RxPduIdFunctional;    /* PDU_ID_INVALID: no functional addressing            */
    PduIdType         TxPduId;              /* id passed to PduR_DcmTransmit()                     */
    PduIdType         TxConfirmationPduId;  /* id used by the PduR in Dcm_CopyTxData() etc.        */
    NetworkHandleType ComMChannel;
    uint16            TesterSourceAddress;
} Dcm_ConnectionCfgType;

/** DcmDspSessionRow.  Row 0 has to be the default session. */
typedef struct {
    Dcm_SesCtrlType Level;
    uint16          P2ServerMaxTicks;       /* main-function ticks until NRC 0x78 is sent          */
    uint16          P2StarServerMaxTicks;   /* ticks between further NRC 0x78                      */
    uint16          P2ServerMaxMs;          /* reported in the 0x10 response, resolution 1 ms      */
    uint16          P2StarServerMax10Ms;    /* reported in the 0x10 response, resolution 10 ms     */
} Dcm_SessionCfgType;

typedef Std_ReturnType (*Dcm_GetSeedFncType)(const uint8* SecurityAccessDataRecord, Dcm_OpStatusType OpStatus,
                                             uint8* Seed, Dcm_NegativeResponseCodeType* ErrorCode);
typedef Std_ReturnType (*Dcm_CompareKeyFncType)(const uint8* Key, Dcm_OpStatusType OpStatus,
                                                Dcm_NegativeResponseCodeType* ErrorCode);

/** DcmDspSecurityRow.  requestSeed = 2 * Level - 1, sendKey = 2 * Level. */
typedef struct {
    Dcm_SecLevelType      Level;                /* 1..63 */
    uint8                 SeedSize;
    uint8                 KeySize;
    uint8                 AdrSize;              /* securityAccessDataRecord in the seed request */
    uint8                 NumAttDelay;          /* failed attempts that start the delay timer, 0 = never */
    uint16                DelayTimeTicks;
    uint16                DelayTimeOnBootTicks;
    uint32                SessionMask;          /* sessions in which the level may be requested */
    Dcm_GetSeedFncType    GetSeedFnc;
    Dcm_CompareKeyFncType CompareKeyFnc;
} Dcm_SecurityCfgType;

/** Service handler (DcmDsdSidTabFnc).  The request data starts behind the
 *  SID; for services with sub-function the suppress bit is already removed. */
typedef Std_ReturnType (*Dcm_ServiceHandlerFncType)(Dcm_ExtendedOpStatusType OpStatus,
                                                    Dcm_MsgContextType* pMsgContext,
                                                    Dcm_NegativeResponseCodeType* ErrorCode);

/** DcmDsdSubService: optional access restriction of single sub-functions. */
typedef struct {
    uint8  SubFunction;
    uint32 SessionMask;
    uint32 SecurityMask;
} Dcm_SubServiceCfgType;

/** DcmDsdService. */
typedef struct {
    uint8                        Sid;
    boolean                      SubfuncAvail;      /* byte 1 is a sub-function with suppress bit */
    uint8                        Addressing;        /* DCM_ADDR_... */
    uint32                       SessionMask;
    uint32                       SecurityMask;
    Dcm_ServiceHandlerFncType    Handler;
    const Dcm_SubServiceCfgType* SubServices;       /* NULL_PTR: the handler checks the sub-function */
    uint8                        NumSubServices;
} Dcm_ServiceCfgType;

typedef Std_ReturnType (*Dcm_DidConditionCheckReadFncType)(Dcm_OpStatusType OpStatus,
                                                           Dcm_NegativeResponseCodeType* ErrorCode);
typedef Std_ReturnType (*Dcm_DidReadDataLengthFncType)(Dcm_OpStatusType OpStatus, uint16* DataLength);
typedef Std_ReturnType (*Dcm_DidReadDataFncType)(Dcm_OpStatusType OpStatus, uint8* Data,
                                                 Dcm_NegativeResponseCodeType* ErrorCode);
typedef Std_ReturnType (*Dcm_DidWriteDataFncType)(const uint8* Data, uint16 DataLength, Dcm_OpStatusType OpStatus,
                                                  Dcm_NegativeResponseCodeType* ErrorCode);

/** DcmDspDid. */
typedef struct {
    uint16                           Did;
    uint16                           DataLength;            /* bytes; maximum if ReadDataLengthFnc is set */
    Dcm_DidConditionCheckReadFncType ConditionCheckReadFnc; /* optional */
    Dcm_DidReadDataLengthFncType     ReadDataLengthFnc;     /* optional: variable length */
    Dcm_DidReadDataFncType           ReadFnc;               /* NULL_PTR: not readable */
    Dcm_DidWriteDataFncType          WriteFnc;              /* NULL_PTR: not writable */
    uint32                           ReadSessionMask;
    uint32                           ReadSecurityMask;
    uint32                           WriteSessionMask;
    uint32                           WriteSecurityMask;
} Dcm_DidCfgType;

/** Routine operation.  @p dataInOut holds the option record on entry and the
 *  status record on return; @p currentDataLength is updated accordingly.   */
typedef Std_ReturnType (*Dcm_RoutineFncType)(Dcm_OpStatusType OpStatus, uint8* dataInOut,
                                             uint16* currentDataLength,
                                             Dcm_NegativeResponseCodeType* ErrorCode);

/** DcmDspRoutine. */
typedef struct {
    uint16             RoutineId;
    Dcm_RoutineFncType StartFnc;            /* NULL_PTR: operation not supported */
    Dcm_RoutineFncType StopFnc;
    Dcm_RoutineFncType RequestResultsFnc;
    uint32             SessionMask;
    uint32             SecurityMask;
} Dcm_RoutineCfgType;

/* Request notification (DcmDsdServiceRequestManufacturerNotification). */
typedef Std_ReturnType (*Dcm_IndicationFncType)(uint8 SID, const uint8* RequestData, uint32 DataSize,
                                                uint8 ReqType, uint16 ConnectionId,
                                                Dcm_NegativeResponseCodeType* ErrorCode,
                                                Dcm_ProtocolType ProtocolType, uint16 TesterSourceAddress);
typedef Std_ReturnType (*Dcm_ConfirmationFncType)(uint8 SID, uint8 ReqType, uint16 ConnectionId,
                                                  Dcm_ConfirmationStatusType ConfirmationStatus,
                                                  Dcm_ProtocolType ProtocolType, uint16 TesterSourceAddress);

/* Mode switches which AUTOSAR routes through RTE / SchM mode ports. */
typedef void (*Dcm_SessionChangeFncType)(Dcm_SesCtrlType OldSession, Dcm_SesCtrlType NewSession);
typedef void (*Dcm_SecurityLevelChangeFncType)(Dcm_SecLevelType OldLevel, Dcm_SecLevelType NewLevel);
/** Asked before the positive response to 0x11; E_NOT_OK rejects the reset. */
typedef Std_ReturnType (*Dcm_EcuResetRequestFncType)(uint8 ResetType, Dcm_NegativeResponseCodeType* ErrorCode);
/** Called after the positive response to 0x11 was sent: perform the reset. */
typedef void (*Dcm_EcuResetExecuteFncType)(uint8 ResetType);
typedef void (*Dcm_CommunicationControlFncType)(NetworkHandleType Network, Dcm_CommunicationModeType Mode);
typedef void (*Dcm_ControlDtcSettingFncType)(boolean DtcSettingEnabled);

/** Configuration root. */
typedef struct Dcm_ConfigType_s {
    const Dcm_ConnectionCfgType*    Connections;
    uint8                           NumConnections;
    const Dcm_SessionCfgType*       Sessions;               /* row 0 = default session */
    uint8                           NumSessions;
    const Dcm_SecurityCfgType*      SecurityLevels;
    uint8                           NumSecurityLevels;
    const Dcm_ServiceCfgType*       Services;
    uint8                           NumServices;
    const Dcm_DidCfgType*           Dids;
    uint16                          NumDids;
    const Dcm_RoutineCfgType*       Routines;
    uint16                          NumRoutines;
    const uint8*                    EcuResetTypes;          /* supported 0x11 sub-functions */
    uint8                           NumEcuResetTypes;
    const NetworkHandleType*        ComCtrlAllChannels;     /* channels addressed by 0x28 subnet "all" */
    uint8                           NumComCtrlAllChannels;

    uint16                          S3ServerTicks;
    uint8                           MaxNumRespPend;         /* DCM_MAX_RESP_PEND_UNLIMITED or a limit */
    uint8                           MaxDidToRead;           /* DIDs per 0x22 request */
    boolean                         RespondAllRequest;      /* answer SIDs 0x40..0x7F / 0xC0..0xFF */
    uint8                           DemClientId;

    Dcm_IndicationFncType           IndicationFnc;          /* optional */
    Dcm_ConfirmationFncType         ConfirmationFnc;        /* optional */
    Dcm_SessionChangeFncType        SessionChangeFnc;       /* optional */
    Dcm_SecurityLevelChangeFncType  SecurityLevelChangeFnc; /* optional */
    Dcm_EcuResetRequestFncType      EcuResetRequestFnc;     /* optional */
    Dcm_EcuResetExecuteFncType      EcuResetExecuteFnc;     /* optional */
    Dcm_CommunicationControlFncType CommunicationControlFnc;/* optional */
    Dcm_ControlDtcSettingFncType    ControlDtcSettingFnc;   /* optional */
} Dcm_ConfigType;

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */
void Dcm_Init(const Dcm_ConfigType* ConfigPtr);
void Dcm_MainFunction(void);
void Dcm_GetVersionInfo(Std_VersionInfoType* versionInfo);

Std_ReturnType Dcm_GetSecurityLevel(Dcm_SecLevelType* SecLevel);
Std_ReturnType Dcm_GetSesCtrlType(Dcm_SesCtrlType* SesCtrlType);
Std_ReturnType Dcm_GetActiveProtocol(Dcm_ProtocolType* ActiveProtocolType, uint16* ConnectionId,
                                     uint16* TesterSourceAddress);
Std_ReturnType Dcm_ResetToDefaultSession(void);
/** FALSE: the Dcm no longer keeps the ComM channel awake for diagnostics. */
Std_ReturnType Dcm_SetActiveDiagnostic(boolean active);
/** Dem callback (DemCallbackDTCStatusChanged); reserved for ResponseOnEvent. */
Std_ReturnType Dcm_DemTriggerOnDTCStatus(uint32 DTC, uint8 DTCStatusOld, uint8 DTCStatusNew);

/* ------------------------------------------------------------------------- */
/* Built-in service handlers for the service table                            */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dcm_Dsp_DiagnosticSessionControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                                Dcm_NegativeResponseCodeType* ErrorCode);     /* 0x10 */
Std_ReturnType Dcm_Dsp_EcuReset(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                Dcm_NegativeResponseCodeType* ErrorCode);                     /* 0x11 */
Std_ReturnType Dcm_Dsp_ClearDiagnosticInformation(Dcm_ExtendedOpStatusType OpStatus,
                                                  Dcm_MsgContextType* pMsgContext,
                                                  Dcm_NegativeResponseCodeType* ErrorCode);   /* 0x14 */
Std_ReturnType Dcm_Dsp_ReadDTCInformation(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                          Dcm_NegativeResponseCodeType* ErrorCode);           /* 0x19 */
Std_ReturnType Dcm_Dsp_ReadDataByIdentifier(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                            Dcm_NegativeResponseCodeType* ErrorCode);         /* 0x22 */
Std_ReturnType Dcm_Dsp_SecurityAccess(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                      Dcm_NegativeResponseCodeType* ErrorCode);               /* 0x27 */
Std_ReturnType Dcm_Dsp_CommunicationControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                            Dcm_NegativeResponseCodeType* ErrorCode);         /* 0x28 */
Std_ReturnType Dcm_Dsp_WriteDataByIdentifier(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                             Dcm_NegativeResponseCodeType* ErrorCode);        /* 0x2E */
Std_ReturnType Dcm_Dsp_RoutineControl(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                      Dcm_NegativeResponseCodeType* ErrorCode);               /* 0x31 */
Std_ReturnType Dcm_Dsp_TesterPresent(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                     Dcm_NegativeResponseCodeType* ErrorCode);                /* 0x3E */
Std_ReturnType Dcm_Dsp_ControlDTCSetting(Dcm_ExtendedOpStatusType OpStatus, Dcm_MsgContextType* pMsgContext,
                                         Dcm_NegativeResponseCodeType* ErrorCode);            /* 0x85 */

#endif /* DCM_H */
