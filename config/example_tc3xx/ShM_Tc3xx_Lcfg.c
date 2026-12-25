/**
 * @file    ShM_Tc3xx_Lcfg.c
 * @brief   Example configuration of the AURIX TC3xx / AUTOSAR port.
 *
 * Register addresses are those of the TC39x (Infineon register definition
 * files IfxStm_reg.h and IfxCpu_reg.h); check them for the derivative in use.
 */
#include "ShM_Tc3xx.h"
#include "ShM_Tc3xx_SafeState.h"
#include "ShM_Tc3xx_Hw.h"
#include "ShM_Lcfg.h"
#include "Csm.h"

/* ------------------------------------------------------------------------- */
/* Event latches (private RAM of the owner)                                  */
/* ------------------------------------------------------------------------- */
#define SHM_START_SEC_PRIVATE_SAFETY
#include "ShM_MemMap.h"
static ShM_Tc3xx_EventLatchType ShM_Tc3xx_Latch_Safety;
static ShM_Tc3xx_TrapTestType ShM_Tc3xx_TrapTest_Safety;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* Kept over a warm reset: a request that only the alive supervision answered
 * is found again at the next start. */
#define SHM_START_SEC_PRIVATE_SAFETY_NOINIT
#include "ShM_MemMap.h"
static ShM_Tc3xx_SafeStateRequestType ShM_Tc3xx_SafeStateRequest_Safety;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_CTRL
#include "ShM_MemMap.h"
static ShM_Tc3xx_EventLatchType ShM_Tc3xx_Latch_Ctrl;
static ShM_Tc3xx_TrapTestType ShM_Tc3xx_TrapTest_Ctrl;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* Kept over a warm reset: a request that only the alive supervision answered
 * is found again at the next start. */
#define SHM_START_SEC_PRIVATE_CTRL_NOINIT
#include "ShM_MemMap.h"
static ShM_Tc3xx_SafeStateRequestType ShM_Tc3xx_SafeStateRequest_Ctrl;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVATE_COM
#include "ShM_MemMap.h"
static ShM_Tc3xx_EventLatchType ShM_Tc3xx_Latch_Com;
static ShM_Tc3xx_TrapTestType ShM_Tc3xx_TrapTest_Com;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* Kept over a warm reset: a request that only the alive supervision answered
 * is found again at the next start. */
#define SHM_START_SEC_PRIVATE_COM_NOINIT
#include "ShM_MemMap.h"
static ShM_Tc3xx_SafeStateRequestType ShM_Tc3xx_SafeStateRequest_Com;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

#define SHM_START_SEC_PRIVILEGED
#include "ShM_MemMap.h"
static ShM_Tc3xx_EventLatchType ShM_Tc3xx_Latch_Privileged;
/* State of the safe state monitor: only trusted code can write it. */
static ShM_Tc3xx_SafeStateMonitorType ShM_Tc3xx_SafeStateMonitor;
/* Work data of the copy of the history in the non-volatile memory. It holds
 * the RAM block the NVRAM Manager reads from and writes to. */
static ShM_Tc3xx_SafeStateNvType ShM_Tc3xx_SafeStateNv;
/* Target of the MPU trap test: no non-trusted OS-Application can read or
 * write this section, and nothing uses the word. */
static volatile uint32_t ShM_Tc3xx_ProbeTarget;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* History of the ECU reaction: only trusted code can write it, and it is kept
 * over a warm reset. */
#define SHM_START_SEC_PRIVILEGED_NOINIT
#include "ShM_MemMap.h"
static ShM_Tc3xx_SafeStateHistoryType ShM_Tc3xx_SafeStateHistory;
#define SHM_STOP_SEC
#include "ShM_MemMap.h"

/* ------------------------------------------------------------------------- */
/* Partitions: OS-Application and every task / ISR that calls ShM            */
/* ------------------------------------------------------------------------- */
/* Per partition: the one task that uses the endpoints (ShM_Write, ShM_Read,
 * ShM_MainFunction; AoU-04) and the background task that forwards the events.
 * Isr_Com_Gateway transmits through ShM_Transmit(): the COM partition either
 * gives it a channel of its own or suspends category 2 interrupts around the
 * ShM calls of Task_Com_5ms on the same channel (AoU-04). */
