/**
 * @file    Xfrm_Lcfg.c
 * @brief   Transformer configuration of the demo ECU: the per data element
 *          functions the RTE calls and their descriptors.
 *
 *   WheelSpeeds    Tx  ComXf -> E2EXf (P05, in-place)       -> Com signal group array
 *   TorqueRequest  Rx  Com signal group array -> E2EXf_Inv (P05) -> ComXf_Inv
 *   VehicleStatus  Tx  SomeIpXf -> E2EXf (P04, out-of-place) -> LdCom
 *   DriverCommand  Rx  LdCom -> E2EXf_Inv (P04) -> SomeIpXf_Inv
 *   SetTorqueLimit     LdCom -> SomeIpXf_Inv (request) / SomeIpXf (response) -> LdCom
 */
#include "ComXf_Cfg.h"
#include "SomeIpXf_Cfg.h"
#include "E2EXf_Cfg.h"
#include "Com_Cfg.h"

/* ------------------------------------------------------------------------- */
/* COM based transformer                                                      */
/* ------------------------------------------------------------------------- */

/* Positions are relative to the start of the signal group array; bytes 0..2
 * are the E2E profile 5 header (CRC, counter).                               */

uint8 ComXf_Com_WheelSpeeds(uint8* buffer, uint32* bufferLength, const WheelSpeeds_T* dataElement)
{
    static const ComXf_SignalMappingType ComXf_Map_WheelSpeeds[] = {
        COMXF_MAPPING(WheelSpeeds_T, Front,   COMXF_UINT16, 24u, 16u, COMXF_LITTLE_ENDIAN),
        COMXF_MAPPING(WheelSpeeds_T, Rear,    COMXF_UINT16, 40u, 16u, COMXF_LITTLE_ENDIAN),
        COMXF_MAPPING(WheelSpeeds_T, Quality, COMXF_UINT8,  56u, 8u,  COMXF_LITTLE_ENDIAN)
    };
    static const ComXf_TransformerConfigType ComXf_Cfg_WheelSpeeds = {
        ComXf_Map_WheelSpeeds, 3u, COM_SIGNALGROUP_ARRAY_LENGTH_WheelSpeeds, 0xFFu
    };

    return ComXf_Serialize(&ComXf_Cfg_WheelSpeeds, buffer, bufferLength, dataElement);
}

uint8 ComXf_Inv_Com_TorqueRequest(const uint8* buffer, uint32 bufferLength, TorqueRequest_T* dataElement)
{
    static const ComXf_SignalMappingType ComXf_Map_TorqueRequest[] = {
        COMXF_MAPPING(TorqueRequest_T, Torque, COMXF_SINT16,  24u, 16u, COMXF_LITTLE_ENDIAN),
        COMXF_MAPPING(TorqueRequest_T, Mode,   COMXF_UINT8,   40u, 8u,  COMXF_LITTLE_ENDIAN),
        COMXF_MAPPING(TorqueRequest_T, Enable, COMXF_BOOLEAN, 48u, 1u,  COMXF_LITTLE_ENDIAN)
    };
    static const ComXf_TransformerConfigType ComXf_Cfg_TorqueRequest = {
        ComXf_Map_TorqueRequest, 3u, COM_SIGNALGROUP_ARRAY_LENGTH_TorqueRequest, 0xFFu
    };

    return ComXf_Deserialize(&ComXf_Cfg_TorqueRequest, buffer, bufferLength, dataElement);
}

/* ------------------------------------------------------------------------- */
/* SOME/IP transformer                                                        */
/* ------------------------------------------------------------------------- */

static const SomeIpXf_TypeType SomeIpXf_Type_SpeedSamples =
    SOMEIPXF_DYNAMIC_ARRAY_TYPE(SpeedSamples_T, Size, Values, &SomeIpXf_Type_uint16, 4u, 4u, 0u);
static const SomeIpXf_MemberType SomeIpXf_Members_VehicleStatus[] = {
    SOMEIPXF_MEMBER(VehicleStatus_T, Timestamp,          &SomeIpXf_Type_uint32),
    SOMEIPXF_MEMBER(VehicleStatus_T, VehicleSpeed,       &SomeIpXf_Type_uint16),
    SOMEIPXF_MEMBER(VehicleStatus_T, AppliedTorque,      &SomeIpXf_Type_sint16),
    SOMEIPXF_MEMBER(VehicleStatus_T, TorqueLimit,        &SomeIpXf_Type_uint16),
    SOMEIPXF_MEMBER(VehicleStatus_T, TorqueRequestState, &SomeIpXf_Type_uint8),
    SOMEIPXF_MEMBER(VehicleStatus_T, TorqueEnabled,      &SomeIpXf_Type_boolean),
    SOMEIPXF_MEMBER(VehicleStatus_T, Samples,            &SomeIpXf_Type_SpeedSamples)
};
static const SomeIpXf_TypeType SomeIpXf_Type_VehicleStatus =
    SOMEIPXF_STRUCT_TYPE(VehicleStatus_T, SomeIpXf_Members_VehicleStatus, 0u);

