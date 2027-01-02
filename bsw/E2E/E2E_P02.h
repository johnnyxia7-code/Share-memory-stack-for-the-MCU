/**
 * @file    E2E_P02.h
 * @brief   E2E Profile 2: CRC-8 (polynomial 0x2F), 4 bit counter (0..15) and
 *          an 8 bit Data ID selected by the counter from a list of 16 IDs.
 */
#ifndef E2E_P02_H
#define E2E_P02_H

#include "E2E_Types.h"

typedef struct {
    uint16 DataLength;                /* length of Data in bits, multiple of 8                */
    uint8  DataIDList[16];            /* Data IDs, indexed by the counter value               */
    uint8  MaxDeltaCounterInit;       /* initial maximum allowed counter gap                  */
    uint8  MaxNoNewOrRepeatedData;    /* tolerated cycles without new data                    */
    uint8  SyncCounterInit;           /* valid Data required for re-synchronisation           */
    uint16 Offset;                    /* bit offset of the E2E header (CRC byte), multiple of
                                         8; 0 gives the classic profile 2 layout              */
} E2E_P02ConfigType;

typedef struct {
    uint8 Counter;                    /* counter of the last protected Data, 0..15            */
} E2E_P02ProtectStateType;

typedef enum {
    E2E_P02STATUS_OK            = 0x00,
    E2E_P02STATUS_NONEWDATA     = 0x01,
    E2E_P02STATUS_WRONGCRC      = 0x02,
    E2E_P02STATUS_SYNC          = 0x03,
    E2E_P02STATUS_INITIAL       = 0x04,
    E2E_P02STATUS_REPEATED      = 0x08,
    E2E_P02STATUS_OKSOMELOST    = 0x20,
    E2E_P02STATUS_WRONGSEQUENCE = 0x40
} E2E_P02CheckStatusType;

typedef struct {
    uint8                  LastValidCounter;
    uint8                  MaxDeltaCounter;
    boolean                WaitForFirstData;
    boolean                NewDataAvailable;  /* set by the caller before each check          */
    uint8                  LostData;
    E2E_P02CheckStatusType Status;
    uint8                  SyncCounter;
    uint8                  NoNewOrRepeatedDataCounter;
} E2E_P02CheckStateType;

/* Type names of AUTOSAR releases before 4.1.1 */
typedef E2E_P02ProtectStateType E2E_P02SenderStateType;
typedef E2E_P02CheckStateType   E2E_P02ReceiverStateType;
typedef E2E_P02CheckStatusType  E2E_P02ReceiverStatusType;

Std_ReturnType E2E_P02ProtectInit(E2E_P02ProtectStateType* StatePtr);
Std_ReturnType E2E_P02Protect(const E2E_P02ConfigType* ConfigPtr, E2E_P02ProtectStateType* StatePtr,
                              uint8* DataPtr);
Std_ReturnType E2E_P02CheckInit(E2E_P02CheckStateType* StatePtr);
Std_ReturnType E2E_P02Check(const E2E_P02ConfigType* ConfigPtr, E2E_P02CheckStateType* StatePtr,
                            const uint8* DataPtr);
/** @param profileBehavior TRUE: R4.2 behaviour (like profiles 4/5/6), FALSE: legacy behaviour. */
E2E_PCheckStatusType E2E_P02MapStatusToSM(Std_ReturnType CheckReturn, E2E_P02CheckStatusType Status,
                                          boolean profileBehavior);

#endif /* E2E_P02_H */