static const TaskType ShM_Tc3xx_Tasks_Safety[] =
    { Task_Safety_1ms, Task_Safety_Background, Task_Safety_MpuProbe };
static const TaskType ShM_Tc3xx_Tasks_Ctrl[] =
    { Task_Ctrl_1ms, Task_Ctrl_Background, Task_Ctrl_MpuProbe };
static const TaskType ShM_Tc3xx_Tasks_Com[] =
    { Task_Com_5ms, Task_Com_Background, Task_Com_MpuProbe };
static const ISRType ShM_Tc3xx_Isrs_Com[] = { Isr_Com_Gateway };

static const ShM_Tc3xx_PartitionCfgType ShM_Tc3xx_Partitions[SHM_NUM_PARTITIONS] =
{
    /* SHM_PARTITION_SAFETY */
    /* ASIL D: a violation of the memory protection stops the ECU */
    { OsApp_Safety, ShM_Tc3xx_Tasks_Safety, 3U, NULL, 0U, &ShM_Tc3xx_Latch_Safety, true,
      &ShM_Tc3xx_TrapTest_Safety, Task_Safety_MpuProbe, &ShM_Tc3xx_ProbeTarget, true,
      PRO_SHUTDOWN },
    /* SHM_PARTITION_CTRL */
    { OsApp_Ctrl, ShM_Tc3xx_Tasks_Ctrl, 3U, NULL, 0U, &ShM_Tc3xx_Latch_Ctrl, true,
      &ShM_Tc3xx_TrapTest_Ctrl, Task_Ctrl_MpuProbe, &ShM_Tc3xx_ProbeTarget, true,
      PRO_SHUTDOWN },
    /* SHM_PARTITION_COM */
    /* QM: a violation ends the OS-Application only, the ASIL partitions see
     * the timeout of its channels */
    { OsApp_Com, ShM_Tc3xx_Tasks_Com, 3U, ShM_Tc3xx_Isrs_Com, 1U, &ShM_Tc3xx_Latch_Com, true,
      &ShM_Tc3xx_TrapTest_Com, Task_Com_MpuProbe, &ShM_Tc3xx_ProbeTarget, true,
      PRO_TERMINATEAPPL }
};

/* ------------------------------------------------------------------------- */
/* Csm jobs: one job per key, partition and usage. The jobs of one key refer */
/* to two HSM key slots with the same key value: "generate" allowed only for */
/* the slot of the writer, "verify only" for the slot of the reader.         */
/* ------------------------------------------------------------------------- */
static const ShM_Tc3xx_JobCfgType ShM_Tc3xx_Jobs[] =
{
    { SHM_KEY_TORQUE_REQUEST, SHM_PARTITION_CTRL, SHM_TC3XX_JOB_GENERATE,
      CsmConf_CsmJob_ShM_TorqueRequest_Generate },
    { SHM_KEY_TORQUE_REQUEST, SHM_PARTITION_SAFETY, SHM_TC3XX_JOB_VERIFY,
      CsmConf_CsmJob_ShM_TorqueRequest_Verify },
    { SHM_KEY_COM_COMMAND, SHM_PARTITION_COM, SHM_TC3XX_JOB_GENERATE,
      CsmConf_CsmJob_ShM_ComCommand_Generate },
    { SHM_KEY_COM_COMMAND, SHM_PARTITION_SAFETY, SHM_TC3XX_JOB_VERIFY,
      CsmConf_CsmJob_ShM_ComCommand_Verify }
};

/* ------------------------------------------------------------------------- */
/* Static protection registers that are read back                            */
/* ------------------------------------------------------------------------- */
/* Bus level write protection of the DLMU of CPU0, region 0, where the shared
 * areas are linked (write access enable per master tag). The register is set
 * by the start-up code under Safety ENDINIT protection. The expected value
 * below is a placeholder: derive it from the master tag identifiers in the
 * user manual of the derivative. */
