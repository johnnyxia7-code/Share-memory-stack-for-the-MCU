/**
 * @file    Bsw_BitAccess.h
 * @brief   Bit-field access to PDU buffers, shared by Com and the COM based
 *          transformer so that both pack signals identically.
 *
 * Bits are numbered 0..7 in byte 0 (bit 0 = least significant), 8..15 in
 * byte 1 and so on.
 *  - little endian: bitPos is the least significant bit of the field, the
 *    field grows towards higher bit numbers.
 *  - big endian: bitPos is the most significant bit of the field, the field
 *    continues towards bit 0 of that byte and then at bit 7 of the next byte.
 */
#ifndef BSW_BITACCESS_H
#define BSW_BITACCESS_H

#include "Std_Types.h"

LOCAL_INLINE uint64 Bsw_MaskOf(uint16 bitSize)
{
    return (bitSize >= 64u) ? 0xFFFFFFFFFFFFFFFFull : ((1ull << bitSize) - 1ull);
}

LOCAL_INLINE sint64 Bsw_SignExtend(uint64 raw, uint16 bitSize)
{
    uint64 value = raw;

    if ((bitSize > 0u) && (bitSize < 64u) && (((raw >> (uint16)(bitSize - 1u)) & (uint64)1u) != 0u)) {
        value |= ~Bsw_MaskOf(bitSize);
    }
    return (sint64)value;
}

LOCAL_INLINE boolean Bsw_GetBit(const uint8* buf, uint32 pos)
{
    return (boolean)(((buf[pos >> 3] >> (pos & 7u)) & 1u) != 0u);
}

LOCAL_INLINE void Bsw_SetBit(uint8* buf, uint32 pos, boolean value)
{
    if (value != FALSE) {
        buf[pos >> 3] = (uint8)(buf[pos >> 3] | (uint8)(1u << (pos & 7u)));
    } else {
        buf[pos >> 3] = (uint8)(buf[pos >> 3] & (uint8)~(uint8)(1u << (pos & 7u)));
    }
}

LOCAL_INLINE uint64 Bsw_ReadBits(const uint8* buf, uint32 bitPos, uint16 bitSize, boolean bigEndian)
{
    uint64 raw       = 0u;
    uint16 remaining = bitSize;

    if (bigEndian != FALSE) {
        uint32 byte = bitPos >> 3;
        uint8  bit  = (uint8)(bitPos & 7u);         /* current most significant bit */

        while (remaining > 0u) {
            uint16 avail = (uint16)bit + 1u;         /* bits left in this byte */
            uint8  n     = (uint8)((avail < remaining) ? avail : remaining);
            uint8 chunk = (uint8)((buf[byte] >> (bit + 1u - n)) & (uint8)((1u << n) - 1u));

            raw       = (raw << n) | chunk;
            remaining = (uint16)(remaining - n);
            byte++;
            bit = 7u;
        }
    } else {
        uint32 pos   = bitPos;
        uint8  shift = 0u;

        while (remaining > 0u) {
            uint8 off   = (uint8)(pos & 7u);
            uint16 avail = (uint16)8u - (uint16)off;
            uint8  n     = (uint8)((avail < remaining) ? avail : remaining);
            uint8 chunk = (uint8)((buf[pos >> 3] >> off) & (uint8)((1u << n) - 1u));

            raw      |= ((uint64)chunk) << shift;
            shift     = (uint8)(shift + n);
            pos      += n;
            remaining = (uint16)(remaining - n);
        }
    }
    return raw;
}

LOCAL_INLINE void Bsw_WriteBits(uint8* buf, uint32 bitPos, uint16 bitSize, boolean bigEndian, uint64 raw)
{
    uint16 remaining = bitSize;

    if (bigEndian != FALSE) {
        uint32 byte = bitPos >> 3;
        uint8  bit  = (uint8)(bitPos & 7u);

        while (remaining > 0u) {
            uint16 avail  = (uint16)bit + 1u;
            uint8  n      = (uint8)((avail < remaining) ? avail : remaining);
            uint8 lsbOff = (uint8)(bit + 1u - n);
            uint8 mask   = (uint8)(((1u << n) - 1u) << lsbOff);
            uint8 low    = (uint8)((1u << n) - 1u);
            uint8 chunk  = (uint8)((raw >> (uint16)(remaining - n)) & (uint64)low);

            buf[byte] = (uint8)((buf[byte] & (uint8)~mask) | (uint8)(chunk << lsbOff));
            remaining = (uint16)(remaining - n);
            byte++;
            bit = 7u;
        }
    } else {
        uint32 pos   = bitPos;
        uint8  shift = 0u;

        while (remaining > 0u) {
            uint8 off   = (uint8)(pos & 7u);
            uint16 avail = (uint16)8u - (uint16)off;
            uint8  n     = (uint8)((avail < remaining) ? avail : remaining);
            uint8 mask  = (uint8)(((1u << n) - 1u) << off);
            uint8 chunk = (uint8)((raw >> shift) & ((1u << n) - 1u));

            buf[pos >> 3] = (uint8)((buf[pos >> 3] & (uint8)~mask) | (uint8)(chunk << off));
            shift     = (uint8)(shift + n);
            pos      += n;
            remaining = (uint16)(remaining - n);
        }
    }
}

/* Index of the last byte a bit field touches. */
LOCAL_INLINE uint32 Bsw_LastByteOf(uint32 bitPos, uint16 bitSize, boolean bigEndian)
{
    uint32 retVal;

    if (bigEndian != FALSE) {
        uint32 firstByte   = bitPos >> 3;
        uint32 bitsInFirst = (bitPos & 7u) + 1u;

        if (bitSize <= bitsInFirst) {
            retVal = firstByte;
        } else {
            retVal = firstByte + ((bitSize - bitsInFirst + 7u) >> 3);
        }
    } else {
        retVal = (bitPos + bitSize - 1u) >> 3;
    }

    return retVal;
}

#endif /* BSW_BITACCESS_H */
