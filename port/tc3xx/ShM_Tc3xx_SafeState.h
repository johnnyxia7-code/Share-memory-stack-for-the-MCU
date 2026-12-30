/**
 * @file    ShM_Tc3xx_SafeState.h
 * @brief   ECU reaction to a safe state request of ShM on AURIX TC3xx:
 *          software alarm of the Safety Management Unit (SMU), fault
 *          signalling protocol and watchdog reset through the AUTOSAR
 *          Watchdog Manager (docs/07, chapter 3.7).
 *
 * Two independent paths lead to the safe state of the ECU:
 *
 *  1. A monitor in a trusted task raises an SMU software alarm as soon as it
 *     sees a request, checks that the SMU took it, and requests a watchdog
 *     reset if it did not or after a configured time. A request made in
 *     supervisor mode (ProtectionHook, start-up code) raises the alarm in the
 *     requesting call already.
 *  2. A partition that asked for the safe state no longer reports its
 *     checkpoint to the Watchdog Manager, and the monitor no longer reports
 *     its own. The alive supervision of the Watchdog Manager then stops
 *     serving the watchdog also if the monitor does not run.
 *
 * The reaction is latched in RAM that only trusted code can write and ends
 * with a reset only.
 *
 * A history record in RAM that keeps its content over a warm reset stores
 * the cause and the status of the last reaction and counts the starts that
 * ended in the reaction one after the other. When that count reaches the
 * configured limit, the next start is locked: the fault signal is raised
 * again, no further reset is requested, the watchdog is served, and the
 * start-up code is told not to start the data exchange.
 *
 * If a block of the NVRAM Manager is configured, the monitor keeps a copy of
 * the history in the non-volatile memory. A start after a loss of the supply
 * takes the history from there, so that the count and a lock outlast the
 * supply. The reaction never waits for the non-volatile memory: the RAM
 * record is written first, the copy follows in the monitor cycles after it
 * or, if the ECU was reset before, in the next start.
 *
 * The copy is a redundant block of the NVRAM Manager and carries an AES-128
 * CMAC that the HSM generates and verifies through the Csm. A record with a
 * wrong MAC is not used. Whether a start that needs the copy and finds no
 * authentic one has no history or is locked is a configuration
 * (ShM_Tc3xx_SafeStateConfigType::nvFailClosed).
 */
#ifndef SHM_TC3XX_SAFESTATE_H
#define SHM_TC3XX_SAFESTATE_H

#include <stdbool.h>
#include <stdint.h>
#include "ShM_Types.h"
#include "WdgM.h"
#include "NvM.h"
#include "Csm.h"

/** ShM_Tc3xx_SafeStateConfigType::resetDelay: no watchdog reset while the
 *  SMU confirms the alarm. */
#define SHM_TC3XX_SAFESTATE_NO_RESET        (0xFFFFFFFFU)

/** ShM_Tc3xx_SafeStateConfigType::resetLimit: the starts are not counted
 *  against a limit. */
#define SHM_TC3XX_SAFESTATE_NO_LIMIT        (0U)

/** ShM_Tc3xx_SafeStateConfigType::healCycles: the count is cleared only by a
 *  loss of the RAM content or by ShM_Tc3xx_SafeState_ClearHistory(). */
#define SHM_TC3XX_SAFESTATE_NO_HEALING      (0xFFFFFFFFU)

/** ShM_Tc3xx_SafeStateConfigType::nvBlock: the history is kept in RAM only
 *  (block 0 of the NVRAM Manager stands for the multi block requests). */
#define SHM_TC3XX_SAFESTATE_NO_NV           ((NvM_BlockIdType)0U)

/** Highest number of a software alarm (alarm group 10, argument of the
 *  SMU_Alarm command: 4 bits). */
#define SHM_TC3XX_SAFESTATE_MAX_ALARM       (15U)

