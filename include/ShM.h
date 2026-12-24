/**
 * @file    ShM.h
 * @brief   Shared Memory Manager (ShM) - public API.
 *
 * ShM exchanges data between software partitions (OS-Applications / cores) of
 * one microcontroller through statically configured shared RAM. It provides
 *
 *  - spatial freedom from interference by a single-owner memory layout that is
 *    enforced by the MPU,
 *  - end-to-end data protection (CRC-32, data id, 64-bit counter, timeout),
 *  - optional authentication and replay protection (AES-128 CMAC),
 *  - wait-free / lock-free transport without any cross-core lock.
 *
 * Reentrancy: all functions are reentrant for different channels. For one
 * endpoint (one partition on one channel) ShM_Write / ShM_Read /
 * ShM_MainFunction must not preempt each other (AoU-04).
 */
#ifndef SHM_H
#define SHM_H

#include "ShM_Types.h"
#include "ShM_CfgTypes.h"

#define SHM_VENDOR_ID           (0xFFFFU)
#define SHM_SW_MAJOR_VERSION    (0U)
#define SHM_SW_MINOR_VERSION    (1U)
#define SHM_SW_PATCH_VERSION    (0U)

/**
 * @brief  Validates the configuration, clears all shared areas, applies the
 *         memory protection and starts all partitions.
 * @pre    Trusted (privileged) context, single-threaded start-up phase.
 * @return SHM_E_OK, SHM_E_ACCESS, SHM_E_CONFIG, SHM_E_FAULT
 */
ShM_ReturnType ShM_Init(void);

/**
 * @brief  Stops all partitions and zeroises shared areas and contexts.
 * @pre    Trusted (privileged) context, no endpoint active.
 * @return SHM_E_OK, SHM_E_ACCESS, SHM_E_CONFIG
 */
ShM_ReturnType ShM_DeInit(void);

/**
 * @brief  Publishes a new value (state channel) or enqueues a message (queue).
 * @param  channel  channel on which the caller is the configured writer
 * @param  data     payload, private to the caller
 * @param  length   1 .. configured maximum length
 * @return SHM_E_OK, SHM_E_FULL, SHM_E_PARAM, SHM_E_UNINIT, SHM_E_ACCESS,
 *         SHM_E_PROTOCOL, SHM_E_CRYPTO, SHM_E_FAULT
 */
ShM_ReturnType ShM_Write(ShM_ChannelIdType channel, const uint8_t *data, uint32_t length);

/**
 * @brief  Reads and verifies the latest value (state) or next message (queue).
 *
 * The payload is copied into @p buffer first and verified on that private copy
 * (no time-of-check / time-of-use window). On every return value other than
 * SHM_E_OK the buffer does not contain usable data: it is either untouched
 * (SHM_E_NO_NEW_DATA, SHM_E_TIMEOUT, early rejections) or zeroised, and
 * @p length is 0.
 *
 * @param  channel     channel on which the caller is a configured reader
 * @param  buffer      destination, private to the caller
 * @param  bufferSize  must be >= configured maximum length of the channel
 * @param  length      out: number of valid bytes in @p buffer
 * @return SHM_E_OK, SHM_E_NO_NEW_DATA, SHM_E_TIMEOUT, SHM_E_BUSY,
 *         SHM_E_INTEGRITY, SHM_E_AUTH, SHM_E_SEQUENCE, SHM_E_PROTOCOL,
 *         SHM_E_CRYPTO, SHM_E_PARAM, SHM_E_UNINIT, SHM_E_ACCESS, SHM_E_FAULT
 */
ShM_ReturnType ShM_Read(ShM_ChannelIdType channel, uint8_t *buffer, uint32_t bufferSize,
                        uint32_t *length);

/**
 * @brief  Returns the reception state of @p channel for the calling reader.
 * @return SHM_E_OK, SHM_E_PARAM, SHM_E_UNINIT, SHM_E_ACCESS, SHM_E_FAULT
 */
ShM_ReturnType ShM_GetChannelState(ShM_ChannelIdType channel, ShM_ChannelStateType *state);

/**
 * @brief  Returns the module state of the calling partition.
 *         Any inconsistency is reported as SHM_STATE_FAULT.
 */
ShM_StateType ShM_GetState(void);

/**
 * @brief  Cyclic supervision for the calling partition: configuration
 *         signature, redundancy of private contexts, guard words, scrubbing of
 *         published indices, MPU read-back and timeout supervision.
 *         Period: see AoU-06.
 */
void ShM_MainFunction(void);

/**
 * @brief  Puts the calling partition into SHM_STATE_FAULT: from now on it
 *         neither sends nor receives (fail-silent). Its readers see a timeout
 *         after the configured time and use their substitute values. Only
 *         ShM_Init() ends the state.
 *
 *         For a supervision outside the stack that finds the partition no
 *         longer trustworthy, e.g. the memory protection checks of the port.
 *         ShM_MainFunction() does the same on its own when the read-back of
 *         the memory protection fails and the partition is configured with
 *         SHM_REACTION_FAIL_SILENT.
 * @return SHM_E_OK, SHM_E_ACCESS (caller is no partition)
 */
ShM_ReturnType ShM_EnterSafeState(void);

#endif /* SHM_H */
