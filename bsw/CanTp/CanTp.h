/**
 * @file    CanTp.h
 * @brief   CAN Transport Layer (SWS_CANTransportLayer, ISO 15765-2) - public API.
 *
 * Segmentation and reassembly of N-SDUs of up to 65535 bytes over classic CAN
 * and CAN FD.  The module owns no data buffers: payload is exchanged with the
 * upper layer frame by frame through the PduR_CanTp interface.
 *
 * Identifier spaces
 *  - CanTp_Transmit / CanTp_CancelTransmit: index into CanTp_ConfigType::TxNSdus
 *  - CanTp_CancelReceive / CanTp_ChangeParameter / CanTp_ReadParameter:
 *    index into CanTp_ConfigType::RxNSdus
 *  - CanTp_RxIndication / CanTp_TxConfirmation: the N-PDU ids named in the
 *    N-SDU configuration (RxNPduId, RxFcNPduId, TxConfirmationId, TxFcConfirmationId)
 */
#ifndef CANTP_H
#define CANTP_H

#include "ComStack_Types.h"

#define CANTP_VENDOR_ID               STD_VENDOR_ID
#define CANTP_MODULE_ID               35u
#define CANTP_SW_MAJOR_VERSION        1u
#define CANTP_SW_MINOR_VERSION        0u
#define CANTP_SW_PATCH_VERSION        0u

/* Service IDs */
#define CANTP_SID_INIT                0x01u
#define CANTP_SID_SHUTDOWN            0x02u
#define CANTP_SID_MAIN_FUNCTION       0x06u
#define CANTP_SID_GET_VERSION_INFO    0x07u
#define CANTP_SID_READ_PARAMETER      0x0Bu
#define CANTP_SID_TX_CONFIRMATION     0x40u
#define CANTP_SID_RX_INDICATION       0x42u
#define CANTP_SID_TRANSMIT            0x49u
#define CANTP_SID_CANCEL_TRANSMIT     0x4Au
#define CANTP_SID_CHANGE_PARAMETER    0x4Bu
#define CANTP_SID_CANCEL_RECEIVE      0x4Cu

/* Development errors */
#define CANTP_E_PARAM_CONFIG          0x01u
#define CANTP_E_PARAM_ID              0x02u
#define CANTP_E_PARAM_POINTER         0x03u
#define CANTP_E_INIT_FAILED           0x04u
#define CANTP_E_UNINIT                0x20u
#define CANTP_E_INVALID_TX_ID         0x30u
#define CANTP_E_INVALID_RX_ID         0x40u

/* Runtime errors */
#define CANTP_E_PADDING               0x70u
#define CANTP_E_INVALID_TATYPE        0x90u
#define CANTP_E_OPER_NOT_SUPPORTED    0xA0u
#define CANTP_E_COM                   0xB0u
#define CANTP_E_RX_COM                0xC0u
#define CANTP_E_TX_COM                0xD0u

/** N_PCI layout.  With statically configured CAN identifiers "normal fixed"
 *  uses the standard and "mixed 29 bit" the mixed frame layout.             */
typedef enum {
    CANTP_STANDARD = 0,     /**< normal addressing: N_PCI starts in byte 0             */
    CANTP_EXTENDED = 1,     /**< byte 0 carries N_TA, N_PCI starts in byte 1           */
    CANTP_MIXED    = 2      /**< byte 0 carries N_AE, N_PCI starts in byte 1           */
} CanTp_AddressingFormatType;
#define CANTP_NORMALFIXED             CANTP_STANDARD
#define CANTP_MIXED29BIT              CANTP_MIXED

typedef enum {
    CANTP_PHYSICAL   = 0,   /**< 1:1 communication, segmented messages allowed         */
    CANTP_FUNCTIONAL = 1    /**< 1:n communication, single frames only                 */
} CanTp_TaTypeType;

typedef enum {
    CANTP_MODE_FULL_DUPLEX = 0,
    CANTP_MODE_HALF_DUPLEX = 1  /**< no reception while a transmission of the channel runs and vice versa */
} CanTp_ChannelModeType;