/** Bits of ShM_Tc3xx_SafeState_GetStatus(). */
#define SHM_TC3XX_SAFESTATE_REACTING        (0x01U)    /**< the monitor has started the reaction     */
#define SHM_TC3XX_SAFESTATE_ALARM           (0x02U)    /**< the SMU confirmed the last alarm command */
#define SHM_TC3XX_SAFESTATE_ALARM_FAILED    (0x04U)    /**< the SMU did not confirm it               */
#define SHM_TC3XX_SAFESTATE_RESET           (0x08U)    /**< a watchdog reset was requested           */
#define SHM_TC3XX_SAFESTATE_LOCKED          (0x10U)    /**< reset limit reached: this start is locked */

/** Bits of ShM_Tc3xx_SafeState_GetNvStatus(). */
#define SHM_TC3XX_SAFESTATE_NV_NO_DATA      (0x01U)    /**< this start read no valid history from the non-volatile memory */
#define SHM_TC3XX_SAFESTATE_NV_PENDING      (0x02U)    /**< the non-volatile memory does not hold the present history yet  */
#define SHM_TC3XX_SAFESTATE_NV_FAILED       (0x04U)    /**< it could not be stored: attempts used up, or a job is overdue  */
#define SHM_TC3XX_SAFESTATE_NV_NOT_AUTHENTIC (0x08U)   /**< this start read a complete record whose MAC is wrong: changed outside this module */
#define SHM_TC3XX_SAFESTATE_NV_RETRIED      (0x10U)    /**< this start needed more than one attempt to read the copy or to verify its MAC */

/** Largest value of ShM_Tc3xx_SafeStateConfigType::nvReadRetries. */
#define SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES  (7U)
/** Largest value of ShM_Tc3xx_SafeStateConfigType::nvRetryWaitMs. */
#define SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT (1000U)

/** Length of the AES-128 CMAC of the copy in the non-volatile memory. */
#define SHM_TC3XX_SAFESTATE_NV_MAC_LEN      (16U)

/** Causes that are no event of ShM (see ShM_Tc3xx_SafeStateRequestType). */
#define SHM_TC3XX_SAFESTATE_CAUSE_NONE      (0x00000000U)
/** The monitor lost its state or was never armed. */
#define SHM_TC3XX_SAFESTATE_CAUSE_MONITOR   (0xFEFFFFFFU)
/** The history record was found damaged: one reaction is assumed. */
#define SHM_TC3XX_SAFESTATE_CAUSE_HISTORY   (0xFDFFFFFFU)
/** Cause handed out for a start that is locked because it had to rely on the
 *  copy in the non-volatile memory and found no authentic one
 *  (ShM_Tc3xx_SafeStateConfigType::nvFailClosed). */
#define SHM_TC3XX_SAFESTATE_CAUSE_NV        (0xFCFFFFFFU)

/** A safe state request. Anything but the idle pattern is a request. */
typedef struct
{
    uint32_t state;
    uint32_t cause;     /**< first cause: event << 24 | partition << 16 | channel */
} ShM_Tc3xx_SafeStateRequestType;

/** One copy of the history. */
typedef struct
{
    uint32_t magic;
    uint32_t count;     /**< starts in a row that ended in the reaction */
    uint32_t cause;     /**< cause of the last reaction                 */
    uint32_t status;    /**< SHM_TC3XX_SAFESTATE_* bits stored last; 0: this run has not reacted */
    uint32_t crc;       /**< CRC-32 of the four words above             */
} ShM_Tc3xx_SafeStateRecordType;

/** History of the reaction. Lives in RAM that only trusted code can write
 *  and that the start-up code does not initialise, so that it keeps its
 *  content over a warm reset. Two copies, written one after the other: a
 *  reset in the middle of an update leaves one of them complete. */
typedef struct
{
    ShM_Tc3xx_SafeStateRecordType record[2];
} ShM_Tc3xx_SafeStateHistoryType;

