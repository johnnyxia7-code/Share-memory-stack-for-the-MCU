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
 */
#ifndef SHM_TC3XX_SAFESTATE_H
#define SHM_TC3XX_SAFESTATE_H

#include <stdbool.h>
#include <stdint.h>
#include "ShM_Types.h"
#include "WdgM.h"

/** ShM_Tc3xx_SafeStateConfigType::resetDelay: no watchdog reset while the
 *  SMU confirms the alarm. */
#define SHM_TC3XX_SAFESTATE_NO_RESET        (0xFFFFFFFFU)

/** ShM_Tc3xx_SafeStateConfigType::resetLimit: the starts are not counted
 *  against a limit. */
#define SHM_TC3XX_SAFESTATE_NO_LIMIT        (0U)

/** ShM_Tc3xx_SafeStateConfigType::healCycles: the count is cleared only by a
 *  loss of the RAM content or by ShM_Tc3xx_SafeState_ClearHistory(). */
#define SHM_TC3XX_SAFESTATE_NO_HEALING      (0xFFFFFFFFU)

/** Highest number of a software alarm (alarm group 10, argument of the
 *  SMU_Alarm command: 4 bits). */
#define SHM_TC3XX_SAFESTATE_MAX_ALARM       (15U)

/** Bits of ShM_Tc3xx_SafeState_GetStatus(). */
#define SHM_TC3XX_SAFESTATE_REACTING        (0x01U)    /**< the monitor has started the reaction     */
#define SHM_TC3XX_SAFESTATE_ALARM           (0x02U)    /**< the SMU confirmed the last alarm command */
#define SHM_TC3XX_SAFESTATE_ALARM_FAILED    (0x04U)    /**< the SMU did not confirm it               */
#define SHM_TC3XX_SAFESTATE_RESET           (0x08U)    /**< a watchdog reset was requested           */
#define SHM_TC3XX_SAFESTATE_LOCKED          (0x10U)    /**< reset limit reached: this start is locked */

/** Causes that are no event of ShM (see ShM_Tc3xx_SafeStateRequestType). */
#define SHM_TC3XX_SAFESTATE_CAUSE_NONE      (0x00000000U)
/** The monitor lost its state or was never armed. */
#define SHM_TC3XX_SAFESTATE_CAUSE_MONITOR   (0xFEFFFFFFU)
/** The history record was found damaged: one reaction is assumed. */
#define SHM_TC3XX_SAFESTATE_CAUSE_HISTORY   (0xFDFFFFFFU)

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
    uint32_t status;    /**< SHM_TC3XX_SAFESTATE_* bits stored last before that reset    */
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
 *         content of that RAM is not defined. The history is then discarded:
 *         a cold power-on ends a lock.
 */
bool ShM_Tc3xx_Cbk_WarmStart(void);

/**
 * @brief  Reads the history, withdraws every request and arms the monitor,
 *         or locks this start if the reset limit is reached.
 *
 * A request of a partition that is still stored and was not counted by the
 * monitor (the previous run ended on the watchdog path) is counted here.
 * In the locked case the SMU alarm is raised before the function returns.
 *
 * @pre    Supervisor mode, before StartOS and before ShM_Init(), after the
 *         SMU was configured.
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
 * @brief  Erases the history, for example by an authorised diagnostic
 *         routine after a repair. A lock of the running start stays until
 *         the next start.
 * @return SHM_E_OK; SHM_E_ACCESS if not called in supervisor mode.
 */
ShM_ReturnType ShM_Tc3xx_SafeState_ClearHistory(void);

#endif /* SHM_TC3XX_SAFESTATE_H */
