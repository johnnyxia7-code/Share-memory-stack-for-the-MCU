/**
 * @file    ShM_Integration.h
 * @brief   Example integration of ShM into an AUTOSAR Classic start-up and
 *          task schedule on AURIX TC3xx.
 *
 * Start-up on the master core (CPU0), in this order:
 *
 *   EcuM_Init
 *     driver initialisation: Mcu, ..., Fls_17_Dmu_Init, Fee_Init
 *     ShM_Integration_InitPreOs()       supervisor mode, before StartCore()
 *       ShM_FvM_Init()                  increments the trip counter in Fee
 *       ShM_Init()                      validates, clears, starts all partitions
 *     StartCore(CPU1), StartCore(CPU2)
 *   StartOS
 *     NvM_ReadAll (uses Fee from here on)
 *     first activation of a task:
 *     ShM_Integration_CheckAfterStartOs() checks the MPU setup of the OS
 *
 * A result other than SHM_E_OK keeps the ECU in its safe state.
 */
#ifndef SHM_INTEGRATION_H
#define SHM_INTEGRATION_H

#include "ShM_Types.h"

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

#endif /* SHM_INTEGRATION_H */
