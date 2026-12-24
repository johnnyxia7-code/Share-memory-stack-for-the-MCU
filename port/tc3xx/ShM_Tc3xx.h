/**
 * @file    ShM_Tc3xx.h
 * @brief   Port of the Shared Memory Manager to Infineon AURIX TC3xx with an
 *          AUTOSAR Classic OS (scalability class 3 or 4, multi-core) and the
 *          HSM reached through the AUTOSAR crypto stack (Csm).
 *
 * Mapping of the port interface (include/ShM_Port.h):
 *
 *   caller identity     GetApplicationID()               [SWS_Os_00261]
 *   trusted context     PSW.IO == supervisor
 *   tick                one window register of the system timer STM
 *   epoch               trip counter of ShM_FvM (bsw/ShM_FvM.h, stored by Fee)
 *   atomic load/store   aligned 32-bit access + DSYNC
 *   MAC                 Csm_MacGenerate / Csm_MacVerify, streaming, HSM job
 *   memory protection   configured in the OS (static); the port verifies it
 *                       with CheckTaskMemoryAccess / CheckISRMemoryAccess
 *                       [SWS_Os_00513, SWS_Os_00512] and by register read-back
 *   events              latched per partition, forwarded to Dem / IdsM by
 *                       ShM_Tc3xx_DispatchEvents()
 *
 * See docs/07_TC3xx_AUTOSAR_Integration.md.
 */
#ifndef SHM_TC3XX_H
#define SHM_TC3XX_H

#include "Std_Types.h"
#include "Os.h"
#include "ShM_Types.h"

/* ------------------------------------------------------------------------- */
/* Configuration data model                                                  */
/* ------------------------------------------------------------------------- */

/** Bit n set: shared areas may be located in address segment n.
 *  Default: DSPR of every core (global addresses, segments 1 and 3..7) and
 *  the non-cached view of DLMU / LMU (segment 0xB). Not allowed: the cached
 *  view (segment 9), because each core has its own data cache, and the core
 *  local view of the DSPR (segment 0xD), which addresses different memory on
 *  each core. */
#define SHM_TC3XX_SEGMENTS_DEFAULT  (0x08FAU)

/** Marks a latched event; the low 16 bits hold the channel. */
#define SHM_TC3XX_EVT_PENDING       (0x80000000U)

/** Event latch. One object per partition plus one for privileged callers,
 *  each linked into the private RAM of its owner. */
typedef struct
{
    uint32_t pending[SHM_EVT_COUNT];    /**< SHM_TC3XX_EVT_PENDING | channel, 0: none */
    uint32_t count[SHM_EVT_COUNT];      /**< saturating statistics counter            */
} ShM_Tc3xx_EventLatchType;

/** One ShM partition = one OS-Application. */
typedef struct
{
    ApplicationType           application;  /**< OS-Application of the partition       */
    const TaskType           *tasks;        /**< every task that calls ShM             */
    uint32_t                  numTasks;
    const ISRType            *isrs;         /**< every category 2 ISR that calls ShM   */
    uint32_t                  numIsrs;
    ShM_Tc3xx_EventLatchType *latch;        /**< private RAM of the partition          */
    bool                      userMode;     /**< true: non-trusted OS-Application. It
                                                 runs in user mode, confined by the MPU,
                                                 and its MPU registers are read back.
                                                 false: trusted OS-Application, which the
                                                 MPU does not confine                     */
} ShM_Tc3xx_PartitionCfgType;

#define SHM_TC3XX_JOB_GENERATE      ((uint8_t)0x6AU)
#define SHM_TC3XX_JOB_VERIFY        ((uint8_t)0x95U)

/** Binds a key slot of ShM to one Csm job of one partition. */
typedef struct
{
    uint32_t            keyId;      /**< ShM_ChannelCfgType.keyId                   */
    ShM_PartitionIdType partition;  /**< only this partition may use the job        */
    uint8_t             usage;      /**< SHM_TC3XX_JOB_GENERATE / _VERIFY           */
    uint32              csmJobId;   /**< CsmJobId, processed synchronously          */
} ShM_Tc3xx_JobCfgType;

/** Expected content of a protection register that is static at run time,
 *  e.g. the bus level protection of DSPR / DLMU (CPUx_SPR_SPROT_*,
 *  CPUx_DLMU_SPROT_*). */
typedef struct
{
    const volatile uint32_t *reg;
    uint32_t                 mask;
    uint32_t                 expected;
} ShM_Tc3xx_RegCheckType;

