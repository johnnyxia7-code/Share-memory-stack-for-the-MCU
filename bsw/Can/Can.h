/**
 * @file    Can.h
 * @brief   CAN Driver (SWS_CANDriver) - public API and configuration types.
 *
 * The driver is hardware independent: every register access goes through the
 * port interface of Can_Hw.h.  One hardware object (HOH) maps to exactly one
 * mailbox of the port; receive objects carry an acceptance filter that the
 * driver applies in software and additionally hands to the port so that a
 * real controller can program its hardware filters.
 */
#ifndef CAN_H
#define CAN_H

#include "Can_GeneralTypes.h"

#define CAN_VENDOR_ID                         STD_VENDOR_ID
#define CAN_MODULE_ID                         80u
#define CAN_SW_MAJOR_VERSION                  1u
#define CAN_SW_MINOR_VERSION                  0u
#define CAN_SW_PATCH_VERSION                  0u

/* Service IDs */
#define CAN_SID_INIT                          0x00u
#define CAN_SID_MAIN_FUNCTION_WRITE           0x01u
#define CAN_SID_SET_CONTROLLER_MODE           0x03u
#define CAN_SID_DISABLE_CONTROLLER_INTERRUPTS 0x04u
#define CAN_SID_ENABLE_CONTROLLER_INTERRUPTS  0x05u
#define CAN_SID_WRITE                         0x06u
#define CAN_SID_GET_VERSION_INFO              0x07u
#define CAN_SID_MAIN_FUNCTION_READ            0x08u
#define CAN_SID_MAIN_FUNCTION_BUS_OFF         0x09u
#define CAN_SID_MAIN_FUNCTION_WAKEUP          0x0Au
#define CAN_SID_MAIN_FUNCTION_MODE            0x0Cu
#define CAN_SID_SET_BAUDRATE                  0x0Fu
#define CAN_SID_DEINIT                        0x10u
#define CAN_SID_GET_CONTROLLER_ERROR_STATE    0x11u
#define CAN_SID_GET_CONTROLLER_MODE           0x12u

/* Development errors */
#define CAN_E_PARAM_POINTER                   0x01u
#define CAN_E_PARAM_HANDLE                    0x02u
#define CAN_E_PARAM_DATA_LENGTH               0x03u
#define CAN_E_PARAM_CONTROLLER                0x04u
#define CAN_E_UNINIT                          0x05u
#define CAN_E_TRANSITION                      0x06u
#define CAN_E_PARAM_BAUDRATE                  0x07u
#define CAN_E_INIT_FAILED                     0x09u
#define CAN_E_PARAM_LPDU                      0x0Au

/* Runtime errors */
#define CAN_E_DATALOST                        0x01u

/** Largest payload of a classic CAN frame / of a CAN FD frame. */
#define CAN_MAX_CLASSIC_DATA_LENGTH           8u
#define CAN_MAX_FD_DATA_LENGTH                64u

/** How an event class of a controller is serviced. */
typedef enum {
    CAN_PROCESSING_POLLING   = 0,   /**< by the Can_MainFunction_xxx              */
    CAN_PROCESSING_INTERRUPT = 1    /**< by the Can_Isr_xxx entry of Can_Hw.h     */
} Can_ProcessingType;

typedef enum {
    CAN_OBJECT_TYPE_RECEIVE  = 0,
    CAN_OBJECT_TYPE_TRANSMIT = 1
} Can_ObjectTypeType;

/** One selectable bit timing of a controller. */
typedef struct {
    uint16 BaudRateConfigId;        /**< identifier used by Can_SetBaudrate()                 */
    uint16 BaudRateKbps;            /**< nominal (arbitration phase) bit rate                 */
    uint16 FdBaudRateKbps;          /**< data phase bit rate, 0 = controller without CAN FD   */
    uint8  PropSeg;                 /**< propagation segment in time quanta                   */
    uint8  Seg1;                    /**< phase segment 1 in time quanta                       */
    uint8  Seg2;                    /**< phase segment 2 in time quanta                       */
    uint8  SyncJumpWidth;           /**< synchronisation jump width in time quanta            */
} Can_BaudrateConfigType;

typedef struct {
    uint8                         HwChannel;            /**< channel number given to the port  */
    const Can_BaudrateConfigType* BaudrateConfigs;
    uint8                         BaudrateConfigCount;
    uint8                         DefaultBaudrateIndex; /**< index into BaudrateConfigs        */
    Can_ProcessingType            RxProcessing;
    Can_ProcessingType            TxProcessing;
    Can_ProcessingType            BusOffProcessing;
} Can_ControllerConfigType;

/**
 * Hardware object.  The object id (HRH / HTH handed to CanIf and expected by
 * Can_Write) is the index of the entry in Can_ConfigType::HardwareObjects.
 */
typedef struct {
    Can_ObjectTypeType ObjectType;
    uint8              ControllerId;    /**< index into Can_ConfigType::Controllers          */
    uint8              HwMailbox;       /**< mailbox / filter number given to the port       */
    /** Receive objects: a frame is accepted if (id & FilterMask) == (FilterCode & FilterMask).
     *  Bit 31 (CAN_ID_EXTENDED_FLAG) takes part in the comparison; mask 0 accepts everything. */
    Can_IdType         FilterCode;
    Can_IdType         FilterMask;
    /** Transmit objects: byte used to fill a CAN FD frame up to the next valid length. */
    uint8              FdPaddingValue;
    /** Transmit objects: Can_Write() with sdu == NULL_PTR fetches the data via CanIf_TriggerTransmit(). */
    boolean            TriggerTransmitEnable;
} Can_HardwareObjectConfigType;

typedef struct Can_ConfigType_s {
    const Can_ControllerConfigType*     Controllers;
    uint8                               ControllerCount;
    const Can_HardwareObjectConfigType* HardwareObjects;
    Can_HwHandleType                    HardwareObjectCount;
} Can_ConfigType;

void Can_Init(const Can_ConfigType* Config);
void Can_DeInit(void);
void Can_GetVersionInfo(Std_VersionInfoType* versioninfo);
Std_ReturnType Can_SetBaudrate(uint8 Controller, uint16 BaudRateConfigID);
Std_ReturnType Can_SetControllerMode(uint8 Controller, Can_ControllerStateType Transition);
void Can_DisableControllerInterrupts(uint8 Controller);
void Can_EnableControllerInterrupts(uint8 Controller);
Std_ReturnType Can_GetControllerErrorState(uint8 ControllerId, Can_ErrorStateType* ErrorStatePtr);
Std_ReturnType Can_GetControllerMode(uint8 Controller, Can_ControllerStateType* ControllerModePtr);
Std_ReturnType Can_Write(Can_HwHandleType Hth, const Can_PduType* PduInfo);

void Can_MainFunction_Write(void);
void Can_MainFunction_Read(void);
void Can_MainFunction_BusOff(void);
void Can_MainFunction_Wakeup(void);
void Can_MainFunction_Mode(void);

#endif /* CAN_H */