#define SHM_TC3XX_CPU0_DLMU_SPROT_RGNACCENA0_W  (0xF880E208U)
#define SHM_TC3XX_EXPECTED_ACCEN                (0x0000003FU)

static const ShM_Tc3xx_RegCheckType ShM_Tc3xx_RegChecks[] =
{
    { SHM_TC3XX_SFR(SHM_TC3XX_CPU0_DLMU_SPROT_RGNACCENA0_W), 0xFFFFFFFFU,
      SHM_TC3XX_EXPECTED_ACCEN }
};

/* ------------------------------------------------------------------------- */
/* Port configuration                                                        */
/* ------------------------------------------------------------------------- */
/* STM0_TIM4: bits 47..16 of the 64-bit system timer of CPU0. One read gives a
 * coherent 32-bit value; resolution 2^16 / fSTM, wrap after 2^48 / fSTM. */
#define SHM_TC3XX_STM0_TIM4     (0xF0001020U)

const ShM_Tc3xx_ConfigType ShM_Tc3xx_Config =
{
    .partitions = ShM_Tc3xx_Partitions,
    .numPartitions = SHM_NUM_PARTITIONS,
    .jobs = ShM_Tc3xx_Jobs,
    .numJobs = 4U,
    .regChecks = ShM_Tc3xx_RegChecks,
    .numRegChecks = 1U,
    .tickRegister = SHM_TC3XX_SFR(SHM_TC3XX_STM0_TIM4),
    .segmentMask = SHM_TC3XX_SEGMENTS_DEFAULT,
    .readIsolation = true,
    .privilegedLatch = &ShM_Tc3xx_Latch_Privileged,
    /* lost memory protection and a partition that became silent */
    .safeStateEvents = SHM_TC3XX_EVENT_BIT(SHM_EVT_MEMPROT) |
                       SHM_TC3XX_EVENT_BIT(SHM_EVT_INTERNAL_FAULT),
    .otherReaction = PRO_SHUTDOWN
};

/* ------------------------------------------------------------------------- */
/* ECU reaction to a safe state request (ShM_Tc3xx_SafeState.h)              */
/* ------------------------------------------------------------------------- */

/* Number of the software alarm (ALM10[n]) reserved for ShM. The integration
 * configures its reaction in the SMU: here assumed to be the fault
 * signalling protocol, which opens the external safety path. */
#define SHM_TC3XX_SMU_SW_ALARM          (3U)

/* Time for the external safety path and for the storage of the event before
 * the watchdog resets the ECU: 5 cycles of the 10 ms task of the monitor. */
#define SHM_TC3XX_RESET_DELAY_CYCLES    (5U)

/* Three starts in a row may end in the reaction. The fourth start is locked:
 * fault signalled, no reset, no data exchange. With the copy of the history
 * in the non-volatile memory the lock outlasts the supply: it ends with the
 * diagnostic routine ShM_Tc3xx_Diag_EraseHistory_Start() and a reset. */
#define SHM_TC3XX_RESET_LIMIT           (3U)

/* 60 s without request, in cycles of the 10 ms task of the monitor, and the
 * count starts again. */
#define SHM_TC3XX_HEAL_CYCLES           (6000U)

/* Copy of the history in the non-volatile memory. Before the OS runs the
 * read job may take as many steps of the memory stack as the jobs of the
 * freshness value manager (SHM_FVM_MAX_POLL_CYCLES); a write job is reported
 * as failed after 500 ms. The write of a reaction that the watchdog reset
 * overtakes (SHM_TC3XX_RESET_DELAY_CYCLES) is repeated in the next start. */
#define SHM_TC3XX_NV_READ_POLLS         (20000U)
/* The read and the verification of the MAC are repeated twice before the
 * start decides that there is no authentic copy: with nvFailClosed that
 * decision locks the ECU until a workshop visit, and one refused request or
 * one failed job shall not be enough for it. */
#define SHM_TC3XX_NV_READ_RETRIES       (2U)
/* Before each repetition the start-up waits 10 ms (ShM_Tc3xx_Cbk_NvRetryWait
 * in ShM_Tc3xx_Cbk.c): a memory stack or an HSM that is not ready at the
 * first request gets 20 ms in all. To be set from what the real ones need
 * after a reset, against the start-up budget. */
