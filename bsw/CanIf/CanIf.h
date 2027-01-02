/**
 * @file    CanIf.h
 * @brief   CAN Interface (SWS_CANInterface) - public API.
 */
#ifndef CANIF_H
#define CANIF_H

#include "Can_GeneralTypes.h"

#define CANIF_VENDOR_ID               STD_VENDOR_ID
#define CANIF_MODULE_ID               60u
#define CANIF_SW_MAJOR_VERSION        1u
#define CANIF_SW_MINOR_VERSION        0u
#define CANIF_SW_PATCH_VERSION        0u

/* Service IDs */
#define CANIF_SID_INIT                          0x01u
#define CANIF_SID_DEINIT                        0x02u
#define CANIF_SID_SET_CONTROLLER_MODE           0x03u
#define CANIF_SID_GET_CONTROLLER_MODE           0x04u
#define CANIF_SID_SET_PDU_MODE                  0x09u
#define CANIF_SID_GET_PDU_MODE                  0x0Au
#define CANIF_SID_GET_VERSION_INFO              0x0Bu
#define CANIF_SID_SET_DYNAMIC_TX_ID             0x0Cu
#define CANIF_SID_TX_CONFIRMATION               0x13u
#define CANIF_SID_RX_INDICATION                 0x14u
#define CANIF_SID_CONTROLLER_BUS_OFF            0x16u
#define CANIF_SID_CONTROLLER_MODE_INDICATION    0x17u
#define CANIF_SID_GET_TX_CONFIRMATION_STATE     0x19u
#define CANIF_SID_SET_BAUDRATE                  0x27u
#define CANIF_SID_TRIGGER_TRANSMIT              0x41u
#define CANIF_SID_TRANSMIT                      0x49u
#define CANIF_SID_GET_CONTROLLER_ERROR_STATE    0x4Bu

/* Development errors */
#define CANIF_E_PARAM_CANID                     10u
#define CANIF_E_PARAM_HOH                       12u
#define CANIF_E_PARAM_LPDU                      13u
#define CANIF_E_PARAM_CONTROLLERID              15u
#define CANIF_E_PARAM_POINTER                   20u
#define CANIF_E_PARAM_CTRLMODE                  21u
#define CANIF_E_PARAM_PDU_MODE                  22u
#define CANIF_E_UNINIT                          30u
#define CANIF_E_INVALID_TXPDUID                 50u
#define CANIF_E_INVALID_RXPDUID                 60u
#define CANIF_E_INIT_FAILED                     80u

/* Runtime errors */
#define CANIF_E_INVALID_DATA_LENGTH             61u
#define CANIF_E_DATA_LENGTH_MISMATCH            62u
#define CANIF_E_STOPPED                         70u
#define CANIF_E_TXPDU_LENGTH_EXCEEDED           90u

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

/* ------------------------------------------------------------------------- */
/* Configuration                                                              */
/* ------------------------------------------------------------------------- */

