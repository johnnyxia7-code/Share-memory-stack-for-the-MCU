/**
 * @file    Rte_SwcSensor.h
 * @brief   Application header of the software component SwcSensor.
 */
#ifndef RTE_SWCSENSOR_H
#define RTE_SWCSENSOR_H

#include "Rte_Type.h"
#include "Dem.h"

/* ---- runnables ---- */
void SwcSensor_Init(void);
void SwcSensor_Step(void);          /* timing event, 10 ms */

/* ---- sender ports ---- */
Std_ReturnType Rte_Write_SwcSensor_VehicleSpeed_Value(uint16 data);
Std_ReturnType Rte_Write_SwcSensor_WheelSpeeds_Data(const WheelSpeeds_T* data);

/* ---- client ports ---- */
Std_ReturnType Rte_Call_SwcSensor_WheelSensor_Read(uint16* front, uint16* rear);
Std_ReturnType Rte_Call_SwcSensor_WheelSpeedMonitor_SetEventStatus(Dem_EventStatusType status);

/* Port API as seen by the component (the RTE core uses the full names). */
#ifndef RTE_CORE
#define Rte_Write_VehicleSpeed_Value            Rte_Write_SwcSensor_VehicleSpeed_Value
#define Rte_Write_WheelSpeeds_Data              Rte_Write_SwcSensor_WheelSpeeds_Data
#define Rte_Call_WheelSensor_Read               Rte_Call_SwcSensor_WheelSensor_Read
#define Rte_Call_WheelSpeedMonitor_SetEventStatus Rte_Call_SwcSensor_WheelSpeedMonitor_SetEventStatus
#endif /* RTE_CORE */

#endif /* RTE_SWCSENSOR_H */
