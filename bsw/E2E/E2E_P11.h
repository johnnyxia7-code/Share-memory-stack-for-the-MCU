/**
 * @file    E2E_P11.h
 * @brief   E2E Profile 11: CRC-8 (SAE J1850), 4 bit counter (0..14), 16 bit
 *          Data ID (both bytes implicit, or 12 bit with an explicit nibble).
 *          Bus-compatible with profile 1 variants 1A and 1C.
 */
#ifndef E2E_P11_H
#define E2E_P11_H

#include "E2E_Types.h"

typedef enum {
    E2E_P11_DATAID_BOTH   = 0,   /* both bytes of the Data ID included in the CRC (11A)       */
    E2E_P11_DATAID_NIBBLE = 3    /* low byte implicit, low nibble of high byte explicit (11C) */
} E2E_P11DataIDMode;

typedef struct {
    uint16            DataLength;           /* length of Data in bits, multiple of 8             */
    uint16            DataID;               /* system-unique identifier of the Data              */
    uint8             MaxDeltaCounter;      /* maximum allowed gap between consecutive counters  */
    E2E_P11DataIDMode DataIDMode;
    uint16            CRCOffset;            /* bit offset of the CRC byte, multiple of 8         */
    uint16            CounterOffset;        /* bit offset of the counter nibble, multiple of 4   */
    uint16            DataIDNibbleOffset;   /* bit offset of the Data ID nibble (NIBBLE mode)    */
} E2E_P11ConfigType;

typedef struct {
    uint8 Counter;                          /* counter of the next Data, 0..14                   */
} E2E_P11ProtectStateType;

typedef enum {
    E2E_P11STATUS_OK            = 0x00,
    E2E_P11STATUS_NONEWDATA     = 0x01,
    E2E_P11STATUS_ERROR         = 0x07,
    E2E_P11STATUS_REPEATED      = 0x08,
    E2E_P11STATUS_OKSOMELOST    = 0x20,
    E2E_P11STATUS_WRONGSEQUENCE = 0x40
} E2E_P11CheckStatusType;

typedef struct {
    E2E_P11CheckStatusType Status;          /* result of the last check                          */
    uint8                  Counter;         /* counter of the last Data with a correct CRC       */
} E2E_P11CheckStateType;

Std_ReturnType E2E_P11ProtectInit(E2E_P11ProtectStateType* StatePtr);
Std_ReturnType E2E_P11Protect(const E2E_P11ConfigType* ConfigPtr, E2E_P11ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length);
Std_ReturnType E2E_P11CheckInit(E2E_P11CheckStateType* StatePtr);
/** @p DataPtr == NULL_PTR together with @p Length == 0 means "no new data in this cycle". */
Std_ReturnType E2E_P11Check(const E2E_P11ConfigType* ConfigPtr, E2E_P11CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length);
E2E_PCheckStatusType E2E_P11MapStatusToSM(Std_ReturnType CheckReturn, E2E_P11CheckStatusType Status);

#endif /* E2E_P11_H */