/** Receive indication of an upper layer (PduR_CanIfRxIndication, CanTp_RxIndication, CanNm_RxIndication, ...). */
typedef void (*CanIf_RxIndicationFnType)(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
/** Transmit confirmation of an upper layer (PduR_CanIfTxConfirmation, CanTp_TxConfirmation, ...). */
typedef void (*CanIf_TxConfirmationFnType)(PduIdType TxPduId, Std_ReturnType result);
/** Trigger transmit of an upper layer (PduR_CanIfTriggerTransmit, ...). */
typedef Std_ReturnType (*CanIf_TriggerTransmitFnType)(PduIdType TxPduId, PduInfoType* PduInfoPtr);
/** Bus-off notification (CanSM_ControllerBusOff). */
typedef void (*CanIf_ControllerBusOffFnType)(uint8 ControllerId);
/** Controller mode notification (CanSM_ControllerModeIndication). */
typedef void (*CanIf_ControllerModeIndicationFnType)(uint8 ControllerId, Can_ControllerStateType ControllerMode);

/** Value of CanIf_TxPduConfigType::TxBufferIndex for an unbuffered L-PDU. */
#define CANIF_NO_TX_BUFFER            0xFFFFu
/** Mask selecting every identifier bit: exact match of a 11 or 29 bit identifier. */
#define CANIF_CANID_MASK_EXACT        CAN_ID_EXTENDED_MASK

/** CAN controller as seen by the CanIf users; the CanIf ControllerId is the index of the entry. */
typedef struct {
    uint8 CanControllerId;                  /**< controller id of the CAN driver */
} CanIf_ControllerConfigType;

/** Transmit L-PDU; the TxPduId of CanIf_Transmit() is the index of the entry. */
typedef struct {
    Can_IdType                  CanId;          /**< identifier incl. CAN_ID_EXTENDED_FLAG / CAN_ID_FD_FLAG       */
    Can_HwHandleType            Hth;            /**< hardware transmit handle of the CAN driver                   */
    uint8                       ControllerId;   /**< CanIf controller the HTH belongs to                          */
    uint8                       DataLength;     /**< configured PDU length (<= 8, <= 64 for CAN FD)               */
    boolean                     Truncation;     /**< TRUE: longer requests are cut to DataLength, FALSE: rejected */
    boolean                     DynamicId;      /**< identifier may be changed with CanIf_SetDynamicTxId()        */
    uint16                      TxBufferIndex;  /**< private buffer slot used while the HTH is busy, or CANIF_NO_TX_BUFFER */
    PduIdType                   UpperPduId;     /**< id passed to TxConfirmation / TriggerTransmit                */
    CanIf_TxConfirmationFnType  TxConfirmation; /**< may be NULL_PTR                                              */
    CanIf_TriggerTransmitFnType TriggerTransmit;/**< may be NULL_PTR; required for requests without data pointer  */
} CanIf_TxPduConfigType;

typedef enum {
    CANIF_RX_FILTER_MASK  = 0,  /**< accept if (id & CanIdMask) == (CanId & CanIdMask)   */
    CANIF_RX_FILTER_RANGE = 1   /**< accept if CanId <= id <= CanIdUpper                 */
} CanIf_RxFilterTypeType;

/** Receive L-PDU.  The table is searched in order; the first entry that matches is used. */
typedef struct {
    CanIf_RxFilterTypeType   FilterType;
    Can_IdType               CanId;         /**< identifier / lower limit, incl. CAN_ID_EXTENDED_FLAG for 29 bit  */
    Can_IdType               CanIdMask;     /**< CANIF_RX_FILTER_MASK: relevant identifier bits                   */
    Can_IdType               CanIdUpper;    /**< CANIF_RX_FILTER_RANGE: upper limit (identifier bits only)        */
    Can_HwHandleType         Hrh;           /**< hardware receive handle the frame must arrive on                 */
    uint8                    DataLength;    /**< smallest accepted length when DataLengthCheck is TRUE            */
    boolean                  DataLengthCheck;
    boolean                  MetaData;      /**< TRUE: MetaDataPtr holds the 32 bit CAN identifier, LSB first     */
    PduIdType                UpperPduId;    /**< id passed to RxIndication                                        */
    CanIf_RxIndicationFnType RxIndication;
} CanIf_RxPduConfigType;

typedef struct CanIf_ConfigType_s {
    const CanIf_ControllerConfigType*    Controllers;
    uint8                                ControllerCount;
    const CanIf_TxPduConfigType*         TxPdus;
    PduIdType                            TxPduCount;
    const CanIf_RxPduConfigType*         RxPdus;
    PduIdType                            RxPduCount;
    CanIf_ControllerBusOffFnType         ControllerBusOff;          /**< may be NULL_PTR */
    CanIf_ControllerModeIndicationFnType ControllerModeIndication;  /**< may be NULL_PTR */
} CanIf_ConfigType;

/* ------------------------------------------------------------------------- */
/* Services                                                                   */
/* ------------------------------------------------------------------------- */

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

/** Changes the identifier of a transmit L-PDU configured with DynamicId (flags in bits 31/30 as in Can_IdType). */
void CanIf_SetDynamicTxId(PduIdType CanIfTxSduId, Can_IdType CanId);
/** Selects another bit timing of a stopped controller (see Can_SetBaudrate). */
Std_ReturnType CanIf_SetBaudrate(uint8 ControllerId, uint16 BaudRateConfigID);

#endif /* CANIF_H */
