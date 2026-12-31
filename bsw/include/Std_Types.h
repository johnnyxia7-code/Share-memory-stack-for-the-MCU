/**
 * @file    Std_Types.h
 * @brief   AUTOSAR standard types (SWS_StandardTypes, R22-11), including the
 *          transformer related types shared by RTE and the transformers.
 */
#ifndef STD_TYPES_H
#define STD_TYPES_H

#include "Platform_Types.h"
#include "Compiler.h"

#define STD_VENDOR_ID                         0xFFFFu   /* no registered vendor */
#define STD_AR_RELEASE_MAJOR_VERSION          4u
#define STD_AR_RELEASE_MINOR_VERSION          8u
#define STD_AR_RELEASE_REVISION_VERSION       0u

typedef uint8 Std_ReturnType;

#ifndef STATUSTYPEDEFINED
#define STATUSTYPEDEFINED
#define E_OK                                  0x00u
typedef unsigned char StatusType;             /* OSEK compliance */
#endif
#define E_NOT_OK                              0x01u

#define STD_HIGH                              0x01u
#define STD_LOW                               0x00u
#define STD_ACTIVE                            0x01u
#define STD_IDLE                              0x00u
#define STD_ON                                0x01u
#define STD_OFF                               0x00u

typedef struct {
    uint16 vendorID;
    uint16 moduleID;
    uint8  sw_major_version;
    uint8  sw_minor_version;
    uint8  sw_patch_version;
} Std_VersionInfoType;

/* ------------------------------------------------------------------------- */
/* Transformer types (SWS_Std_00021 ff.)                                      */
/* ------------------------------------------------------------------------- */
typedef uint8 Std_TransformerErrorCode;

typedef uint8 Std_TransformerClass;
#define STD_TRANSFORMER_UNSPECIFIED           0x00u
#define STD_TRANSFORMER_SERIALIZER            0x01u
#define STD_TRANSFORMER_SAFETY                0x02u
#define STD_TRANSFORMER_SECURITY              0x03u
#define STD_TRANSFORMER_CUSTOM                0xFFu

typedef struct {
    Std_TransformerErrorCode errorCode;
    Std_TransformerClass     transformerClass;
} Std_TransformerError;

/* Forwarded transformer status (draft in R22-11).  The specification reuses the
 * names E_SAFETY_INVALID_REP/SEQ for these values although the safety error
 * table assigns 0x41/0x42 to them; the forward codes therefore carry their own
 * prefix here.                                                               */
typedef uint8 Std_TransformerForwardCode;
#define STD_TRANSFORMER_FORWARD_INVALID_REP   0x01u
#define STD_TRANSFORMER_FORWARD_INVALID_SEQ   0x02u
#define STD_TRANSFORMER_FORWARD_INVALID_CRC   0x03u

typedef struct {
    Std_TransformerForwardCode errorCode;
    Std_TransformerClass       transformerClass;
} Std_TransformerForward;

typedef uint8 Std_MessageTypeType;
#define STD_MESSAGETYPE_REQUEST               0x00u
#define STD_MESSAGETYPE_RESPONSE              0x01u

typedef uint8 Std_MessageResultType;
#define STD_MESSAGERESULT_OK                  0x00u
#define STD_MESSAGERESULT_ERROR               0x01u

typedef Std_ReturnType (*Std_ExtractProtocolHeaderFieldsType)(
    const uint8*           buffer,
    uint32                 bufferLength,
    Std_MessageTypeType*   messageType,
    Std_MessageResultType* messageResult);

#endif /* STD_TYPES_H */
