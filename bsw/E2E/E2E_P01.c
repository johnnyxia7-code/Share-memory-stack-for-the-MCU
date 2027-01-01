/**
 * @file    E2E_P01.c
 * @brief   E2E Profile 1 (PRS_E2EProtocol 6.5).
 */
#include "E2E_P01.h"
#include "Crc.h"

#define E2E_P01_COUNTER_MODULO        15u    /* counter values 0..14, 0xF is the invalid value */
#define E2E_P01_MAX_COUNTER           14u
#define E2E_P01_MAX_DELTA_LIMIT       14u

static uint8 E2E_P01_ReadNibble(const uint8* Data, uint16 BitOffset)
{
    uint8 value = Data[BitOffset / 8u];

    if ((BitOffset % 8u) != 0u) {
        value = (uint8)(value >> 4);
    }
    return (uint8)(value & 0x0Fu);
}

static void E2E_P01_WriteNibble(uint8* Data, uint16 BitOffset, uint8 Value)
{
    uint8* target = &Data[BitOffset / 8u];

    if ((BitOffset % 8u) == 0u) {
        *target = (uint8)((*target & 0xF0u) | (Value & 0x0Fu));
    } else {
        *target = (uint8)((*target & 0x0Fu) | (uint8)((Value << 4) & 0xF0u));
    }
}

static boolean E2E_P01_NibbleOffsetValid(const E2E_P01ConfigType* Config, uint16 BitOffset)
{
    return (boolean)(((BitOffset % 4u) == 0u) &&
                     (((uint32)BitOffset + 4u) <= Config->DataLength) &&
                     ((BitOffset / 8u) != (Config->CRCOffset / 8u)));
}

static boolean E2E_P01_ConfigValid(const E2E_P01ConfigType* Config)
{
    boolean valid = TRUE;

    if (((Config->DataLength % 8u) != 0u) || (Config->DataLength < 16u) ||
        ((Config->CRCOffset % 8u) != 0u) || (Config->CRCOffset >= Config->DataLength) ||
        (E2E_P01_NibbleOffsetValid(Config, Config->CounterOffset) == FALSE)) {
        valid = FALSE;
    } else {
        switch (Config->DataIDMode) {
        case E2E_P01_DATAID_BOTH:
        case E2E_P01_DATAID_ALT:
        case E2E_P01_DATAID_LOW:
            break;
        case E2E_P01_DATAID_NIBBLE:
            if ((E2E_P01_NibbleOffsetValid(Config, Config->DataIDNibbleOffset) == FALSE) ||
                (Config->DataIDNibbleOffset == Config->CounterOffset)) {
                valid = FALSE;
            }
            break;
        default:
            valid = FALSE;
            break;
        }
    }
    return valid;
}

/* CRC over Data ID (depending on the inclusion mode) and Data without the CRC
 * byte.  The CRC library is used with start value 0xFF / "not first call" and
 * the last XOR is undone, which gives the CRC-8 with start value 0x00 and XOR
 * value 0x00 required by the profile.                                         */
static uint8 E2E_P01_ComputeCrc(const E2E_P01ConfigType* Config, uint8 Counter, const uint8* Data)
{
    const uint8  idLow     = (uint8)(Config->DataID & 0xFFu);
    const uint8  idHigh    = (uint8)(Config->DataID >> 8);
    const uint8  zero      = 0u;
    const uint16 crcByte   = (uint16)(Config->CRCOffset / 8u);
    const uint16 dataBytes = (uint16)(Config->DataLength / 8u);
    uint8        crc;

    switch (Config->DataIDMode) {
    case E2E_P01_DATAID_BOTH:
        crc = Crc_CalculateCRC8(&idLow, 1u, 0xFFu, FALSE);
        crc = Crc_CalculateCRC8(&idHigh, 1u, crc, FALSE);
        break;
    case E2E_P01_DATAID_ALT:
        crc = Crc_CalculateCRC8(((Counter % 2u) == 0u) ? &idLow : &idHigh, 1u, 0xFFu, FALSE);
        break;
    case E2E_P01_DATAID_NIBBLE:
        crc = Crc_CalculateCRC8(&idLow, 1u, 0xFFu, FALSE);
        crc = Crc_CalculateCRC8(&zero, 1u, crc, FALSE);
        break;
    case E2E_P01_DATAID_LOW:
    default:
        crc = Crc_CalculateCRC8(&idLow, 1u, 0xFFu, FALSE);
        break;
    }

    if (crcByte > 0u) {
        crc = Crc_CalculateCRC8(Data, crcByte, crc, FALSE);
    }
    if (crcByte < (uint16)(dataBytes - 1u)) {
        crc = Crc_CalculateCRC8(&Data[crcByte + 1u], (uint32)dataBytes - crcByte - 1u, crc, FALSE);
    }
    return (uint8)(crc ^ 0xFFu);
}

static void E2E_P01_ProcessNoNewOrRepeatedData(E2E_P01CheckStateType* State)
{
    if (State->NoNewOrRepeatedDataCounter < E2E_P01_MAX_COUNTER) {
        State->NoNewOrRepeatedDataCounter++;
    }
}

