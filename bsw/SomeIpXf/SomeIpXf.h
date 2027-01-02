/**
 * @file    SomeIpXf.h
 * @brief   SOME/IP Transformer (SWS_SOMEIPTransformer).
 *
 * In a tool based AUTOSAR project the functions SomeIpXf_<transformerId> are
 * generated per data element.  This implementation provides one table driven
 * serializer instead: the data type is described by SomeIpXf_TypeType
 * descriptors and the generated-style functions of the ECU configuration are
 * one-line wrappers around the engine functions below, e.g.
 *
 *   uint8 SomeIpXf_Swc_Port_Elem(uint8* buffer, uint32* bufferLength, const T* data)
 *   { return SomeIpXf_SR_Serialize(&SomeIpXf_Cfg_Swc_Port_Elem, buffer, bufferLength, data); }
 *
 * Wire format: the 8 byte part of the SOME/IP header the transformer owns
 * (Request ID, Protocol Version, Interface Version, Message Type, Return
 * Code) followed by the payload.  Message ID and Length are added by the bus
 * specific layer.
 *
 * Supported data types: all basic types, structs (optional length field),
 * fixed size arrays (optional length field, any dimension through nesting) and
 * variable size arrays in the AUTOSAR representation
 * struct { <size indicator>; <element> payload[N]; } with a 8/16/32 bit length
 * field.  Strings are transported as uint8 arrays (the application provides
 * BOM and termination).  Not supported: unions, TLV encoded (optional)
 * members, bit fields.
 */
#ifndef SOMEIPXF_H
#define SOMEIPXF_H

#include <stddef.h>
#include "TransformerTypes.h"

#define SOMEIPXF_VENDOR_ID                    STD_VENDOR_ID
#define SOMEIPXF_MODULE_ID                    174u
#define SOMEIPXF_SW_MAJOR_VERSION             1u
#define SOMEIPXF_SW_MINOR_VERSION             0u
#define SOMEIPXF_SW_PATCH_VERSION             0u

/* Service IDs */
#define SOMEIPXF_SID_GET_VERSION_INFO         0x00u
#define SOMEIPXF_SID_INIT                     0x01u
#define SOMEIPXF_SID_DEINIT                   0x02u
#define SOMEIPXF_SID_TRANSFORMER              0x03u
#define SOMEIPXF_SID_INV_TRANSFORMER          0x04u
#define SOMEIPXF_SID_EXTRACT_HEADER_FIELDS    0x05u

/* Development errors */
#define SOMEIPXF_E_UNINIT                     0x01u
#define SOMEIPXF_E_INIT_FAILED                0x02u
#define SOMEIPXF_E_PARAM                      0x03u
#define SOMEIPXF_E_PARAM_POINTER              0x04u

/* On-wire constants */
#define SOMEIPXF_HEADER_LENGTH                8u
#define SOMEIPXF_PROTOCOL_VERSION             0x01u

#define SOMEIPXF_MESSAGE_TYPE_REQUEST             0x00u
#define SOMEIPXF_MESSAGE_TYPE_REQUEST_NO_RETURN   0x01u
#define SOMEIPXF_MESSAGE_TYPE_NOTIFICATION        0x02u
#define SOMEIPXF_MESSAGE_TYPE_RESPONSE            0x80u
#define SOMEIPXF_MESSAGE_TYPE_ERROR               0x81u

/* Return codes of the SOME/IP header (SWS_SomeIpXf_00115) */
#define SOMEIPXF_E_NOT_READY                  0x04u
#define SOMEIPXF_E_NOT_REACHABLE              0x05u
#define SOMEIPXF_E_TIMEOUT                    0x06u
#define SOMEIPXF_E_WRONG_PROTOCOL_VERSION     0x07u
#define SOMEIPXF_E_WRONG_INTERFACE_VERSION    0x08u
#define SOMEIPXF_E_MALFORMED_MESSAGE          0x09u
#define SOMEIPXF_E_WRONG_MESSAGE_TYPE         0x0Au
#define SOMEIPXF_RETURN_CODE_APP_ERROR_OFFSET 0x1Fu     /* application error n is sent as n + 0x1F */