/** Receive N-SDU (connection from a remote sender to this ECU). */
typedef struct {
    PduIdType                  RxNPduId;            /**< CanTp_RxIndication id of the SF / FF / CF frames        */
    PduIdType                  TxFcNPduId;          /**< CanIf_Transmit id of the flow control frame, PDU_ID_INVALID if none */
    PduIdType                  TxFcConfirmationId;  /**< CanTp_TxConfirmation id of the flow control frame       */
    PduIdType                  PduRId;              /**< id used in the PduR_CanTp reception calls               */
    CanTp_AddressingFormatType AddressingFormat;
    uint8                      RxAddress;           /**< N_TA / N_AE expected in byte 0 (extended / mixed)       */
    uint8                      TxAddress;           /**< N_TA / N_AE written to byte 0 of the flow control frame */
    CanTp_TaTypeType           TaType;
    uint8                      Channel;             /**< index into ChannelModes                                 */
    uint8                      BlockSize;           /**< BS announced to the sender (0 = no further flow control)*/
    uint8                      STmin;               /**< STmin announced to the sender, ISO 15765-2 coding       */
    uint8                      WftMax;              /**< maximum number of consecutive FC(WAIT)                  */
    boolean                    PaddingActivation;   /**< frames are padded to 8 bytes and shorter ones rejected  */
    uint16                     NarTicks;            /**< timeout for the confirmation of a flow control frame    */
    uint16                     NbrTicks;            /**< interval between FC(WAIT) while the upper layer has no buffer */
    uint16                     NcrTicks;            /**< timeout for the next consecutive frame                  */
} CanTp_RxNSduConfigType;

/** Transmit N-SDU (connection from this ECU to a remote receiver). */
typedef struct {
    PduIdType                  TxNPduId;            /**< CanIf_Transmit id of the SF / FF / CF frames            */
    PduIdType                  TxConfirmationId;    /**< CanTp_TxConfirmation id of these frames                 */
    PduIdType                  RxFcNPduId;          /**< CanTp_RxIndication id of the flow control frame, PDU_ID_INVALID if none */
    PduIdType                  PduRId;              /**< id used in the PduR_CanTp transmission calls            */
    CanTp_AddressingFormatType AddressingFormat;
    uint8                      TxAddress;           /**< N_TA / N_AE written to byte 0 (extended / mixed)        */
    uint8                      RxAddress;           /**< N_TA / N_AE expected in byte 0 of the flow control frame*/
    CanTp_TaTypeType           TaType;
    uint8                      Channel;             /**< index into ChannelModes                                 */
    uint8                      TxDl;                /**< frame length: 8 = classic CAN, 12/16/20/24/32/48/64 = CAN FD */
    boolean                    PaddingActivation;   /**< frames are padded to 8 bytes, shorter FC rejected       */
    uint16                     NasTicks;            /**< timeout for the confirmation of a transmitted frame     */
    uint16                     NbsTicks;            /**< timeout for the flow control frame of the receiver      */
    uint16                     NcsTicks;            /**< timeout for the upper layer to provide transmit data    */
} CanTp_TxNSduConfigType;

/** Converts a time into calls of CanTp_MainFunction() for the N_xx timeout fields (rounded up). */
#define CANTP_US_TO_TICKS(timeUs, periodUs)   ((uint16)((((uint32)(timeUs)) + ((uint32)(periodUs)) - 1u) / ((uint32)(periodUs))))
#define CANTP_MS_TO_TICKS(timeMs, periodUs)   CANTP_US_TO_TICKS(((uint32)(timeMs)) * 1000u, (periodUs))

/**
 * All timeouts are counted in calls of CanTp_MainFunction(); 0 is treated as 1.
 * The main function sends at most one frame per connection and call, so its
 * period is the shortest separation time between consecutive frames.  A
 * separation time requested by the receiver (STmin) is rounded up to full
 * periods plus one, which guarantees it even when a confirmation arrives just
 * before the next call.
 */
typedef struct CanTp_ConfigType_s {
    const CanTp_RxNSduConfigType* RxNSdus;
    PduIdType                     RxNSduCount;
    const CanTp_TxNSduConfigType* TxNSdus;
    PduIdType                     TxNSduCount;
    const CanTp_ChannelModeType*  ChannelModes;         /**< may be NULL_PTR: every channel is full duplex */
    uint8                         ChannelCount;
    uint32                        MainFunctionPeriodUs; /**< call period of CanTp_MainFunction(), used for STmin */
    uint8                         PaddingByte;          /**< value of unused frame bytes                       */
} CanTp_ConfigType;

void CanTp_Init(const CanTp_ConfigType* CfgPtr);
void CanTp_Shutdown(void);
void CanTp_GetVersionInfo(Std_VersionInfoType* versioninfo);
Std_ReturnType CanTp_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
Std_ReturnType CanTp_CancelTransmit(PduIdType TxPduId);
Std_ReturnType CanTp_CancelReceive(PduIdType RxPduId);
Std_ReturnType CanTp_ChangeParameter(PduIdType id, TPParameterType parameter, uint16 value);
Std_ReturnType CanTp_ReadParameter(PduIdType id, TPParameterType parameter, uint16* value);
void CanTp_MainFunction(void);

/* Callbacks invoked by the CAN Interface */
void CanTp_RxIndication(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
void CanTp_TxConfirmation(PduIdType TxPduId, Std_ReturnType result);

#endif /* CANTP_H */