typedef struct
{
    const ShM_Tc3xx_PartitionCfgType *partitions;     /**< index = ShM_PartitionIdType */
    uint32_t                          numPartitions;
    const ShM_Tc3xx_JobCfgType       *jobs;
    uint32_t                          numJobs;
    const ShM_Tc3xx_RegCheckType     *regChecks;
    uint32_t                          numRegChecks;
    const volatile uint32_t          *tickRegister;   /**< e.g. STM0_TIM4              */
    uint32_t                          segmentMask;    /**< SHM_TC3XX_SEGMENTS_DEFAULT  */
    bool                              readIsolation;  /**< third parties must not read */
    ShM_Tc3xx_EventLatchType         *privilegedLatch;/**< supervisor mode callers     */
} ShM_Tc3xx_ConfigType;

/** The port configuration (provided by ShM_Tc3xx_Lcfg.c, located in ROM). */
extern const ShM_Tc3xx_ConfigType ShM_Tc3xx_Config;

/* ------------------------------------------------------------------------- */
/* Services of the port in addition to ShM_Port.h                            */
/* ------------------------------------------------------------------------- */

/**
 * @brief  Checks the complete access matrix: for every shared area and every
 *         task / ISR of every partition the OS must grant exactly the access
 *         the ShM configuration foresees (owner read/write, peer read-only,
 *         everybody else no write access and, if readIsolation is set, no
 *         read access). Every private object of ShM (partition state, writer
 *         and reader context) must be writable for its owner and for no
 *         other partition. Also compares the configured protection registers.
 *
 *         Call it from a task after StartOS, before the partitions exchange
 *         data, and cyclically at a low rate. A deviation is latched as
 *         SHM_EVT_MEMPROT.
 * @return SHM_E_OK or SHM_E_FAULT
 */
ShM_ReturnType ShM_Tc3xx_CheckIsolation(void);

/**
 * @brief  Reads the memory protection registers of the core for the calling
 *         task / ISR (SYSCON.PROTEN, PSW.PRS, DPRE_x, DPWE_x, DPRx_L / _U) and
 *         compares what they allow with the ShM configuration:
 *         - the memory protection is enabled and the caller runs in user mode,
 *         - the areas it owns and its own private objects can be read and
 *           written completely,
 *         - the areas of its peers can be read completely and no byte of them
 *           written,
 *         - no byte of any other area and of any foreign private object can
 *           be written and, if readIsolation is set, no byte of an unrelated
 *           area read.
 *
 *         The registers show the setting of the running context only: call it
 *         from every task and ISR class of every partition with userMode,
 *         after StartOS and cyclically at a low rate. A deviation is latched
 *         as SHM_EVT_MEMPROT. ShM_Port_MemProtVerify(), and with it
 *         ShM_MainFunction(), reads the same registers for the areas of the
 *         calling partition.
 * @return SHM_E_OK, SHM_E_FAULT (deviation, or called in supervisor mode),
 *         SHM_E_ACCESS (caller is no partition with userMode)
 */
ShM_ReturnType ShM_Tc3xx_CheckMpu(void);

/**
 * @brief  Reads and clears the latched occurrence of @p event.
 * @param  latch    latch of the calling partition
 * @param  channel  out: channel of the latest occurrence (may be
 *                  SHM_CHANNEL_NONE)
 * @return true if the event occurred since the last call
 */
bool ShM_Tc3xx_TakeEvent(ShM_Tc3xx_EventLatchType *latch, ShM_EventType event,
                         ShM_ChannelIdType *channel);

/**
 * @brief  Hands the latched events of the calling partition to
 *         ShM_Tc3xx_Cbk_Event(). A caller in supervisor mode also empties the
 *         latch of the privileged callers. Call it cyclically from a context
 *         of the partition that may use Dem / IdsM. [QM]
 */
void ShM_Tc3xx_DispatchEvents(void);

/**
 * @brief  Callout, provided by the integrator: maps an event to
 *         Dem_SetEventStatus() and / or IdsM_SetSecurityEvent(). Called from
 *         ShM_Tc3xx_DispatchEvents() only, never from a safety function.
 * @param  partition  reporting partition, SHM_PARTITION_INVALID for the
 *                    latch of the privileged callers
 */
void ShM_Tc3xx_Cbk_Event(ShM_PartitionIdType partition, ShM_ChannelIdType channel,
                         ShM_EventType event);

#endif /* SHM_TC3XX_H */
