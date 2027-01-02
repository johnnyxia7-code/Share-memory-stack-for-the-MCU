/**
 * @file    SwcController.c
 * @brief   Example control component.
 *
 *  - receives the E2E protected torque request, supervises it (E2E status and
 *    timeout are reported as diagnostic events) and applies it within the
 *    calibrated limit if the function is permitted by the FiM
 *  - sends a status record to the application core every 100 ms
 *  - executes commands of the application core
 *  - is the server of CalibrationService.SetTorqueLimit and keeps the limit in
 *    a non-volatile block
 */
#include "Rte_SwcController.h"

#define SWCCONTROLLER_STATUS_PERIOD_CYCLES  10u     /* 10 * 10 ms */
#define SWCCONTROLLER_MAX_TORQUE_LIMIT      1000u   /* Nm */
#define SWCCONTROLLER_IGNITION_ON           2u

static uint16         SwcController_TorqueLimit;
static sint16         SwcController_AppliedTorque;
static boolean        SwcController_TorqueEnabled;
static uint8          SwcController_Gear;
static uint8          SwcController_RequestState;
static uint8          SwcController_Cycle;
static uint32         SwcController_TimeMs;
static SpeedSamples_T SwcController_Samples;

static void SwcController_AddSample(uint16 speed)
{
    if (SwcController_Samples.Size < 4u) {
        SwcController_Samples.Values[SwcController_Samples.Size] = speed;
        SwcController_Samples.Size++;
    } else {
        uint8 i;

        for (i = 0u; i < 3u; i++) {
            SwcController_Samples.Values[i] = SwcController_Samples.Values[i + 1u];
        }
        SwcController_Samples.Values[3] = speed;
    }
}

void SwcController_Init(void)
{
    const uint8* calibration = Rte_Pim_Calibration();

    SwcController_TorqueLimit   = (uint16)(((uint16)calibration[0] << 8) | calibration[1]);
    SwcController_AppliedTorque = 0;
    SwcController_TorqueEnabled = FALSE;
    SwcController_Gear          = 0u;
    SwcController_RequestState  = 0u;
    SwcController_Cycle         = 0u;
    SwcController_TimeMs        = 0u;
    SwcController_Samples.Size  = 0u;

    /* The component needs the bus as long as it runs. */
    (void)Rte_Call_ComMUser_RequestComMode(COMM_FULL_COMMUNICATION);
}

