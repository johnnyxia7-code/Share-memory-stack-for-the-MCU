/**
 * @file    NmStack_Cfg.h
 * @brief   Handles and timing of the example configuration in NmStack_PBcfg.c.
 *
 * One CAN network with full AUTOSAR NM.  All main functions are called every
 * 10 ms, so one tick equals 10 ms.
 */
#ifndef NMSTACK_CFG_H
#define NMSTACK_CFG_H

#include "ComM.h"
#include "CanSM.h"
#include "Nm.h"
#include "CanNm.h"

#define NMSTACK_NETWORK                 0u      /* ComM channel = network handle of CanSM, Nm and CanNm */
#define NMSTACK_CAN_CONTROLLER          0u
#define NMSTACK_USER_APPLICATION        0u
#define NMSTACK_USER_GATEWAY            1u

#define NMSTACK_CANIF_TX_NM_PDU         10u     /* CanIf_Transmit handle of the NM PDU            */
#define NMSTACK_CANNM_TX_CONFIRMATION   20u     /* handle passed to CanNm_TxConfirmation          */
#define NMSTACK_CANNM_RX_PDU            30u     /* handle passed to CanNm_RxIndication            */
#define NMSTACK_NODE_ID                 0x21u
#define NMSTACK_DEM_EVENT_BUS_OFF       77u

#define NMSTACK_MS_TO_TICKS(ms)         ((uint32)((ms) / 10u))

#define NMSTACK_NM_TIMEOUT              NMSTACK_MS_TO_TICKS(1000u)
#define NMSTACK_NM_REPEAT_MESSAGE       NMSTACK_MS_TO_TICKS(1500u)
#define NMSTACK_NM_WAIT_BUS_SLEEP       NMSTACK_MS_TO_TICKS(750u)
#define NMSTACK_NM_MSG_CYCLE            NMSTACK_MS_TO_TICKS(500u)
#define NMSTACK_NM_MSG_CYCLE_OFFSET     NMSTACK_MS_TO_TICKS(30u)
#define NMSTACK_BOR_TIME_L1             NMSTACK_MS_TO_TICKS(100u)
#define NMSTACK_BOR_TIME_L2             NMSTACK_MS_TO_TICKS(1000u)
#define NMSTACK_BOR_TIME_TX_ENSURED     NMSTACK_MS_TO_TICKS(200u)

extern const ComM_ConfigType  ComM_Config;
extern const CanSM_ConfigType CanSM_Config;
extern const Nm_ConfigType    Nm_Config;
extern const CanNm_ConfigType CanNm_Config;

/* Implemented by the test: mode switch notification of the application user. */
void NmStack_UserModeNotification(ComM_UserHandleType User, ComM_ModeType ComMode);

#endif /* NMSTACK_CFG_H */
