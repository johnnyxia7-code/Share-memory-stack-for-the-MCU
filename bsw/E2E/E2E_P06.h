/**
 * @file    E2E_P06.h
 * @brief   E2E Profile 6: 5 byte header with CRC-16 (CCITT-FALSE), 16 bit
 *          length and 8 bit counter; 16 bit Data ID included implicitly.
 */
#ifndef E2E_P06_H
#define E2E_P06_H

#include "E2E_Types.h"

typedef struct {
    uint16 Offset;            /* bit offset of the E2E header in Data, multiple of 8         */
    uint16 MinDataLength;     /* minimal length of Data in bits (>= 40)                      */
    uint16 MaxDataLength;     /* maximal length of Data in bits                              */
    uint16 DataID;            /* system-unique identifier of the Data                        */
    uint8  MaxDeltaCounter;   /* maximum allowed gap between two consecutive counters        */
} E2E_P06ConfigType;

typedef struct {
    uint8 Counter;            /* counter of the next Data, 0..0xFF                           */
} E2E_P06ProtectStateType;

typedef enum {
    E2E_P06STATUS_OK            = 0x00,
    E2E_P06STATUS_NONEWDATA     = 0x01,
    E2E_P06STATUS_ERROR         = 0x07,
    E2E_P06STATUS_REPEATED      = 0x08,
    E2E_P06STATUS_OKSOMELOST    = 0x20,
    E2E_P06STATUS_WRONGSEQUENCE = 0x40
} E2E_P06CheckStatusType;

typedef struct {
    E2E_P06CheckStatusType Status;    /* result of the last check                            */
    uint8                  Counter;   /* counter of the last Data with a correct CRC         */
} E2E_P06CheckStateType;

Std_ReturnType E2E_P06ProtectInit(E2E_P06ProtectStateType* StatePtr);
Std_ReturnType E2E_P06Protect(const E2E_P06ConfigType* ConfigPtr, E2E_P06ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length);
Std_ReturnType E2E_P06CheckInit(E2E_P06CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P06Check(const E2E_P06ConfigType* ConfigPtr, E2E_P06CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length);
E2E_PCheckStatusType E2E_P06MapStatusToSM(Std_ReturnType CheckReturn, E2E_P06CheckStatusType Status);

#endif /* E2E_P06_H */