/** What the block of the NVRAM Manager holds: a record of the history and
 *  its AES-128 CMAC, computed by the HSM over the four words the CRC covers.
 *  The CRC tells a memory fault, the MAC a record that this ECU did not
 *  write. */
typedef struct
{
    ShM_Tc3xx_SafeStateRecordType record;
    uint8_t                       mac[SHM_TC3XX_SAFESTATE_NV_MAC_LEN];
} ShM_Tc3xx_SafeStateNvRecordType;

/** Work data of the copy in the non-volatile memory. Lives in RAM only
 *  trusted code can write. */
typedef struct
{
    /** The RAM block handed to the NVRAM Manager. Not touched while a job
     *  of the block is pending. */
    ShM_Tc3xx_SafeStateNvRecordType image;
    /** What the non-volatile memory holds, as far as known. */
    ShM_Tc3xx_SafeStateRecordType stored;
    uint32_t                      state;
    uint32_t                      cycles;      /**< monitor cycles the job is pending       */
    uint32_t                      attempts;    /**< failed attempts to store the image      */
    uint32_t                      noData;      /**< 0, NV_NO_DATA, or NV_NO_DATA | NV_NOT_AUTHENTIC */
    uint32_t                      retried;     /**< repetitions the read of this start needed */
} ShM_Tc3xx_SafeStateNvType;

/** State of the monitor. Lives in RAM only trusted code can write. */
typedef struct
{
    uint32_t                       state;
    uint32_t                       stateInv;
    uint32_t                       cycles;      /**< monitor cycles without request, or since the reaction began */
    uint32_t                       status;      /**< SHM_TC3XX_SAFESTATE_* bits              */
    uint32_t                       flags;       /**< internal                                */
    uint32_t                       count;       /**< copy of the history: count              */
    uint32_t                       cause;       /**< copy of the history: cause              */
    uint32_t                       lastCount;   /**< history as found at this start          */
    uint32_t                       lastCause;
    uint32_t                       lastStatus;
    ShM_Tc3xx_SafeStateRequestType request;     /**< request of trusted code, no partition   */
} ShM_Tc3xx_SafeStateMonitorType;

/** What ShM_Tc3xx_SafeState_TakeHistory() returns. */
typedef struct
{
    uint32_t count;     /**< starts in a row that ended in the reaction, before this one */
    uint32_t cause;     /**< cause of the last of them                                   */
    uint32_t status;    /**< SHM_TC3XX_SAFESTATE_* bits stored last before that reset; after a
                         *   loss of the supply: as the non-volatile memory holds them     */
    bool     locked;    /**< the reset limit is reached, this start is locked            */
} ShM_Tc3xx_SafeStateHistoryInfoType;

typedef struct
{
    /** Request of the partition, in its private RAM. If that RAM keeps its
     *  content over a warm reset, a request that only the watchdog path
     *  answered is counted and its cause kept at the next start. */
    ShM_Tc3xx_SafeStateRequestType *request;
    /** true: a request of this partition leads to the ECU reaction, and the
     *  partition withholds its checkpoint. false: the request is stored for
     *  diagnosis only. */
    bool                            ecuReaction;
    /** true: ShM_Tc3xx_SafeState_Alive() reports the checkpoint below. */
    bool                            supervised;
    WdgM_SupervisedEntityIdType     entity;
    WdgM_CheckpointIdType           checkpoint;
} ShM_Tc3xx_SafeStatePartitionCfgType;

