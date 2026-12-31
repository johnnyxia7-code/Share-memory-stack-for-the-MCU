/**
 * @file    ComM_Types.h
 * @brief   Communication Manager - types shared with BswM, Dcm, Nm and the bus state managers.
 */
#ifndef COMM_TYPES_H
#define COMM_TYPES_H

#include "ComStack_Types.h"

typedef uint8 ComM_ModeType;
#define COMM_NO_COMMUNICATION                   0x00u
#define COMM_SILENT_COMMUNICATION               0x01u
#define COMM_FULL_COMMUNICATION                 0x02u

typedef uint8 ComM_StateType;
#define COMM_NO_COM_NO_PENDING_REQUEST          0x00u
#define COMM_NO_COM_REQUEST_PENDING             0x01u
#define COMM_FULL_COM_NETWORK_REQUESTED         0x02u
#define COMM_FULL_COM_READY_SLEEP               0x03u
#define COMM_SILENT_COM                         0x04u

typedef enum {
    COMM_UNINIT = 0x00,
    COMM_INIT   = 0x01
} ComM_InitStatusType;

typedef uint8 ComM_UserHandleType;
typedef uint8 ComM_InhibitionStatusType;

/* Extension of Std_ReturnType */
#define COMM_E_MODE_LIMITATION                  0x02u

#endif /* COMM_TYPES_H */
