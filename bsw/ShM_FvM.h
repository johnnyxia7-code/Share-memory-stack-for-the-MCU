/**
 * @file    ShM_FvM.h
 * @brief   Freshness value manager of the Shared Memory Manager.
 *
 * The freshness value of ShM follows the construction "Freshness Value Based
 * on Multiple Freshness Counters" of AUTOSAR SecOC (SWS SecOC R22-11,
 * chapter 11.4):
 *
 *     bit 63 .. 40   trip counter (TripCnt), 24 bit
 *     bit 39 ..  0   message counter (MsgCnt), 40 bit
 *
 * The trip counter is incremented once for every start of the ECU (power-on,
 * wake-up, reset) and kept in data flash through the AUTOSAR Fee module. The
 * message counter is kept per channel by the ShM core and restarts with every
 * trip. There is no reset counter and no truncation: writer and reader are
 * started by the same ShM_Init() and the complete value is stored with every
 * message, so no synchronisation message is needed.
 *
 * Deviation from SecOC 11.4: at its maximum the trip counter does not wrap to
 * the initial value. ShM_FvM_Init() fails instead, because a wrap would make
 * recorded messages valid again.
 *
 * Storage: two Fee blocks, each holding one record
 *     magic | trip counter | inverted trip counter | CRC-32
 * At start-up the higher valid value is incremented, written over the other
 * block and read back before it is used. A loss of power during the write
 * therefore never destroys the only valid record.
 *
 * If only one block holds a usable record, the other one may have held the
 * higher value, i.e. the trip counter that was already used. The counter then
 * continues two above the surviving value, so that no value is used twice.
 *
 * The trip counter of a start is handed out once (ShM_FvM_TakeTripCounter).
 * A second ShM_Init() needs a new ShM_FvM_Init().
 */
#ifndef SHM_FVM_H
#define SHM_FVM_H

#include "Std_Types.h"
#include "ShM_FvM_Cfg.h"

/** Size of one record = configured size of both Fee blocks, in bytes. */
#define SHM_FVM_RECORD_LEN      (16U)

/** Largest usable trip counter (24 bit). */
#define SHM_FVM_TRIP_MAX        (0x00FFFFFFU)

typedef uint8 ShM_FvM_StatusType;
/** ShM_FvM_Init() not called or failed: no freshness, ShM_Init() will fail. */
#define SHM_FVM_UNINIT          ((ShM_FvM_StatusType)0x00U)
/** Trip counter of this start is stored and may be used. */
#define SHM_FVM_READY           ((ShM_FvM_StatusType)0xA5U)
/** No valid record in either block (new or erased data flash). */
#define SHM_FVM_NOT_PROVISIONED ((ShM_FvM_StatusType)0x3CU)
/** Fee did not accept or complete a job. */
#define SHM_FVM_MEM_ERROR       ((ShM_FvM_StatusType)0x5AU)
/** Trip counter has reached its maximum. */
#define SHM_FVM_EXHAUSTED       ((ShM_FvM_StatusType)0xC3U)
/** Trip counter of this start was handed out; it is not handed out again. */
#define SHM_FVM_USED            ((ShM_FvM_StatusType)0x99U)

/**
 * @brief  Reads both records, stores the next trip counter (highest value
 *         + 1, or + 2 if one record is lost) and reads it back. Synchronous: drives the memory stack through
 *         SHM_FVM_MEMSTACK_MAINFUNCTION() for at most SHM_FVM_MAX_POLL_CYCLES
 *         cycles per job.
 * @pre    Fls and Fee are initialised and idle, NvM does not use Fee yet.
 *         Trusted start-up context, before ShM_Init().
 * @return E_OK: status is SHM_FVM_READY. E_NOT_OK: see ShM_FvM_GetStatus().
 */
Std_ReturnType ShM_FvM_Init(void);

/**
 * @brief  Writes the first record into both blocks. Only succeeds if no block
 *         holds a valid record. For the end-of-line process and for the
 *         replacement of the data flash content in a workshop.
 * @pre    As ShM_FvM_Init(). Access to this service must be restricted by
 *         the integrator (e.g. authenticated diagnostic routine).
 * @return E_OK: records written, ShM_FvM_Init() may be called.
 */
Std_ReturnType ShM_FvM_Provision(void);

/**
 * @brief  Trip counter of the current start, 1 .. SHM_FVM_TRIP_MAX. For
 *         information (diagnostics); it does not hand the value out.
 * @return E_OK only if the status is SHM_FVM_READY or SHM_FVM_USED and the
 *         stored value is consistent; otherwise E_NOT_OK and *tripCounter
 *         is 0.
 */
Std_ReturnType ShM_FvM_GetTripCounter(uint32 *tripCounter);

/**
 * @brief  Hands the trip counter of the current start out as the epoch of
 *         one ShM_Init(). Succeeds once per ShM_FvM_Init(): the status
 *         changes from SHM_FVM_READY to SHM_FVM_USED, so that two
 *         initialisations never get the same value.
 * @pre    Trusted context (the state is not writable for a partition).
 * @return E_OK: *tripCounter is 1 .. SHM_FVM_TRIP_MAX. E_NOT_OK: no value,
 *         *tripCounter is 0.
 */
Std_ReturnType ShM_FvM_TakeTripCounter(uint32 *tripCounter);

/** @brief  SHM_FVM_READY / SHM_FVM_USED after a successful ShM_FvM_Init(),
 *          otherwise the reason why there is no trip counter. */
ShM_FvM_StatusType ShM_FvM_GetStatus(void);

#endif /* SHM_FVM_H */