typedef struct
{
    /** One entry per partition of ShM_Config, same order. */
    const ShM_Tc3xx_SafeStatePartitionCfgType *partitions;
    ShM_Tc3xx_SafeStateMonitorType            *monitor;
    /** Supervised entity and checkpoint of the monitor itself. */
    WdgM_SupervisedEntityIdType                monitorEntity;
    WdgM_CheckpointIdType                      monitorCheckpoint;
    /** Software alarm ALM10[smuAlarm], 0 ... SHM_TC3XX_SAFESTATE_MAX_ALARM.
     *  Its reaction (fault signalling protocol, reset, NMI) is configured in
     *  the SMU by the integration. */
    uint8_t                                    smuAlarm;
    /** true: additionally command the fault signalling protocol directly
     *  (SMU_ActivateFSP), independent of the reaction configured for the
     *  alarm. */
    bool                                       activateFsp;
    /** Monitor cycles between the start of the reaction and the request for
     *  a watchdog reset; 0 = in the same cycle. An alarm the SMU does not
     *  confirm leads to the reset at once, whatever this value is. */
    uint32_t                                   resetDelay;
    ShM_Tc3xx_SafeStateHistoryType            *history;
    /** Starts in a row that may end in the reaction. When the history holds
     *  this count, the next start is locked. SHM_TC3XX_SAFESTATE_NO_LIMIT:
     *  no lock. */
    uint32_t                                   resetLimit;
    /** Monitor cycles without request after which the count is cleared.
     *  SHM_TC3XX_SAFESTATE_NO_HEALING: never. */
    uint32_t                                   healCycles;
    /** Block of the NVRAM Manager with the copy of the history: one
     *  ShM_Tc3xx_SafeStateNvRecordType (36 bytes), management type
     *  NVM_BLOCK_REDUNDANT with a CRC of the NVRAM Manager, no RAM block of
     *  its own, used by this module only. SHM_TC3XX_SAFESTATE_NO_NV: the
     *  history is kept in RAM only and a loss of the supply ends a lock;
     *  the members below are then not used. */
    NvM_BlockIdType                            nvBlock;
    ShM_Tc3xx_SafeStateNvType                 *nv;
    /** ShM_Tc3xx_SafeState_Init(): calls of ShM_Tc3xx_Cbk_NvMainFunction()
     *  the read job may take in one attempt. */
    uint32_t                                   nvReadPolls;
    /** ShM_Tc3xx_SafeState_Init(): how often the read of the copy and the
     *  verification of its MAC are repeated before the start decides that
     *  there is no authentic copy; 0 ... SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES,
     *  a larger value is a configuration error. Repeated is what may be
     *  gone at the next request: a read request that was not accepted, a
     *  read job that ended with a failure, a Csm that returned an error.
     *  A read job that did not end within nvReadPolls is not requested
     *  again, because a job in progress cannot be ended: the next attempt
     *  waits another nvReadPolls for the same job, and the wait in front
     *  of it gives it time. Not repeated: a job of the block that is
     *  pending before the first request, a NVRAM Manager that does not
     *  tell its state then, a block reported as holding no data
     *  (NVM_REQ_NV_INVALIDATED), and a record that was read and is
     *  damaged or not authentic. The start then takes at most
     *  (nvReadRetries + 1) times nvReadPolls calls of the callout and as
     *  many jobs of the HSM, and nvReadRetries times nvRetryWaitMs. */
    uint32_t                                   nvReadRetries;
    /** ShM_Tc3xx_SafeState_Init(): time in milliseconds that is waited
     *  before each repetition of the read, for a memory stack or an HSM
     *  that is not ready yet. The wait is done by the callout
     *  ShM_Tc3xx_Cbk_NvRetryWait(). 0: no wait, the callout is not called.
     *  At most SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT; a larger value is a
     *  configuration error. */
    uint32_t                                   nvRetryWaitMs;
    /** Monitor cycles a write job may take before it is reported as failed. */
    uint32_t                                   nvWriteCycles;
    /** Synchronous Csm jobs (AES-128 CMAC in the HSM) that generate and
     *  verify the MAC of the copy. Both use a key of this ECU that no other
     *  job and no non-trusted OS-Application can use. */
    uint32                                     nvMacGenerateJob;
    uint32                                     nvMacVerifyJob;
    /** What a start does that has to rely on the copy (the RAM lost its
     *  content, or both RAM copies are damaged) and finds no authentic one:
     *  the copy cannot be read, is damaged, was never written, carries a
     *  wrong MAC, or the MAC cannot be verified.
     *  false: no history from the memory, as told by
     *         ShM_Tc3xx_SafeState_GetNvStatus(). Destroying the block ends a
     *         lock.
     *  true:  the reset limit counts as reached and the start is locked,
     *         cause SHM_TC3XX_SAFESTATE_CAUSE_NV, until the history was
     *         erased by trusted code and the ECU reset. A new ECU then needs
     *         that routine once at the end of line. Without a reset limit
     *         this has no effect. */
    bool                                       nvFailClosed;
} ShM_Tc3xx_SafeStateConfigType;