static const SomeIpXf_MemberType SomeIpXf_Members_DriverCommand[] = {
    SOMEIPXF_MEMBER(DriverCommand_T, Command,   &SomeIpXf_Type_uint8),
    SOMEIPXF_MEMBER(DriverCommand_T, Parameter, &SomeIpXf_Type_uint16)
};
static const SomeIpXf_TypeType SomeIpXf_Type_DriverCommand =
    SOMEIPXF_STRUCT_TYPE(DriverCommand_T, SomeIpXf_Members_DriverCommand, 0u);

static uint16 SomeIpXf_Session_VehicleStatus;

static const SomeIpXf_SRConfigType SomeIpXf_Cfg_VehicleStatus = {
    &SomeIpXf_Type_VehicleStatus, SOMEIPXF_BIG_ENDIAN, SOMEIPXF_INTERFACE_VERSION,
    SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, &SomeIpXf_Session_VehicleStatus, SOMEIPXF_BUFFER_SIZE_VehicleStatus
};
static const SomeIpXf_SRConfigType SomeIpXf_Cfg_DriverCommand = {
    &SomeIpXf_Type_DriverCommand, SOMEIPXF_BIG_ENDIAN, SOMEIPXF_INTERFACE_VERSION,
    SOMEIPXF_MESSAGE_TYPE_NOTIFICATION, NULL_PTR, SOMEIPXF_BUFFER_SIZE_DriverCommand
};

static const SomeIpXf_TypeType* const SomeIpXf_Args_SetLimit[] = { &SomeIpXf_Type_uint16 };
static const SomeIpXf_CSConfigType SomeIpXf_Cfg_SetLimit = {
    SomeIpXf_Args_SetLimit, 1u,             /* IN limit    */
    SomeIpXf_Args_SetLimit, 1u,             /* OUT applied */
    SOMEIPXF_BIG_ENDIAN, SOMEIPXF_INTERFACE_VERSION,
    TRUE,                                   /* the operation has possible errors */
    TRUE,                                   /* autonomous error reaction         */
    SOMEIPXF_BUFFER_SIZE_SetLimit
};

static const SomeIpXf_SRConfigType* const SomeIpXf_SrTransformers[] = {
    &SomeIpXf_Cfg_VehicleStatus, &SomeIpXf_Cfg_DriverCommand
};
const SomeIpXf_ConfigType SomeIpXf_Config = { SomeIpXf_SrTransformers, 2u };

uint8 SomeIpXf_LdCom_VehicleStatus(uint8* buffer, uint32* bufferLength, const VehicleStatus_T* dataElement)
{
    return SomeIpXf_SR_Serialize(&SomeIpXf_Cfg_VehicleStatus, buffer, bufferLength, dataElement);
}

uint8 SomeIpXf_Inv_LdCom_DriverCommand(const uint8* buffer, uint32 bufferLength, DriverCommand_T* dataElement)
{
    return SomeIpXf_SR_Deserialize(&SomeIpXf_Cfg_DriverCommand, buffer, bufferLength, dataElement);
}

uint8 SomeIpXf_Inv_LdCom_SetLimitRequest(Rte_Cs_TransactionHandleType* TransactionHandle, const uint8* buffer,
                                         uint32 bufferLength, uint16* limit)
{
    void* args[1];

    args[0] = limit;
    return SomeIpXf_CS_DeserializeRequest(&SomeIpXf_Cfg_SetLimit, TransactionHandle, buffer, bufferLength, args);
}

uint8 SomeIpXf_LdCom_SetLimitResponse(const Rte_Cs_TransactionHandleType* TransactionHandle, uint8* buffer,
                                      uint32* bufferLength, Std_ReturnType returnValue, uint16 applied)
{
    const void* args[1];

    args[0] = &applied;
    return SomeIpXf_CS_SerializeResponse(&SomeIpXf_Cfg_SetLimit, TransactionHandle, buffer, bufferLength,
                                         returnValue, args);
}

/* ------------------------------------------------------------------------- */
/* E2E transformer                                                            */
/* ------------------------------------------------------------------------- */

/* The receivers evaluate a window of 5 cycles: valid with at least one good
 * reception and at most two errors.                                          */
static const E2E_SMConfigType E2EXf_StateMachine = { 5u, 1u, 1u, 1u, 2u, 2u, 1u, 3u, 5u, FALSE, TRUE };

