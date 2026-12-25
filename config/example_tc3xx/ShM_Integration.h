/**
 * @file    ShM_Integration.h
 * @brief   Example integration of ShM into an AUTOSAR Classic start-up and
 *          task schedule on AURIX TC3xx.
 *
 * Start-up on the master core (CPU0), in this order:
 *
 *   EcuM_Init
 *     driver initialisation: Mcu, ..., Fls_17_Dmu_Init, Fee_Init, NvM_Init,
 *                            crypto driver, CryIf_Init, Csm_Init (HSM ready),
 *                            Smu, Wdg, WdgM_Init
 *     ShM_Integration_InitPreOs()       supervisor mode, before StartCore()
 *       ShM_Tc3xx_SafeState_Init()      reads the copy of the history with a
 *                                       single block read of the NVRAM Manager,
 *                                       has its MAC verified by the HSM,
 *                                       decides on the lock, arms the monitor
 *       ShM_FvM_Init()                  increments the trip counter in Fee
 *       ShM_Init()                      validates, clears, starts all partitions
 *     StartCore(CPU1), StartCore(CPU2)
 *   StartOS
 *     NvM_ReadAll (uses Fee from here on)
 *     first activation of a task:
 *     ShM_Integration_CheckAfterStartOs() checks the MPU setup of the OS
 *
 * A result other than SHM_E_OK keeps the ECU in its safe state.
 *
 * SHM_E_FAULT from ShM_Integration_InitPreOs() without a call of ShM_Init()
 * is the locked start: the configured number of starts in a row ended in the
 * ECU reaction. The OS is started all the same, so that the watchdog is
 * served and diagnostics can read the cause; the applications do not run
 * their functions. The history is also kept in the redundant NvM block
 * ShM_SafeStateHistory, signed by the HSM, so the lock outlasts the supply.
 * This example fails closed (SHM_TC3XX_NV_FAIL_CLOSED in ShM_Tc3xx_Lcfg.c): a
 * start after a loss of the supply that finds no authentic copy is a locked
 * start as well. That includes the first start of a new ECU: the routine
 * below and a reset are a step at the end of line. The lock ends when the
 * routine ShM_Tc3xx_Diag_EraseHistory_Start() (ShM_Tc3xx_Diag.h), configured
 * in the Dcm for the service RoutineControl, erased the history and the ECU
 * was reset.
 *
 * ShM_Integration_Task_Bsw_10ms() reports the Dem event ShM_HistoryStorage
 * when the copy cannot be brought up to date, the Dem event ShM_HistoryRead
 * when the read of the copy or the verification of its MAC had to be
 * repeated at this start, and the security event ShM_HistoryForged when the
 * stored record carries a wrong MAC.
 */
#ifndef SHM_INTEGRATION_H
#define SHM_INTEGRATION_H

#include <stdbool.h>
#include "ShM_Types.h"
#include "ShM_Tc3xx_SafeState.h"

ShM_ReturnType ShM_Integration_InitPreOs(void);
ShM_ReturnType ShM_Integration_CheckAfterStartOs(void);

/** Bodies of the tasks that serve ShM.
 *
 *  One task per partition calls ShM_MainFunction(); the application calls
 *  ShM_Write() and ShM_Read() of the partition in that same task (AoU-04).
 *  Its period is at most half of the shortest timeout the partition
 *  supervises (AoU-06): SAFETY 1 ms for the 5 ms timeout of TORQUE_REQUEST,
 *  CTRL 1 ms and COM 5 ms for the 30 ms timeout of VEHICLE_STATE.
 *
 *  One background task per partition forwards the latched events of that
 *  partition to Dem and IdsM; it uses no endpoint of ShM. Without it the
 *  events of the partition are never reported. */
void ShM_Integration_Task_Safety_1ms(void);
void ShM_Integration_Task_Safety_Background(void);
void ShM_Integration_Task_Ctrl_1ms(void);
void ShM_Integration_Task_Ctrl_Background(void);
void ShM_Integration_Task_Com_5ms(void);
void ShM_Integration_Task_Com_Background(void);
void ShM_Integration_Task_Bsw_10ms(void);

/** Body of the probe task of every partition (Task_Safety_MpuProbe,
 *  Task_Ctrl_MpuProbe, Task_Com_MpuProbe): the illegal access of the MPU trap
 *  test. The OS terminates the task in that access. */
void ShM_Integration_Task_MpuProbe(void);

/** Safe state request of the example callout ShM_Tc3xx_Cbk_SafeState().
 *
 *  ShM itself reacts by making the affected partition silent. The ECU reacts
 *  through ShM_Tc3xx_SafeState.h: the partition stops its alive indication
 *  to the Watchdog Manager (called in the cyclic tasks above), and the
 *  monitor in ShM_Integration_Task_Bsw_10ms() raises the SMU alarm and then
 *  requests the watchdog reset. The period of that task is the reaction time
 *  to a request made in user mode.
 *
 *  The first function may be called by the partition itself and by trusted
 *  code, the second by trusted code only. */
bool ShM_Integration_SafeStateRequested(ShM_PartitionIdType partition);
/** Any request, also one without partition, and a locked start (trusted
 *  callers only). */
bool ShM_Integration_EcuSafeStateRequested(void);

/** What the previous run left behind, as ShM_Integration_Task_Bsw_10ms() read
 *  it after this start: number of starts in a row that ended in the ECU
 *  reaction, cause of the last one, whether this start is locked. For the
 *  event related data of the two Dem events that task reports.
 *  @return false if the previous run did not end in the reaction (trusted
 *          callers only). */
bool ShM_Integration_GetHistory(ShM_Tc3xx_SafeStateHistoryInfoType *info);

#endif /* SHM_INTEGRATION_H */
