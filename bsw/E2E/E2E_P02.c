/**
 * @file    E2E_P02.c
 * @brief   E2E Profile 2 (PRS_E2EProtocol 6.6).
 *
 * Header: CRC in the byte at Offset, counter in the low nibble of the
 * following byte.  With Offset = 0 this is the classic profile 2 layout (CRC
 * in Data[0], counter in the low nibble of Data[1]).
 */
#include "E2E_P02.h"
#include "Crc.h"

#define E2E_P02_MAX_COUNTER           15u
#define E2E_P02_COUNTER_MODULO        16u

static boolean E2E_P02_ConfigValid(const E2E_P02ConfigType* Config)
{
    return (boolean)(((Config->DataLength % 8u) == 0u) && (Config->DataLength >= 16u) &&
                     ((Config->Offset % 8u) == 0u) &&
                     (Config->Offset <= (uint16)(Config->DataLength - 16u)));
}

/* CRC over all bytes of Data except the CRC byte, extended with the Data ID. */
static uint8 E2E_P02_ComputeCrc(const E2E_P02ConfigType* Config, const uint8* Data, uint8 Counter)
{
    const uint16 offset    = (uint16)(Config->Offset / 8u);
    const uint16 dataBytes = (uint16)(Config->DataLength / 8u);
    uint8        crc;

    if (offset > 0u) {
        crc = Crc_CalculateCRC8H2F(Data, offset, 0xFFu, TRUE);
        crc = Crc_CalculateCRC8H2F(&Data[offset + 1u], (uint32)dataBytes - offset - 1u, crc, FALSE);
    } else {
        crc = Crc_CalculateCRC8H2F(&Data[1], (uint32)dataBytes - 1u, 0xFFu, TRUE);
    }
    return Crc_CalculateCRC8H2F(&Config->DataIDList[Counter & 0x0Fu], 1u, crc, FALSE);
}

static void E2E_P02_ProcessNoNewOrRepeatedData(E2E_P02CheckStateType* State)
{
    if (State->NoNewOrRepeatedDataCounter < E2E_P02_MAX_COUNTER) {
        State->NoNewOrRepeatedDataCounter++;
    }
}

static E2E_P02CheckStatusType E2E_P02_ProcessCounter(const E2E_P02ConfigType* Config,
                                                     E2E_P02CheckStateType*   State,
                                                     uint8                    ReceivedCounter)
{
    E2E_P02CheckStatusType status;
    /* difference modulo 16 */
    const uint8 deltaCounter = (uint8)((uint8)(ReceivedCounter - State->LastValidCounter) & 0x0Fu);

    if (deltaCounter == 0u) {
        E2E_P02_ProcessNoNewOrRepeatedData(State);
        status = E2E_P02STATUS_REPEATED;
    } else if (deltaCounter > State->MaxDeltaCounter) {
        /* too many Data lost: restart the synchronisation */
        State->NoNewOrRepeatedDataCounter = 0u;
        State->SyncCounter                = Config->SyncCounterInit;
        if (State->SyncCounter > 0u) {
            State->MaxDeltaCounter  = Config->MaxDeltaCounterInit;
            State->LastValidCounter = ReceivedCounter;
        }
        status = E2E_P02STATUS_WRONGSEQUENCE;
    } else {
        State->MaxDeltaCounter  = Config->MaxDeltaCounterInit;
        State->LastValidCounter = ReceivedCounter;
        State->LostData         = (uint8)(deltaCounter - 1u);

        if (State->NoNewOrRepeatedDataCounter > Config->MaxNoNewOrRepeatedData) {
            State->SyncCounter = Config->SyncCounterInit;
            status             = E2E_P02STATUS_SYNC;
        } else if (State->SyncCounter > 0u) {
            State->SyncCounter--;
            status = E2E_P02STATUS_SYNC;
        } else if (deltaCounter == 1u) {
            status = E2E_P02STATUS_OK;
        } else {
            status = E2E_P02STATUS_OKSOMELOST;
        }
        State->NoNewOrRepeatedDataCounter = 0u;
    }
    return status;
}

Std_ReturnType E2E_P02ProtectInit(E2E_P02ProtectStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0u;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P02Protect(const E2E_P02ConfigType* ConfigPtr, E2E_P02ProtectStateType* StatePtr,
                              uint8* DataPtr)
{
    Std_ReturnType retVal;
    uint16 offset;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P02_ConfigValid(ConfigPtr) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        /* The counter is incremented before it is used: the first Data carries 1. */
        StatePtr->Counter = (StatePtr->Counter < E2E_P02_MAX_COUNTER) ? (uint8)(StatePtr->Counter + 1u) : 0u;

        DataPtr[offset + 1u] = (uint8)((DataPtr[offset + 1u] & 0xF0u) | (StatePtr->Counter & 0x0Fu));
        DataPtr[offset]      = E2E_P02_ComputeCrc(ConfigPtr, DataPtr, StatePtr->Counter);
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P02CheckInit(E2E_P02CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->LastValidCounter           = 0u;
        StatePtr->MaxDeltaCounter            = 0u;
        StatePtr->WaitForFirstData           = TRUE;
        StatePtr->NewDataAvailable           = TRUE;
        StatePtr->LostData                   = 0u;
        StatePtr->Status                     = E2E_P02STATUS_NONEWDATA;
        StatePtr->NoNewOrRepeatedDataCounter = 0u;
        StatePtr->SyncCounter                = 0u;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P02Check(const E2E_P02ConfigType* ConfigPtr, E2E_P02CheckStateType* StatePtr,
                            const uint8* DataPtr)
{
    Std_ReturnType retVal;
    uint16 offset;
    uint8  receivedCounter;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P02_ConfigValid(ConfigPtr) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        /* The tolerated counter gap grows by one with every check cycle. */
        if (StatePtr->MaxDeltaCounter < E2E_P02_MAX_COUNTER) {
            StatePtr->MaxDeltaCounter++;
        }

        if (StatePtr->NewDataAvailable == FALSE) {
            E2E_P02_ProcessNoNewOrRepeatedData(StatePtr);
            StatePtr->Status = E2E_P02STATUS_NONEWDATA;
            retVal = E2E_E_OK;
        } else {
            receivedCounter = (uint8)(DataPtr[offset + 1u] & 0x0Fu);

            if (DataPtr[offset] != E2E_P02_ComputeCrc(ConfigPtr, DataPtr, receivedCounter)) {
                StatePtr->Status = E2E_P02STATUS_WRONGCRC;
            } else if (StatePtr->WaitForFirstData != FALSE) {
                StatePtr->WaitForFirstData = FALSE;
                StatePtr->MaxDeltaCounter  = ConfigPtr->MaxDeltaCounterInit;
                StatePtr->LastValidCounter = receivedCounter;
                StatePtr->Status           = E2E_P02STATUS_INITIAL;
            } else {
                StatePtr->Status = E2E_P02_ProcessCounter(ConfigPtr, StatePtr, receivedCounter);
            }
            retVal = E2E_E_OK;
        }
    }

    return retVal;
}

E2E_PCheckStatusType E2E_P02MapStatusToSM(Std_ReturnType CheckReturn, E2E_P02CheckStatusType Status,
                                          boolean profileBehavior)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P02STATUS_OK:
        case E2E_P02STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P02STATUS_SYNC:
            result = (profileBehavior != FALSE) ? E2E_P_OK : E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P02STATUS_INITIAL:
            result = (profileBehavior != FALSE) ? E2E_P_WRONGSEQUENCE : E2E_P_OK;
            break;
        case E2E_P02STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P02STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P02STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P02STATUS_WRONGCRC:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
