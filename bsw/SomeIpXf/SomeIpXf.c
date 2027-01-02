/**
 * @file    SomeIpXf.c
 * @brief   SOME/IP Transformer: table driven serializer and deserializer.
 *
 * The type descriptors are walked depth-first with an explicit stack of
 * SOMEIPXF_MAX_NESTING + 1 frames instead of recursion, so the memory needed
 * is fixed; data types that are nested deeper are rejected.
 */
#include <string.h>

#include "SomeIpXf.h"
#include "SomeIpXf_Cfg.h"

#if (SOMEIPXF_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define SOMEIPXF_DET_REPORT(api, err)   (void)Det_ReportError(SOMEIPXF_MODULE_ID, 0u, (api), (err))
#else
#define SOMEIPXF_DET_REPORT(api, err)
#endif

#ifndef SOMEIPXF_MAX_NESTING
#define SOMEIPXF_MAX_NESTING            8u
#endif

/* Header layout (offsets inside the transformer buffer) */
#define SOMEIPXF_HDR_CLIENT_ID          0u
#define SOMEIPXF_HDR_SESSION_ID         2u
#define SOMEIPXF_HDR_PROTOCOL_VERSION   4u
#define SOMEIPXF_HDR_INTERFACE_VERSION  5u
#define SOMEIPXF_HDR_MESSAGE_TYPE       6u
#define SOMEIPXF_HDR_RETURN_CODE        7u