typedef enum {
    SOMEIPXF_BIG_ENDIAN = 0,        /* network byte order (default of SOME/IP) */
    SOMEIPXF_LITTLE_ENDIAN
} SomeIpXf_ByteOrderType;

typedef enum {
    SOMEIPXF_BOOLEAN = 0, SOMEIPXF_UINT8, SOMEIPXF_SINT8, SOMEIPXF_UINT16, SOMEIPXF_SINT16,
    SOMEIPXF_UINT32, SOMEIPXF_SINT32, SOMEIPXF_UINT64, SOMEIPXF_SINT64, SOMEIPXF_FLOAT32, SOMEIPXF_FLOAT64,
    SOMEIPXF_STRUCT,
    SOMEIPXF_ARRAY,                 /* fixed number of elements    */
    SOMEIPXF_DYNAMIC_ARRAY          /* variable number of elements */
} SomeIpXf_TypeKindType;

typedef struct SomeIpXf_TypeType_s SomeIpXf_TypeType;

/** One member of a struct. */
typedef struct {
    const SomeIpXf_TypeType* type;
    uint32                   offset;        /**< offsetof(struct, member) */
} SomeIpXf_MemberType;

/** Description of a C data type and of its serialized form. */
struct SomeIpXf_TypeType_s {
    SomeIpXf_TypeKindType      kind;
    uint32                     size;            /**< sizeof() of the C type                               */
    uint8                      lengthFieldSize; /**< bytes of the length field: 0 (none), 1, 2 or 4;
                                                     a dynamic array defaults to 4 when 0 is given        */
    const SomeIpXf_MemberType* members;         /**< struct                                               */
    uint16                     numMembers;
    const SomeIpXf_TypeType*   element;         /**< arrays: element type                                 */
    uint32                     numElements;     /**< array: element count, dynamic array: capacity        */
    uint32                     sizeOffset;      /**< dynamic array: offsetof the size indicator           */
    uint8                      sizeBytes;       /**< dynamic array: width of the size indicator (1, 2, 4) */
    uint32                     dataOffset;      /**< dynamic array: offsetof the payload array            */
    uint8                      alignment;       /**< dynamic array: pad following data to n bytes (0 = off) */
};

/* Ready-made descriptors of the basic types. */
extern const SomeIpXf_TypeType SomeIpXf_Type_boolean;
extern const SomeIpXf_TypeType SomeIpXf_Type_uint8;
extern const SomeIpXf_TypeType SomeIpXf_Type_sint8;
extern const SomeIpXf_TypeType SomeIpXf_Type_uint16;
extern const SomeIpXf_TypeType SomeIpXf_Type_sint16;
extern const SomeIpXf_TypeType SomeIpXf_Type_uint32;
extern const SomeIpXf_TypeType SomeIpXf_Type_sint32;
extern const SomeIpXf_TypeType SomeIpXf_Type_uint64;
extern const SomeIpXf_TypeType SomeIpXf_Type_sint64;
extern const SomeIpXf_TypeType SomeIpXf_Type_float32;
extern const SomeIpXf_TypeType SomeIpXf_Type_float64;

/* Helpers for writing descriptors */
#define SOMEIPXF_MEMBER(structType, member, typeDesc) \
    { (typeDesc), (uint32)offsetof(structType, member) }
#define SOMEIPXF_STRUCT_TYPE(structType, memberTable, lengthField) \
    { SOMEIPXF_STRUCT, (uint32)sizeof(structType), (lengthField), (memberTable), \
      (uint16)(sizeof(memberTable) / sizeof((memberTable)[0])), NULL_PTR, 0u, 0u, 0u, 0u, 0u }
#define SOMEIPXF_ARRAY_TYPE(arrayType, elementDesc, count, lengthField) \
    { SOMEIPXF_ARRAY, (uint32)sizeof(arrayType), (lengthField), NULL_PTR, 0u, (elementDesc), (count), 0u, 0u, 0u, 0u }
