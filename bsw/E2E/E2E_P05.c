/**
 * @file    E2E_P05.c
 * @brief   E2E Profile 5 (PRS_E2EProtocol 6.8).
 *
 * Header layout at byte offset Offset/8:
 *   +0  CRC     (2 bytes, little endian)
 *   +2  Counter (1 byte)
 * The CRC covers all bytes of Data except the CRC bytes, followed by the low
 * byte and then the high byte of the Data ID.
 */
#include "E2E_P05.h"
#include "Crc.h"

#define E2E_P05_CRC_POS               0u
#define E2E_P05_COUNTER_POS           2u
#define E2E_P05_HEADER_LENGTH         3u

static boolean E2E_P05_LengthValid(const E2E_P05ConfigType* Config, uint16 Length)
{
    return (boolean)((Length == (Config->DataLength / 8u)) && ((Config->Offset % 8u) == 0u) &&
                     (((uint32)(Config->Offset / 8u) + E2E_P05_HEADER_LENGTH) <= Length));
}

static uint16 E2E_P05_ComputeCrc(const E2E_P05ConfigType* Config, const uint8* Data, uint16 Length,
                                 uint16 Offset)
{
    const uint8  idLow  = (uint8)(Config->DataID & 0xFFu);
    const uint8  idHigh = (uint8)(Config->DataID >> 8);
    const uint32 rest   = (uint32)Offset + 2u;
    uint16       crc;

    if (Offset > 0u) {
        crc = Crc_CalculateCRC16(Data, Offset, 0xFFFFu, TRUE);
        crc = Crc_CalculateCRC16(&Data[rest], (uint32)Length - rest, crc, FALSE);
    } else {
        crc = Crc_CalculateCRC16(&Data[rest], (uint32)Length - rest, 0xFFFFu, TRUE);
    }
    crc = Crc_CalculateCRC16(&idLow, 1u, crc, FALSE);
    crc = Crc_CalculateCRC16(&idHigh, 1u, crc, FALSE);
    return crc;
}

Std_ReturnType E2E_P05ProtectInit(E2E_P05ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P05Protect(const E2E_P05ConfigType* ConfigPtr, E2E_P05ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;
    uint16 offset;
    uint16 crc;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P05_LengthValid(ConfigPtr, Length) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        DataPtr[offset + E2E_P05_COUNTER_POS] = StatePtr->Counter;
        crc = E2E_P05_ComputeCrc(ConfigPtr, DataPtr, Length, offset);
        DataPtr[offset + E2E_P05_CRC_POS]      = (uint8)(crc & 0xFFu);
        DataPtr[offset + E2E_P05_CRC_POS + 1u] = (uint8)(crc >> 8);

        StatePtr->Counter++;    /* wraps from 0xFF to 0 */
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P05CheckInit(E2E_P05CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0xFFu;
        StatePtr->Status  = E2E_P05STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P05Check(const E2E_P05ConfigType* ConfigPtr, E2E_P05CheckStateType* StatePtr,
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
            StatePtr->Status = E2E_P05STATUS_NONEWDATA;
        } else {
            if (E2E_P05_LengthValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint16 offset;
                uint16 receivedCrc;
                uint8 receivedCounter;

                offset          = (uint16)(ConfigPtr->Offset / 8u);
                receivedCounter = DataPtr[offset + E2E_P05_COUNTER_POS];
                receivedCrc     = (uint16)((uint16)DataPtr[offset + E2E_P05_CRC_POS] |
                                           ((uint16)DataPtr[offset + E2E_P05_CRC_POS + 1u] << 8));

                if (receivedCrc != E2E_P05_ComputeCrc(ConfigPtr, DataPtr, Length, offset)) {
                    StatePtr->Status = E2E_P05STATUS_ERROR;
                } else {
                    /* difference modulo 2^8 */
                    const uint8 deltaCounter = (uint8)(receivedCounter - StatePtr->Counter);

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P05STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P05STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P05STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P05STATUS_OKSOMELOST;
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

E2E_PCheckStatusType E2E_P05MapStatusToSM(Std_ReturnType CheckReturn, E2E_P05CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P05STATUS_OK:
        case E2E_P05STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P05STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P05STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P05STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P05STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
