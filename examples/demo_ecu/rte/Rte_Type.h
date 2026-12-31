/**
 * @file    Rte_Type.h
 * @brief   Application data types of the demo ECU (generated-style RTE file).
 */
#ifndef RTE_TYPE_H
#define RTE_TYPE_H

#include "Rte.h"

/** Axle speeds in 0.01 km/h with a quality indicator (sent on CAN, E2E profile 5). */
typedef struct {
    uint16 Front;
    uint16 Rear;
    uint8  Quality;         /* 0 = invalid, 3 = fully plausible */
} WheelSpeeds_T;

/** Torque request of the vehicle controller (received on CAN, E2E profile 5). */
typedef struct {
    sint16  Torque;         /* Nm */
    uint8   Mode;
    boolean Enable;
} TorqueRequest_T;

/** Variable size array of the last speed samples (AUTOSAR variable-size array layout). */
typedef struct {
    uint8  Size;
    uint16 Values[4];
} SpeedSamples_T;

/** Status record sent to the application core (SOME/IP serialized, E2E profile 4). */
typedef struct {
    uint32         Timestamp;           /* ms since start                              */
    uint16         VehicleSpeed;        /* 0.01 km/h                                   */
    sint16         AppliedTorque;       /* Nm                                          */
    uint16         TorqueLimit;         /* Nm                                          */
    uint8          TorqueRequestState;  /* status of the last Rte_Read of the request  */
    boolean        TorqueEnabled;
    SpeedSamples_T Samples;
} VehicleStatus_T;

/** Command of the application core (SOME/IP serialized, E2E profile 4). */
typedef struct {
    uint8  Command;
    uint16 Parameter;
} DriverCommand_T;

#define DRIVER_COMMAND_NONE             0u
#define DRIVER_COMMAND_SET_GEAR         1u
#define DRIVER_COMMAND_REQUEST_COM      2u
#define DRIVER_COMMAND_RELEASE_COM      3u

/* Application errors of the client/server interface CalibrationService */
#define RTE_E_CalibrationService_E_OUT_OF_RANGE     ((Std_ReturnType)1u)
#define RTE_E_CalibrationService_E_LOCKED           ((Std_ReturnType)2u)

#endif /* RTE_TYPE_H */
