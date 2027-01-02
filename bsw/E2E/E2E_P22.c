/**
 * @file    E2E_P22.c
 * @brief   E2E Profile 22 (PRS_E2EProtocol 6.13).
 *
 * Header layout at byte offset Offset/8:
 *   +0  CRC     (1 byte)
 *   +1  Counter (low nibble; the high nibble is available for user data)
 * The CRC covers all bytes of Data except the CRC byte, followed by the Data
 * ID that the counter selects from the Data ID list.
 */
#include "E2E_P22.h"
#include "Crc.h"

#define E2E_P22_HEADER_LENGTH         2u
#define E2E_P22_COUNTER_MASK          0x0Fu

static boolean E2E_P22_LengthValid(const E2E_P22ConfigType* Config, uint16 Length)
{
    return (boolean)((Length == (Config->DataLength / 8u)) && ((Config->Offset % 8u) == 0u) &&
                     (((uint32)(Config->Offset / 8u) + E2E_P22_HEADER_LENGTH) <= Length));
}

static uint8 E2E_P22_ComputeCrc(const E2E_P22ConfigType* Config, const uint8* Data, uint16 Length,
                                uint16 Offset, uint8 Counter)
{
    uint8 crc;

    if (Offset > 0u) {
        crc = Crc_CalculateCRC8H2F(Data, Offset, 0xFFu, TRUE);
        crc = Crc_CalculateCRC8H2F(&Data[Offset + 1u], (uint32)Length - Offset - 1u, crc, FALSE);
    } else {
        crc = Crc_CalculateCRC8H2F(&Data[1], (uint32)Length - 1u, 0xFFu, TRUE);
    }
    return Crc_CalculateCRC8H2F(&Config->DataIDList[Counter & E2E_P22_COUNTER_MASK], 1u, crc, FALSE);
}

Std_ReturnType E2E_P22ProtectInit(E2E_P22ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P22Protect(const E2E_P22ConfigType* ConfigPtr, E2E_P22ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;
    uint16 offset;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P22_LengthValid(ConfigPtr, Length) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        /* The counter is incremented before it is used: the first Data carries 1. */
        StatePtr->Counter = (uint8)((StatePtr->Counter + 1u) & E2E_P22_COUNTER_MASK);

        DataPtr[offset + 1u] = (uint8)((DataPtr[offset + 1u] & 0xF0u) | StatePtr->Counter);
        DataPtr[offset]      = E2E_P22_ComputeCrc(ConfigPtr, DataPtr, Length, offset, StatePtr->Counter);
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P22CheckInit(E2E_P22CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0x0Fu;
        StatePtr->Status  = E2E_P22STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P22Check(const E2E_P22ConfigType* ConfigPtr, E2E_P22CheckStateType* StatePtr,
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
            StatePtr->Status = E2E_P22STATUS_NONEWDATA;
        } else {
            if (E2E_P22_LengthValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint16 offset;
                uint8 receivedCounter;

                offset          = (uint16)(ConfigPtr->Offset / 8u);
                receivedCounter = (uint8)(DataPtr[offset + 1u] & E2E_P22_COUNTER_MASK);

                if (DataPtr[offset] != E2E_P22_ComputeCrc(ConfigPtr, DataPtr, Length, offset, receivedCounter)) {
                    StatePtr->Status = E2E_P22STATUS_ERROR;
                } else {
                    /* difference modulo 16 */
                    const uint8 deltaCounter = (uint8)((uint8)(receivedCounter - StatePtr->Counter) & E2E_P22_COUNTER_MASK);

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P22STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P22STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P22STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P22STATUS_OKSOMELOST;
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

E2E_PCheckStatusType E2E_P22MapStatusToSM(Std_ReturnType CheckReturn, E2E_P22CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P22STATUS_OK:
        case E2E_P22STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P22STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P22STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P22STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P22STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