const SomeIpXf_TypeType SomeIpXf_Type_boolean = { SOMEIPXF_BOOLEAN, 1u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_uint8   = { SOMEIPXF_UINT8,   1u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_sint8   = { SOMEIPXF_SINT8,   1u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_uint16  = { SOMEIPXF_UINT16,  2u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_sint16  = { SOMEIPXF_SINT16,  2u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_uint32  = { SOMEIPXF_UINT32,  4u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_sint32  = { SOMEIPXF_SINT32,  4u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_uint64  = { SOMEIPXF_UINT64,  8u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_sint64  = { SOMEIPXF_SINT64,  8u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_float32 = { SOMEIPXF_FLOAT32, 4u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };
const SomeIpXf_TypeType SomeIpXf_Type_float64 = { SOMEIPXF_FLOAT64, 8u, 0u, NULL_PTR, 0u, NULL_PTR, 0u, 0u, 0u, 0u, 0u };

static boolean SomeIpXf_Initialized = FALSE;

/* ------------------------------------------------------------------------- */
/* Byte stream writer / reader                                                */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint8*  buf;
    uint32  size;           /* capacity of buf                               */
    uint32  pos;
    uint8   pendingAlign;   /* alignment to apply before the next element    */
    boolean bigEndian;
    boolean ok;
} SomeIpXf_WriterType;

typedef struct {
    const uint8* buf;
    uint32  limit;          /* end of the region that may be read            */
    uint32  pos;
    uint8   pendingAlign;
    boolean bigEndian;
    boolean ok;
} SomeIpXf_ReaderType;

static void SomeIpXf_PutRaw(uint8* dst, uint64 value, uint8 numBytes, boolean bigEndian)
{
    uint8 i;

    for (i = 0u; i < numBytes; i++) {
        uint8 shift = (uint8)(8u * ((bigEndian == TRUE) ? (uint8)(numBytes - 1u - i) : i));
        dst[i] = (uint8)(value >> shift);
    }
}

static uint64 SomeIpXf_GetRaw(const uint8* src, uint8 numBytes, boolean bigEndian)
{
    uint64 value = 0u;
    uint8  i;

    for (i = 0u; i < numBytes; i++) {
        uint8 shift = (uint8)(8u * ((bigEndian == TRUE) ? (uint8)(numBytes - 1u - i) : i));
        value |= ((uint64)src[i]) << shift;
    }
    return value;
}

/* Inserts the padding requested by a preceding variable length element. */
static void SomeIpXf_WriterAlign(SomeIpXf_WriterType* w)
{
    if (w->pendingAlign > 1u) {
        while ((w->ok == TRUE) && ((w->pos % w->pendingAlign) != 0u)) {
            if (w->pos < w->size) {
                w->buf[w->pos] = 0u;
                w->pos++;
            } else {
                w->ok = FALSE;
            }
        }
    }
    w->pendingAlign = 0u;
}

static void SomeIpXf_WriterPut(SomeIpXf_WriterType* w, uint64 value, uint8 numBytes)
{
    SomeIpXf_WriterAlign(w);
    if ((w->ok == FALSE) || ((w->size - w->pos) < numBytes)) {
        w->ok = FALSE;
    } else {
        SomeIpXf_PutRaw(&w->buf[w->pos], value, numBytes, w->bigEndian);
        w->pos += numBytes;
    }
}

/* Back-patches a length field; fails if the value does not fit into it. */
static void SomeIpXf_WriterPatchLength(SomeIpXf_WriterType* w, uint32 fieldPos, uint32 length, uint8 numBytes)
{
    if (w->ok == FALSE) {
        /* nothing to do */
    } else if (((numBytes == 1u) && (length > 0xFFu)) || ((numBytes == 2u) && (length > 0xFFFFu))) {
        w->ok = FALSE;
    } else {
        SomeIpXf_PutRaw(&w->buf[fieldPos], length, numBytes, w->bigEndian);
    }
}

static void SomeIpXf_ReaderAlign(SomeIpXf_ReaderType* r)
{
    if (r->pendingAlign > 1u) {
        uint32 rest = r->pos % r->pendingAlign;

        if (rest != 0u) {
            uint32 skip = (uint32)r->pendingAlign - rest;

            if ((r->limit - r->pos) < skip) {
                r->ok = FALSE;
            } else {
                r->pos += skip;
            }
        }
    }
    r->pendingAlign = 0u;
}

static uint64 SomeIpXf_ReaderGet(SomeIpXf_ReaderType* r, uint8 numBytes)
{
    uint64 retVal;

    SomeIpXf_ReaderAlign(r);
    if ((r->ok == FALSE) || ((r->limit - r->pos) < numBytes)) {
        r->ok = FALSE;
        retVal = 0u;
    } else {
        uint64 value;

        value = SomeIpXf_GetRaw(&r->buf[r->pos], numBytes, r->bigEndian);
        r->pos += numBytes;
        retVal = value;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Basic types                                                                */
/* ------------------------------------------------------------------------- */

static uint8 SomeIpXf_BasicSize(SomeIpXf_TypeKindType kind)
{
    uint8 size;

    switch (kind) {
        case SOMEIPXF_BOOLEAN: case SOMEIPXF_UINT8: case SOMEIPXF_SINT8:     size = 1u; break;
        case SOMEIPXF_UINT16:  case SOMEIPXF_SINT16:                         size = 2u; break;
        case SOMEIPXF_UINT32:  case SOMEIPXF_SINT32: case SOMEIPXF_FLOAT32:  size = 4u; break;
        case SOMEIPXF_UINT64:  case SOMEIPXF_SINT64: case SOMEIPXF_FLOAT64:  size = 8u; break;
        default:                                                             size = 0u; break;
    }
    return size;
}

/* Reads a basic value from its C object (alignment safe). */
static uint64 SomeIpXf_LoadBasic(SomeIpXf_TypeKindType kind, const uint8* obj)
{
    uint64 raw = 0u;

    switch (SomeIpXf_BasicSize(kind)) {
        case 1u: raw = (kind == SOMEIPXF_BOOLEAN) ? (uint64)((obj[0] != 0u) ? 1u : 0u) : (uint64)obj[0]; break;
        case 2u: { uint16 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = v; } break;
        case 4u: { uint32 v; (void)memcpy((uint8*)&v, obj, sizeof(v)); raw = v; } break;
        case 8u: (void)memcpy((uint8*)&raw, obj, sizeof(raw)); break;
        default: break;
    }
    return raw;
}

static void SomeIpXf_StoreBasic(SomeIpXf_TypeKindType kind, uint8* obj, uint64 raw)
{
    switch (SomeIpXf_BasicSize(kind)) {
        case 1u: obj[0] = (kind == SOMEIPXF_BOOLEAN) ? (uint8)((raw != 0u) ? 1u : 0u) : (uint8)raw; break;
        case 2u: { uint16 v = (uint16)raw; (void)memcpy(obj, (const uint8*)&v, sizeof(v)); } break;
        case 4u: { uint32 v = (uint32)raw; (void)memcpy(obj, (const uint8*)&v, sizeof(v)); } break;
        case 8u: (void)memcpy(obj, (const uint8*)&raw, sizeof(raw)); break;
        default: break;
    }
}

/* Size indicator of a variable size array in its C representation. */
static uint32 SomeIpXf_LoadSize(const SomeIpXf_TypeType* type, const uint8* obj)
{
    uint32 count = 0u;

    switch (type->sizeBytes) {
        case 1u: count = obj[type->sizeOffset]; break;
        case 2u: { uint16 v; (void)memcpy((uint8*)&v, &obj[type->sizeOffset], sizeof(v)); count = v; } break;
        case 4u: (void)memcpy((uint8*)&count, &obj[type->sizeOffset], sizeof(count)); break;
        default: break;
    }
    return count;
}

static void SomeIpXf_StoreSize(const SomeIpXf_TypeType* type, uint8* obj, uint32 count)
{
    switch (type->sizeBytes) {
        case 1u: obj[type->sizeOffset] = (uint8)count; break;
        case 2u: { uint16 v = (uint16)count; (void)memcpy(&obj[type->sizeOffset], (const uint8*)&v, sizeof(v)); } break;
        case 4u: (void)memcpy(&obj[type->sizeOffset], (const uint8*)&count, sizeof(count)); break;
        default: break;
    }
}

static boolean SomeIpXf_LengthFieldValid(uint8 numBytes)
{
    return (boolean)((numBytes == 0u) || (numBytes == 1u) || (numBytes == 2u) || (numBytes == 4u));
}

/* ------------------------------------------------------------------------- */
/* Traversal of a data type                                                   */
/* ------------------------------------------------------------------------- */

/* Structures and arrays are walked depth-first in declaration order without
 * recursion: every open structure or array has one entry on a stack of
 * SOMEIPXF_MAX_NESTING + 1 frames, so the memory needed is fixed.            */
typedef struct {
    const SomeIpXf_TypeType* type;
    const uint8* obj;           /* serialization: object that is read          */
    uint8*       target;        /* deserialization: object that is written     */
    uint32       index;         /* next member / element                       */
    uint32       count;         /* members / elements to process (capacity of a variable size array when reading) */
    uint32       mark;          /* writer: position of the length field; reader: end of the delimited area */
    uint32       start;         /* writer: first byte behind the length field; reader: limit to restore     */
    uint8        lengthField;   /* size of the length field in bytes, 0 = none */
} SomeIpXf_FrameType;

static boolean SomeIpXf_IsContainer(SomeIpXf_TypeKindType kind)
{
    return (boolean)((kind == SOMEIPXF_STRUCT) || (kind == SOMEIPXF_ARRAY) || (kind == SOMEIPXF_DYNAMIC_ARRAY));
}

/* Type of member / element `index` of a structure or array and its offset in the C object. */
static const SomeIpXf_TypeType* SomeIpXf_Child(const SomeIpXf_TypeType* type, uint32 index, uint32* offset)
{
    const SomeIpXf_TypeType* child;

    if (type->kind == SOMEIPXF_STRUCT) {
        child   = type->members[index].type;
        *offset = type->members[index].offset;
    } else if (type->kind == SOMEIPXF_ARRAY) {
        child   = type->element;
        *offset = index * type->element->size;
    } else {
        child   = type->element;
        *offset = type->dataOffset + (index * type->element->size);
    }
    return child;
}

/* ------------------------------------------------------------------------- */
/* Serialization                                                              */
/* ------------------------------------------------------------------------- */

/* Starts a structure or array: writes the place holder of its length field. */
static void SomeIpXf_WriteOpen(SomeIpXf_WriterType* w, SomeIpXf_FrameType* frame)
{
    const SomeIpXf_TypeType* type = frame->type;

    frame->index       = 0u;
    frame->count       = 0u;
    frame->mark        = 0u;
    frame->lengthField = type->lengthFieldSize;
    if (type->kind == SOMEIPXF_DYNAMIC_ARRAY) {
        const uint32 count = SomeIpXf_LoadSize(type, frame->obj);

        if (frame->lengthField == 0u) {
            frame->lengthField = 4u;
        }
        if ((type->element == NULL_PTR) || (count > type->numElements)) {
            w->ok = FALSE;
        } else {
            frame->count = count;
        }
    } else if (type->kind == SOMEIPXF_STRUCT) {
        frame->count = type->numMembers;
    } else if (type->element != NULL_PTR) {
        frame->count = type->numElements;
    } else {
        w->ok = FALSE;
    }
    if ((w->ok == TRUE) && (frame->lengthField > 0u)) {
        SomeIpXf_WriterAlign(w);
        frame->mark = w->pos;
        SomeIpXf_WriterPut(w, 0u, frame->lengthField);
    }
    frame->start = w->pos;
}

/* Finishes a structure or array: fills in its length field. */
static void SomeIpXf_WriteClose(SomeIpXf_WriterType* w, const SomeIpXf_FrameType* frame)
{
    if (frame->lengthField > 0u) {
        SomeIpXf_WriterPatchLength(w, frame->mark, w->pos - frame->start, frame->lengthField);
    }
    if (frame->type->kind == SOMEIPXF_DYNAMIC_ARRAY) {
        /* Padding is only emitted if further data follows (SWS_SomeIpXf_00259). */
        w->pendingAlign = frame->type->alignment;
    }
}

static void SomeIpXf_Serialize(SomeIpXf_WriterType* w, const SomeIpXf_TypeType* rootType, const uint8* rootObj)
{
    SomeIpXf_FrameType       stack[SOMEIPXF_MAX_NESTING + 1u];
    const SomeIpXf_TypeType* type    = rootType;    /* element that is processed next */
    const uint8*             obj     = rootObj;
    boolean                  pending = TRUE;
    uint8                    depth   = 0u;          /* open structures and arrays = nesting level of `type` */

    while ((w->ok == TRUE) && ((pending == TRUE) || (depth > 0u))) {
        if (pending == TRUE) {
            pending = FALSE;
            if ((type == NULL_PTR) || (depth > SOMEIPXF_MAX_NESTING) ||
                (SomeIpXf_LengthFieldValid(type->lengthFieldSize) == FALSE)) {
                w->ok = FALSE;
            } else if (SomeIpXf_IsContainer(type->kind) == TRUE) {
                stack[depth].type   = type;
                stack[depth].obj    = obj;
                stack[depth].target = NULL_PTR;
                SomeIpXf_WriteOpen(w, &stack[depth]);
                depth++;
            } else {
                SomeIpXf_WriterPut(w, SomeIpXf_LoadBasic(type->kind, obj), SomeIpXf_BasicSize(type->kind));
            }
        } else {
            SomeIpXf_FrameType* frame = &stack[depth - 1u];

            if (frame->index < frame->count) {
                uint32 offset = 0u;

                type = SomeIpXf_Child(frame->type, frame->index, &offset);
                obj  = &frame->obj[offset];
                frame->index++;
                pending = TRUE;
            } else {
                SomeIpXf_WriteClose(w, frame);
                depth--;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Deserialization                                                            */
/* ------------------------------------------------------------------------- */

/* Starts a structure or array: reads its length field and limits the reader to that area. */
static void SomeIpXf_ReadOpen(SomeIpXf_ReaderType* r, SomeIpXf_FrameType* frame)
{
    const SomeIpXf_TypeType* type = frame->type;

    frame->index       = 0u;
    frame->count       = 0u;
    frame->start       = r->limit;
    frame->mark        = r->limit;
    frame->lengthField = type->lengthFieldSize;
    if (type->kind == SOMEIPXF_DYNAMIC_ARRAY) {
        if (frame->lengthField == 0u) {
            frame->lengthField = 4u;
        }
        if (type->element == NULL_PTR) {
            r->ok = FALSE;
        }
    }
    if ((r->ok == TRUE) && (frame->lengthField > 0u)) {
        const uint32 length = (uint32)SomeIpXf_ReaderGet(r, frame->lengthField);

        if ((r->ok == FALSE) || ((r->limit - r->pos) < length)) {
            r->ok = FALSE;
        } else {
            frame->mark = r->pos + length;
            r->limit    = frame->mark;
        }
    }
    if (r->ok == TRUE) {
        if (type->kind == SOMEIPXF_STRUCT) {
            frame->count = type->numMembers;
        } else if (type->element != NULL_PTR) {
            frame->count = type->numElements;       /* variable size array: its capacity */
        } else {
            r->ok = FALSE;
        }
    }
}

/* TRUE while a structure or array has a further member / element to read. */
static boolean SomeIpXf_ReadMore(const SomeIpXf_ReaderType* r, const SomeIpXf_FrameType* frame)
{
    boolean more = (boolean)(frame->index < frame->count);

    if ((more == TRUE) && (frame->type->kind == SOMEIPXF_DYNAMIC_ARRAY)) {
        more = (boolean)(r->pos < frame->mark);     /* as many elements as the length field covers */
    }
    return more;
}

/* Finishes a structure or array: skips what this version does not know and restores the limit. */
static void SomeIpXf_ReadClose(SomeIpXf_ReaderType* r, const SomeIpXf_FrameType* frame)
{
    if (frame->type->kind == SOMEIPXF_DYNAMIC_ARRAY) {
        r->pos = frame->mark;                       /* elements beyond the capacity are skipped (SWS_SomeIpXf_00223) */
        SomeIpXf_StoreSize(frame->type, frame->target, frame->index);
        r->pendingAlign = frame->type->alignment;
    } else if (frame->lengthField > 0u) {
        r->pos = frame->mark;                       /* skip members this version does not know (SWS_SomeIpXf_00219) */
    } else {
        /* no length field: the data ends with the last member */
    }
    r->limit = frame->start;
}

static void SomeIpXf_Deserialize(SomeIpXf_ReaderType* r, const SomeIpXf_TypeType* rootType, uint8* rootObj)
{
    SomeIpXf_FrameType       stack[SOMEIPXF_MAX_NESTING + 1u];
    const SomeIpXf_TypeType* type    = rootType;    /* element that is processed next */
    uint8*                   obj     = rootObj;
    boolean                  pending = TRUE;
    uint8                    depth   = 0u;          /* open structures and arrays = nesting level of `type` */

    while ((r->ok == TRUE) && ((pending == TRUE) || (depth > 0u))) {
        if (pending == TRUE) {
            pending = FALSE;
            if ((type == NULL_PTR) || (depth > SOMEIPXF_MAX_NESTING) ||
                (SomeIpXf_LengthFieldValid(type->lengthFieldSize) == FALSE)) {
                r->ok = FALSE;
            } else if (SomeIpXf_IsContainer(type->kind) == TRUE) {
                stack[depth].type   = type;
                stack[depth].obj    = obj;
                stack[depth].target = obj;
                SomeIpXf_ReadOpen(r, &stack[depth]);
                depth++;
            } else {
                const uint64 raw = SomeIpXf_ReaderGet(r, SomeIpXf_BasicSize(type->kind));

                if (r->ok == TRUE) {
                    SomeIpXf_StoreBasic(type->kind, obj, raw);
                }
            }
        } else {
            SomeIpXf_FrameType* frame = &stack[depth - 1u];

            if (SomeIpXf_ReadMore(r, frame) == TRUE) {
                uint32 offset = 0u;

                type = SomeIpXf_Child(frame->type, frame->index, &offset);
                obj  = &frame->target[offset];
                frame->index++;
                pending = TRUE;
            } else {
                SomeIpXf_ReadClose(r, frame);
                depth--;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Header handling                                                            */
/* ------------------------------------------------------------------------- */

static void SomeIpXf_WriteHeader(uint8* buffer, uint16 clientId, uint16 sessionId, uint8 interfaceVersion,
                                 uint8 messageType, uint8 returnCode)
{
    buffer[SOMEIPXF_HDR_CLIENT_ID]              = (uint8)(clientId >> 8);
    buffer[SOMEIPXF_HDR_CLIENT_ID + 1u]         = (uint8)clientId;
    buffer[SOMEIPXF_HDR_SESSION_ID]             = (uint8)(sessionId >> 8);
    buffer[SOMEIPXF_HDR_SESSION_ID + 1u]        = (uint8)sessionId;
    buffer[SOMEIPXF_HDR_PROTOCOL_VERSION]       = SOMEIPXF_PROTOCOL_VERSION;
    buffer[SOMEIPXF_HDR_INTERFACE_VERSION]      = interfaceVersion;
    buffer[SOMEIPXF_HDR_MESSAGE_TYPE]           = messageType;
    buffer[SOMEIPXF_HDR_RETURN_CODE]            = returnCode;
}

/* Checks length, protocol and interface version of a received message. */
static uint8 SomeIpXf_CheckHeader(const uint8* buffer, uint32 bufferLength, uint8 interfaceVersion)
{
    uint8 retVal;

    if (bufferLength < SOMEIPXF_HEADER_LENGTH) {
        retVal = E_SER_MALFORMED_MESSAGE;
    } else if (buffer[SOMEIPXF_HDR_PROTOCOL_VERSION] != SOMEIPXF_PROTOCOL_VERSION) {
        retVal = E_SER_WRONG_PROTOCOL_VERSION;
    } else if (buffer[SOMEIPXF_HDR_INTERFACE_VERSION] != interfaceVersion) {
        retVal = E_SER_WRONG_INTERFACE_VERSION;
    } else {
        retVal = E_OK;
    }

    return retVal;
}

static void SomeIpXf_ReadTransactionHandle(const uint8* buffer, Rte_Cs_TransactionHandleType* handle)
{
    handle->clientId        = (uint16)(((uint16)buffer[SOMEIPXF_HDR_CLIENT_ID] << 8) |
                                       buffer[SOMEIPXF_HDR_CLIENT_ID + 1u]);
    handle->sequenceCounter = (uint16)(((uint16)buffer[SOMEIPXF_HDR_SESSION_ID] << 8) |
                                       buffer[SOMEIPXF_HDR_SESSION_ID + 1u]);
}

/* Common entry check of the transformer functions. */
static boolean SomeIpXf_EntryOk(boolean pointersValid, uint8 apiId)
{
    boolean retVal;

    if (SomeIpXf_Initialized == FALSE) {
        SOMEIPXF_DET_REPORT(apiId, SOMEIPXF_E_UNINIT);
        retVal = FALSE;
    } else if (pointersValid == FALSE) {
        SOMEIPXF_DET_REPORT(apiId, SOMEIPXF_E_PARAM_POINTER);
        retVal = FALSE;
    } else {
        (void)apiId;
        retVal = TRUE;
    }

    return retVal;
}

/* Serializes a list of arguments behind the header and reports the used length. */
static uint8 SomeIpXf_SerializeArgs(uint8* buffer, uint32 bufferSize, uint32* bufferLength,
                                    SomeIpXf_ByteOrderType byteOrder, const SomeIpXf_TypeType* const* types,
                                    const void* const* args, uint8 numArgs)
{
    uint8 retVal;
    SomeIpXf_WriterType w;
    uint8               i;

    w.buf          = buffer;
    w.size         = bufferSize;
    w.pos          = SOMEIPXF_HEADER_LENGTH;
    w.pendingAlign = 0u;
    w.bigEndian    = (boolean)(byteOrder == SOMEIPXF_BIG_ENDIAN);
    w.ok           = (boolean)(bufferSize >= SOMEIPXF_HEADER_LENGTH);

    for (i = 0u; i < numArgs; i++) {
        if ((types == NULL_PTR) || (args == NULL_PTR) || (args[i] == NULL_PTR)) {
            w.ok = FALSE;
        } else {
            SomeIpXf_Serialize(&w, types[i], (const uint8*)args[i]);
        }
    }
    if (w.ok == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else {
        *bufferLength = w.pos;
        retVal = E_OK;
    }

    return retVal;
}

static uint8 SomeIpXf_DeserializeArgs(const uint8* buffer, uint32 bufferLength, SomeIpXf_ByteOrderType byteOrder,
                                      const SomeIpXf_TypeType* const* types, void* const* args, uint8 numArgs)
{
    uint8 retVal;
    boolean retDone = FALSE;
    SomeIpXf_ReaderType r;
    uint8               i;

    r.buf          = buffer;
    r.limit        = bufferLength;
    r.pos          = SOMEIPXF_HEADER_LENGTH;
    r.pendingAlign = 0u;
    r.bigEndian    = (boolean)(byteOrder == SOMEIPXF_BIG_ENDIAN);
    r.ok           = TRUE;

    for (i = 0u; (retDone == FALSE) && (i < numArgs); i++) {
        if ((types == NULL_PTR) || (args == NULL_PTR) || (args[i] == NULL_PTR)) {
            retVal = E_SER_GENERIC_ERROR;
            retDone = TRUE;
        } else {
            SomeIpXf_Deserialize(&r, types[i], (uint8*)args[i]);
        }
    }
    if (retDone == FALSE) {
        /* Data behind the known arguments is ignored (SWS_SomeIpXf_00016, 00169). */
        retVal = (r.ok == TRUE) ? (uint8)E_OK : (uint8)E_SER_MALFORMED_MESSAGE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Module API                                                                 */
/* ------------------------------------------------------------------------- */

void SomeIpXf_Init(const SomeIpXf_ConfigType* config)
{
    if ((config != NULL_PTR) && (config->numSrTransformers > 0u) && (config->srTransformers == NULL_PTR)) {
        SOMEIPXF_DET_REPORT(SOMEIPXF_SID_INIT, SOMEIPXF_E_INIT_FAILED);
        SomeIpXf_Initialized = FALSE;
    } else {
        if (config != NULL_PTR) {
            uint16 i;

            for (i = 0u; i < config->numSrTransformers; i++) {
                if ((config->srTransformers[i] != NULL_PTR) && (config->srTransformers[i]->sessionCounter != NULL_PTR)) {
                    *config->srTransformers[i]->sessionCounter = 1u;        /* SWS_SomeIpXf_00213 */
                }
            }
        }
        SomeIpXf_Initialized = TRUE;
    }
}

void SomeIpXf_DeInit(void)
{
    SomeIpXf_Initialized = FALSE;
}

void SomeIpXf_GetVersionInfo(Std_VersionInfoType* versionInfo)
{
    if (versionInfo == NULL_PTR) {
        SOMEIPXF_DET_REPORT(SOMEIPXF_SID_GET_VERSION_INFO, SOMEIPXF_E_PARAM_POINTER);
    } else {
        versionInfo->vendorID         = SOMEIPXF_VENDOR_ID;
        versionInfo->moduleID         = SOMEIPXF_MODULE_ID;
        versionInfo->sw_major_version = SOMEIPXF_SW_MAJOR_VERSION;
        versionInfo->sw_minor_version = SOMEIPXF_SW_MINOR_VERSION;
        versionInfo->sw_patch_version = SOMEIPXF_SW_PATCH_VERSION;
    }
}

Std_ReturnType SomeIpXf_ExtractProtocolHeaderFields(const uint8* buffer, uint32 bufferLength,
                                                    Std_MessageTypeType* messageType,
                                                    Std_MessageResultType* messageResult)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8 type;

    if ((buffer == NULL_PTR) || (messageType == NULL_PTR) || (messageResult == NULL_PTR)) {
        SOMEIPXF_DET_REPORT(SOMEIPXF_SID_EXTRACT_HEADER_FIELDS, SOMEIPXF_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if ((bufferLength < SOMEIPXF_HEADER_LENGTH) ||                                  /* SWS_SomeIpXf_00297 */
        (buffer[SOMEIPXF_HDR_PROTOCOL_VERSION] != SOMEIPXF_PROTOCOL_VERSION)) {
        /* SWS_SomeIpXf_00298 */
        retVal = E_NOT_OK;
    } else {
        type = buffer[SOMEIPXF_HDR_MESSAGE_TYPE];
        if (type == SOMEIPXF_MESSAGE_TYPE_REQUEST) {
            *messageType = STD_MESSAGETYPE_REQUEST;
        } else if ((type == SOMEIPXF_MESSAGE_TYPE_RESPONSE) || (type == SOMEIPXF_MESSAGE_TYPE_ERROR)) {
            *messageType = STD_MESSAGETYPE_RESPONSE;
        } else {
            retVal = E_NOT_OK;                                                            /* SWS_SomeIpXf_00299 */
            retDone = TRUE;
        }
        if (retDone == FALSE) {
            *messageResult = ((type == SOMEIPXF_MESSAGE_TYPE_ERROR) || (buffer[SOMEIPXF_HDR_RETURN_CODE] != 0u))
                                 ? (Std_MessageResultType)STD_MESSAGERESULT_ERROR
                                 : (Std_MessageResultType)STD_MESSAGERESULT_OK;
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Sender/receiver                                                            */
/* ------------------------------------------------------------------------- */

uint8 SomeIpXf_SR_Serialize(const SomeIpXf_SRConfigType* config, uint8* buffer, uint32* bufferLength,
                            const void* dataElement)
{
    uint8 retVal;
    const void* args[1];
    uint16      session = 0u;
    uint8       result;

    if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (buffer != NULL_PTR) && (bufferLength != NULL_PTR)),
                         SOMEIPXF_SID_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else if ((config->dataType != NULL_PTR) && (dataElement == NULL_PTR)) {
        SOMEIPXF_DET_REPORT(SOMEIPXF_SID_TRANSFORMER, SOMEIPXF_E_PARAM_POINTER);
        retVal = E_SER_GENERIC_ERROR;
    } else {
        args[0] = dataElement;
        result  = SomeIpXf_SerializeArgs(buffer, config->bufferSize, bufferLength, config->byteOrder,
                                         &config->dataType, args, (config->dataType != NULL_PTR) ? 1u : 0u);
        if (result != E_OK) {
            retVal = result;
        } else {
            if (config->sessionCounter != NULL_PTR) {
                session = *config->sessionCounter;
                /* SWS_SomeIpXf_00214 / 00215: increment, roll over from 0xFFFF to 1. */
                *config->sessionCounter = (session == 0xFFFFu) ? 1u : (uint16)(session + 1u);
            }
            SomeIpXf_WriteHeader(buffer, 0u, session, config->interfaceVersion, config->messageType, E_OK);
            retVal = E_OK;
        }
    }

    return retVal;
}

uint8 SomeIpXf_SR_Deserialize(const SomeIpXf_SRConfigType* config, const uint8* buffer, uint32 bufferLength,
                              void* dataElement)
{
    uint8 retVal;
    void* args[1];
    uint8 result;

    if ((buffer == NULL_PTR) && (bufferLength == 0u)) {
        retVal = E_NO_DATA;                                               /* SWS_SomeIpXf_00264 */
    } else if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (buffer != NULL_PTR)),
                         SOMEIPXF_SID_INV_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else if ((config->dataType != NULL_PTR) && (dataElement == NULL_PTR)) {
        SOMEIPXF_DET_REPORT(SOMEIPXF_SID_INV_TRANSFORMER, SOMEIPXF_E_PARAM_POINTER);
        retVal = E_SER_GENERIC_ERROR;
    } else {
        result = SomeIpXf_CheckHeader(buffer, bufferLength, config->interfaceVersion);
        if (result != E_OK) {
            retVal = result;
        } else if (buffer[SOMEIPXF_HDR_MESSAGE_TYPE] != config->messageType) {
            retVal = E_SER_WRONG_MESSAGE_TYPE;
        } else {
            args[0] = dataElement;
            retVal = SomeIpXf_DeserializeArgs(buffer, bufferLength, config->byteOrder, &config->dataType, args,
                                            (config->dataType != NULL_PTR) ? 1u : 0u);
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Client/server                                                              */
/* ------------------------------------------------------------------------- */

uint8 SomeIpXf_CS_SerializeRequest(const SomeIpXf_CSConfigType* config,
                                   const Rte_Cs_TransactionHandleType* TransactionHandle,
                                   uint8* buffer, uint32* bufferLength, const void* const* args)
{
    uint8 retVal;

    if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (TransactionHandle != NULL_PTR) &&
                                   (buffer != NULL_PTR) && (bufferLength != NULL_PTR)),
                         SOMEIPXF_SID_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else {
        uint8 result;

        result = SomeIpXf_SerializeArgs(buffer, config->bufferSize, bufferLength, config->byteOrder,
                                        config->requestArgs, args, config->numRequestArgs);
        if (result == E_OK) {
            SomeIpXf_WriteHeader(buffer, TransactionHandle->clientId, TransactionHandle->sequenceCounter,
                                 config->interfaceVersion, SOMEIPXF_MESSAGE_TYPE_REQUEST, E_OK);   /* SWS_SomeIpXf_00106 */
        }
        retVal = result;
    }

    return retVal;
}

uint8 SomeIpXf_CS_DeserializeRequest(const SomeIpXf_CSConfigType* config,
                                     Rte_Cs_TransactionHandleType* TransactionHandle,
                                     const uint8* buffer, uint32 bufferLength, void* const* args)
{
    uint8 retVal;
    uint8 result;

    if ((buffer == NULL_PTR) && (bufferLength == 0u)) {
        retVal = E_NO_DATA;                                               /* SWS_SomeIpXf_00265 */
    } else if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (TransactionHandle != NULL_PTR) &&
                                   (buffer != NULL_PTR)), SOMEIPXF_SID_INV_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else if (bufferLength < SOMEIPXF_HEADER_LENGTH) {
        retVal = E_SER_MALFORMED_MESSAGE;
    } else {
        /* The request ID is needed for the response, even for an error response. */
        SomeIpXf_ReadTransactionHandle(buffer, TransactionHandle);
        result = SomeIpXf_CheckHeader(buffer, bufferLength, config->interfaceVersion);
        if (result != E_OK) {
            retVal = result;
        } else if (buffer[SOMEIPXF_HDR_MESSAGE_TYPE] != SOMEIPXF_MESSAGE_TYPE_REQUEST) {
            retVal = E_SER_WRONG_MESSAGE_TYPE;
        } else {
            retVal = SomeIpXf_DeserializeArgs(buffer, bufferLength, config->byteOrder, config->requestArgs, args,
                                            config->numRequestArgs);
        }
    }

    return retVal;
}

uint8 SomeIpXf_CS_SerializeResponse(const SomeIpXf_CSConfigType* config,
                                    const Rte_Cs_TransactionHandleType* TransactionHandle,
                                    uint8* buffer, uint32* bufferLength, Std_ReturnType returnValue,
                                    const void* const* args)
{
    uint8 retVal;
    boolean retDone = FALSE;
    uint8 returnCode = E_OK;
    uint8 result;

    if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (TransactionHandle != NULL_PTR) &&
                                   (buffer != NULL_PTR) && (bufferLength != NULL_PTR)),
                         SOMEIPXF_SID_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else if ((config->autonomousErrorReaction == TRUE) && (returnValue >= 0x80u)) {
        /* SWS_SomeIpXf_00201: header only, return code = error - 0x80. */
        if (config->bufferSize < SOMEIPXF_HEADER_LENGTH) {
            retVal = E_SER_GENERIC_ERROR;
        } else {
            SomeIpXf_WriteHeader(buffer, TransactionHandle->clientId, TransactionHandle->sequenceCounter,
                                 config->interfaceVersion, SOMEIPXF_MESSAGE_TYPE_RESPONSE,
                                 (uint8)(returnValue - 0x80u));
            *bufferLength = SOMEIPXF_HEADER_LENGTH;
            retVal = E_OK;                                                    /* SWS_SomeIpXf_00202 */
        }
    } else {
        if (config->hasPossibleErrors == TRUE) {
            if (returnValue >= 0x40u) {
                retVal = E_SER_GENERIC_ERROR;         /* not an application error (range 0x01..0x3F) */
                retDone = TRUE;
            } else if (returnValue != E_OK) {
                returnCode = (uint8)(returnValue + SOMEIPXF_RETURN_CODE_APP_ERROR_OFFSET);   /* SWS_SomeIpXf_00107 */
            } else {
                /* nothing to do */
            }
        }
        if (retDone == FALSE) {
            result = SomeIpXf_SerializeArgs(buffer, config->bufferSize, bufferLength, config->byteOrder,
                                            config->responseArgs, args, config->numResponseArgs);
            if (result == E_OK) {
                SomeIpXf_WriteHeader(buffer, TransactionHandle->clientId, TransactionHandle->sequenceCounter,
                                     config->interfaceVersion, SOMEIPXF_MESSAGE_TYPE_RESPONSE, returnCode);
            }
            retVal = result;
        }
    }

    return retVal;
}

uint8 SomeIpXf_CS_DeserializeResponse(const SomeIpXf_CSConfigType* config,
                                      Rte_Cs_TransactionHandleType* TransactionHandle,
                                      const uint8* buffer, uint32 bufferLength,
                                      Std_ReturnType* returnValue, void* const* args)
{
    uint8 retVal;
    uint8 result;
    uint8 returnCode;

    if ((buffer == NULL_PTR) && (bufferLength == 0u)) {
        retVal = E_NO_DATA;
    } else if (SomeIpXf_EntryOk((boolean)((config != NULL_PTR) && (TransactionHandle != NULL_PTR) &&
                                   (buffer != NULL_PTR)), SOMEIPXF_SID_INV_TRANSFORMER) == FALSE) {
        retVal = E_SER_GENERIC_ERROR;
    } else {
        result = SomeIpXf_CheckHeader(buffer, bufferLength, config->interfaceVersion);
        if (result != E_OK) {
            retVal = result;
        } else if ((buffer[SOMEIPXF_HDR_MESSAGE_TYPE] != SOMEIPXF_MESSAGE_TYPE_RESPONSE) &&
            (buffer[SOMEIPXF_HDR_MESSAGE_TYPE] != SOMEIPXF_MESSAGE_TYPE_ERROR)) {
            retVal = E_SER_WRONG_MESSAGE_TYPE;
        } else {
            SomeIpXf_ReadTransactionHandle(buffer, TransactionHandle);

            returnCode = buffer[SOMEIPXF_HDR_RETURN_CODE];
            if ((returnCode != E_OK) && (returnCode <= SOMEIPXF_RETURN_CODE_APP_ERROR_OFFSET)) {
                /* The server reported a SOME/IP level error (e.g. an autonomous error
                 * response): no payload; the error is handed on as hard transformer
                 * error in the 0x80 range, mirroring SWS_SomeIpXf_00201.              */
                if (returnValue != NULL_PTR) {
                    *returnValue = (Std_ReturnType)(returnCode + 0x80u);
                }
                retVal = (uint8)(returnCode + 0x80u);
            } else if ((returnCode != E_OK) && ((returnValue == NULL_PTR) || (config->hasPossibleErrors == FALSE))) {
                retVal = E_SER_GENERIC_ERROR;             /* application error although none is defined */
            } else {
                if (returnCode != E_OK) {
                    *returnValue = (Std_ReturnType)(returnCode - SOMEIPXF_RETURN_CODE_APP_ERROR_OFFSET);
                } else if (returnValue != NULL_PTR) {
                    *returnValue = E_OK;
                } else {
                    /* no return value transported */
                }
                retVal = SomeIpXf_DeserializeArgs(buffer, bufferLength, config->byteOrder, config->responseArgs, args,
                                                config->numResponseArgs);
            }
        }
    }

    return retVal;
}
