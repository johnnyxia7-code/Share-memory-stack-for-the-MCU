/**
 * @file    ComXf.c
 * @brief   COM Based Transformer implementation.
 */
#include <string.h>

#include "ComXf.h"
#include "ComXf_Cfg.h"
#include "Bsw_BitAccess.h"

#if (COMXF_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define COMXF_DET_REPORT(api, err)  (void)Det_ReportError(COMXF_MODULE_ID, 0u, (api), (err))
#else
#define COMXF_DET_REPORT(api, err)
#endif

static boolean ComXf_Initialized = FALSE;

/* C object -> raw value (alignment safe). */
static uint64 ComXf_Load(ComXf_DataTypeType type, const uint8* obj)
{
    uint64 raw = 0u;

    switch (type) {
        case COMXF_BOOLEAN: raw = (obj[0] != 0u) ? (uint64)1u : (uint64)0u;                                   break;
        case COMXF_UINT8:   raw = obj[0];                                                    break;
        case COMXF_SINT8:   raw = (uint64)(sint64)(sint8)obj[0];                             break;
        case COMXF_UINT16:  { uint16 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = v; }          break;
        case COMXF_SINT16:  { sint16 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = (uint64)(sint64)v; } break;
        case COMXF_UINT32:
        case COMXF_FLOAT32: { uint32 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = v; }          break;
        case COMXF_SINT32:  { sint32 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = (uint64)(sint64)v; } break;
        case COMXF_UINT64:
        case COMXF_SINT64:
        case COMXF_FLOAT64: (void)memcpy((uint8*)&raw, obj, sizeof(raw));                             break;
        default:                                                                              break;
    }
    return raw;
}

/* Raw value -> C object, with sign extension for signed types. */
static void ComXf_Store(ComXf_DataTypeType type, uint16 bitSize, uint64 raw, uint8* obj)
{
    switch (type) {
        case COMXF_BOOLEAN: obj[0] = (uint8)((raw != 0u) ? 1u : 0u);                          break;
        case COMXF_UINT8:   obj[0] = (uint8)raw;                                              break;
        case COMXF_SINT8:   obj[0] = (uint8)Bsw_SignExtend(raw, bitSize);                     break;
        case COMXF_UINT16:  { uint16 v = (uint16)raw; (void)memcpy(obj, (const uint8*)&v, sizeof(v)); }     break;
        case COMXF_SINT16:  { sint16 v = (sint16)Bsw_SignExtend(raw, bitSize); (void)memcpy(obj, (const uint8*)&v, sizeof(v)); } break;
        case COMXF_UINT32:
        case COMXF_FLOAT32: { uint32 v = (uint32)raw; (void)memcpy(obj, (const uint8*)&v, sizeof(v)); }     break;
        case COMXF_SINT32:  { sint32 v = (sint32)Bsw_SignExtend(raw, bitSize); (void)memcpy(obj, (const uint8*)&v, sizeof(v)); } break;
        case COMXF_UINT64:
        case COMXF_FLOAT64: (void)memcpy(obj, (const uint8*)&raw, sizeof(raw));                             break;
        case COMXF_SINT64:  { sint64 v = Bsw_SignExtend(raw, bitSize); (void)memcpy(obj, (const uint8*)&v, sizeof(v)); } break;
        default:                                                                              break;
    }
}

static boolean ComXf_MappingValid(const ComXf_SignalMappingType* m, uint32 bufferLength)
{
    boolean retVal;

    if (m->bitSize == 0u) {
        retVal = FALSE;
    } else if (m->type == COMXF_UINT8_N) {
        if (((m->bitSize & 7u) != 0u) || ((m->bitPosition & 7u) != 0u)) {
            retVal = FALSE;
        } else {
            retVal = (boolean)(((m->bitPosition + m->bitSize) >> 3) <= bufferLength);
        }
    } else if (m->bitSize > 64u) {
        retVal = FALSE;
    } else {
        retVal = (boolean)(Bsw_LastByteOf(m->bitPosition, m->bitSize,
                                        (boolean)(m->endianness == COMXF_BIG_ENDIAN)) < bufferLength);
    }

    return retVal;
}

static boolean ComXf_EntryOk(boolean pointersValid, uint8 apiId)
{
    boolean retVal;

    if (ComXf_Initialized == FALSE) {
        COMXF_DET_REPORT(apiId, COMXF_E_UNINIT);
        retVal = FALSE;
    } else if (pointersValid == FALSE) {
        COMXF_DET_REPORT(apiId, COMXF_E_PARAM_POINTER);
        retVal = FALSE;
    } else {
        (void)apiId;
        retVal = TRUE;
    }

    return retVal;
}

