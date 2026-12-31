/**
 * @file    CanIf.h
 * @brief   CAN Interface (SWS_CANInterface) - public API.
 */
#ifndef CANIF_H
#define CANIF_H

#include "Can_GeneralTypes.h"

#define CANIF_VENDOR_ID               STD_VENDOR_ID
#define CANIF_MODULE_ID               60u

typedef enum {
    CANIF_OFFLINE           = 0x00,
    CANIF_TX_OFFLINE        = 0x01,
    CANIF_TX_OFFLINE_ACTIVE = 0x02,
    CANIF_ONLINE            = 0x03
} CanIf_PduModeType;

typedef enum {
    CANIF_NO_NOTIFICATION    = 0x00,
    CANIF_TX_RX_NOTIFICATION = 0x01
} CanIf_NotifStatusType;

/* Post-build configuration root (defined by the module owner). */
typedef struct CanIf_ConfigType_s CanIf_ConfigType;

void CanIf_Init(const CanIf_ConfigType* ConfigPtr);
void CanIf_DeInit(void);
Std_ReturnType CanIf_SetControllerMode(uint8 ControllerId, Can_ControllerStateType ControllerMode);
Std_ReturnType CanIf_GetControllerMode(uint8 ControllerId, Can_ControllerStateType* ControllerModePtr);
Std_ReturnType CanIf_GetControllerErrorState(uint8 ControllerId, Can_ErrorStateType* ErrorStatePtr);
Std_ReturnType CanIf_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
Std_ReturnType CanIf_SetPduMode(uint8 ControllerId, CanIf_PduModeType PduModeRequest);
Std_ReturnType CanIf_GetPduMode(uint8 ControllerId, CanIf_PduModeType* PduModePtr);
CanIf_NotifStatusType CanIf_GetTxConfirmationState(uint8 ControllerId);
void CanIf_GetVersionInfo(Std_VersionInfoType* VersionInfo);

#endif /* CANIF_H */
