/**
 * @file    E2E_P01.h
 * @brief   E2E Profile 1: CRC-8 (SAE J1850), 4 bit counter (0..14), 16 bit
 *          Data ID included implicitly in the CRC (variants 1A, 1B, 1C).
 */
#ifndef E2E_P01_H
#define E2E_P01_H

#include "E2E_Types.h"

/** Inclusion mode of the two-byte Data ID in the one-byte CRC. */
typedef enum {
    E2E_P01_DATAID_BOTH   = 0,   /* both bytes included (variant 1A)                          */
    E2E_P01_DATAID_ALT    = 1,   /* low byte for even, high byte for odd counters (1B)        */
    E2E_P01_DATAID_LOW    = 2,   /* only the low byte is included                             */
    E2E_P01_DATAID_NIBBLE = 3    /* low byte implicit, low nibble of high byte explicit (1C)  */
} E2E_P01DataIDMode;

typedef struct {
    uint16            CounterOffset;          /* bit offset of the counter nibble, multiple of 4  */
    uint16            CRCOffset;              /* bit offset of the CRC byte, multiple of 8        */
    uint16            DataID;                 /* Data ID for masquerading protection              */
    uint16            DataIDNibbleOffset;     /* bit offset of the Data ID nibble (NIBBLE mode)   */
    E2E_P01DataIDMode DataIDMode;
    uint16            DataLength;             /* length of Data in bits, multiple of 8            */
    uint8             MaxDeltaCounterInit;    /* initial maximum allowed counter gap              */
    uint8             MaxNoNewOrRepeatedData; /* tolerated cycles without new data                */
    uint8             SyncCounterInit;        /* valid Data required for re-synchronisation       */
} E2E_P01ConfigType;

typedef struct {
    uint8 Counter;                            /* counter of the next Data, 0..14                  */
} E2E_P01ProtectStateType;

typedef enum {
    E2E_P01STATUS_OK            = 0x00,
    E2E_P01STATUS_NONEWDATA     = 0x01,
    E2E_P01STATUS_WRONGCRC      = 0x02,
    E2E_P01STATUS_SYNC          = 0x03,
    E2E_P01STATUS_INITIAL       = 0x04,
    E2E_P01STATUS_REPEATED      = 0x08,
    E2E_P01STATUS_OKSOMELOST    = 0x20,
    E2E_P01STATUS_WRONGSEQUENCE = 0x40
} E2E_P01CheckStatusType;

typedef struct {
    uint8                  LastValidCounter;
    uint8                  MaxDeltaCounter;
    boolean                WaitForFirstData;
    boolean                NewDataAvailable;  /* set by the caller before each check             */
    uint8                  LostData;
    E2E_P01CheckStatusType Status;
    uint8                  SyncCounter;
    uint8                  NoNewOrRepeatedDataCounter;
} E2E_P01CheckStateType;

/* Type names of AUTOSAR releases before 4.1.1 */
typedef E2E_P01ProtectStateType E2E_P01SenderStateType;
typedef E2E_P01CheckStateType   E2E_P01ReceiverStateType;
typedef E2E_P01CheckStatusType  E2E_P01ReceiverStatusType;

Std_ReturnType E2E_P01ProtectInit(E2E_P01ProtectStateType* StatePtr);
Std_ReturnType E2E_P01Protect(const E2E_P01ConfigType* ConfigPtr, E2E_P01ProtectStateType* StatePtr,
                              uint8* DataPtr);
Std_ReturnType E2E_P01CheckInit(E2E_P01CheckStateType* StatePtr);
Std_ReturnType E2E_P01Check(const E2E_P01ConfigType* Config, E2E_P01CheckStateType* State,
                            const uint8* Data);
/** @param profileBehavior TRUE: R4.2 behaviour (like profiles 4/5/6), FALSE: legacy behaviour. */
E2E_PCheckStatusType E2E_P01MapStatusToSM(Std_ReturnType CheckReturn, E2E_P01CheckStatusType Status,
                                          boolean profileBehavior);

#endif /* E2E_P01_H */
