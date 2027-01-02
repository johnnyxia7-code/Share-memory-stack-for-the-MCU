/**
 * @file    E2E_P04.h
 * @brief   E2E Profile 4: 12 byte header with 16 bit length, 16 bit counter,
 *          32 bit Data ID and CRC-32 (polynomial 0xF4ACFB13).
 */
#ifndef E2E_P04_H
#define E2E_P04_H

#include "E2E_Types.h"

typedef struct {
    uint32 DataID;            /* system-unique identifier of the Data                        */
    uint16 Offset;            /* bit offset of the E2E header in Data, multiple of 8         */
    uint16 MinDataLength;     /* minimal length of Data in bits (>= 96)                      */
    uint16 MaxDataLength;     /* maximal length of Data in bits                              */
    uint16 MaxDeltaCounter;   /* maximum allowed gap between two consecutive counters        */
} E2E_P04ConfigType;

typedef struct {
    uint16 Counter;           /* counter of the next Data, 0..0xFFFF                         */
} E2E_P04ProtectStateType;

typedef enum {
    E2E_P04STATUS_OK            = 0x00,
    E2E_P04STATUS_NONEWDATA     = 0x01,
    E2E_P04STATUS_ERROR         = 0x07,
    E2E_P04STATUS_REPEATED      = 0x08,
    E2E_P04STATUS_OKSOMELOST    = 0x20,
    E2E_P04STATUS_WRONGSEQUENCE = 0x40
} E2E_P04CheckStatusType;

typedef struct {
    E2E_P04CheckStatusType Status;    /* result of the last check                            */
    uint16                 Counter;   /* counter of the last Data with a correct CRC         */
} E2E_P04CheckStateType;

Std_ReturnType E2E_P04ProtectInit(E2E_P04ProtectStateType* StatePtr);
Std_ReturnType E2E_P04Protect(const E2E_P04ConfigType* ConfigPtr, E2E_P04ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length);
Std_ReturnType E2E_P04CheckInit(E2E_P04CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P04Check(const E2E_P04ConfigType* ConfigPtr, E2E_P04CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length);
E2E_PCheckStatusType E2E_P04MapStatusToSM(Std_ReturnType CheckReturn, E2E_P04CheckStatusType Status);

#endif /* E2E_P04_H */
