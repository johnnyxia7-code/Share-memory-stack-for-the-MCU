/**
 * @file    Rte.c
 * @brief   RTE of the demo ECU (generated-style file).
 *
 * This file is what an RTE generator would emit for the three software
 * components of the example: the port API, the execution of the transformer
 * chains, the callbacks of Com / LdCom and the tasks that run the runnables.
 *
 * Transformer chains
 *   Rte_Write WheelSpeeds     ComXf -> E2EXf                 -> Com_SendSignalGroupArray
 *   Rte_Read  TorqueRequest   Com_ReceiveSignalGroupArray    -> E2EXf_Inv -> ComXf_Inv
 *   Rte_Write VehicleStatus   SomeIpXf -> E2EXf              -> LdCom_Transmit
 *   Rte_Read  DriverCommand   (LdCom indication)             -> E2EXf_Inv -> SomeIpXf_Inv
 *   server    SetTorqueLimit  (LdCom indication) -> SomeIpXf_Inv -> runnable -> SomeIpXf -> LdCom_Transmit
 *
 * Reception with E2E protection: the inverse chain runs in the context of
 * Rte_Read.  When nothing was received since the last call the E2E transformer
 * is called without data, so that its state machine detects the loss of
 * communication.  The data handed to the component is the last value that
 * passed the E2E check of its own message.
 */
#define RTE_CORE

#include <string.h>

#include "Rte_Main.h"
#include "Rte_Cbk.h"
#include "Rte_SwcSensor.h"
#include "Rte_SwcController.h"
#include "Rte_SwcDiag.h"

#include "Os.h"
#include "Os_Cfg.h"
#include "Com_Cfg.h"
#include "LdCom_Cfg.h"
#include "ComM_Cfg.h"
#include "Dem_Cfg.h"
#include "FiM_Cfg.h"
#include "NvM_Cfg.h"
#include "ComXf_Cfg.h"
#include "SomeIpXf_Cfg.h"
#include "E2EXf_Cfg.h"
#include "IoHwAb.h"

#define RTE_APP_TASK_OFFSET_MS          5u
#define RTE_APP_TASK_PERIOD_MS          10u

#define RTE_RAW_SIZE_DriverCommand      (SOMEIPXF_BUFFER_SIZE_DriverCommand + E2EXF_P04_HEADER_BYTES)
#define RTE_RAW_SIZE_SetLimit           SOMEIPXF_BUFFER_SIZE_SetLimit

static boolean Rte_Running = FALSE;

/* ---- intra-ECU data ---- */
static uint16 Rte_Buffer_VehicleSpeed;

/* ---- TorqueRequest (Com signal group, array access) ---- */
static TorqueRequest_T Rte_Buffer_TorqueRequest;
static boolean         Rte_Flag_TorqueRequest_New;
static boolean         Rte_Flag_TorqueRequest_Timeout;
static boolean         Rte_Flag_TorqueRequest_Received;

/* ---- DriverCommand (LdCom) ---- */
static DriverCommand_T Rte_Buffer_DriverCommand;
static uint8           Rte_Raw_DriverCommand[RTE_RAW_SIZE_DriverCommand];
static uint32          Rte_RawLength_DriverCommand;
static boolean         Rte_Flag_DriverCommand_New;
static boolean         Rte_Flag_DriverCommand_Received;

/* ---- CalibrationService.SetTorqueLimit request (LdCom) ---- */
static uint8   Rte_Raw_SetLimit[RTE_RAW_SIZE_SetLimit];
static uint32  Rte_RawLength_SetLimit;
static boolean Rte_Flag_SetLimit_Pending;

/* ---- ComM user mode ---- */
static ComM_ModeType Rte_Mode_ComMUser = COMM_NO_COMMUNICATION;

/* ------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* ------------------------------------------------------------------------- */

static Std_ReturnType Rte_FromCom(uint8 comResult)
{
    Std_ReturnType result;

    if (comResult == E_OK) {
        result = RTE_E_OK;
    } else if (comResult == COM_BUSY) {
        result = RTE_E_COM_BUSY;
    } else {
        result = RTE_E_COM_STOPPED;
    }
    return result;
}