/** Provided by the integration (link time configuration). */
extern const ShM_Tc3xx_SafeStateConfigType ShM_Tc3xx_SafeStateConfig;

/**
 * @brief  Callout, provided by the integration: did the RAM with the history
 *         and with the requests of the partitions keep its content since the
 *         previous run?
 *
 * Called once by ShM_Tc3xx_SafeState_Init(), in supervisor mode.
 *
 * @return true after a warm reset (watchdog, SMU, software, reset pin with
 *         the supply present); false after a cold power-on and whenever the
 *         content of that RAM is not defined. The history in RAM is then
 *         discarded and the copy in the non-volatile memory used; without
 *         such a copy a cold power-on ends a lock.
 */
bool ShM_Tc3xx_Cbk_WarmStart(void);

/**
 * @brief  Callout, provided by the integration: runs the memory stack for one
 *         step (NvM_MainFunction and the main functions of the modules below
 *         it).
 *
 * Called by ShM_Tc3xx_SafeState_Init() only, before the OS runs, at most
 * ShM_Tc3xx_SafeStateConfigType::nvReadPolls times, while the read job of the
 * history is pending. Not called if no block is configured.
 */
void ShM_Tc3xx_Cbk_NvMainFunction(void);

/**
 * @brief  Callout, provided by the integration: waits before the read of the
 *         history is repeated.
 *
 * Called by ShM_Tc3xx_SafeState_Init() only, before the OS runs, in
 * supervisor mode: once before each repetition of the read, i.e. at most
 * ShM_Tc3xx_SafeStateConfigType::nvReadRetries times per start; not before
 * the first attempt and not after the last one. Not called if nvRetryWaitMs
 * is 0 or no block is configured. The read job of the block is pending
 * while it runs if it did not end in the attempt before: the callout may
 * run the memory stack, which gives that job time, and shall request
 * nothing for the block and not touch the RAM of this module.
 *
 * The callout shall return after that time also if its time base does not
 * run: the time of the start-up is bounded by it.
 *
 * @param  milliseconds  ShM_Tc3xx_SafeStateConfigType::nvRetryWaitMs, 1 ...
 *                       SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT
 */
void ShM_Tc3xx_Cbk_NvRetryWait(uint32_t milliseconds);

/**
 * @brief  Reads the history, withdraws every request and arms the monitor,
 *         or locks this start if the reset limit is reached.
 *
 * A request of a partition that is still stored and was not counted by the
 * monitor (the previous run ended on the watchdog path) is counted here.
 * In the locked case the SMU alarm is raised before the function returns.
 *
 * With a block of the NVRAM Manager configured, the copy of the history is
 * read first, with a bounded number of steps of the memory stack. After a
 * warm reset the history in RAM is the newer one and is used; after a loss
 * of the supply the copy is. Without a valid copy the count starts at zero.
 * If the RAM kept its content and both copies in it are damaged, one
 * reaction is added to the count of the non-volatile copy.
 *
 * @pre    Supervisor mode, before StartOS and before ShM_Init(), after the
 *         SMU was configured. With a block configured: after NvM_Init() and
 *         the initialisation of the modules below it, with no other job of
 *         the memory stack pending.
 * @return SHM_E_OK; SHM_E_FAULT if this start is locked: the caller shall
 *         not start the data exchange; SHM_E_ACCESS if not called in
 *         supervisor mode; SHM_E_CONFIG if the alarm number does not exist.
 *         Nothing is changed in the last two cases.
 */
