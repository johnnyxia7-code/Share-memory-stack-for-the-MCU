/**
 * @file    ShM_Proto.c
 * @brief   Slot format and end-to-end protection of the Shared Memory Manager.
 *
 * Protected span (CRC and MAC): magic | dataId | length | ctrLo | ctrHi | payload
 * The header fields are serialised little endian so that the result does not
 * depend on structure layout or padding.
 *
 * Safety mechanisms  : SM-03 (CRC), SM-04 (data id), SM-06 (logical flow check)
 * Security controls  : SC-03 (CMAC), SC-05 (verification on private copy)
 */
#include "ShM_Prv.h"
#include "ShM_Crc.h"

/* Logical program-flow signature of ShM_Proto_Verify (SM-06 / SC-08). */
#define SHM_FLOW_START      (0x1D2C3B4AU)
#define SHM_FLOW_MAGIC      (0x00010203U)
#define SHM_FLOW_DATAID     (0x00040506U)
#define SHM_FLOW_LENGTH     (0x0008090AU)
#define SHM_FLOW_CRC        (0x000C0D0EU)
#define SHM_FLOW_AUTH       (0x00101112U)
#define SHM_FLOW_EXPECTED   (SHM_FLOW_START + SHM_FLOW_MAGIC + SHM_FLOW_DATAID + \
                             SHM_FLOW_LENGTH + SHM_FLOW_CRC + SHM_FLOW_AUTH)

static void ShM_Proto_PutU32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)(value & 0xFFU);
    dst[1] = (uint8_t)((value >> 8U) & 0xFFU);
    dst[2] = (uint8_t)((value >> 16U) & 0xFFU);
    dst[3] = (uint8_t)((value >> 24U) & 0xFFU);
}

static void ShM_Proto_Pack(const ShM_SlotHdrType *hdr, uint8_t *packed)
{
    ShM_Proto_PutU32(&packed[0], hdr->magic);
    ShM_Proto_PutU32(&packed[4], hdr->dataId);
    ShM_Proto_PutU32(&packed[8], hdr->length);
    ShM_Proto_PutU32(&packed[12], hdr->ctrLo);
    ShM_Proto_PutU32(&packed[16], hdr->ctrHi);
}

static uint32_t ShM_Proto_Crc(const uint8_t *packed, const uint8_t *data, uint32_t length)
{
    uint32_t crc = ShM_Crc_Start();

    crc = ShM_Crc_Update(crc, packed, SHM_PROT_HDR_LEN);
    crc = ShM_Crc_Update(crc, data, length);

    return ShM_Crc_Finish(crc);
}

ShM_ReturnType ShM_Proto_Protect(const ShM_ChannelCfgType *ch, uint64_t counter,
                                 const uint8_t *data, uint32_t length,
                                 ShM_SlotHdrType *hdr)
{
    ShM_ReturnType ret = SHM_E_OK;
    uint8_t packed[SHM_PROT_HDR_LEN];
    uint32_t i;

    hdr->magic  = SHM_SLOT_MAGIC;
    hdr->dataId = ch->dataId;
    hdr->length = length;
    hdr->ctrLo  = (uint32_t)(counter & 0xFFFFFFFFULL);
    hdr->ctrHi  = (uint32_t)(counter >> 32U);
    hdr->rsvd   = 0U;

    ShM_Proto_Pack(hdr, packed);
    hdr->crc = ShM_Proto_Crc(packed, data, length);

    for (i = 0U; i < SHM_MAC_LEN; i++)
    {
        hdr->mac[i] = 0U;
    }

    if (ch->sec == SHM_SEC_MAC)
    {
        if (ShM_Port_MacGenerate(ch->keyId, packed, SHM_PROT_HDR_LEN, data, length,
                                 hdr->mac) != SHM_E_OK)
        {
            ret = SHM_E_CRYPTO;
        }
    }

    return ret;
}

