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

/** Highest number of a software alarm (alarm group 10, argument of the
 *  SMU_Alarm command: 4 bits). */
#define SHM_TC3XX_SAFESTATE_MAX_ALARM       (15U)

/** Bits of ShM_Tc3xx_SafeState_GetStatus(). */
#define SHM_TC3XX_SAFESTATE_REACTING        (0x01U)    /**< the monitor has started the reaction     */
#define SHM_TC3XX_SAFESTATE_ALARM           (0x02U)    /**< the SMU confirmed the last alarm command */
#define SHM_TC3XX_SAFESTATE_ALARM_FAILED    (0x04U)    /**< the SMU did not confirm it               */
#define SHM_TC3XX_SAFESTATE_RESET           (0x08U)    /**< a watchdog reset was requested           */

/** A safe state request. Anything but the idle pattern is a request. */
typedef struct
{
    uint32_t state;
    uint32_t cause;     /**< first cause: event << 24 | partition << 16 | channel */
} ShM_Tc3xx_SafeStateRequestType;

/** State of the monitor. Lives in RAM only trusted code can write. */
typedef struct
{
    uint32_t                       state;
    uint32_t                       stateInv;
    uint32_t                       cycles;      /**< monitor cycles since the reaction began */
    uint32_t                       status;      /**< SHM_TC3XX_SAFESTATE_* bits              */
    ShM_Tc3xx_SafeStateRequestType request;     /**< request of trusted code, no partition   */
} ShM_Tc3xx_SafeStateMonitorType;

typedef struct
{
    /** Request of the partition, in its private RAM. */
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
} ShM_Tc3xx_SafeStateConfigType;

/** Provided by the integration (link time configuration). */
extern const ShM_Tc3xx_SafeStateConfigType ShM_Tc3xx_SafeStateConfig;

/**
 * @brief  Withdraws every request and arms the monitor.
 * @pre    Supervisor mode, before StartOS and before ShM_Init(), after the
 *         SMU was configured.
 * @return SHM_E_OK; SHM_E_ACCESS if not called in supervisor mode;
 *         SHM_E_CONFIG if the alarm number does not exist. Nothing is
 *         changed in the two error cases.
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
 * @pre    Called cyclically by every supervised partition, in the task its
 *         alive supervision is configured for.
 */
void ShM_Tc3xx_SafeState_Alive(void);

/**
 * @brief  The monitor: starts and continues the ECU reaction, otherwise
 *         reports its own checkpoint.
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

#endif /* SHM_TC3XX_SAFESTATE_H */
