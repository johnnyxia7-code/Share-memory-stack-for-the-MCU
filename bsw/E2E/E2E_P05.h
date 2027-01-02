/**
 * @file    E2E_P05.h
 * @brief   E2E Profile 5: 3 byte header with CRC-16 (CCITT-FALSE) and 8 bit
 *          counter; fixed data length; 16 bit Data ID included implicitly.
 */
#ifndef E2E_P05_H
#define E2E_P05_H

#include "E2E_Types.h"

typedef struct {
    uint16 Offset;            /* bit offset of the E2E header in Data, multiple of 8         */
    uint16 DataLength;        /* length of Data in bits, multiple of 8                       */
    uint16 DataID;            /* system-unique identifier of the Data                        */
    uint8  MaxDeltaCounter;   /* maximum allowed gap between two consecutive counters        */
} E2E_P05ConfigType;

typedef struct {
    uint8 Counter;            /* counter of the next Data, 0..0xFF                           */
} E2E_P05ProtectStateType;

typedef enum {
    E2E_P05STATUS_OK            = 0x00,
    E2E_P05STATUS_NONEWDATA     = 0x01,
    E2E_P05STATUS_ERROR         = 0x07,
    E2E_P05STATUS_REPEATED      = 0x08,
    E2E_P05STATUS_OKSOMELOST    = 0x20,
    E2E_P05STATUS_WRONGSEQUENCE = 0x40
} E2E_P05CheckStatusType;

typedef struct {
    E2E_P05CheckStatusType Status;    /* result of the last check                            */
    uint8                  Counter;   /* counter of the last Data with a correct CRC         */
} E2E_P05CheckStateType;

Std_ReturnType E2E_P05ProtectInit(E2E_P05ProtectStateType* StatePtr);
Std_ReturnType E2E_P05Protect(const E2E_P05ConfigType* ConfigPtr, E2E_P05ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length);
Std_ReturnType E2E_P05CheckInit(E2E_P05CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P05Check(const E2E_P05ConfigType* ConfigPtr, E2E_P05CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length);
E2E_PCheckStatusType E2E_P05MapStatusToSM(Std_ReturnType CheckReturn, E2E_P05CheckStatusType Status);

#endif /* E2E_P05_H */