void SwcController_Step(void)
{
    TorqueRequest_T      request;
    Std_TransformerError xfError;
    Std_ReturnType       status;
    boolean              usable;
    boolean              permitted = FALSE;
    uint8                ignition  = 0u;
    uint16               speed     = 0u;

    SwcController_TimeMs += 10u;

    /* ---- torque request: E2E status and age ---- */
    status = Rte_Read_TorqueRequest_Data(&request, &xfError);
    SwcController_RequestState = xfError.errorCode;

    if ((xfError.transformerClass == STD_TRANSFORMER_SAFETY) && ((xfError.errorCode & 0x0Fu) == 0x03u)) {
        (void)Rte_Call_E2EMonitor_SetEventStatus(DEM_EVENT_STATUS_PREFAILED);   /* check failed */
    } else if (xfError.errorCode == E_OK) {
        (void)Rte_Call_E2EMonitor_SetEventStatus(DEM_EVENT_STATUS_PREPASSED);
    } else {
        /* no new data in this cycle: no test result */
    }
    if (Rte_HasOverlayedError(status)) {
        (void)Rte_Call_TimeoutMonitor_SetEventStatus(DEM_EVENT_STATUS_FAILED);
    } else if (xfError.errorCode == E_OK) {
        (void)Rte_Call_TimeoutMonitor_SetEventStatus(DEM_EVENT_STATUS_PASSED);
    } else {
        /* nothing received in this cycle, deadline not yet violated */
    }

    /* Usable: communication is in state VALID of the E2E state machine and not aged. */
    usable = (boolean)((Rte_IsInfrastructureError(status) == FALSE) || (status == RTE_E_SOFT_TRANSFORMER_ERROR));
    usable = (boolean)(usable && ((xfError.errorCode & 0xF0u) == 0x00u) && (Rte_HasOverlayedError(status) == FALSE));

    (void)Rte_Call_TorqueControlPermission_GetFunctionPermission(&permitted);
    (void)Rte_Read_IgnitionState_Value(&ignition);

    if (usable && permitted && (request.Enable == TRUE) && (ignition == SWCCONTROLLER_IGNITION_ON)) {
        sint16 limit = (sint16)SwcController_TorqueLimit;

        SwcController_AppliedTorque = (request.Torque > limit) ? limit
                                      : ((request.Torque < (sint16)(-limit)) ? (sint16)(-limit) : request.Torque);
        SwcController_TorqueEnabled = TRUE;
    } else {
        SwcController_AppliedTorque = 0;            /* safe state */
        SwcController_TorqueEnabled = FALSE;
    }
    (void)Rte_Write_EngineRunning_Value(SwcController_TorqueEnabled);
    (void)Rte_Write_Gear_Value(SwcController_Gear);

    /* ---- status record for the application core ---- */
    SwcController_Cycle++;
    if (SwcController_Cycle >= SWCCONTROLLER_STATUS_PERIOD_CYCLES) {
        VehicleStatus_T vehicleStatus;

        SwcController_Cycle = 0u;
        (void)Rte_Read_VehicleSpeed_Value(&speed);
        SwcController_AddSample(speed);

        vehicleStatus.Timestamp          = SwcController_TimeMs;
        vehicleStatus.VehicleSpeed       = speed;
        vehicleStatus.AppliedTorque      = SwcController_AppliedTorque;
        vehicleStatus.TorqueLimit        = SwcController_TorqueLimit;
        vehicleStatus.TorqueRequestState = SwcController_RequestState;
        vehicleStatus.TorqueEnabled      = SwcController_TorqueEnabled;
        vehicleStatus.Samples            = SwcController_Samples;
        (void)Rte_Write_VehicleStatus_Status(&vehicleStatus);
    }
}

void SwcController_OnDriverCommand(void)
{
    DriverCommand_T      command;
    Std_TransformerError xfError;
    Std_ReturnType       status = Rte_Read_DriverCommand_Command(&command, &xfError);

    /* Commands are only executed when their own message passed the E2E check. */
    if (Rte_IsInfrastructureError(status) && (status != RTE_E_SOFT_TRANSFORMER_ERROR)) {
        /* nothing to do */
    } else if ((xfError.errorCode & 0x0Fu) != 0u) {
        /* nothing to do */
    } else {
        switch (command.Command) {
            case DRIVER_COMMAND_SET_GEAR:
                SwcController_Gear = (uint8)(command.Parameter & 0x07u);
                break;
            case DRIVER_COMMAND_REQUEST_COM:
                (void)Rte_Call_ComMUser_RequestComMode(COMM_FULL_COMMUNICATION);
                break;
            case DRIVER_COMMAND_RELEASE_COM:
                (void)Rte_Call_ComMUser_RequestComMode(COMM_NO_COMMUNICATION);
                break;
            default:
                break;
        }
    }
}

Std_ReturnType SwcController_SetTorqueLimit(uint16 limit, uint16* applied)
{
    Std_ReturnType retVal;
    uint8* calibration = Rte_Pim_Calibration();

    if (limit > SWCCONTROLLER_MAX_TORQUE_LIMIT) {
        retVal = RTE_E_CalibrationService_E_OUT_OF_RANGE;
    } else {
        SwcController_TorqueLimit = limit;
        calibration[0] = (uint8)(limit >> 8);
        calibration[1] = (uint8)limit;
        (void)Rte_Call_CalibrationNv_SetRamBlockStatus(TRUE);       /* stored with the next NvM_WriteAll */
        *applied = limit;
        retVal = RTE_E_OK;
    }

    return retVal;
}

Std_ReturnType SwcController_GetTorqueLimit(uint16* limit)
{
    *limit = SwcController_TorqueLimit;
    return RTE_E_OK;
}
