/**
 * @file    E2E_P22.h
 * @brief   E2E Profile 22: CRC-8 (polynomial 0x2F), 4 bit counter (0..15) and
 *          an 8 bit Data ID selected by the counter from a list of 16 IDs.
 *          Bus-compatible with profile 2 when Offset is 0.
 */
#ifndef E2E_P22_H
#define E2E_P22_H

#include "E2E_Types.h"

typedef struct {
    uint16 DataLength;        /* length of Data in bits, multiple of 8                       */
    uint8  DataIDList[16];    /* Data IDs, indexed by the counter value                      */
    uint8  MaxDeltaCounter;   /* maximum allowed gap between two consecutive counters        */
    uint16 Offset;            /* bit offset of the E2E header in Data, multiple of 8         */
} E2E_P22ConfigType;

typedef struct {
    uint8 Counter;            /* counter of the last protected Data, 0..15                   */
} E2E_P22ProtectStateType;

typedef enum {
    E2E_P22STATUS_OK            = 0x00,
    E2E_P22STATUS_NONEWDATA     = 0x01,
    E2E_P22STATUS_ERROR         = 0x07,
    E2E_P22STATUS_REPEATED      = 0x08,
    E2E_P22STATUS_OKSOMELOST    = 0x20,
    E2E_P22STATUS_WRONGSEQUENCE = 0x40
} E2E_P22CheckStatusType;

typedef struct {
    uint8                  Counter;   /* counter of the last Data with a correct CRC         */
    E2E_P22CheckStatusType Status;    /* result of the last check                            */
} E2E_P22CheckStateType;

Std_ReturnType E2E_P22ProtectInit(E2E_P22ProtectStateType* StatePtr);
Std_ReturnType E2E_P22Protect(const E2E_P22ConfigType* ConfigPtr, E2E_P22ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length);
Std_ReturnType E2E_P22CheckInit(E2E_P22CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P22Check(const E2E_P22ConfigType* ConfigPtr, E2E_P22CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length);
E2E_PCheckStatusType E2E_P22MapStatusToSM(Std_ReturnType CheckReturn, E2E_P22CheckStatusType Status);

#endif /* E2E_P22_H */
