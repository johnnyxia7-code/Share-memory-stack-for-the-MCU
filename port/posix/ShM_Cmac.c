/**
 * @file    ShM_Cmac.c
 * @brief   Software AES-128 CMAC (RFC 4493) for the host simulation port.
 *          See ShM_Cmac.h - not for production use.
 */
#include "ShM_Cmac.h"
#include <stdbool.h>
#include <string.h>

static uint8_t ShM_Cmac_Sbox[256];
static bool    ShM_Cmac_SboxReady = false;

static uint8_t ShM_Cmac_Rotl8(uint8_t value, uint32_t shift)
{
    return (uint8_t)((uint8_t)(value << shift) | (uint8_t)(value >> (8U - shift)));
}

static uint8_t ShM_Cmac_Xtime(uint8_t value)
{
    return (uint8_t)((uint8_t)(value << 1U) ^ (((value & 0x80U) != 0U) ? 0x1BU : 0x00U));
}

/* The S-box is computed instead of typed in: multiplicative inverse in
 * GF(2^8) followed by the affine transformation. */
static void ShM_Cmac_InitSbox(void)
{
    uint8_t p = 1U;
    uint8_t q = 1U;

    do
    {
        uint8_t x;

        p = (uint8_t)(p ^ ShM_Cmac_Xtime(p));          /* p = p * 3 */
        q ^= (uint8_t)(q << 1U);                       /* q = q / 3 */
        q ^= (uint8_t)(q << 2U);
        q ^= (uint8_t)(q << 4U);
        if ((q & 0x80U) != 0U)
        {
            q ^= 0x09U;
        }

        x = (uint8_t)(q ^ ShM_Cmac_Rotl8(q, 1U) ^ ShM_Cmac_Rotl8(q, 2U) ^
                      ShM_Cmac_Rotl8(q, 3U) ^ ShM_Cmac_Rotl8(q, 4U));
        ShM_Cmac_Sbox[p] = (uint8_t)(x ^ 0x63U);
    } while (p != 1U);

    ShM_Cmac_Sbox[0] = 0x63U;
    ShM_Cmac_SboxReady = true;
}

static void ShM_Cmac_ExpandKey(const uint8_t *key, uint8_t *roundKeys)
{
    uint8_t rcon = 1U;
    uint32_t i;

    (void)memcpy(roundKeys, key, 16U);

    for (i = 16U; i < 176U; i += 4U)
    {
        uint8_t t[4];

        (void)memcpy(t, &roundKeys[i - 4U], 4U);

        if ((i % 16U) == 0U)
        {
            const uint8_t first = t[0];

            t[0] = (uint8_t)(ShM_Cmac_Sbox[t[1]] ^ rcon);
            t[1] = ShM_Cmac_Sbox[t[2]];
            t[2] = ShM_Cmac_Sbox[t[3]];
            t[3] = ShM_Cmac_Sbox[first];
            rcon = ShM_Cmac_Xtime(rcon);
        }

        roundKeys[i]      = (uint8_t)(roundKeys[i - 16U] ^ t[0]);
        roundKeys[i + 1U] = (uint8_t)(roundKeys[i - 15U] ^ t[1]);
        roundKeys[i + 2U] = (uint8_t)(roundKeys[i - 14U] ^ t[2]);
        roundKeys[i + 3U] = (uint8_t)(roundKeys[i - 13U] ^ t[3]);
    }
}