/* WheelSpeeds: sender only */
static const E2E_P05ConfigType E2EXf_P05_WheelSpeeds = { 0u, 64u, E2EXF_DATAID_WheelSpeeds, 2u };
static E2E_P05ProtectStateType E2EXf_Protect_WheelSpeeds;
static const E2EXf_P05Type E2EXf_Cfg_WheelSpeeds_Objects = { &E2EXf_P05_WheelSpeeds, &E2EXf_Protect_WheelSpeeds, NULL_PTR };
static const E2EXf_TransformerConfigType E2EXf_Cfg_WheelSpeeds = {
    .profile = E2EXF_PROFILE_05, .p05 = &E2EXf_Cfg_WheelSpeeds_Objects,
    .smConfig = NULL_PTR, .smState = NULL_PTR, .smWindow = NULL_PTR,
    .inPlace = TRUE, .headerLength = 0u, .upperHeaderBitsToShift = 0u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* TorqueRequest: receiver only */
static const E2E_P05ConfigType E2EXf_P05_TorqueRequest = { 0u, 64u, E2EXF_DATAID_TorqueRequest, 2u };
static E2E_P05CheckStateType E2EXf_Check_TorqueRequest;
static E2E_SMCheckStateType  E2EXf_Sm_TorqueRequest;
static uint8                 E2EXf_Window_TorqueRequest[5];
static const E2EXf_P05Type E2EXf_Cfg_TorqueRequest_Objects = { &E2EXf_P05_TorqueRequest, NULL_PTR, &E2EXf_Check_TorqueRequest };
static const E2EXf_TransformerConfigType E2EXf_Cfg_TorqueRequest = {
    .profile = E2EXF_PROFILE_05, .p05 = &E2EXf_Cfg_TorqueRequest_Objects,
    .smConfig = &E2EXf_StateMachine, .smState = &E2EXf_Sm_TorqueRequest, .smWindow = E2EXf_Window_TorqueRequest,
    .inPlace = TRUE, .headerLength = 0u, .upperHeaderBitsToShift = 0u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* VehicleStatus: sender only, header behind the SOME/IP header */
static const E2E_P04ConfigType E2EXf_P04_VehicleStatus = { E2EXF_DATAID_VehicleStatus, 64u, 160u, 1024u, 2u };
static E2E_P04ProtectStateType E2EXf_Protect_VehicleStatus;
static const E2EXf_P04Type E2EXf_Cfg_VehicleStatus_Objects = { &E2EXf_P04_VehicleStatus, &E2EXf_Protect_VehicleStatus, NULL_PTR };
static const E2EXf_TransformerConfigType E2EXf_Cfg_VehicleStatus = {
    .profile = E2EXF_PROFILE_04, .p04 = &E2EXf_Cfg_VehicleStatus_Objects,
    .smConfig = NULL_PTR, .smState = NULL_PTR, .smWindow = NULL_PTR,
    .inPlace = FALSE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

/* DriverCommand: receiver only */
static const E2E_P04ConfigType E2EXf_P04_DriverCommand = { E2EXF_DATAID_DriverCommand, 64u, 160u, 1024u, 2u };
static E2E_P04CheckStateType E2EXf_Check_DriverCommand;
static E2E_SMCheckStateType  E2EXf_Sm_DriverCommand;
static uint8                 E2EXf_Window_DriverCommand[5];
static const E2EXf_P04Type E2EXf_Cfg_DriverCommand_Objects = { &E2EXf_P04_DriverCommand, NULL_PTR, &E2EXf_Check_DriverCommand };
static const E2EXf_TransformerConfigType E2EXf_Cfg_DriverCommand = {
    .profile = E2EXF_PROFILE_04, .p04 = &E2EXf_Cfg_DriverCommand_Objects,
    .smConfig = &E2EXf_StateMachine, .smState = &E2EXf_Sm_DriverCommand, .smWindow = E2EXf_Window_DriverCommand,
    .inPlace = FALSE, .headerLength = 96u, .upperHeaderBitsToShift = 64u,
    .profileBehaviorR4_2 = TRUE, .disableEndToEndCheck = FALSE
};

static const E2EXf_TransformerConfigType* const E2EXf_Transformers[] = {
    &E2EXf_Cfg_WheelSpeeds, &E2EXf_Cfg_TorqueRequest, &E2EXf_Cfg_VehicleStatus, &E2EXf_Cfg_DriverCommand
};
const E2EXf_ConfigType E2EXf_Config = { E2EXf_Transformers, 4u };

uint8 E2EXf_Com_WheelSpeeds(uint8* buffer, uint32* bufferLength, uint32 inputBufferLength)
{
    return E2EXf_Protect(&E2EXf_Cfg_WheelSpeeds, buffer, bufferLength, NULL_PTR, inputBufferLength);
}

uint8 E2EXf_Inv_Com_TorqueRequest(uint8* buffer, uint32* bufferLength, uint32 inputBufferLength)
{
    return E2EXf_Check(&E2EXf_Cfg_TorqueRequest, buffer, bufferLength, NULL_PTR, inputBufferLength);
}

uint8 E2EXf_LdCom_VehicleStatus(uint8* buffer, uint32* bufferLength, const uint8* inputBuffer,
                                uint32 inputBufferLength)
{
    return E2EXf_Protect(&E2EXf_Cfg_VehicleStatus, buffer, bufferLength, inputBuffer, inputBufferLength);
}

uint8 E2EXf_Inv_LdCom_DriverCommand(uint8* buffer, uint32* bufferLength, const uint8* inputBuffer,
                                    uint32 inputBufferLength)
{
    return E2EXf_Check(&E2EXf_Cfg_DriverCommand, buffer, bufferLength, inputBuffer, inputBufferLength);
}
