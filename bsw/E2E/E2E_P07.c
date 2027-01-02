/**
 * @file    E2E_P07.c
 * @brief   E2E Profile 7 (PRS_E2EProtocol 6.3 and 6.10).
 *
 * Header layout at byte offset Offset/8, all fields big endian:
 *   +0   CRC     (8 bytes, over everything except the CRC bytes)
 *   +8   Length  (4 bytes, complete Data including header)
 *   +12  Counter (4 bytes)
 *   +16  Data ID (4 bytes)
 */
#include "E2E_P07.h"
#include "Crc.h"

#define E2E_P07_CRC_POS               0u
#define E2E_P07_LENGTH_POS            8u
#define E2E_P07_COUNTER_POS           12u
#define E2E_P07_DATAID_POS            16u
#define E2E_P07_HEADER_LENGTH         20u

static uint32 E2E_P07_Read32(const uint8* Data)
{
    return ((uint32)Data[0] << 24) | ((uint32)Data[1] << 16) | ((uint32)Data[2] << 8) | (uint32)Data[3];
}

static void E2E_P07_Write32(uint8* Data, uint32 Value)
{
    Data[0] = (uint8)(Value >> 24);
    Data[1] = (uint8)(Value >> 16);
    Data[2] = (uint8)(Value >> 8);
    Data[3] = (uint8)Value;
}

/* Length within the configured limits and large enough to hold the header. */
static boolean E2E_P07_LengthValid(const E2E_P07ConfigType* Config, uint32 Length)
{
    const uint32 offset = Config->Offset / 8u;

    return (boolean)((Length >= (Config->MinDataLength / 8u)) && (Length <= (Config->MaxDataLength / 8u)) &&
                     ((Config->Offset % 8u) == 0u) && (Length >= E2E_P07_HEADER_LENGTH) &&
                     (offset <= (Length - E2E_P07_HEADER_LENGTH)));
}

static uint64 E2E_P07_ComputeCrc(const uint8* Data, uint32 Length, uint32 Offset)
{
    const uint32 rest = Offset + E2E_P07_LENGTH_POS;
    uint64       crc;

    if (Offset > 0u) {
        crc = Crc_CalculateCRC64(Data, Offset, 0xFFFFFFFFFFFFFFFFuLL, TRUE);
        crc = Crc_CalculateCRC64(&Data[rest], Length - rest, crc, FALSE);
    } else {
        crc = Crc_CalculateCRC64(&Data[rest], Length - rest, 0xFFFFFFFFFFFFFFFFuLL, TRUE);
    }
    return crc;
}

Std_ReturnType E2E_P07ProtectInit(E2E_P07ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P07Protect(const E2E_P07ConfigType* ConfigPtr, E2E_P07ProtectStateType* StatePtr,
                              uint8* DataPtr, uint32 Length)
{
    Std_ReturnType retVal;
    uint32 offset;
    uint64 crc;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P07_LengthValid(ConfigPtr, Length) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = ConfigPtr->Offset / 8u;

        E2E_P07_Write32(&DataPtr[offset + E2E_P07_LENGTH_POS], Length);
        E2E_P07_Write32(&DataPtr[offset + E2E_P07_COUNTER_POS], StatePtr->Counter);
        E2E_P07_Write32(&DataPtr[offset + E2E_P07_DATAID_POS], ConfigPtr->DataID);
        crc = E2E_P07_ComputeCrc(DataPtr, Length, offset);
        E2E_P07_Write32(&DataPtr[offset + E2E_P07_CRC_POS], (uint32)(crc >> 32));
        E2E_P07_Write32(&DataPtr[offset + E2E_P07_CRC_POS + 4u], (uint32)(crc & 0xFFFFFFFFu));

        StatePtr->Counter++;    /* wraps from 0xFFFFFFFF to 0 */
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P07CheckInit(E2E_P07CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0xFFFFFFFFu;
        StatePtr->Status  = E2E_P07STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P07Check(const E2E_P07ConfigType* ConfigPtr, E2E_P07CheckStateType* StatePtr,
                            const uint8* DataPtr, uint32 Length)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (((DataPtr == NULL_PTR) && (Length != 0u)) || ((DataPtr != NULL_PTR) && (Length == 0u))) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        if (DataPtr == NULL_PTR) {
            StatePtr->Status = E2E_P07STATUS_NONEWDATA;
        } else {
            if (E2E_P07_LengthValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint32 offset;
                uint32 receivedLength;
                uint32 receivedCounter;
                uint32 receivedDataId;
                uint64 receivedCrc;

                offset          = ConfigPtr->Offset / 8u;
                receivedLength  = E2E_P07_Read32(&DataPtr[offset + E2E_P07_LENGTH_POS]);
                receivedCounter = E2E_P07_Read32(&DataPtr[offset + E2E_P07_COUNTER_POS]);
                receivedDataId  = E2E_P07_Read32(&DataPtr[offset + E2E_P07_DATAID_POS]);
                receivedCrc     = ((uint64)E2E_P07_Read32(&DataPtr[offset + E2E_P07_CRC_POS]) << 32) |
                                  (uint64)E2E_P07_Read32(&DataPtr[offset + E2E_P07_CRC_POS + 4u]);

                if ((receivedCrc != E2E_P07_ComputeCrc(DataPtr, Length, offset)) ||
                    (receivedDataId != ConfigPtr->DataID) || (receivedLength != Length)) {
                    StatePtr->Status = E2E_P07STATUS_ERROR;
                } else {
                    /* difference modulo 2^32 */
                    const uint32 deltaCounter = receivedCounter - StatePtr->Counter;

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P07STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P07STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P07STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P07STATUS_OKSOMELOST;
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

E2E_PCheckStatusType E2E_P07MapStatusToSM(Std_ReturnType CheckReturn, E2E_P07CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P07STATUS_OK:
        case E2E_P07STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P07STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P07STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P07STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P07STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
