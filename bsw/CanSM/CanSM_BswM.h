/**
 * @file    CanSM_BswM.h
 * @brief   CAN State Manager - state type reported to the BswM.
 */
#ifndef CANSM_BSWM_H
#define CANSM_BSWM_H

#include "ComStack_Types.h"

typedef enum {
    CANSM_BSWM_NO_COMMUNICATION     = 0x00,
    CANSM_BSWM_SILENT_COMMUNICATION = 0x01,
    CANSM_BSWM_FULL_COMMUNICATION   = 0x02,
    CANSM_BSWM_BUS_OFF              = 0x03,
    CANSM_BSWM_CHANGE_BAUDRATE      = 0x04
} CanSM_BswMCurrentStateType;

#endif /* CANSM_BSWM_H */