#define SHM_TC3XX_NV_RETRY_WAIT_MS      (10U)
#define SHM_TC3XX_NV_WRITE_CYCLES       (50U)

/* The copy is a redundant NvM block and carries an AES-128 CMAC of the HSM.
 * What a start does that needs the copy and finds no authentic one is a
 * decision of the project:
 *   false  no history from the memory. The ECU stays available after a
 *          fault of the data flash; whoever can destroy the block ends a
 *          lock.
 *   true   that start is locked until the erase routine has run and the
 *          ECU was reset. Nobody without the key of the HSM can end a lock
 *          by destroying or replacing the block.
 * The example fails closed. Consequence: a new ECU, an ECU with new data
 * flash content and an ECU that lost both NV blocks start locked. The erase
 * routine (ShM_Tc3xx_Diag.h) and a reset are therefore a step at the end of
 * line and after such a repair. A project that decides otherwise sets the
 * macro in its build; the tests run both. */
#ifndef SHM_TC3XX_NV_FAIL_CLOSED
#define SHM_TC3XX_NV_FAIL_CLOSED        (true)
#endif

/* A request of every partition leads to the ECU reaction: a deviating memory
 * protection of the QM partition endangers the ASIL partitions as well. */
static const ShM_Tc3xx_SafeStatePartitionCfgType ShM_Tc3xx_SafeStatePartitions[SHM_NUM_PARTITIONS] =
{
    /* SHM_PARTITION_SAFETY */
    { &ShM_Tc3xx_SafeStateRequest_Safety, true, true,
      WdgMConf_WdgMSupervisedEntity_ShM_Safety, WdgMConf_WdgMCheckpoint_ShM_Safety_Alive },
    /* SHM_PARTITION_CTRL */
    { &ShM_Tc3xx_SafeStateRequest_Ctrl, true, true,
      WdgMConf_WdgMSupervisedEntity_ShM_Ctrl, WdgMConf_WdgMCheckpoint_ShM_Ctrl_Alive },
    /* SHM_PARTITION_COM */
    { &ShM_Tc3xx_SafeStateRequest_Com, true, true,
      WdgMConf_WdgMSupervisedEntity_ShM_Com, WdgMConf_WdgMCheckpoint_ShM_Com_Alive }
};

const ShM_Tc3xx_SafeStateConfigType ShM_Tc3xx_SafeStateConfig =
{
    .partitions        = ShM_Tc3xx_SafeStatePartitions,
    .monitor           = &ShM_Tc3xx_SafeStateMonitor,
    .monitorEntity     = WdgMConf_WdgMSupervisedEntity_ShM_Monitor,
    .monitorCheckpoint = WdgMConf_WdgMCheckpoint_ShM_Monitor_Alive,
    .smuAlarm          = SHM_TC3XX_SMU_SW_ALARM,
    .activateFsp       = true,
    .resetDelay        = SHM_TC3XX_RESET_DELAY_CYCLES,
    .history           = &ShM_Tc3xx_SafeStateHistory,
    .resetLimit        = SHM_TC3XX_RESET_LIMIT,
    .healCycles        = SHM_TC3XX_HEAL_CYCLES,
    .nvBlock           = NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory,
    .nv                = &ShM_Tc3xx_SafeStateNv,
    .nvReadPolls       = SHM_TC3XX_NV_READ_POLLS,
    .nvReadRetries     = SHM_TC3XX_NV_READ_RETRIES,
    .nvRetryWaitMs     = SHM_TC3XX_NV_RETRY_WAIT_MS,
    .nvWriteCycles     = SHM_TC3XX_NV_WRITE_CYCLES,
    .nvMacGenerateJob  = CsmConf_CsmJob_ShM_History_Generate,
    .nvMacVerifyJob    = CsmConf_CsmJob_ShM_History_Verify,
    .nvFailClosed      = SHM_TC3XX_NV_FAIL_CLOSED
};