ShM_ReturnType ShM_Proto_Verify(const ShM_ChannelCfgType *ch, const ShM_SlotHdrType *hdr,
                                const uint8_t *data)
{
    ShM_ReturnType ret = SHM_E_INTEGRITY;
    uint32_t flow = SHM_FLOW_START;
    uint8_t packed[SHM_PROT_HDR_LEN];
    bool pass;

    /* 1. layout version */
    pass = ((hdr->magic == SHM_SLOT_MAGIC) && (hdr->rsvd == 0U));

    /* 2. masquerade / misrouting */
    if (pass)
    {
        flow += SHM_FLOW_MAGIC;
        pass = (hdr->dataId == ch->dataId);
    }

    /* 3. length, also guarantees that the CRC stays inside the caller buffer */
    if (pass)
    {
        flow += SHM_FLOW_DATAID;
        pass = ((hdr->length > 0U) && (hdr->length <= ch->maxLen));
    }

    /* 4. corruption. Computed in the (ASIL D) context of the reader. */
    if (pass)
    {
        flow += SHM_FLOW_LENGTH;
        ShM_Proto_Pack(hdr, packed);
        pass = (ShM_Proto_Crc(packed, data, hdr->length) == hdr->crc);
    }

    /* 5. authenticity */
    if (pass)
    {
        flow += SHM_FLOW_CRC;

        if (ch->sec == SHM_SEC_MAC)
        {
            ret = ShM_Port_MacVerify(ch->keyId, packed, SHM_PROT_HDR_LEN, data, hdr->length,
                                     hdr->mac);
            if ((ret != SHM_E_OK) && (ret != SHM_E_AUTH))
            {
                ret = SHM_E_CRYPTO;
            }
        }
        else
        {
            ret = SHM_E_OK;
        }

        if (ret == SHM_E_OK)
        {
            flow += SHM_FLOW_AUTH;
        }
    }

    /* A positive result is only released if every check has really been
     * executed in order (random control-flow fault or glitch attack). */
    if ((ret == SHM_E_OK) && (flow != SHM_FLOW_EXPECTED))
    {
        ret = SHM_E_FAULT;
    }

    return ret;
}

void ShM_Proto_StoreSlot(volatile uint32_t *slot, const ShM_SlotHdrType *hdr,
                         const uint8_t *data)
{
    /* Deviation MISRA C:2012 Rule 11.3 (exception: conversion to a pointer to
     * unsigned char): byte access to word aligned shared memory. */
    volatile uint8_t *mac = (volatile uint8_t *)&slot[SHM_SLOT_W_MAC];
    volatile uint8_t *payload = (volatile uint8_t *)&slot[SHM_SLOT_W_PAYLOAD];
    uint32_t i;

    slot[SHM_SLOT_W_MAGIC]  = hdr->magic;
    slot[SHM_SLOT_W_DATAID] = hdr->dataId;
    slot[SHM_SLOT_W_LENGTH] = hdr->length;
    slot[SHM_SLOT_W_CTR_LO] = hdr->ctrLo;
    slot[SHM_SLOT_W_CTR_HI] = hdr->ctrHi;
    slot[SHM_SLOT_W_CRC]    = hdr->crc;
    slot[SHM_SLOT_W_RSVD]   = hdr->rsvd;

    for (i = 0U; i < SHM_MAC_LEN; i++)
    {
        mac[i] = hdr->mac[i];
    }

    for (i = 0U; i < hdr->length; i++)
    {
        payload[i] = data[i];
    }
}

void ShM_Proto_LoadHeader(const volatile uint32_t *slot, ShM_SlotHdrType *hdr)
{
    const volatile uint8_t *mac = (const volatile uint8_t *)&slot[SHM_SLOT_W_MAC];
    uint32_t i;

    /* Every shared word is fetched exactly once (no double fetch, SC-05). */
    hdr->magic  = slot[SHM_SLOT_W_MAGIC];
    hdr->dataId = slot[SHM_SLOT_W_DATAID];
    hdr->length = slot[SHM_SLOT_W_LENGTH];
    hdr->ctrLo  = slot[SHM_SLOT_W_CTR_LO];
    hdr->ctrHi  = slot[SHM_SLOT_W_CTR_HI];
    hdr->crc    = slot[SHM_SLOT_W_CRC];
    hdr->rsvd   = slot[SHM_SLOT_W_RSVD];

    for (i = 0U; i < SHM_MAC_LEN; i++)
    {
        hdr->mac[i] = mac[i];
    }
}

void ShM_Proto_LoadPayload(const volatile uint32_t *slot, uint8_t *buffer, uint32_t length)
{
    const volatile uint8_t *payload = (const volatile uint8_t *)&slot[SHM_SLOT_W_PAYLOAD];
    uint32_t i;

    for (i = 0U; i < length; i++)
    {
        buffer[i] = payload[i];
    }
}
