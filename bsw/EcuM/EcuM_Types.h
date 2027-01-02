/**
 * @file    EcuM_Types.h
 * @brief   ECU State Manager - types shared with BswM, ComM and the wakeup sources.
 */
#ifndef ECUM_TYPES_H
#define ECUM_TYPES_H

#include "Std_Types.h"

typedef uint8 EcuM_StateType;
#define ECUM_SUBSTATE_MASK            0x0Fu
#define ECUM_STATE_STARTUP            0x10u
#define ECUM_STATE_STARTUP_ONE        0x11u
#define ECUM_STATE_STARTUP_TWO        0x12u
#define ECUM_STATE_WAKEUP             0x20u
#define ECUM_STATE_WAKEUP_ONE         0x21u
#define ECUM_STATE_WAKEUP_VALIDATION  0x22u
#define ECUM_STATE_WAKEUP_REACTION    0x23u
#define ECUM_STATE_WAKEUP_TWO         0x24u
#define ECUM_STATE_WAKEUP_WAKESLEEP   0x25u
#define ECUM_STATE_WAKEUP_TTII        0x26u
#define ECUM_STATE_RUN                0x30u
#define ECUM_STATE_APP_RUN            0x32u
#define ECUM_STATE_APP_POST_RUN       0x33u
#define ECUM_STATE_POST_RUN_ALIAS      ECUM_STATE_APP_POST_RUN
#define ECUM_STATE_SHUTDOWN           0x40u
#define ECUM_STATE_PREP_SHUTDOWN      0x44u
#define ECUM_STATE_GO_SLEEP           0x49u
#define ECUM_STATE_GO_OFF_ONE         0x4Du
#define ECUM_STATE_GO_OFF_TWO         0x4Eu
#define ECUM_STATE_SLEEP              0x50u
#define ECUM_STATE_OFF                0x80u
#define ECUM_STATE_RESET              0x90u

/** Bit field: one bit per wakeup source, bits 0..4 are standardised. */
typedef uint32 EcuM_WakeupSourceType;
#define ECUM_WKSOURCE_POWER           0x00000001u
#define ECUM_WKSOURCE_RESET           0x00000002u
#define ECUM_WKSOURCE_INTERNAL_RESET  0x00000004u
#define ECUM_WKSOURCE_INTERNAL_WDG    0x00000008u
#define ECUM_WKSOURCE_EXTERNAL_WDG    0x00000010u
#define ECUM_WKSOURCE_ALL_SOURCES     0xFFFFFFFFu

typedef uint8 EcuM_WakeupStatusType;
#define ECUM_WKSTATUS_NONE            0x00u
#define ECUM_WKSTATUS_PENDING         0x01u
#define ECUM_WKSTATUS_VALIDATED       0x02u
#define ECUM_WKSTATUS_EXPIRED         0x03u

typedef uint8 EcuM_RunStatusType;
#define ECUM_RUNSTATUS_UNKNOWN        0x00u
#define ECUM_RUNSTATUS_REQUESTED      0x01u
#define ECUM_RUNSTATUS_RELEASED       0x02u

typedef uint8 EcuM_ShutdownTargetType;
#define ECUM_SHUTDOWN_TARGET_SLEEP    0x00u
#define ECUM_SHUTDOWN_TARGET_RESET    0x01u
#define ECUM_SHUTDOWN_TARGET_OFF      0x02u

typedef uint8 EcuM_ShutdownModeType;   /* reset modality or sleep mode index */
#define ECUM_RESET_MCU                0x00u
#define ECUM_RESET_WDG                0x01u
#define ECUM_RESET_IO                 0x02u

typedef uint8 EcuM_ShutdownCauseType;
#define ECUM_CAUSE_UNKNOWN            0x00u
#define ECUM_CAUSE_ECU_STATE          0x01u
#define ECUM_CAUSE_WDGM               0x02u
#define ECUM_CAUSE_DCM                0x03u

typedef uint8 EcuM_BootTargetType;
#define ECUM_BOOT_TARGET_APP          0x00u
#define ECUM_BOOT_TARGET_OEM_BOOTLOADER 0x01u
#define ECUM_BOOT_TARGET_SYS_BOOTLOADER 0x02u

typedef uint8 EcuM_UserType;

#endif /* ECUM_TYPES_H */
