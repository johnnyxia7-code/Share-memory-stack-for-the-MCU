/**
 * @file    SwcSensor.c
 * @brief   Example sensor component: reads the axle speed sensors, publishes
 *          the vehicle speed (plain Com signal) and the wheel speeds (E2E
 *          protected signal group) and monitors their plausibility.
 */
#include "Rte_SwcSensor.h"

#define SWCSENSOR_MAX_AXLE_DIFFERENCE   500u    /* 5.00 km/h */
#define SWCSENSOR_QUALITY_GOOD          3u
#define SWCSENSOR_QUALITY_INVALID       0u

void SwcSensor_Init(void)
{
    /* nothing to initialise: the component is stateless */
}

void SwcSensor_Step(void)
{
    WheelSpeeds_T speeds;
    uint16        front = 0u;
    uint16        rear  = 0u;
    uint16        difference;
    boolean       implausible;

    (void)Rte_Call_WheelSensor_Read(&front, &rear);

    difference  = (front > rear) ? (uint16)(front - rear) : (uint16)(rear - front);
    implausible = (boolean)(difference > SWCSENSOR_MAX_AXLE_DIFFERENCE);

    /* Diagnostic monitor: the Dem debounces the pre-qualified results. */
    (void)Rte_Call_WheelSpeedMonitor_SetEventStatus(implausible ? DEM_EVENT_STATUS_PREFAILED
                                                                : DEM_EVENT_STATUS_PREPASSED);

    speeds.Front   = front;
    speeds.Rear    = rear;
    speeds.Quality = implausible ? SWCSENSOR_QUALITY_INVALID : SWCSENSOR_QUALITY_GOOD;
    (void)Rte_Write_WheelSpeeds_Data(&speeds);
    (void)Rte_Write_VehicleSpeed_Value((uint16)(((uint32)front + rear) / 2u));
}
