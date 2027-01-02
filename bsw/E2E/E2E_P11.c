/**
 * @file    E2E_P11.c
 * @brief   E2E Profile 11 (PRS_E2EProtocol 6.12).
 */
#include "E2E_P11.h"
#include "Crc.h"

#define E2E_P11_COUNTER_MODULO        15u    /* counter values 0..14, 0xF is the invalid value */
#define E2E_P11_MAX_COUNTER           14u

static uint8 E2E_P11_ReadNibble(const uint8* Data, uint16 BitOffset)
{
    uint8 value = Data[BitOffset / 8u];

    if ((BitOffset % 8u) != 0u) {
        value = (uint8)(value >> 4);
    }
    return (uint8)(value & 0x0Fu);
}

static void E2E_P11_WriteNibble(uint8* Data, uint16 BitOffset, uint8 Value)
{
    uint8* target = &Data[BitOffset / 8u];

    if ((BitOffset % 8u) == 0u) {
        *target = (uint8)((*target & 0xF0u) | (Value & 0x0Fu));
    } else {
        *target = (uint8)((*target & 0x0Fu) | (uint8)((Value << 4) & 0xF0u));
    }
}

static boolean E2E_P11_NibbleOffsetValid(const E2E_P11ConfigType* Config, uint16 BitOffset)
{
    return (boolean)(((BitOffset % 4u) == 0u) &&
                     (((uint32)BitOffset + 4u) <= Config->DataLength) &&
                     ((BitOffset / 8u) != (Config->CRCOffset / 8u)));
}

/* Configuration consistent and Length equal to the configured data length. */
static boolean E2E_P11_InputValid(const E2E_P11ConfigType* Config, uint16 Length)
{
    boolean valid = TRUE;

    if ((Length != (Config->DataLength / 8u)) || ((Config->DataLength % 8u) != 0u) ||
        (Config->DataLength < 16u) ||
        ((Config->CRCOffset % 8u) != 0u) || (Config->CRCOffset >= Config->DataLength) ||
        (E2E_P11_NibbleOffsetValid(Config, Config->CounterOffset) == FALSE)) {
        valid = FALSE;
    } else if (Config->DataIDMode == E2E_P11_DATAID_NIBBLE) {
        if ((E2E_P11_NibbleOffsetValid(Config, Config->DataIDNibbleOffset) == FALSE) ||
            (Config->DataIDNibbleOffset == Config->CounterOffset)) {
            valid = FALSE;
        }
    } else if (Config->DataIDMode != E2E_P11_DATAID_BOTH) {
        valid = FALSE;
    } else {
        /* E2E_P11_DATAID_BOTH: nothing else to check */
    }
    return valid;
}

/* CRC over the Data ID bytes and Data without the CRC byte; start value and
 * XOR value 0x00 as in profile 1 (see E2E_P01.c).                             */
static uint8 E2E_P11_ComputeCrc(const E2E_P11ConfigType* Config, const uint8* Data, uint16 Length)
{
    const uint8  idLow  = (uint8)(Config->DataID & 0xFFu);
    const uint8  idHigh = (Config->DataIDMode == E2E_P11_DATAID_NIBBLE) ? (uint8)0u
                                                                         : (uint8)(Config->DataID >> 8);
    const uint16 offset = (uint16)(Config->CRCOffset / 8u);
    uint8        crc;

    crc = Crc_CalculateCRC8(&idLow, 1u, 0xFFu, FALSE);
    crc = Crc_CalculateCRC8(&idHigh, 1u, crc, FALSE);

    if (offset > 0u) {
        crc = Crc_CalculateCRC8(Data, offset, crc, FALSE);
    }
    if (((uint32)offset + 1u) < Length) {
        crc = Crc_CalculateCRC8(&Data[offset + 1u], (uint32)Length - offset - 1u, crc, FALSE);
    }
    return (uint8)(crc ^ 0xFFu);
}

Std_ReturnType E2E_P11ProtectInit(E2E_P11ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P11Protect(const E2E_P11ConfigType* ConfigPtr, E2E_P11ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if ((E2E_P11_InputValid(ConfigPtr, Length) == FALSE) || (StatePtr->Counter > E2E_P11_MAX_COUNTER)) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        if (ConfigPtr->DataIDMode == E2E_P11_DATAID_NIBBLE) {
            E2E_P11_WriteNibble(DataPtr, ConfigPtr->DataIDNibbleOffset, (uint8)((ConfigPtr->DataID >> 8) & 0x0Fu));
        }
        E2E_P11_WriteNibble(DataPtr, ConfigPtr->CounterOffset, StatePtr->Counter);
        DataPtr[ConfigPtr->CRCOffset / 8u] = E2E_P11_ComputeCrc(ConfigPtr, DataPtr, Length);

        StatePtr->Counter = (uint8)((StatePtr->Counter + 1u) % E2E_P11_COUNTER_MODULO);
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P11CheckInit(E2E_P11CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0x0Eu;
        StatePtr->Status  = E2E_P11STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P11Check(const E2E_P11ConfigType* ConfigPtr, E2E_P11CheckStateType* StatePtr,
                            const uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (((DataPtr == NULL_PTR) && (Length != 0u)) || ((DataPtr != NULL_PTR) && (Length == 0u))) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        if (DataPtr == NULL_PTR) {
            StatePtr->Status = E2E_P11STATUS_NONEWDATA;
        } else {
            if (E2E_P11_InputValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint8 receivedCounter;
                boolean dataValid;

                receivedCounter = E2E_P11_ReadNibble(DataPtr, ConfigPtr->CounterOffset);

                dataValid = (boolean)(DataPtr[ConfigPtr->CRCOffset / 8u] == E2E_P11_ComputeCrc(ConfigPtr, DataPtr, Length));
                if ((dataValid != FALSE) && (ConfigPtr->DataIDMode == E2E_P11_DATAID_NIBBLE)) {
                    dataValid = (boolean)(E2E_P11_ReadNibble(DataPtr, ConfigPtr->DataIDNibbleOffset) ==
                                          (uint8)((ConfigPtr->DataID >> 8) & 0x0Fu));
                }
                /* 0xF is the reserved invalid counter value and never sent by a profile 11 sender. */
                if (receivedCounter > E2E_P11_MAX_COUNTER) {
                    dataValid = FALSE;
                }

                if (dataValid == FALSE) {
                    StatePtr->Status = E2E_P11STATUS_ERROR;
                } else {
                    uint8 deltaCounter;

                    /* difference with wrap-around after 0xE */
                    if (receivedCounter >= StatePtr->Counter) {
                        deltaCounter = (uint8)(receivedCounter - StatePtr->Counter);
                    } else {
                        deltaCounter = (uint8)((E2E_P11_COUNTER_MODULO + receivedCounter) - StatePtr->Counter);
                    }

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P11STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P11STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P11STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P11STATUS_OKSOMELOST;
                    }
                    StatePtr->Counter = receivedCounter;
                }
            }
        }
        if (retDone == FALSE) {
            retVal = E2E_E_OK;
        }
    }

    return retVal;
}

E2E_PCheckStatusType E2E_P11MapStatusToSM(Std_ReturnType CheckReturn, E2E_P11CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P11STATUS_OK:
        case E2E_P11STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P11STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P11STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P11STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P11STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
