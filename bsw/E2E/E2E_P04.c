/**
 * @file    E2E_P04.c
 * @brief   E2E Profile 4 (PRS_E2EProtocol 6.3 and 6.7).
 *
 * Header layout at byte offset Offset/8, all fields big endian:
 *   +0  Length  (2 bytes, complete Data including header)
 *   +2  Counter (2 bytes)
 *   +4  Data ID (4 bytes)
 *   +8  CRC     (4 bytes, over everything except the CRC bytes)
 */
#include "E2E_P04.h"
#include "Crc.h"

#define E2E_P04_LENGTH_POS            0u
#define E2E_P04_COUNTER_POS           2u
#define E2E_P04_DATAID_POS            4u
#define E2E_P04_CRC_POS               8u
#define E2E_P04_HEADER_LENGTH         12u

static uint16 E2E_P04_Read16(const uint8* Data)
{
    return (uint16)(((uint16)Data[0] << 8) | (uint16)Data[1]);
}

static uint32 E2E_P04_Read32(const uint8* Data)
{
    return ((uint32)Data[0] << 24) | ((uint32)Data[1] << 16) | ((uint32)Data[2] << 8) | (uint32)Data[3];
}

static void E2E_P04_Write16(uint8* Data, uint16 Value)
{
    Data[0] = (uint8)(Value >> 8);
    Data[1] = (uint8)Value;
}

static void E2E_P04_Write32(uint8* Data, uint32 Value)
{
    Data[0] = (uint8)(Value >> 24);
    Data[1] = (uint8)(Value >> 16);
    Data[2] = (uint8)(Value >> 8);
    Data[3] = (uint8)Value;
}

/* Length within the configured limits and large enough to hold the header. */
static boolean E2E_P04_LengthValid(const E2E_P04ConfigType* Config, uint16 Length)
{
    return (boolean)((Length >= (Config->MinDataLength / 8u)) && (Length <= (Config->MaxDataLength / 8u)) &&
                     ((Config->Offset % 8u) == 0u) &&
                     (((uint32)(Config->Offset / 8u) + E2E_P04_HEADER_LENGTH) <= Length));
}

static uint32 E2E_P04_ComputeCrc(const uint8* Data, uint16 Length, uint16 Offset)
{
    const uint32 crcPos = (uint32)Offset + E2E_P04_CRC_POS;
    const uint32 rest   = crcPos + 4u;
    uint32       crc    = Crc_CalculateCRC32P4(Data, crcPos, 0xFFFFFFFFu, TRUE);

    if (rest < Length) {
        crc = Crc_CalculateCRC32P4(&Data[rest], (uint32)Length - rest, crc, FALSE);
    }
    return crc;
}

Std_ReturnType E2E_P04ProtectInit(E2E_P04ProtectStateType* StatePtr)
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

Std_ReturnType E2E_P04Protect(const E2E_P04ConfigType* ConfigPtr, E2E_P04ProtectStateType* StatePtr,
                              uint8* DataPtr, uint16 Length)
{
    Std_ReturnType retVal;
    uint16 offset;

    if ((ConfigPtr == NULL_PTR) || (StatePtr == NULL_PTR) || (DataPtr == NULL_PTR)) {
        retVal = E2E_E_INPUTERR_NULL;
    } else if (E2E_P04_LengthValid(ConfigPtr, Length) == FALSE) {
        retVal = E2E_E_INPUTERR_WRONG;
    } else {
        offset = (uint16)(ConfigPtr->Offset / 8u);

        E2E_P04_Write16(&DataPtr[offset + E2E_P04_LENGTH_POS], Length);
        E2E_P04_Write16(&DataPtr[offset + E2E_P04_COUNTER_POS], StatePtr->Counter);
        E2E_P04_Write32(&DataPtr[offset + E2E_P04_DATAID_POS], ConfigPtr->DataID);
        E2E_P04_Write32(&DataPtr[offset + E2E_P04_CRC_POS], E2E_P04_ComputeCrc(DataPtr, Length, offset));

        StatePtr->Counter++;    /* wraps from 0xFFFF to 0 */
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P04CheckInit(E2E_P04CheckStateType* StatePtr)
{
    Std_ReturnType retVal;

    if (StatePtr == NULL_PTR) {
        retVal = E2E_E_INPUTERR_NULL;
    } else {
        StatePtr->Counter = 0xFFFFu;
        StatePtr->Status  = E2E_P04STATUS_ERROR;
        retVal = E2E_E_OK;
    }

    return retVal;
}

Std_ReturnType E2E_P04Check(const E2E_P04ConfigType* ConfigPtr, E2E_P04CheckStateType* StatePtr,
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
            StatePtr->Status = E2E_P04STATUS_NONEWDATA;
        } else {
            if (E2E_P04_LengthValid(ConfigPtr, Length) == FALSE) {
                retVal = E2E_E_INPUTERR_WRONG;
                retDone = TRUE;
            } else {
                uint16 offset;
                uint16 receivedLength;
                uint16 receivedCounter;
                uint32 receivedDataId;
                uint32 receivedCrc;

                offset          = (uint16)(ConfigPtr->Offset / 8u);
                receivedLength  = E2E_P04_Read16(&DataPtr[offset + E2E_P04_LENGTH_POS]);
                receivedCounter = E2E_P04_Read16(&DataPtr[offset + E2E_P04_COUNTER_POS]);
                receivedDataId  = E2E_P04_Read32(&DataPtr[offset + E2E_P04_DATAID_POS]);
                receivedCrc     = E2E_P04_Read32(&DataPtr[offset + E2E_P04_CRC_POS]);

                if ((receivedCrc != E2E_P04_ComputeCrc(DataPtr, Length, offset)) ||
                    (receivedDataId != ConfigPtr->DataID) || (receivedLength != Length)) {
                    StatePtr->Status = E2E_P04STATUS_ERROR;
                } else {
                    /* difference modulo 2^16 */
                    const uint16 deltaCounter = (uint16)(receivedCounter - StatePtr->Counter);

                    if (deltaCounter > ConfigPtr->MaxDeltaCounter) {
                        StatePtr->Status = E2E_P04STATUS_WRONGSEQUENCE;
                    } else if (deltaCounter == 0u) {
                        StatePtr->Status = E2E_P04STATUS_REPEATED;
                    } else if (deltaCounter == 1u) {
                        StatePtr->Status = E2E_P04STATUS_OK;
                    } else {
                        StatePtr->Status = E2E_P04STATUS_OKSOMELOST;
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

E2E_PCheckStatusType E2E_P04MapStatusToSM(Std_ReturnType CheckReturn, E2E_P04CheckStatusType Status)
{
    E2E_PCheckStatusType result = E2E_P_ERROR;

    if (CheckReturn == E2E_E_OK) {
        switch (Status) {
        case E2E_P04STATUS_OK:
        case E2E_P04STATUS_OKSOMELOST:
            result = E2E_P_OK;
            break;
        case E2E_P04STATUS_REPEATED:
            result = E2E_P_REPEATED;
            break;
        case E2E_P04STATUS_NONEWDATA:
            result = E2E_P_NONEWDATA;
            break;
        case E2E_P04STATUS_WRONGSEQUENCE:
            result = E2E_P_WRONGSEQUENCE;
            break;
        case E2E_P04STATUS_ERROR:
        default:
            result = E2E_P_ERROR;
            break;
        }
    }
    return result;
}
