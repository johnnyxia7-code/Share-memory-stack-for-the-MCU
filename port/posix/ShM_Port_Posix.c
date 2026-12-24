/**
 * @file    ShM_Port_Posix.c
 * @brief   Host simulation port of the Shared Memory Manager (GCC / Clang).
 *
 * For verification on a PC only. See docs/05_Safety_and_Security_Manual.md
 * for the requirements on a target port.
 */
#include "ShM_Port.h"
#include "ShM_Port_Posix.h"
#include "ShM_Cmac.h"
#include <string.h>

typedef struct
{
    bool                valid;
    uint8_t             key[16];
    ShM_PartitionIdType generator;
} ShM_PortPosix_KeyType;

typedef struct
{
    ShM_PartitionIdType      partition;
    const volatile uint32_t *base;
    uint32_t                 words;
    ShM_AccessType           access;
} ShM_PortPosix_GrantType;

static _Thread_local ShM_PartitionIdType ShM_PortPosix_Caller = SHM_PARTITION_INVALID;
static _Thread_local bool ShM_PortPosix_Trusted = false;

static volatile uint32_t ShM_PortPosix_Tick;
static uint32_t ShM_PortPosix_Epoch = 1U;
static ShM_PortPosix_KeyType ShM_PortPosix_Keys[SHM_PORTPOSIX_MAX_KEYS];
static ShM_PortPosix_GrantType ShM_PortPosix_Grants[SHM_PORTPOSIX_MAX_GRANTS];
static uint32_t ShM_PortPosix_NumGrants;
static bool ShM_PortPosix_CryptoFails;
static bool ShM_PortPosix_ApplyFails;
static volatile uint32_t ShM_PortPosix_Events[SHM_EVT_COUNT];
static volatile uint32_t ShM_PortPosix_LastChannel;
static ShM_PortPosix_LoadHookType ShM_PortPosix_LoadHook = NULL;

/* ------------------------------------------------------------------------- */
/* Test control                                                              */
/* ------------------------------------------------------------------------- */
void ShM_PortPosix_Reset(void)
{
    static const uint8_t defaultKey[16] =
    {
        0x2BU, 0x7EU, 0x15U, 0x16U, 0x28U, 0xAEU, 0xD2U, 0xA6U,
        0xABU, 0xF7U, 0x15U, 0x88U, 0x09U, 0xCFU, 0x4FU, 0x3CU
    };
    uint32_t i;

    ShM_PortPosix_Tick = 0U;
    ShM_PortPosix_NumGrants = 0U;
    ShM_PortPosix_CryptoFails = false;
    ShM_PortPosix_ApplyFails = false;
    ShM_PortPosix_LoadHook = NULL;
    ShM_PortPosix_ClearEvents();

    for (i = 0U; i < SHM_PORTPOSIX_MAX_KEYS; i++)
    {
        uint32_t k;

        ShM_PortPosix_Keys[i].valid = true;
        ShM_PortPosix_Keys[i].generator = SHM_PARTITION_INVALID;

        /* distinct key per slot */
        for (k = 0U; k < 16U; k++)
        {
            ShM_PortPosix_Keys[i].key[k] = (uint8_t)(defaultKey[k] ^ (uint8_t)(i * 17U));
        }
    }
}

void ShM_PortPosix_SetCaller(ShM_PartitionIdType partition)
{
    ShM_PortPosix_Caller = partition;
}

void ShM_PortPosix_SetTrusted(bool trusted)
{
    ShM_PortPosix_Trusted = trusted;
}

void ShM_PortPosix_SetEpoch(uint32_t epoch)
{
    ShM_PortPosix_Epoch = epoch;
}

void ShM_PortPosix_SetTick(uint32_t tick)
{
    __atomic_store_n(&ShM_PortPosix_Tick, tick, __ATOMIC_SEQ_CST);
}

void ShM_PortPosix_AdvanceTick(uint32_t ticks)
{
    (void)__atomic_add_fetch(&ShM_PortPosix_Tick, ticks, __ATOMIC_SEQ_CST);
}

