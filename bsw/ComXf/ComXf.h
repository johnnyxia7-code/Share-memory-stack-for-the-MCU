/**
 * @file    ComXf.h
 * @brief   COM Based Transformer (SWS_COMBasedTransformer).
 *
 * Serializes a composite data element into the uint8-array representation of
 * a Com signal group (Com_SendSignalGroupArray / Com_ReceiveSignalGroupArray)
 * using the signal layout of the communication matrix.  Packing rules are
 * those of Com (Bsw_BitAccess.h); bit positions are relative to the start of
 * the array representation.
 *
 * The functions ComXf_<transformerId> of the ECU configuration are one-line
 * wrappers around ComXf_Serialize / ComXf_Deserialize.
 */
#ifndef COMXF_H
#define COMXF_H

#include <stddef.h>
#include "TransformerTypes.h"

#define COMXF_VENDOR_ID                   STD_VENDOR_ID
#define COMXF_MODULE_ID                   175u
#define COMXF_SW_MAJOR_VERSION            1u
#define COMXF_SW_MINOR_VERSION            0u
#define COMXF_SW_PATCH_VERSION            0u

/* Service IDs */
#define COMXF_SID_GET_VERSION_INFO        0x00u
#define COMXF_SID_INIT                    0x01u
#define COMXF_SID_DEINIT                  0x02u
#define COMXF_SID_TRANSFORMER             0x03u
#define COMXF_SID_INV_TRANSFORMER         0x04u

/* Development errors */
#define COMXF_E_UNINIT                    0x01u
#define COMXF_E_INIT_FAILED               0x02u
#define COMXF_E_PARAM                     0x03u
#define COMXF_E_PARAM_POINTER             0x04u

typedef enum {
    COMXF_BOOLEAN = 0, COMXF_UINT8, COMXF_SINT8, COMXF_UINT16, COMXF_SINT16, COMXF_UINT32, COMXF_SINT32,
    COMXF_UINT64, COMXF_SINT64, COMXF_FLOAT32, COMXF_FLOAT64,
    COMXF_UINT8_N                   /**< byte array, bitSize = 8 * number of bytes, byte aligned */
} ComXf_DataTypeType;

typedef enum {
    COMXF_LITTLE_ENDIAN = 0,
    COMXF_BIG_ENDIAN,
    COMXF_OPAQUE
} ComXf_EndiannessType;

/** Mapping of one primitive element of the data element to its group signal. */
typedef struct {
    uint32               offset;        /**< offsetof() inside the data element, 0 for a primitive */
    ComXf_DataTypeType   type;
    uint32               bitPosition;   /**< relative to the start of the array representation    */
    uint16               bitSize;
    ComXf_EndiannessType endianness;
} ComXf_SignalMappingType;

#define COMXF_MAPPING(structType, member, type, bitPosition, bitSize, endianness) \
    { (uint32)offsetof(structType, member), (type), (bitPosition), (bitSize), (endianness) }

typedef struct {
    const ComXf_SignalMappingType* mappings;
    uint16                         numMappings;
    uint32                         bufferLength;        /**< bytes of the array representation        */
    uint8                          unusedAreasDefault;  /**< value of gaps (ComTxIPduUnusedAreasDefault) */
} ComXf_TransformerConfigType;

typedef struct ComXf_ConfigType_s {
    uint8 dummy;
} ComXf_ConfigType;

void ComXf_Init(const ComXf_ConfigType* config);
void ComXf_DeInit(void);
void ComXf_GetVersionInfo(Std_VersionInfoType* versionInfo);

uint8 ComXf_Serialize(const ComXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                      const void* dataElement);
uint8 ComXf_Deserialize(const ComXf_TransformerConfigType* config, const uint8* buffer, uint32 bufferLength,
                        void* dataElement);

#endif /* COMXF_H */
