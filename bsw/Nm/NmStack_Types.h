/**
 * @file    NmStack_Types.h
 * @brief   Types shared by the Nm interface and the bus specific network
 *          management modules (SWS_NetworkManagementInterface chapter 8.2).
 */
#ifndef NMSTACK_TYPES_H
#define NMSTACK_TYPES_H

#include "ComStack_Types.h"

/** Operational modes of the network management state machine. */
typedef enum {
    NM_MODE_BUS_SLEEP         = 0x00,
    NM_MODE_PREPARE_BUS_SLEEP = 0x01,
    NM_MODE_SYNCHRONIZE       = 0x02,
    NM_MODE_NETWORK           = 0x03
} Nm_ModeType;

/** States of the network management state machine. */
typedef enum {
    NM_STATE_UNINIT            = 0x00,
    NM_STATE_BUS_SLEEP         = 0x01,
    NM_STATE_PREPARE_BUS_SLEEP = 0x02,
    NM_STATE_READY_SLEEP       = 0x03,
    NM_STATE_NORMAL_OPERATION  = 0x04,
    NM_STATE_REPEAT_MESSAGE    = 0x05,
    NM_STATE_SYNCHRONIZE       = 0x06,
    NM_STATE_OFFLINE           = 0x07
} Nm_StateType;

/** Bus specific network management behind an Nm channel. */
typedef enum {
    NM_BUSNM_CANNM     = 0x00,
    NM_BUSNM_FRNM      = 0x01,
    NM_BUSNM_UDPNM     = 0x02,
    NM_BUSNM_GENERICNM = 0x03,
    NM_BUSNM_J1939NM   = 0x04,
    NM_BUSNM_LOCALNM   = 0x05,
    NM_BUSNM_UNDEF     = 0xFF
} Nm_BusNmType;

#endif /* NMSTACK_TYPES_H */
