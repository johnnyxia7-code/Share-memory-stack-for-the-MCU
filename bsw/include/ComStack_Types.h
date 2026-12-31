/**
 * @file    ComStack_Types.h
 * @brief   AUTOSAR communication stack types (SWS_CommunicationStackTypes).
 */
#ifndef COMSTACK_TYPES_H
#define COMSTACK_TYPES_H

#include "Std_Types.h"

/* PduIdType / PduLengthType are ECU-configuration dependent in AUTOSAR.  The
 * stack uses 16 bit for both: up to 65535 PDUs, up to 65535 byte per SDU.    */
typedef uint16 PduIdType;
typedef uint16 PduLengthType;

typedef struct {
    uint8*        SduDataPtr;
    uint8*        MetaDataPtr;
    PduLengthType SduLength;
} PduInfoType;

typedef uint8 PNCHandleType;

typedef enum {
    TP_STMIN = 0x00,
    TP_BS    = 0x01,
    TP_BC    = 0x02
} TPParameterType;

typedef enum {
    BUFREQ_OK       = 0x00,
    BUFREQ_E_NOT_OK = 0x01,
    BUFREQ_E_BUSY   = 0x02,
    BUFREQ_E_OVFL   = 0x03
} BufReq_ReturnType;

typedef enum {
    TP_DATACONF    = 0x00,
    TP_DATARETRY   = 0x01,
    TP_CONFPENDING = 0x02
} TpDataStateType;

typedef struct {
    TpDataStateType TpDataState;
    PduLengthType   TxTpDataCnt;
} RetryInfoType;

typedef uint8 NetworkHandleType;

typedef uint8 IcomConfigIdType;

typedef enum {
    ICOM_SWITCH_E_OK     = 0x00,
    ICOM_SWITCH_E_FAILED = 0x01
} IcomSwitch_ErrorType;

/* Value used throughout the configuration tables for "no PDU". */
#define PDU_ID_INVALID            ((PduIdType)0xFFFFu)

#endif /* COMSTACK_TYPES_H */