void ComXf_Init(const ComXf_ConfigType* config)
{
    (void)config;
    ComXf_Initialized = TRUE;
}

void ComXf_DeInit(void)
{
    ComXf_Initialized = FALSE;
}

void ComXf_GetVersionInfo(Std_VersionInfoType* versionInfo)
{
    if (versionInfo == NULL_PTR) {
        COMXF_DET_REPORT(COMXF_SID_GET_VERSION_INFO, COMXF_E_PARAM_POINTER);
    } else {
        versionInfo->vendorID         = COMXF_VENDOR_ID;
        versionInfo->moduleID         = COMXF_MODULE_ID;
        versionInfo->sw_major_version = COMXF_SW_MAJOR_VERSION;
        versionInfo->sw_minor_version = COMXF_SW_MINOR_VERSION;
        versionInfo->sw_patch_version = COMXF_SW_PATCH_VERSION;
    }
}

uint8 ComXf_Serialize(const ComXf_TransformerConfigType* config, uint8* buffer, uint32* bufferLength,
                      const void* dataElement)
{
    uint8 retVal;
    boolean retDone = FALSE;
    const uint8* obj = (const uint8*)dataElement;
    uint16       i;

    if (ComXf_EntryOk((boolean)((config != NULL_PTR) && (buffer != NULL_PTR) && (bufferLength != NULL_PTR) &&
                                (dataElement != NULL_PTR)), COMXF_SID_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else {
        for (i = 0u; (retDone == FALSE) && (i < config->numMappings); i++) {
            if (ComXf_MappingValid(&config->mappings[i], config->bufferLength) == FALSE) {
                COMXF_DET_REPORT(COMXF_SID_TRANSFORMER, COMXF_E_PARAM);
                retVal = E_SER_GENERIC_ERROR;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            /* Gaps and the areas reserved for further transformers get the default
             * pattern of the I-PDU (SWS_ComXf_00036, SWS_ComXf_00037).               */
            (void)memset(buffer, (int)config->unusedAreasDefault, (size_t)config->bufferLength);

            for (i = 0u; i < config->numMappings; i++) {
                const ComXf_SignalMappingType* m = &config->mappings[i];

                if (m->type == COMXF_UINT8_N) {
                    (void)memcpy(&buffer[m->bitPosition >> 3], &obj[m->offset], (size_t)(m->bitSize >> 3));
                } else {
                    Bsw_WriteBits(buffer, m->bitPosition, m->bitSize, (boolean)(m->endianness == COMXF_BIG_ENDIAN),
                                  ComXf_Load(m->type, &obj[m->offset]) & Bsw_MaskOf(m->bitSize));
                }
            }
            *bufferLength = config->bufferLength;
            retVal = E_OK;
        }
    }

    return retVal;
}

uint8 ComXf_Deserialize(const ComXf_TransformerConfigType* config, const uint8* buffer, uint32 bufferLength,
                        void* dataElement)
{
    uint8 retVal;
    boolean retDone = FALSE;
    uint8* obj = (uint8*)dataElement;
    uint16 i;

    if ((buffer == NULL_PTR) && (bufferLength == 0u)) {
        retVal = E_NO_DATA;                               /* nothing received: output untouched */
    } else if (ComXf_EntryOk((boolean)((config != NULL_PTR) && (buffer != NULL_PTR) && (dataElement != NULL_PTR)),
                      COMXF_SID_INV_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else {
        /* Larger representations are accepted, the tail is ignored (SWS_ComXf_00013). */
        if (bufferLength < config->bufferLength) {
            retVal = E_SER_GENERIC_ERROR;
        } else {
            for (i = 0u; (retDone == FALSE) && (i < config->numMappings); i++) {
                if (ComXf_MappingValid(&config->mappings[i], config->bufferLength) == FALSE) {
                    COMXF_DET_REPORT(COMXF_SID_INV_TRANSFORMER, COMXF_E_PARAM);
                    retVal = E_SER_GENERIC_ERROR;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                for (i = 0u; i < config->numMappings; i++) {
                    const ComXf_SignalMappingType* m = &config->mappings[i];

                    if (m->type == COMXF_UINT8_N) {
                        (void)memcpy(&obj[m->offset], &buffer[m->bitPosition >> 3], (size_t)(m->bitSize >> 3));
                    } else {
                        ComXf_Store(m->type, m->bitSize,
                                    Bsw_ReadBits(buffer, m->bitPosition, m->bitSize,
                                                 (boolean)(m->endianness == COMXF_BIG_ENDIAN)),
                                    &obj[m->offset]);
                    }
                }
                retVal = E_OK;
            }
        }
    }

    return retVal;
}