void ShM_PortPosix_SetKey(uint32_t keyId, const uint8_t *key, ShM_PartitionIdType generator)
{
    if (keyId < SHM_PORTPOSIX_MAX_KEYS)
    {
        ShM_PortPosix_Keys[keyId].valid = true;
        ShM_PortPosix_Keys[keyId].generator = generator;
        (void)memcpy(ShM_PortPosix_Keys[keyId].key, key, 16U);
    }
}

void ShM_PortPosix_SetLoadHook(ShM_PortPosix_LoadHookType hook)
{
    ShM_PortPosix_LoadHook = hook;
}

void ShM_PortPosix_FailCrypto(bool fail)
{
    ShM_PortPosix_CryptoFails = fail;
}

void ShM_PortPosix_FailMemProtApply(bool fail)
{
    ShM_PortPosix_ApplyFails = fail;
}

void ShM_PortPosix_CorruptGrant(uint32_t index)
{
    if (index < ShM_PortPosix_NumGrants)
    {
        ShM_PortPosix_Grants[index].access =
            (ShM_PortPosix_Grants[index].access == SHM_ACCESS_RO) ? SHM_ACCESS_RW : SHM_ACCESS_RO;
    }
}

uint32_t ShM_PortPosix_GrantCount(void)
{
    return ShM_PortPosix_NumGrants;
}

ShM_PartitionIdType ShM_PortPosix_GrantPartition(uint32_t index)
{
    return (index < ShM_PortPosix_NumGrants) ? ShM_PortPosix_Grants[index].partition
                                             : SHM_PARTITION_INVALID;
}

uint32_t ShM_PortPosix_EventCount(ShM_EventType event)
{
    uint32_t count = 0U;

    if ((uint32_t)event < SHM_EVT_COUNT)
    {
        count = __atomic_load_n(&ShM_PortPosix_Events[event], __ATOMIC_SEQ_CST);
    }

    return count;
}

uint32_t ShM_PortPosix_EventTotal(void)
{
    uint32_t total = 0U;
    uint32_t i;

    for (i = 0U; i < SHM_EVT_COUNT; i++)
    {
        total += __atomic_load_n(&ShM_PortPosix_Events[i], __ATOMIC_SEQ_CST);
    }

    return total;
}

ShM_ChannelIdType ShM_PortPosix_LastEventChannel(void)
{
    return (ShM_ChannelIdType)__atomic_load_n(&ShM_PortPosix_LastChannel, __ATOMIC_SEQ_CST);
}

void ShM_PortPosix_ClearEvents(void)
{
    uint32_t i;

    for (i = 0U; i < SHM_EVT_COUNT; i++)
    {
        __atomic_store_n(&ShM_PortPosix_Events[i], 0U, __ATOMIC_SEQ_CST);
    }

    __atomic_store_n(&ShM_PortPosix_LastChannel, (uint32_t)SHM_CHANNEL_NONE, __ATOMIC_SEQ_CST);
}

/* ------------------------------------------------------------------------- */
/* Port interface                                                            */
/* ------------------------------------------------------------------------- */
ShM_PartitionIdType ShM_Port_GetCallerPartition(void)
{
    return ShM_PortPosix_Caller;
}

bool ShM_Port_IsTrustedContext(void)
{
    return ShM_PortPosix_Trusted;
}

uint32_t ShM_Port_GetTick(void)
{
    return __atomic_load_n(&ShM_PortPosix_Tick, __ATOMIC_SEQ_CST);
}

/* Models a monotonic counter that survives resets: it is deliberately not
 * touched by ShM_PortPosix_Reset(). */
uint32_t ShM_Port_GetEpoch(void)
{
    const uint32_t epoch = ShM_PortPosix_Epoch;

    if (epoch != 0U)
    {
        ShM_PortPosix_Epoch++;
    }

    return epoch;
}

uint32_t ShM_Port_AtomicLoad32(const volatile uint32_t *address)
{
    if (ShM_PortPosix_LoadHook != NULL)
    {
        ShM_PortPosix_LoadHook(address);
    }

    return __atomic_load_n(address, __ATOMIC_SEQ_CST);
}

void ShM_Port_AtomicStore32(volatile uint32_t *address, uint32_t value)
{
    __atomic_store_n(address, value, __ATOMIC_SEQ_CST);
}