static E2E_P01CheckStatusType E2E_P01_ProcessCounter(const E2E_P01ConfigType* Config,
                                                     E2E_P01CheckStateType*   State,
                                                     uint8                    ReceivedCounter)
{
    E2E_P01CheckStatusType status;
    uint8                  deltaCounter;

    if (ReceivedCounter >= State->LastValidCounter) {
        deltaCounter = (uint8)(ReceivedCounter - State->LastValidCounter);
    } else {
        deltaCounter = (uint8)((E2E_P01_COUNTER_MODULO + ReceivedCounter) - State->LastValidCounter);
    }

    if (deltaCounter == 0u) {
        E2E_P01_ProcessNoNewOrRepeatedData(State);
        status = E2E_P01STATUS_REPEATED;
    } else if (deltaCounter > State->MaxDeltaCounter) {
        /* too many Data lost: restart the synchronisation */
        State->NoNewOrRepeatedDataCounter = 0u;
        State->SyncCounter                = Config->SyncCounterInit;
        if (State->SyncCounter > 0u) {
            State->MaxDeltaCounter  = Config->MaxDeltaCounterInit;
            State->LastValidCounter = ReceivedCounter;
        }
        status = E2E_P01STATUS_WRONGSEQUENCE;
    } else {
        State->MaxDeltaCounter  = Config->MaxDeltaCounterInit;
        State->LastValidCounter = ReceivedCounter;
        State->LostData         = (uint8)(deltaCounter - 1u);

        if (State->NoNewOrRepeatedDataCounter > Config->MaxNoNewOrRepeatedData) {
            State->SyncCounter = Config->SyncCounterInit;
            status             = E2E_P01STATUS_SYNC;
        } else if (State->SyncCounter > 0u) {
            State->SyncCounter--;
            status = E2E_P01STATUS_SYNC;
        } else if (deltaCounter == 1u) {
            status = E2E_P01STATUS_OK;
        } else {
            status = E2E_P01STATUS_OKSOMELOST;
        }
        State->NoNewOrRepeatedDataCounter = 0u;
    }
    return status;
}

Std_ReturnType E2E_P01ProtectInit(E2E_P01ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P01Protect(const E2E_P01ConfigType* ConfigPtr, E2E_P01ProtectStateType* StatePtr,
                              uint8* DataPtr)
{
    Std_ReturnType retVal;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if ((E2E_P01_ConfigValid(ConfigPtr) == FALSE) || (StatePtr->Counter > E2E_P01_MAX_COUNTER)) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        E2E_P01_WriteNibble(DataPtr, ConfigPtr->CounterOffset, StatePtr->Counter);
        if (ConfigPtr->DataIDMode == E2E_P01_DATAID_NIBBLE) {
            E2E_P01_WriteNibble(DataPtr, ConfigPtr->DataIDNibbleOffset, (uint8)((ConfigPtr->DataID >> 8) & 0x0Fu));
        }
        DataPtr[ConfigPtr->CRCOffset / 8u] = E2E_P01_ComputeCrc(ConfigPtr, StatePtr->Counter, DataPtr);

        StatePtr->Counter = (uint8)((StatePtr->Counter + 1u) % E2E_P01_COUNTER_MODULO);
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P01CheckInit(E2E_P01CheckStateType* StatePtr)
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
        StatePtr->Status                     = E2E_P01STATUS_NONEWDATA;
        StatePtr->NoNewOrRepeatedDataCounter = 0u;
        StatePtr->SyncCounter                = 0u;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P01Check(const E2E_P01ConfigType* Config, E2E_P01CheckStateType* State,
                            const uint8* Data)
{
    Std_ReturnType retVal;
    uint8   receivedCounter;
    boolean dataValid;

    if ((Config == NULL_PTR) || (State == NULL_PTR) || (Data == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P01_ConfigValid(Config) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        /* The tolerated counter gap grows by one with every check cycle. */
        if (State->MaxDeltaCounter < E2E_P01_MAX_DELTA_LIMIT) {
            State->MaxDeltaCounter++;
        }

        if (State->NewDataAvailable == FALSE) {
            E2E_P01_ProcessNoNewOrRepeatedData(State);
            State->Status = E2E_P01STATUS_NONEWDATA;
            retVal = E2E_E_OK;
        } else {
            receivedCounter = E2E_P01_ReadNibble(Data, Config->CounterOffset);
            if (receivedCounter > E2E_P01_MAX_COUNTER) {
                retVal = E2E_E_INPUTERR_WRONG;
            } else {
                dataValid = (boolean)(Data[Config->CRCOffset / 8u] == E2E_P01_ComputeCrc(Config, receivedCounter, Data));
                if ((dataValid != FALSE) && (Config->DataIDMode == E2E_P01_DATAID_NIBBLE)) {
                    dataValid = (boolean)(E2E_P01_ReadNibble(Data, Config->DataIDNibbleOffset) ==
                                          (uint8)((Config->DataID >> 8) & 0x0Fu));
                }

                if (dataValid == FALSE) {
                    State->Status = E2E_P01STATUS_WRONGCRC;
                } else if (State->WaitForFirstData != FALSE) {
                    State->WaitForFirstData = FALSE;
                    State->MaxDeltaCounter  = Config->MaxDeltaCounterInit;
                    State->LastValidCounter = receivedCounter;
                    State->Status           = E2E_P01STATUS_INITIAL;
                } else {
                    State->Status = E2E_P01_ProcessCounter(Config, State, receivedCounter);
                }
                retVal = E2E_E_OK;
            }
        }
    }

    return retVal;
}

E2E_PCheckStatusType E2E_P01MapStatusToSM(Std_ReturnType CheckReturn, E2E_P01CheckStatusType Status,
                                          boolean profileBehavior)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P01STATUS_OK:
        case E2E_P01STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P01STATUS_SYNC:
            result = (profileBehavior != FALSE) ? E2E_P_OK : E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P01STATUS_INITIAL:
            result = (profileBehavior != FALSE) ? E2E_P_WRONGSEQUENCE : E2E_P_OK;
            break;
        case E2E_P01STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P01STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P01STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P01STATUS_WRONGCRC:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
