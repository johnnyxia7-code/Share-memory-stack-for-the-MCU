/**
 * @file    Rte_SwcController.h
 * @brief   Application header of the software component SwcController.
 */
#ifndef RTE_SWCCONTROLLER_H
#define RTE_SWCCONTROLLER_H

#include "Rte_Type.h"
#include "Dem.h"
#include "ComM_Types.h"

/* ---- runnables ---- */
void SwcController_Init(void);
void SwcController_Step(void);                  /* timing event, 10 ms               */
void SwcController_OnDriverCommand(void);       /* data received event DriverCommand */
/* operation invoked event of CalibrationService.SetTorqueLimit */
Std_ReturnType SwcController_SetTorqueLimit(uint16 limit, uint16* applied);
Std_ReturnType SwcController_GetTorqueLimit(uint16* limit);

/* ---- receiver ports ---- */
/* Transformed data: the status of the transformer chain is returned in transformerError. */
Std_ReturnType Rte_Read_SwcController_TorqueRequest_Data(TorqueRequest_T* data, Std_TransformerError* transformerError);
Std_ReturnType Rte_Read_SwcController_DriverCommand_Command(DriverCommand_T* data, Std_TransformerError* transformerError);
Std_ReturnType Rte_Read_SwcController_VehicleSpeed_Value(uint16* data);
Std_ReturnType Rte_Read_SwcController_IgnitionState_Value(uint8* data);

/* ---- sender ports ---- */
Std_ReturnType Rte_Write_SwcController_VehicleStatus_Status(const VehicleStatus_T* data);
Std_ReturnType Rte_Write_SwcController_EngineRunning_Value(boolean data);
Std_ReturnType Rte_Write_SwcController_Gear_Value(uint8 data);

/* ---- client ports (BSW services) ---- */
Std_ReturnType Rte_Call_SwcController_TorqueRequestE2EMonitor_SetEventStatus(Dem_EventStatusType status);
Std_ReturnType Rte_Call_SwcController_TorqueRequestTimeoutMonitor_SetEventStatus(Dem_EventStatusType status);
Std_ReturnType Rte_Call_SwcController_TorqueControlPermission_GetFunctionPermission(boolean* permission);
Std_ReturnType Rte_Call_SwcController_ComMUser_RequestComMode(ComM_ModeType mode);
Std_ReturnType Rte_Call_SwcController_CalibrationNv_SetRamBlockStatus(boolean changed);

/* ---- mode port and per-instance memory ---- */
ComM_ModeType Rte_Mode_SwcController_ComMUser_currentMode(void);
uint8* Rte_Pim_SwcController_Calibration(void);         /* NvM RAM block, 4 bytes */

/* Port API as seen by the component (the RTE core uses the full names). */
#ifndef RTE_CORE
#define Rte_Read_TorqueRequest_Data             Rte_Read_SwcController_TorqueRequest_Data
#define Rte_Read_DriverCommand_Command          Rte_Read_SwcController_DriverCommand_Command
#define Rte_Read_VehicleSpeed_Value             Rte_Read_SwcController_VehicleSpeed_Value
#define Rte_Read_IgnitionState_Value            Rte_Read_SwcController_IgnitionState_Value
#define Rte_Write_VehicleStatus_Status          Rte_Write_SwcController_VehicleStatus_Status
#define Rte_Write_EngineRunning_Value           Rte_Write_SwcController_EngineRunning_Value
#define Rte_Write_Gear_Value                    Rte_Write_SwcController_Gear_Value
#define Rte_Call_TorqueRequestE2EMonitor_SetEventStatus     Rte_Call_SwcController_TorqueRequestE2EMonitor_SetEventStatus
#define Rte_Call_TorqueRequestTimeoutMonitor_SetEventStatus Rte_Call_SwcController_TorqueRequestTimeoutMonitor_SetEventStatus
#define Rte_Call_TorqueControlPermission_GetFunctionPermission Rte_Call_SwcController_TorqueControlPermission_GetFunctionPermission
#define Rte_Call_ComMUser_RequestComMode        Rte_Call_SwcController_ComMUser_RequestComMode
#define Rte_Call_CalibrationNv_SetRamBlockStatus Rte_Call_SwcController_CalibrationNv_SetRamBlockStatus
#define Rte_Mode_ComMUser_currentMode           Rte_Mode_SwcController_ComMUser_currentMode
#define Rte_Pim_Calibration                     Rte_Pim_SwcController_Calibration
#endif /* RTE_CORE */

#endif /* RTE_SWCCONTROLLER_H */
