/**
 * @file    Rte_Cbk.h
 * @brief   Callbacks of the RTE that the BSW invokes (generated-style RTE file).
 */
#ifndef RTE_CBK_H
#define RTE_CBK_H

#include "ComStack_Types.h"
#include "ComM_Types.h"

/* Com notifications */
void Rte_COMCbk_IgnitionState(void);
void Rte_COMCbk_TorqueRequest(void);
void Rte_COMCbkRxTOut_TorqueRequest(void);

/* LdCom notifications */
void Rte_LdComCbkTxConfirmation_VehicleStatus(Std_ReturnType result);
void Rte_LdComCbkRxIndication_DriverCommand(const PduInfoType* info);
void Rte_LdComCbkRxIndication_SetLimitRequest(const PduInfoType* info);

/* ComM user mode notification (mode switch interface of the ComM user port) */
void Rte_ComMCbk_UserModeNotification(ComM_UserHandleType User, ComM_ModeType ComMode);

#endif /* RTE_CBK_H */
