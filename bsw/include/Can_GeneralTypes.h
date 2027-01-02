/**
 * @file    Can_GeneralTypes.h
 * @brief   Types shared by the CAN driver, CAN interface and their users
 *          (SWS_CANDriver chapter 8.2).
 */
#ifndef CAN_GENERAL_TYPES_H
#define CAN_GENERAL_TYPES_H

#include "ComStack_Types.h"

/* 29-bit capable CAN identifier.  The two most significant bits carry the
 * frame type: bit 31 = extended identifier, bit 30 = CAN FD frame.           */
typedef uint32 Can_IdType;
#define CAN_ID_EXTENDED_FLAG          0x80000000u
#define CAN_ID_FD_FLAG                0x40000000u
#define CAN_ID_STANDARD_MASK          0x000007FFu
#define CAN_ID_EXTENDED_MASK          0x1FFFFFFFu

typedef uint16 Can_HwHandleType;

typedef struct {
    PduIdType    swPduHandle;
    uint8        length;
    Can_IdType   id;
    const uint8* sdu;
} Can_PduType;

typedef struct {
    Can_IdType       CanId;
    Can_HwHandleType Hoh;
    uint8            ControllerId;
} Can_HwType;

typedef enum {
    CAN_ERRORSTATE_ACTIVE  = 0x00,
    CAN_ERRORSTATE_PASSIVE = 0x01,
    CAN_ERRORSTATE_BUSOFF  = 0x02
} Can_ErrorStateType;

typedef enum {
    CAN_CS_UNINIT  = 0x00,
    CAN_CS_STARTED = 0x01,
    CAN_CS_STOPPED = 0x02,
    CAN_CS_SLEEP   = 0x03
} Can_ControllerStateType;

/* Extension of Std_ReturnType for Can_Write (SWS_Can_00039). */
#define CAN_BUSY                      0x02u

typedef enum {
    CANTRCV_TRCVMODE_SLEEP   = 0x00,
    CANTRCV_TRCVMODE_STANDBY = 0x01,
    CANTRCV_TRCVMODE_NORMAL  = 0x02
} CanTrcv_TrcvModeType;

typedef enum {
    CANTRCV_WUMODE_ENABLE  = 0x00,
    CANTRCV_WUMODE_DISABLE = 0x01,
    CANTRCV_WUMODE_CLEAR   = 0x02
} CanTrcv_TrcvWakeupModeType;

#endif /* CAN_GENERAL_TYPES_H */