static void ShM_Cmac_Encrypt(const uint8_t *roundKeys, uint8_t *block)
{
    uint32_t round;
    uint32_t i;

    for (i = 0U; i < 16U; i++)
    {
        block[i] ^= roundKeys[i];
    }

    for (round = 1U; round <= 10U; round++)
    {
        uint8_t t[16];

        /* SubBytes + ShiftRows */
        for (i = 0U; i < 16U; i++)
        {
            t[i] = ShM_Cmac_Sbox[block[(i + (4U * (i % 4U))) % 16U]];
        }

        if (round < 10U)
        {
            /* MixColumns */
            for (i = 0U; i < 16U; i += 4U)
            {
                const uint8_t a0 = t[i];
                const uint8_t a1 = t[i + 1U];
                const uint8_t a2 = t[i + 2U];
                const uint8_t a3 = t[i + 3U];
                const uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);

                t[i]      = (uint8_t)(a0 ^ all ^ ShM_Cmac_Xtime((uint8_t)(a0 ^ a1)));
                t[i + 1U] = (uint8_t)(a1 ^ all ^ ShM_Cmac_Xtime((uint8_t)(a1 ^ a2)));
                t[i + 2U] = (uint8_t)(a2 ^ all ^ ShM_Cmac_Xtime((uint8_t)(a2 ^ a3)));
                t[i + 3U] = (uint8_t)(a3 ^ all ^ ShM_Cmac_Xtime((uint8_t)(a3 ^ a0)));
            }
        }

        for (i = 0U; i < 16U; i++)
        {
            block[i] = (uint8_t)(t[i] ^ roundKeys[(round * 16U) + i]);
        }
    }
}

/* Doubling in GF(2^128) (sub-key generation). */
static void ShM_Cmac_Double(uint8_t *block)
{
    const uint8_t carry = (uint8_t)(block[0] >> 7U);
    uint32_t i;

    for (i = 0U; i < 15U; i++)
    {
        block[i] = (uint8_t)((uint8_t)(block[i] << 1U) | (uint8_t)(block[i + 1U] >> 7U));
    }

    block[15] = (uint8_t)((uint8_t)(block[15] << 1U) ^ ((carry != 0U) ? 0x87U : 0x00U));
}

void ShM_Cmac_Start(ShM_CmacCtxType *ctx, const uint8_t *key)
{
    if (!ShM_Cmac_SboxReady)
    {
        ShM_Cmac_InitSbox();
    }

    ShM_Cmac_ExpandKey(key, ctx->roundKeys);
    (void)memset(ctx->state, 0, sizeof(ctx->state));
    (void)memset(ctx->buffer, 0, sizeof(ctx->buffer));
    ctx->buffered = 0U;
}

void ShM_Cmac_Update(ShM_CmacCtxType *ctx, const uint8_t *data, uint32_t length)
{
    uint32_t i;
    uint32_t k;

    for (i = 0U; i < length; i++)
    {
        /* the last block is kept back for ShM_Cmac_Finish */
        if (ctx->buffered == SHM_CMAC_BLOCK)
        {
            for (k = 0U; k < SHM_CMAC_BLOCK; k++)
            {
                ctx->state[k] ^= ctx->buffer[k];
            }

            ShM_Cmac_Encrypt(ctx->roundKeys, ctx->state);
            ctx->buffered = 0U;
        }

        ctx->buffer[ctx->buffered] = data[i];
        ctx->buffered++;
    }
}

void ShM_Cmac_Finish(ShM_CmacCtxType *ctx, uint8_t *mac)
{
    uint8_t subKey[SHM_CMAC_BLOCK];
    uint32_t k;

    (void)memset(subKey, 0, sizeof(subKey));
    ShM_Cmac_Encrypt(ctx->roundKeys, subKey);
    ShM_Cmac_Double(subKey);                            /* K1 */

    if (ctx->buffered < SHM_CMAC_BLOCK)
    {
        ShM_Cmac_Double(subKey);                        /* K2 */
        ctx->buffer[ctx->buffered] = 0x80U;

        for (k = ctx->buffered + 1U; k < SHM_CMAC_BLOCK; k++)
        {
            ctx->buffer[k] = 0U;
        }
    }

    for (k = 0U; k < SHM_CMAC_BLOCK; k++)
    {
        ctx->state[k] ^= (uint8_t)(ctx->buffer[k] ^ subKey[k]);
    }

    ShM_Cmac_Encrypt(ctx->roundKeys, ctx->state);
    (void)memcpy(mac, ctx->state, SHM_CMAC_BLOCK);
    (void)memset(ctx, 0, sizeof(*ctx));
}
