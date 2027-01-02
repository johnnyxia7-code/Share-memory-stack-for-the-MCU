/**
 * @file    E2E_P06.c
 * @brief   E2E Profile 6 (PRS_E2EProtocol 6.9).
 *
 * Header layout at byte offset Offset/8, all fields big endian:
 *   +0  CRC     (2 bytes)
 *   +2  Length  (2 bytes, complete Data including header)
 *   +4  Counter (1 byte)
 * The CRC covers all bytes of Data except the CRC bytes, followed by the high
 * byte and then the low byte of the Data ID.
 */
#include "E2E_P06.h"
#include "Crc.h"

#define E2E_P06_CRC_POS               0u
#define E2E_P06_LENGTH_POS            2u
#define E2E_P06_COUNTER_POS           4u
#define E2E_P06_HEADER_LENGTH         5u

static boolean E2E_P06_LengthValid(const E2E_P06ConfigType* Config, uint16 Length)
{
    return (boolean)((Length >= (Config->MinDataLength / 8u)) && (Length <= (Config->MaxDataLength / 8u)) &&
                     ((Config->Offset % 8u) == 0u) &&
                     (((uint32)(Config->Offset / 8u) + E2E_P06_HEADER_LENGTH) <= Length));
}

static uint16 E2E_P06_ComputeCrc(const E2E_P06ConfigType* Config, const uint8* Data, uint16 Length,
                                 uint16 Offset)
{
    const uint8  idHigh = (uint8)(Config->DataID >> 8);
    const uint8  idLow  = (uint8)(Config->DataID & 0xFFu);
    const uint32 rest   = (uint32)Offset + 2u;
    uint16       crc;

    if (Offset > 0u) {
        crc = Crc_CalculateCRC16(Data, Offset, 0xFFFFu, TRUE);
        crc = Crc_CalculateCRC16(&Data[rest], (uint32)Length - rest, crc, FALSE);
    } else {
        crc = Crc_CalculateCRC16(&Data[rest], (uint32)Length - rest, 0xFFFFu, TRUE);
    }
    crc = Crc_CalculateCRC16(&idHigh, 1u, crc, FALSE);
    crc = Crc_CalculateCRC16(&idLow, 1u, crc, FALSE);
    return crc;
}

Std_ReturnType E2E_P06ProtectInit(E2E_P06ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P06Protect(const E2E_P06ConfigType* ConfigPtr, E2E_P06ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;
    uint16 offset;
    uint16 crc;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P06_LengthValid(ConfigPtr, Length) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        DataPtr[offset + E2E_P06_LENGTH_POS]      = (uint8)(Length >> 8);
        DataPtr[offset + E2E_P06_LENGTH_POS + 1u] = (uint8)(Length & 0xFFu);
        DataPtr[offset + E2E_P06_COUNTER_POS]     = StatePtr->Counter;
        crc = E2E_P06_ComputeCrc(ConfigPtr, DataPtr, Length, offset);
        DataPtr[offset + E2E_P06_CRC_POS]      = (uint8)(crc >> 8);
        DataPtr[offset + E2E_P06_CRC_POS + 1u] = (uint8)(crc & 0xFFu);

        StatePtr->Counter++;    /* wraps from 0xFF to 0 */
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P06CheckInit(E2E_P06CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0xFFu;
        StatePtr->Status  = E2E_P06STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P06Check(const E2E_P06ConfigType* ConfigPtr, E2E_P06CheckStateType* StatePtr,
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
            StatePtr->Status = E2E_P06STATUS_NONEWDATA;
        } else {
            if (E2E_P06_LengthValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint16 offset;
                uint16 receivedCrc;
                uint16 receivedLength;
                uint8 receivedCounter;

                offset          = (uint16)(ConfigPtr->Offset / 8u);
                receivedCrc     = (uint16)(((uint16)DataPtr[offset + E2E_P06_CRC_POS] << 8) |
                                           (uint16)DataPtr[offset + E2E_P06_CRC_POS + 1u]);
                receivedLength  = (uint16)(((uint16)DataPtr[offset + E2E_P06_LENGTH_POS] << 8) |
                                           (uint16)DataPtr[offset + E2E_P06_LENGTH_POS + 1u]);
                receivedCounter = DataPtr[offset + E2E_P06_COUNTER_POS];

                if ((receivedCrc != E2E_P06_ComputeCrc(ConfigPtr, DataPtr, Length, offset)) ||
                    (receivedLength != Length)) {
                    StatePtr->Status = E2E_P06STATUS_ERROR;
                } else {
                    /* difference modulo 2^8 */
                    const uint8 deltaCounter = (uint8)(receivedCounter - StatePtr->Counter);

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P06STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P06STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P06STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P06STATUS_OKSOMELOST;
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

E2E_PCheckStatusType E2E_P06MapStatusToSM(Std_ReturnType CheckReturn, E2E_P06CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P06STATUS_OK:
        case E2E_P06STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P06STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P06STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P06STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P06STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