#define SOMEIPXF_DYNAMIC_ARRAY_TYPE(structType, sizeMember, dataMember, elementDesc, capacity, lengthField, align) \
    { SOMEIPXF_DYNAMIC_ARRAY, (uint32)sizeof(structType), (lengthField), NULL_PTR, 0u, (elementDesc), (capacity), \
      (uint32)offsetof(structType, sizeMember), (uint8)sizeof(((structType*)0)->sizeMember), \
      (uint32)offsetof(structType, dataMember), (align) }

/** Transformer of one sender/receiver data element (or external trigger when dataType is NULL_PTR). */
typedef struct {
    const SomeIpXf_TypeType* dataType;
    SomeIpXf_ByteOrderType   byteOrder;
    uint8                    interfaceVersion;
    uint8                    messageType;       /**< NOTIFICATION or REQUEST_NO_RETURN            */
    uint16*                  sessionCounter;    /**< NULL_PTR: session handling inactive           */
    uint32                   bufferSize;        /**< size of the buffer the RTE provides           */
} SomeIpXf_SRConfigType;

/** Transformer pair of one client/server operation. */
typedef struct {
    const SomeIpXf_TypeType* const* requestArgs;    /**< IN and INOUT arguments in interface order  */
    uint8                           numRequestArgs;
    const SomeIpXf_TypeType* const* responseArgs;   /**< INOUT and OUT arguments in interface order */
    uint8                           numResponseArgs;
    SomeIpXf_ByteOrderType          byteOrder;
    uint8                           interfaceVersion;
    boolean                         hasPossibleErrors;        /**< return value is transported       */
    boolean                         autonomousErrorReaction;  /**< csErrorReaction = autonomous      */
    uint32                          bufferSize;
} SomeIpXf_CSConfigType;

/** Module configuration: the session counters to reset in SomeIpXf_Init. */
typedef struct SomeIpXf_ConfigType_s {
    const SomeIpXf_SRConfigType* const* srTransformers;
    uint16                              numSrTransformers;
} SomeIpXf_ConfigType;

void SomeIpXf_Init(const SomeIpXf_ConfigType* config);
void SomeIpXf_DeInit(void);
void SomeIpXf_GetVersionInfo(Std_VersionInfoType* versionInfo);
Std_ReturnType SomeIpXf_ExtractProtocolHeaderFields(const uint8* buffer, uint32 bufferLength,
                                                    Std_MessageTypeType* messageType,
                                                    Std_MessageResultType* messageResult);

/* --- Engine behind SomeIpXf_<transformerId> / SomeIpXf_Inv_<transformerId> --- */

uint8 SomeIpXf_SR_Serialize(const SomeIpXf_SRConfigType* config, uint8* buffer, uint32* bufferLength,
                            const void* dataElement);
uint8 SomeIpXf_SR_Deserialize(const SomeIpXf_SRConfigType* config, const uint8* buffer, uint32 bufferLength,
                              void* dataElement);

/* Client side */
uint8 SomeIpXf_CS_SerializeRequest(const SomeIpXf_CSConfigType* config,
                                   const Rte_Cs_TransactionHandleType* TransactionHandle,
                                   uint8* buffer, uint32* bufferLength, const void* const* args);
uint8 SomeIpXf_CS_DeserializeResponse(const SomeIpXf_CSConfigType* config,
                                      Rte_Cs_TransactionHandleType* TransactionHandle,
                                      const uint8* buffer, uint32 bufferLength,
                                      Std_ReturnType* returnValue, void* const* args);
/* Server side */
uint8 SomeIpXf_CS_DeserializeRequest(const SomeIpXf_CSConfigType* config,
                                     Rte_Cs_TransactionHandleType* TransactionHandle,
                                     const uint8* buffer, uint32 bufferLength, void* const* args);
uint8 SomeIpXf_CS_SerializeResponse(const SomeIpXf_CSConfigType* config,
                                    const Rte_Cs_TransactionHandleType* TransactionHandle,
                                    uint8* buffer, uint32* bufferLength, Std_ReturnType returnValue,
                                    const void* const* args);

#endif /* SOMEIPXF_H */
