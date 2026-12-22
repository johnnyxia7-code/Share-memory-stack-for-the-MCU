/**
 * @file    ShM_Port.h
 * @brief   Platform abstraction of the Shared Memory Manager.
 *
 * The integrator implements these functions for the target MCU / OS / HSM.
 * Each function carries an assumed integrity level; the assumptions are part
 * of the safety manual (docs/05_Safety_and_Security_Manual.md).
 *
 * Typical AUTOSAR Classic mapping:
 *   ShM_Port_GetCallerPartition  -> GetApplicationID()
 *   ShM_Port_IsTrustedContext    -> start-up phase / trusted OS-Application
 *   ShM_Port_GetTick             -> GetCounterValue() of an ASIL D counter
 *   ShM_Port_GetEpoch            -> monotonic counter of the HSM / secured NVM
 *   ShM_Port_AtomicLoad32/Store32-> compiler intrinsic + DSYNC / DMB barrier
 *   ShM_Port_MacGenerate/Verify  -> Csm_MacGenerate / Csm_MacVerify (HSM)
 *   ShM_Port_MemProt*            -> OS / MPU driver, MPU register read-back
 *   ShM_Port_ReportEvent         -> Dem_SetEventStatus / IdsM_SetSecurityEvent
 */
#ifndef SHM_PORT_H
#define SHM_PORT_H

#include "ShM_Types.h"

/** Length of the authentication tag in bytes (full AES-128 CMAC). */
#define SHM_MAC_LEN     (16U)

/**
 * @brief  Identity of the calling partition, derived from the OS / hardware,
 *         never from a caller supplied argument. [ASIL D, security relevant]
 */
ShM_PartitionIdType ShM_Port_GetCallerPartition(void);

/**
 * @brief  true if the caller runs privileged in a trusted start-up / shut-down
 *         context. [ASIL D, security relevant]
 */
bool ShM_Port_IsTrustedContext(void);

/**
 * @brief  Free running, monotonic tick counter (wraps at 2^32). [ASIL D]
 */
uint32_t ShM_Port_GetTick(void);

/**
 * @brief  Initialisation epoch: a number in 1 .. 0xFFFFFF that is strictly
 *         greater than the value returned for every earlier initialisation
 *         of this ECU, across resets and power cycles (e.g. monotonic counter
 *         of the HSM or a tamper protected boot counter in NVM). It forms the
 *         upper 24 bits of every sequence counter, so that messages recorded
 *         before a reset can never be replayed after it (CSR-004).
 *         Called from ShM_Init only. [security relevant]
 */
uint32_t ShM_Port_GetEpoch(void);

/**
 * @brief  Atomic 32-bit load with acquire semantics (full barrier). [ASIL D]
 */
uint32_t ShM_Port_AtomicLoad32(const volatile uint32_t *address);

/**
 * @brief  Atomic 32-bit store with release semantics (full barrier): every
 *         store issued before it is visible to other cores no later than the
 *         stored value itself. [ASIL D]
 */
void ShM_Port_AtomicStore32(volatile uint32_t *address, uint32_t value);

/**
 * @brief  Computes the authentication tag over header || data with the key in
 *         slot @p keyId. The key-usage policy of the crypto service must bind
 *         "generate" to the writer partition of the channel (AoU-09).
 * @return SHM_E_OK or SHM_E_CRYPTO
 */
ShM_ReturnType ShM_Port_MacGenerate(uint32_t keyId,
                                    const uint8_t *header, uint32_t headerLen,
                                    const uint8_t *data, uint32_t dataLen,
                                    uint8_t *mac);

/**
 * @brief  Verifies the authentication tag in constant time.
 * @return SHM_E_OK, SHM_E_AUTH (tag mismatch) or SHM_E_CRYPTO (service failure)
 */
ShM_ReturnType ShM_Port_MacVerify(uint32_t keyId,
                                  const uint8_t *header, uint32_t headerLen,
                                  const uint8_t *data, uint32_t dataLen,
                                  const uint8_t *mac);

/**
 * @brief  Grants @p partition the access @p access to the given area and to
 *         nothing else of it; all partitions without a grant have no access.
 *         Called from ShM_Init only. [ASIL D, security relevant]
 * @return SHM_E_OK or SHM_E_FAULT
 */
ShM_ReturnType ShM_Port_MemProtApply(ShM_PartitionIdType partition,
                                     const volatile uint32_t *base, uint32_t words,
                                     ShM_AccessType access);

/**
 * @brief  Reads back the effective protection setting and compares it with the
 *         expected grant. Called cyclically. [ASIL D, security relevant]
 * @return SHM_E_OK or SHM_E_FAULT
 */
ShM_ReturnType ShM_Port_MemProtVerify(ShM_PartitionIdType partition,
                                      const volatile uint32_t *base, uint32_t words,
                                      ShM_AccessType access);

/**
 * @brief  Reports a safety and / or security event. Must not block and must
 *         be callable from every partition. @p channel is SHM_CHANNEL_NONE
 *         for module level events.
 */
void ShM_Port_ReportEvent(ShM_ChannelIdType channel, ShM_EventType event);

#endif /* SHM_PORT_H */
