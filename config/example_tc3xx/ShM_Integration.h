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

/** Bodies of the tasks that serve ShM. Application calls of ShM_Write() and
 *  ShM_Read() are made in the same task as ShM_MainFunction() of the
 *  partition (AoU-04). */
void ShM_Integration_Task_Safety_10ms(void);
void ShM_Integration_Task_Ctrl_1ms(void);
void ShM_Integration_Task_Com_5ms(void);
void ShM_Integration_Task_Com_Background(void);
void ShM_Integration_Task_Bsw_10ms(void);

#endif /* SHM_INTEGRATION_H */