/* Records the result of one transformer in the chain status. */
static void Rte_NoteTransformer(uint8 code, Std_TransformerClass transformerClass, Std_ReturnType* status,
                                Std_TransformerError* transformerError)
{
    if (code == E_OK) {
        /* nothing to do */
    } else {
        if ((transformerError != NULL_PTR) && (transformerError->errorCode == E_OK)) {
            transformerError->errorCode        = code;     /* the first error of the chain is reported */
            transformerError->transformerClass = transformerClass;
        }
        if (XFRM_IS_HARD_ERROR(code)) {
            *status = RTE_E_HARD_TRANSFORMER_ERROR;
        } else if (*status == RTE_E_OK) {
            *status = RTE_E_SOFT_TRANSFORMER_ERROR;
        } else {
            /* keep the more severe status */
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                  */
/* ------------------------------------------------------------------------- */

Std_ReturnType Rte_Start(void)
{
    /* Called once per start-up; the RTE state is set up from scratch. */
    Rte_Buffer_VehicleSpeed = 0u;
    (void)memset(&Rte_Buffer_TorqueRequest, 0, sizeof(Rte_Buffer_TorqueRequest));
    (void)memset(&Rte_Buffer_DriverCommand, 0, sizeof(Rte_Buffer_DriverCommand));
    Rte_Flag_TorqueRequest_New      = FALSE;
    Rte_Flag_TorqueRequest_Timeout  = FALSE;
    Rte_Flag_TorqueRequest_Received = FALSE;
    Rte_Flag_DriverCommand_New      = FALSE;
    Rte_Flag_DriverCommand_Received = FALSE;
    Rte_Flag_SetLimit_Pending       = FALSE;
    Rte_RawLength_DriverCommand     = 0u;
    Rte_RawLength_SetLimit          = 0u;

    /* init runnables */
    SwcSensor_Init();
    SwcController_Init();
    SwcDiag_Init();

    Rte_Running = TRUE;
    (void)CancelAlarm(OsAlarm_App);
    (void)SetRelAlarm(OsAlarm_App, RTE_APP_TASK_OFFSET_MS / OS_TICK_PERIOD_MS, RTE_APP_TASK_PERIOD_MS / OS_TICK_PERIOD_MS);
    return RTE_E_OK;
}

Std_ReturnType Rte_Stop(void)
{
    if (Rte_Running == TRUE) {
        (void)CancelAlarm(OsAlarm_App);
        Rte_Running = FALSE;
    }
    return RTE_E_OK;
}

/* ------------------------------------------------------------------------- */
/* Tasks                                                                      */
/* ------------------------------------------------------------------------- */

/* Server side of CalibrationService.SetTorqueLimit: request -> runnable -> response. */
static void Rte_Server_SetTorqueLimit(void)
{
    Rte_Cs_TransactionHandleType handle = { 0u, 0u };
    uint8          request[RTE_RAW_SIZE_SetLimit];
    uint8          response[SOMEIPXF_BUFFER_SIZE_SetLimit];
    uint32         responseLength = 0u;
    uint16         limit   = 0u;
    uint16         applied = 0u;
    PduInfoType    info;

    SuspendOSInterrupts();
    if (Rte_Flag_SetLimit_Pending == FALSE) {
        ResumeOSInterrupts();
    } else {
        uint32 requestLength;

        Rte_Flag_SetLimit_Pending = FALSE;
        requestLength = Rte_RawLength_SetLimit;
        (void)memcpy(request, Rte_Raw_SetLimit, (size_t)requestLength);
        ResumeOSInterrupts();

        if (requestLength < SOMEIPXF_HEADER_LENGTH) {
            /* no request ID: nothing to answer */
        } else {
            uint8 xf;
            Std_ReturnType returnValue;

            xf = SomeIpXf_Inv_LdCom_SetLimitRequest(&handle, request, requestLength, &limit);
            if (xf == E_OK) {
                returnValue = SwcController_SetTorqueLimit(limit, &applied);
            } else {
                returnValue = xf;                           /* autonomous error response of the transformer */
            }
            if (SomeIpXf_LdCom_SetLimitResponse(&handle, response, &responseLength, returnValue, applied) == E_OK) {
                info.SduDataPtr  = response;
                info.MetaDataPtr = NULL_PTR;
                info.SduLength   = (PduLengthType)responseLength;
                (void)LdCom_Transmit(LdComConf_LdComIPdu_SetLimitResponse, &info);
            }
        }
    }
}

/* Runnables triggered by timing events. */
TASK(OsTask_App)
{
    if (Rte_Running == TRUE) {
        SwcSensor_Step();
        SwcController_Step();
    }
    (void)TerminateTask();
}

/* Runnables triggered by data received and operation invoked events. */
TASK(OsTask_AppEvent)
{
    EventMaskType events = 0u;

    (void)GetEvent(OsTask_AppEvent, &events);
    (void)ClearEvent(events);
    if (Rte_Running == TRUE) {
        if ((events & OsEvent_DriverCommand) != 0u) {
            SwcController_OnDriverCommand();
        }
        if ((events & OsEvent_SetLimitRequest) != 0u) {
            Rte_Server_SetTorqueLimit();
        }
    }
    (void)TerminateTask();
}

/* ------------------------------------------------------------------------- */
/* Callbacks of Com, LdCom and ComM                                           */
/* ------------------------------------------------------------------------- */

void Rte_COMCbk_IgnitionState(void)
{
    /* Value is read from Com on demand; nothing to buffer. */
}

void Rte_COMCbk_TorqueRequest(void)
{
    Rte_Flag_TorqueRequest_New      = TRUE;
    Rte_Flag_TorqueRequest_Timeout  = FALSE;
    Rte_Flag_TorqueRequest_Received = TRUE;
}

void Rte_COMCbkRxTOut_TorqueRequest(void)
{
    Rte_Flag_TorqueRequest_Timeout = TRUE;
}

void Rte_LdComCbkTxConfirmation_VehicleStatus(Std_ReturnType result)
{
    (void)result;       /* no transmission acknowledgement requested by the component */
}

void Rte_LdComCbkRxIndication_DriverCommand(const PduInfoType* info)
{
    if ((info == NULL_PTR) || (info->SduLength > RTE_RAW_SIZE_DriverCommand)) {
        /* does not fit the buffer of the chain: drop */
    } else {
        SuspendOSInterrupts();
        (void)memcpy(Rte_Raw_DriverCommand, info->SduDataPtr, info->SduLength);
        Rte_RawLength_DriverCommand = info->SduLength;
        Rte_Flag_DriverCommand_New  = TRUE;
        ResumeOSInterrupts();
        (void)SetEvent(OsTask_AppEvent, OsEvent_DriverCommand);
    }
}

void Rte_LdComCbkRxIndication_SetLimitRequest(const PduInfoType* info)
{
    if ((info == NULL_PTR) || (info->SduLength > RTE_RAW_SIZE_SetLimit)) {
        /* nothing to do */
    } else {
        SuspendOSInterrupts();
        (void)memcpy(Rte_Raw_SetLimit, info->SduDataPtr, info->SduLength);
        Rte_RawLength_SetLimit    = info->SduLength;
        Rte_Flag_SetLimit_Pending = TRUE;
        ResumeOSInterrupts();
        (void)SetEvent(OsTask_AppEvent, OsEvent_SetLimitRequest);
    }
}

void Rte_ComMCbk_UserModeNotification(ComM_UserHandleType User, ComM_ModeType ComMode)
{
    if (User == ComMConf_ComMUser_Application) {
        Rte_Mode_ComMUser = ComMode;
    }
}

/* ------------------------------------------------------------------------- */
/* SwcSensor                                                                  */
/* ------------------------------------------------------------------------- */

Std_ReturnType Rte_Write_SwcSensor_VehicleSpeed_Value(uint16 data)
{
    SuspendOSInterrupts();
    Rte_Buffer_VehicleSpeed = data;                 /* intra-ECU receivers */
    ResumeOSInterrupts();
    return Rte_FromCom(Com_SendSignal(ComConf_ComSignal_VehicleSpeed, &data));
}

Std_ReturnType Rte_Write_SwcSensor_WheelSpeeds_Data(const WheelSpeeds_T* data)
{
    Std_ReturnType retVal;
    uint8          buffer[COM_SIGNALGROUP_ARRAY_LENGTH_WheelSpeeds];
    uint32         length = 0u;
    Std_ReturnType status = RTE_E_OK;

    Rte_NoteTransformer(ComXf_Com_WheelSpeeds(buffer, &length, data), STD_TRANSFORMER_SERIALIZER, &status, NULL_PTR);
    if (status != RTE_E_HARD_TRANSFORMER_ERROR) {
        Rte_NoteTransformer(E2EXf_Com_WheelSpeeds(buffer, &length, length), STD_TRANSFORMER_SAFETY, &status, NULL_PTR);
    }
    if (status == RTE_E_HARD_TRANSFORMER_ERROR) {
        retVal = status;                              /* nothing is sent */
    } else {
        if (Com_SendSignalGroupArray(ComConf_ComSignalGroup_WheelSpeeds, buffer) != E_OK) {
            status = RTE_E_COM_STOPPED;
        }
        retVal = status;
    }

    return retVal;
}

Std_ReturnType Rte_Call_SwcSensor_WheelSensor_Read(uint16* front, uint16* rear)
{
    IoHwAb_GetWheelSpeeds(front, rear);
    return RTE_E_OK;
}

Std_ReturnType Rte_Call_SwcSensor_WheelSpeedMonitor_SetEventStatus(Dem_EventStatusType status)
{
    return Dem_SetEventStatus(DemConf_DemEventParameter_WheelSpeedImplausible, status);
}

/* ------------------------------------------------------------------------- */
/* SwcController                                                              */
/* ------------------------------------------------------------------------- */

Std_ReturnType Rte_Read_SwcController_TorqueRequest_Data(TorqueRequest_T* data, Std_TransformerError* transformerError)
{
    uint8          buffer[COM_SIGNALGROUP_ARRAY_LENGTH_TorqueRequest];
    uint32         length = 0u;
    uint8          safety;
    boolean        newData;
    boolean        timeout;
    Std_ReturnType status = RTE_E_OK;

    transformerError->errorCode        = E_OK;
    transformerError->transformerClass = STD_TRANSFORMER_UNSPECIFIED;

    SuspendOSInterrupts();
    newData = Rte_Flag_TorqueRequest_New;
    timeout = Rte_Flag_TorqueRequest_Timeout;
    Rte_Flag_TorqueRequest_New = FALSE;
    ResumeOSInterrupts();

    if (newData == TRUE) {
        (void)Com_ReceiveSignalGroupArray(ComConf_ComSignalGroup_TorqueRequest, buffer);
        safety = E2EXf_Inv_Com_TorqueRequest(buffer, &length, COM_SIGNALGROUP_ARRAY_LENGTH_TorqueRequest);
    } else {
        safety = E2EXf_Inv_Com_TorqueRequest(NULL_PTR, &length, 0u);
    }
    Rte_NoteTransformer(safety, STD_TRANSFORMER_SAFETY, &status, transformerError);

    /* Deserialize only a message that passed its own E2E check (status nibble OK). */
    if ((newData == TRUE) && (XFRM_IS_HARD_ERROR(safety) == FALSE) && ((safety & 0x0Fu) == 0u)) {
        TorqueRequest_T value;
        uint8           serializer = ComXf_Inv_Com_TorqueRequest(buffer, length, &value);

        Rte_NoteTransformer(serializer, STD_TRANSFORMER_SERIALIZER, &status, transformerError);
        if (XFRM_IS_HARD_ERROR(serializer) == FALSE) {
            SuspendOSInterrupts();
            Rte_Buffer_TorqueRequest = value;
            ResumeOSInterrupts();
        }
    }

    SuspendOSInterrupts();
    *data = Rte_Buffer_TorqueRequest;               /* last valid value */
    ResumeOSInterrupts();

    if ((status == RTE_E_OK) && (Rte_Flag_TorqueRequest_Received == FALSE)) {
        status = RTE_E_NEVER_RECEIVED;
    }
    if (timeout == TRUE) {
        status = (Std_ReturnType)(status | RTE_E_MAX_AGE_EXCEEDED);
    }
    return status;
}

Std_ReturnType Rte_Read_SwcController_DriverCommand_Command(DriverCommand_T* data, Std_TransformerError* transformerError)
{
    uint8          raw[RTE_RAW_SIZE_DriverCommand];
    uint8          plain[RTE_RAW_SIZE_DriverCommand];
    uint32         rawLength = 0u;
    uint32         length    = 0u;
    uint8          safety;
    boolean        newData;
    Std_ReturnType status = RTE_E_OK;

    transformerError->errorCode        = E_OK;
    transformerError->transformerClass = STD_TRANSFORMER_UNSPECIFIED;

    SuspendOSInterrupts();
    newData = Rte_Flag_DriverCommand_New;
    if (newData == TRUE) {
        rawLength = Rte_RawLength_DriverCommand;
        (void)memcpy(raw, Rte_Raw_DriverCommand, (size_t)rawLength);
        Rte_Flag_DriverCommand_New = FALSE;
    }
    ResumeOSInterrupts();

    if (newData == TRUE) {
        safety = E2EXf_Inv_LdCom_DriverCommand(plain, &length, raw, rawLength);
    } else {
        safety = E2EXf_Inv_LdCom_DriverCommand(plain, &length, NULL_PTR, 0u);
    }
    Rte_NoteTransformer(safety, STD_TRANSFORMER_SAFETY, &status, transformerError);

    if ((newData == TRUE) && (XFRM_IS_HARD_ERROR(safety) == FALSE) && ((safety & 0x0Fu) == 0u)) {
        DriverCommand_T value;
        uint8           serializer = SomeIpXf_Inv_LdCom_DriverCommand(plain, length, &value);

        Rte_NoteTransformer(serializer, STD_TRANSFORMER_SERIALIZER, &status, transformerError);
        if (XFRM_IS_HARD_ERROR(serializer) == FALSE) {
            Rte_Buffer_DriverCommand        = value;
            Rte_Flag_DriverCommand_Received = TRUE;
        }
    }
    *data = Rte_Buffer_DriverCommand;
    if ((status == RTE_E_OK) && (Rte_Flag_DriverCommand_Received == FALSE)) {
        status = RTE_E_NEVER_RECEIVED;
    }
    return status;
}

Std_ReturnType Rte_Read_SwcController_VehicleSpeed_Value(uint16* data)
{
    SuspendOSInterrupts();
    *data = Rte_Buffer_VehicleSpeed;
    ResumeOSInterrupts();
    return RTE_E_OK;
}

Std_ReturnType Rte_Read_SwcController_IgnitionState_Value(uint8* data)
{
    return Rte_FromCom(Com_ReceiveSignal(ComConf_ComSignal_IgnitionState, data));
}

Std_ReturnType Rte_Write_SwcController_VehicleStatus_Status(const VehicleStatus_T* data)
{
    Std_ReturnType retVal;
    uint8          serialized[SOMEIPXF_BUFFER_SIZE_VehicleStatus];
    uint8          protectedData[SOMEIPXF_BUFFER_SIZE_VehicleStatus + E2EXF_P04_HEADER_BYTES];
    uint32         serializedLength = 0u;
    uint32         protectedLength  = 0u;
    Std_ReturnType status = RTE_E_OK;
    PduInfoType    info;

    Rte_NoteTransformer(SomeIpXf_LdCom_VehicleStatus(serialized, &serializedLength, data),
                        STD_TRANSFORMER_SERIALIZER, &status, NULL_PTR);
    if (status != RTE_E_HARD_TRANSFORMER_ERROR) {
        Rte_NoteTransformer(E2EXf_LdCom_VehicleStatus(protectedData, &protectedLength, serialized, serializedLength),
                            STD_TRANSFORMER_SAFETY, &status, NULL_PTR);
    }
    if (status == RTE_E_HARD_TRANSFORMER_ERROR) {
        retVal = status;
    } else {
        info.SduDataPtr  = protectedData;
        info.MetaDataPtr = NULL_PTR;
        info.SduLength   = (PduLengthType)protectedLength;
        if (LdCom_Transmit(LdComConf_LdComIPdu_VehicleStatus, &info) != E_OK) {
            status = RTE_E_COM_STOPPED;
        }
        retVal = status;
    }

    return retVal;
}

Std_ReturnType Rte_Write_SwcController_EngineRunning_Value(boolean data)
{
    return Rte_FromCom(Com_SendSignal(ComConf_ComSignal_EngineRunning, &data));
}

Std_ReturnType Rte_Write_SwcController_Gear_Value(uint8 data)
{
    return Rte_FromCom(Com_SendSignal(ComConf_ComSignal_Gear, &data));
}

Std_ReturnType Rte_Call_SwcController_E2EMonitor_SetEventStatus(Dem_EventStatusType status)
{
    return Dem_SetEventStatus(DemConf_DemEventParameter_TorqueRequestE2E, status);
}

Std_ReturnType Rte_Call_SwcController_TimeoutMonitor_SetEventStatus(Dem_EventStatusType status)
{
    return Dem_SetEventStatus(DemConf_DemEventParameter_TorqueRequestTimeout, status);
}

Std_ReturnType Rte_Call_SwcController_TorqueControlPermission_GetFunctionPermission(boolean* permission)
{
    return FiM_GetFunctionPermission(FiMConf_FiMFID_TorqueControl, permission);
}

Std_ReturnType Rte_Call_SwcController_ComMUser_RequestComMode(ComM_ModeType mode)
{
    return ComM_RequestComMode(ComMConf_ComMUser_Application, mode);
}

Std_ReturnType Rte_Call_SwcController_CalibrationNv_SetRamBlockStatus(boolean changed)
{
    return NvM_SetRamBlockStatus(NvMConf_NvMBlockDescriptor_Calibration, changed);
}

ComM_ModeType Rte_Mode_SwcController_ComMUser_currentMode(void)
{
    return Rte_Mode_ComMUser;
}

uint8* Rte_Pim_SwcController_Calibration(void)
{
    return NvM_RamBlock_Calibration;
}

/* ------------------------------------------------------------------------- */
/* SwcDiag                                                                    */
/* ------------------------------------------------------------------------- */

Std_ReturnType Rte_Read_SwcDiag_VehicleSpeed_Value(uint16* data)
{
    SuspendOSInterrupts();
    *data = Rte_Buffer_VehicleSpeed;
    ResumeOSInterrupts();
    return RTE_E_OK;
}

/* Intra-ECU client/server communication is a direct call of the server runnable. */
Std_ReturnType Rte_Call_SwcDiag_Calibration_SetTorqueLimit(uint16 limit, uint16* applied)
{
    return SwcController_SetTorqueLimit(limit, applied);
}

Std_ReturnType Rte_Call_SwcDiag_Calibration_GetTorqueLimit(uint16* limit)
{
    return SwcController_GetTorqueLimit(limit);
}

Std_ReturnType Rte_Call_SwcDiag_VinNv_WriteBlock(void)
{
    return NvM_WriteBlock(NvMConf_NvMBlockDescriptor_Vin, NULL_PTR);
}

Std_ReturnType Rte_Call_SwcDiag_VinNv_GetErrorStatus(NvM_RequestResultType* result)
{
    return NvM_GetErrorStatus(NvMConf_NvMBlockDescriptor_Vin, result);
}

Std_ReturnType Rte_Call_SwcDiag_Entropy_Read(uint32* value)
{
    *value = IoHwAb_GetEntropy();
    return RTE_E_OK;
}

uint8* Rte_Pim_SwcDiag_Vin(void)
{
    return NvM_RamBlock_Vin;
}