static void ShM_PortPosix_Mac(const ShM_PortPosix_KeyType *key,
                              const uint8_t *header, uint32_t headerLen,
                              const uint8_t *data, uint32_t dataLen, uint8_t *mac)
{
    ShM_CmacCtxType ctx;

    ShM_Cmac_Start(&ctx, key->key);
    ShM_Cmac_Update(&ctx, header, headerLen);
    ShM_Cmac_Update(&ctx, data, dataLen);
    ShM_Cmac_Finish(&ctx, mac);
}

ShM_ReturnType ShM_Port_MacGenerate(uint32_t keyId,
                                    const uint8_t *header, uint32_t headerLen,
                                    const uint8_t *data, uint32_t dataLen,
                                    uint8_t *mac)
{
    ShM_ReturnType ret = SHM_E_CRYPTO;

    /* key-usage policy of the HSM: only the bound partition may generate */
    if ((!ShM_PortPosix_CryptoFails) && (keyId < SHM_PORTPOSIX_MAX_KEYS) &&
        ShM_PortPosix_Keys[keyId].valid &&
        (ShM_PortPosix_Keys[keyId].generator == ShM_PortPosix_Caller))
    {
        ShM_PortPosix_Mac(&ShM_PortPosix_Keys[keyId], header, headerLen, data, dataLen, mac);
        ret = SHM_E_OK;
    }

    return ret;
}

ShM_ReturnType ShM_Port_MacVerify(uint32_t keyId,
                                  const uint8_t *header, uint32_t headerLen,
                                  const uint8_t *data, uint32_t dataLen,
                                  const uint8_t *mac)
{
    ShM_ReturnType ret = SHM_E_CRYPTO;

    if ((!ShM_PortPosix_CryptoFails) && (keyId < SHM_PORTPOSIX_MAX_KEYS) &&
        ShM_PortPosix_Keys[keyId].valid)
    {
        uint8_t expected[SHM_MAC_LEN];
        uint8_t difference = 0U;
        uint32_t i;

        ShM_PortPosix_Mac(&ShM_PortPosix_Keys[keyId], header, headerLen, data, dataLen,
                          expected);

        /* constant time comparison */
        for (i = 0U; i < SHM_MAC_LEN; i++)
        {
            difference |= (uint8_t)(expected[i] ^ mac[i]);
        }

        ret = (difference == 0U) ? SHM_E_OK : SHM_E_AUTH;
    }

    return ret;
}

ShM_ReturnType ShM_Port_MemProtApply(ShM_PartitionIdType partition,
                                     const volatile uint32_t *base, uint32_t words,
                                     ShM_AccessType access)
{
    ShM_ReturnType ret = SHM_E_FAULT;

    if ((!ShM_PortPosix_ApplyFails) && (ShM_PortPosix_NumGrants < SHM_PORTPOSIX_MAX_GRANTS))
    {
        ShM_PortPosix_GrantType *grant = &ShM_PortPosix_Grants[ShM_PortPosix_NumGrants];

        grant->partition = partition;
        grant->base = base;
        grant->words = words;
        grant->access = access;
        ShM_PortPosix_NumGrants++;
        ret = SHM_E_OK;
    }

    return ret;
}

ShM_ReturnType ShM_Port_MemProtVerify(ShM_PartitionIdType partition,
                                      const volatile uint32_t *base, uint32_t words,
                                      ShM_AccessType access)
{
    ShM_ReturnType ret = SHM_E_FAULT;
    uint32_t i;

    for (i = 0U; i < ShM_PortPosix_NumGrants; i++)
    {
        const ShM_PortPosix_GrantType *grant = &ShM_PortPosix_Grants[i];

        if ((grant->partition == partition) && (grant->base == base) &&
            (grant->words == words) && (grant->access == access))
        {
            ret = SHM_E_OK;
        }
    }

    return ret;
}

void ShM_Port_ReportEvent(ShM_ChannelIdType channel, ShM_EventType event)
{
    if ((uint32_t)event < SHM_EVT_COUNT)
    {
        (void)__atomic_add_fetch(&ShM_PortPosix_Events[event], 1U, __ATOMIC_SEQ_CST);
        __atomic_store_n(&ShM_PortPosix_LastChannel, (uint32_t)channel, __ATOMIC_SEQ_CST);
    }
}
