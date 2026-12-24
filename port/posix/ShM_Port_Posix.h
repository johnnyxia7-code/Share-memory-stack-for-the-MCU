/**
 * @file    ShM_Port_Posix.h
 * @brief   Control interface of the host simulation port (tests and demo).
 *
 * The port models the properties the stack expects from the target:
 *   - partition identity per thread (GetApplicationID)
 *   - a tick counter under test control
 *   - an MPU grant table with read-back
 *   - an HSM with per-key usage policy (generate bound to one partition)
 *   - an event sink (Dem / IdsM)
 */
#ifndef SHM_PORT_POSIX_H
#define SHM_PORT_POSIX_H

#include "ShM_Types.h"

#define SHM_PORTPOSIX_MAX_KEYS      (8U)
/* largest configuration: every channel with one writer and the maximum number
 * of readers (64 x 9) */
#define SHM_PORTPOSIX_MAX_GRANTS    (576U)

/** Resets tick, events, grants, fault injection; installs the default keys. */
void ShM_PortPosix_Reset(void);

/** Identity of the calling thread (thread local). */
void ShM_PortPosix_SetCaller(ShM_PartitionIdType partition);
/** Trusted (privileged) flag of the calling thread (thread local). */
void ShM_PortPosix_SetTrusted(bool trusted);

/** Value returned by the next ShM_Port_GetEpoch(); it then counts up by itself. */
void ShM_PortPosix_SetEpoch(uint32_t epoch);

void ShM_PortPosix_SetTick(uint32_t tick);
void ShM_PortPosix_AdvanceTick(uint32_t ticks);

/** Installs a key and binds MAC generation to @p generator. */
void ShM_PortPosix_SetKey(uint32_t keyId, const uint8_t *key, ShM_PartitionIdType generator);

/** Fault injection: crypto service unavailable. */
void ShM_PortPosix_FailCrypto(bool fail);
/** Fault injection: MemProtApply fails. */
void ShM_PortPosix_FailMemProtApply(bool fail);
/** Fault injection: flips the access right of grant @p index (MPU register upset). */
void ShM_PortPosix_CorruptGrant(uint32_t index);
uint32_t ShM_PortPosix_GrantCount(void);
/** Partition the grant @p index was applied for. */
ShM_PartitionIdType ShM_PortPosix_GrantPartition(uint32_t index);

/**
 * Test hook called before every ShM_Port_AtomicLoad32. It lets a single
 * threaded test act as "the other core" at an exact point of the protocol
 * (deterministic interleaving). NULL disables the hook.
 */
typedef void (*ShM_PortPosix_LoadHookType)(const volatile uint32_t *address);
void ShM_PortPosix_SetLoadHook(ShM_PortPosix_LoadHookType hook);

uint32_t ShM_PortPosix_EventCount(ShM_EventType event);
uint32_t ShM_PortPosix_EventTotal(void);
ShM_ChannelIdType ShM_PortPosix_LastEventChannel(void);
void ShM_PortPosix_ClearEvents(void);

#endif /* SHM_PORT_POSIX_H */
