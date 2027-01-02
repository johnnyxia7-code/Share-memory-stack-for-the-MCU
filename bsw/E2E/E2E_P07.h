/**
 * @file    E2E_P07.h
 * @brief   E2E Profile 7: 20 byte header with CRC-64 (ECMA), 32 bit length,
 *          32 bit counter and 32 bit Data ID, for large data.
 */
#ifndef E2E_P07_H
#define E2E_P07_H

#include "E2E_Types.h"

typedef struct {
    uint32 DataID;            /* system-unique identifier of the Data                        */
    uint32 Offset;            /* bit offset of the E2E header in Data, multiple of 8         */
    uint32 MinDataLength;     /* minimal length of Data in bits (>= 160)                     */
    uint32 MaxDataLength;     /* maximal length of Data in bits                              */
    uint32 MaxDeltaCounter;   /* maximum allowed gap between two consecutive counters        */
} E2E_P07ConfigType;

typedef struct {
    uint32 Counter;           /* counter of the next Data, 0..0xFFFFFFFF                     */
} E2E_P07ProtectStateType;

typedef enum {
    E2E_P07STATUS_OK            = 0x00,
    E2E_P07STATUS_NONEWDATA     = 0x01,
    E2E_P07STATUS_ERROR         = 0x07,
    E2E_P07STATUS_REPEATED      = 0x08,
    E2E_P07STATUS_OKSOMELOST    = 0x20,
    E2E_P07STATUS_WRONGSEQUENCE = 0x40
} E2E_P07CheckStatusType;

typedef struct {
    E2E_P07CheckStatusType Status;    /* result of the last check                            */
    uint32                 Counter;   /* counter of the last Data with a correct CRC         */
} E2E_P07CheckStateType;

Std_ReturnType E2E_P07ProtectInit(E2E_P07ProtectStateType* StatePtr);
Std_ReturnType E2E_P07Protect(const E2E_P07ConfigType* ConfigPtr, E2E_P07ProtectStateType* StatePtr,
                              uint8* DataPtr, uint32 Length);
Std_ReturnType E2E_P07CheckInit(E2E_P07CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P07Check(const E2E_P07ConfigType* ConfigPtr, E2E_P07CheckStateType* StatePtr,
                            const uint8* DataPtr, uint32 Length);
E2E_PCheckStatusType E2E_P07MapStatusToSM(Std_ReturnType CheckReturn, E2E_P07CheckStatusType Status);

#endif /* E2E_P07_H */