ShM_ReturnType ShM_Tc3xx_SafeState_Init(void);

/**
 * @brief  Stores a safe state request. To be called by the callout
 *         ShM_Tc3xx_Cbk_SafeState() with its arguments.
 *
 * In user mode the request is stored in the private RAM of @p partition,
 * which must be the caller. In supervisor mode it is stored for
 * @p partition or, without a partition, in the RAM of the monitor, and the
 * SMU alarm is raised before the function returns. Neither Dem nor the
 * Watchdog Manager is called.
 */
void ShM_Tc3xx_SafeState_Request(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                                 ShM_EventType event);

/**
 * @brief  Reports the checkpoint of the calling partition to the Watchdog
 *         Manager unless the partition asked for the safe state of the ECU.
 *         In a locked start it is always reported.
 * @pre    Called cyclically by every supervised partition, in the task its
 *         alive supervision is configured for.
 */
void ShM_Tc3xx_SafeState_Alive(void);

/**
 * @brief  The monitor: starts and continues the ECU reaction, otherwise
 *         reports its own checkpoint. In a locked start it raises the SMU
 *         alarm in every cycle, requests no reset and reports its
 *         checkpoint.
 *
 * After that, in every case, it brings the copy of the history in the
 * non-volatile memory up to date: at most one request to the NVRAM Manager
 * per cycle, a new one only when the previous one has ended, and at most
 * three attempts for the same content.
 *
 * @pre    Called cyclically from a task of a trusted OS-Application
 *         (supervisor mode). Its period is the reaction time to a request
 *         made in user mode. Without supervisor mode it does nothing, which
 *         the alive supervision of its checkpoint reveals.
 */
void ShM_Tc3xx_SafeState_MainFunction(void);

/** @return true if @p partition has a request stored, or does not exist.
 *          Callable by the partition itself and by trusted code. */
bool ShM_Tc3xx_SafeState_IsRequested(ShM_PartitionIdType partition);

/** @return true if a request that leads to the ECU reaction is stored or
 *          the reaction has started. Trusted code only. */
bool ShM_Tc3xx_SafeState_IsPending(void);

/** @return SHM_TC3XX_SAFESTATE_* bits. Trusted code only. */
uint32_t ShM_Tc3xx_SafeState_GetStatus(void);

/**
 * @brief  Hands out, once per start, what the history held when this start
 *         began: for the event memory of the ECU.
 * @return SHM_E_OK: @p info is filled, the previous run ended in the
 *         reaction; SHM_E_NO_NEW_DATA: it did not, or the history was taken
 *         already; SHM_E_ACCESS if not called in supervisor mode;
 *         SHM_E_PARAM for a null pointer. @p info is written for SHM_E_OK
 *         only.
 */
ShM_ReturnType ShM_Tc3xx_SafeState_TakeHistory(ShM_Tc3xx_SafeStateHistoryInfoType *info);

/**
 * @brief  Erases the history in RAM, for example by an authorised diagnostic
 *         routine after a repair (ShM_Tc3xx_Diag_EraseHistory_Start()). A
 *         lock of the running start stays until the next start. The copy in
 *         the non-volatile memory follows in the monitor cycles after the
 *         call: see ShM_Tc3xx_SafeState_GetNvStatus().
 * @return SHM_E_OK; SHM_E_ACCESS if not called in supervisor mode.
 */
ShM_ReturnType ShM_Tc3xx_SafeState_ClearHistory(void);

/**
 * @brief  State of the copy of the history in the non-volatile memory.
 * @return SHM_TC3XX_SAFESTATE_NV_* bits; 0 if the non-volatile memory holds
 *         the present history, if no block is configured, and if not called
 *         in supervisor mode.
 */
uint32_t ShM_Tc3xx_SafeState_GetNvStatus(void);

#endif /* SHM_TC3XX_SAFESTATE_H */
