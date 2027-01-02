/**
 * @file    Com.h
 * @brief   AUTOSAR COM (SWS_COM) - signal based communication.
 *
 * Supported: signals and signal groups (shadow buffer and uint8-array access),
 * little/big endian and opaque packing of 1..64 bit values, uint8[n] signals,
 * transfer properties, transmission modes DIRECT / PERIODIC / MIXED / NONE with
 * n-times repetition and transmission mode selection through filters, minimum
 * delay time, update bits, reception filters, invalid values, reception and
 * transmission deadline monitoring, I-PDU groups, I-PDU callouts, immediate
 * and deferred signal processing and a signal gateway.
 *
 * Not supported: dynamic length signals, TP based (large) I-PDUs (use LdCom),
 * I-PDU counters and replication.
 */
#ifndef COM_H
#define COM_H

#include "ComStack_Types.h"

#define COM_VENDOR_ID                         STD_VENDOR_ID
#define COM_MODULE_ID                         50u
#define COM_SW_MAJOR_VERSION                  1u
#define COM_SW_MINOR_VERSION                  0u
#define COM_SW_PATCH_VERSION                  0u

/* Service IDs */
#define COM_SID_INIT                          0x01u
#define COM_SID_DEINIT                        0x02u
#define COM_SID_IPDU_GROUP_START              0x03u
#define COM_SID_IPDU_GROUP_STOP               0x04u
#define COM_SID_DISABLE_RECEPTION_DM          0x05u
#define COM_SID_ENABLE_RECEPTION_DM           0x06u
#define COM_SID_GET_STATUS                    0x07u
#define COM_SID_GET_VERSION_INFO              0x09u
#define COM_SID_SEND_SIGNAL                   0x0Au
#define COM_SID_RECEIVE_SIGNAL                0x0Bu
#define COM_SID_SEND_SIGNAL_GROUP             0x0Du
#define COM_SID_RECEIVE_SIGNAL_GROUP          0x0Eu
#define COM_SID_INVALIDATE_SIGNAL             0x10u
#define COM_SID_TRIGGER_IPDU_SEND             0x17u
#define COM_SID_MAIN_FUNCTION_RX              0x18u
#define COM_SID_MAIN_FUNCTION_TX              0x19u
#define COM_SID_MAIN_FUNCTION_ROUTE_SIGNALS   0x1Au
#define COM_SID_INVALIDATE_SIGNAL_GROUP       0x1Bu
#define COM_SID_SEND_SIGNAL_GROUP_ARRAY       0x23u
#define COM_SID_RECEIVE_SIGNAL_GROUP_ARRAY    0x24u
#define COM_SID_SWITCH_IPDU_TX_MODE           0x27u
#define COM_SID_TX_CONFIRMATION               0x40u
#define COM_SID_TRIGGER_TRANSMIT              0x41u
#define COM_SID_RX_INDICATION                 0x42u

/* Development errors */
#define COM_E_PARAM                           0x01u
#define COM_E_UNINIT                          0x02u
#define COM_E_PARAM_POINTER                   0x03u
#define COM_E_INIT_FAILED                     0x04u
/* Runtime errors */
#define COM_E_SKIPPED_TRANSMISSION            0x05u

/* Extensions of Std_ReturnType */
#define COM_SERVICE_NOT_AVAILABLE             0x80u
#define COM_BUSY                              0x81u

#define COM_NO_UPDATE_BIT                     0xFFFFFFFFu
#define COM_NO_SIGNAL_GROUP                   ((Com_SignalGroupIdType)0xFFFFu)

typedef uint16 Com_SignalIdType;
typedef uint16 Com_SignalGroupIdType;
typedef uint16 Com_IpduGroupIdType;

typedef enum {
    COM_UNINIT = 0x00,
    COM_INIT   = 0x01
} Com_StatusType;

typedef enum {
    COM_BOOLEAN = 0, COM_UINT8, COM_SINT8, COM_UINT16, COM_SINT16, COM_UINT32, COM_SINT32,
    COM_UINT64, COM_SINT64, COM_FLOAT32, COM_FLOAT64,
    COM_UINT8_N                 /**< byte array, bitSize = 8 * number of bytes, byte aligned */
} Com_SignalTypeType;

/**
 * Byte order of a signal inside the I-PDU.  Bits are numbered 0..7 in byte 0
 * (bit 0 = least significant), 8..15 in byte 1 and so on.
 *  - COM_LITTLE_ENDIAN / COM_OPAQUE: bitPosition is the position of the least
 *    significant bit, the signal grows towards higher bit numbers.
 *  - COM_BIG_ENDIAN: bitPosition is the position of the most significant bit,
 *    the signal continues towards bit 0 of that byte and then at bit 7 of the
 *    following byte (the "Motorola forward MSB" convention of DBC files).
 */
typedef enum {
    COM_LITTLE_ENDIAN = 0,
    COM_BIG_ENDIAN,
    COM_OPAQUE
} Com_SignalEndiannessType;

typedef enum {
    COM_PENDING = 0,
    COM_TRIGGERED,
    COM_TRIGGERED_ON_CHANGE,
    COM_TRIGGERED_WITHOUT_REPETITION,
    COM_TRIGGERED_ON_CHANGE_WITHOUT_REPETITION
} Com_TransferPropertyType;

typedef enum {
    COM_TX_MODE_NONE = 0,
    COM_TX_MODE_DIRECT,
    COM_TX_MODE_PERIODIC,
    COM_TX_MODE_MIXED
} Com_TxModeModeType;

typedef enum {
    COM_RECEIVE = 0,
    COM_SEND
} Com_IpduDirectionType;

typedef enum {
    COM_IMMEDIATE = 0,          /**< notifications from Com_RxIndication / Com_TxConfirmation   */
    COM_DEFERRED                /**< notifications from Com_MainFunctionRx / Com_MainFunctionTx */
} Com_IpduSignalProcessingType;

typedef enum {
    COM_CLEAR_UPDATE_BIT_TRANSMIT = 0,
    COM_CLEAR_UPDATE_BIT_CONFIRMATION,
    COM_CLEAR_UPDATE_BIT_TRIGGER_TRANSMIT
} Com_TxIpduClearUpdateBitType;

typedef enum {
    COM_TIMEOUT_ACTION_NONE = 0,
    COM_TIMEOUT_ACTION_REPLACE  /**< replace the signal value by its init value */
} Com_RxDataTimeoutActionType;

typedef enum {
    COM_INVALID_ACTION_NOTIFY = 0,  /**< keep the old value, call the invalid notification       */
    COM_INVALID_ACTION_REPLACE      /**< store the init value, then handle like a normal reception */
} Com_DataInvalidActionType;

typedef enum {
    COM_FILTER_ALWAYS = 0,
    COM_FILTER_NEVER,
    COM_FILTER_MASKED_NEW_EQUALS_X,
    COM_FILTER_MASKED_NEW_DIFFERS_X,
    COM_FILTER_MASKED_NEW_DIFFERS_MASKED_OLD,
    COM_FILTER_NEW_IS_WITHIN,
    COM_FILTER_NEW_IS_OUTSIDE,
    COM_FILTER_ONE_EVERY_N
} Com_FilterAlgorithmType;

/**
 * Filter of a signal.  On reception a value that does not pass is discarded;
 * on transmission the result is the signal's transmission mode condition:
 * the I-PDU uses txModeTrue while at least one condition is TRUE.
 */
typedef struct {
    Com_FilterAlgorithmType algorithm;
    uint64 mask;
    uint64 x;
    sint64 min;
    sint64 max;
    uint32 period;
    uint32 offset;
} Com_FilterType;

typedef void (*Com_NotificationType)(void);

/** Configuration of a signal or of a group signal (they share one handle space). */
typedef struct {
    PduIdType                   ipduId;              /**< Com I-PDU handle                             */
    Com_SignalGroupIdType       signalGroupId;       /**< COM_NO_SIGNAL_GROUP for a plain signal        */
    uint32                      bitPosition;
    uint16                      bitSize;
    Com_SignalTypeType          type;
    Com_SignalEndiannessType    endianness;
    Com_TransferPropertyType    transferProperty;    /**< Tx signals                                    */
    uint32                      updateBitPosition;   /**< COM_NO_UPDATE_BIT if none                     */
    const void*                 initValue;           /**< object of the signal's C type; NULL_PTR = 0    */
    const void*                 invalidValue;        /**< NULL_PTR = no invalid value                   */
    Com_DataInvalidActionType   invalidAction;
    const Com_FilterType*       filter;              /**< NULL_PTR = no filter                          */
    uint16                      firstTimeout;        /**< Rx deadline monitoring [MainFunctionRx ticks] */
    uint16                      timeout;             /**< 0 = no deadline monitoring                    */
    Com_RxDataTimeoutActionType timeoutAction;
    Com_NotificationType        notification;        /**< Rx: indication, Tx: acknowledgement           */
    Com_NotificationType        errorNotification;   /**< Tx: transmission failed / I-PDU stopped       */
    Com_NotificationType        timeoutNotification; /**< Rx or Tx deadline violated                    */
    Com_NotificationType        invalidNotification; /**< Rx: invalid value received                    */
} Com_SignalType;

typedef struct {
    PduIdType                   ipduId;
    const Com_SignalIdType*     groupSignals;
    uint16                      numGroupSignals;
    uint8*                      shadowBuffer;        /**< as long as the I-PDU; unused with arrayAccess */
    Com_TransferPropertyType    transferProperty;
    uint32                      updateBitPosition;
    boolean                     arrayAccess;         /**< Com_Send/ReceiveSignalGroupArray are used     */
    PduLengthType               arrayStartByte;      /**< first byte of the group inside the I-PDU      */
    PduLengthType               arrayLength;         /**< number of bytes covered by the group          */
    uint16                      firstTimeout;
    uint16                      timeout;
    Com_RxDataTimeoutActionType timeoutAction;
    Com_NotificationType        notification;
    Com_NotificationType        errorNotification;
    Com_NotificationType        timeoutNotification;
    Com_NotificationType        invalidNotification;
} Com_SignalGroupType;

typedef struct {
    Com_TxModeModeType mode;
    uint8              numberOfRepetitions;  /**< n > 1: n transmissions per trigger            */
    uint16             repetitionPeriod;     /**< [MainFunctionTx ticks]                        */
    uint16             timeOffset;           /**< first periodic transmission after the start   */
    uint16             timePeriod;
} Com_TxModeType;

typedef struct {
    Com_IpduDirectionType        direction;
    PduLengthType                length;
    uint8*                       buffer;
    PduIdType                    pduRHandleId;       /**< Tx: handle for PduR_ComTransmit               */
    const Com_SignalIdType*      signals;            /**< plain signals of the I-PDU                    */
    uint16                       numSignals;
    const Com_SignalGroupIdType* signalGroups;
    uint16                       numSignalGroups;
    const Com_IpduGroupIdType*   ipduGroups;         /**< none: the I-PDU is always started             */
    uint8                        numIpduGroups;
    Com_IpduSignalProcessingType signalProcessing;
    Com_TxModeType               txModeTrue;
    Com_TxModeType               txModeFalse;
    uint16                       minimumDelayTime;   /**< [MainFunctionTx ticks], 0 = off               */
    uint16                       txTimeout;          /**< Tx deadline monitoring, 0 = off               */
    uint8                        unusedAreasDefault;
    Com_TxIpduClearUpdateBitType clearUpdateBit;
    boolean (*rxCallout)(PduIdType PduId, const PduInfoType* PduInfoPtr);
    boolean (*txCallout)(PduIdType PduId, PduInfoType* PduInfoPtr);
    boolean (*triggerTransmitCallout)(PduIdType PduId, PduInfoType* PduInfoPtr);
} Com_IpduType;

/** Signal gateway relation processed by Com_MainFunctionRouteSignals (scalar signals). */
typedef struct {
    Com_SignalIdType source;        /**< received signal    */
    Com_SignalIdType destination;   /**< transmitted signal */
} Com_GwMappingType;

typedef struct Com_ConfigType_s {
    const Com_IpduType*        ipdus;
    uint16                     numIpdus;
    const Com_SignalType*      signals;
    uint16                     numSignals;
    const Com_SignalGroupType* signalGroups;
    uint16                     numSignalGroups;
    uint16                     numIpduGroups;
    const Com_GwMappingType*   gwMappings;
    uint16                     numGwMappings;
    boolean                    enableMdtForCyclicTransmission;
} Com_ConfigType;

void Com_Init(const Com_ConfigType* config);
void Com_DeInit(void);
void Com_IpduGroupStart(Com_IpduGroupIdType IpduGroupId, boolean initialize);
void Com_IpduGroupStop(Com_IpduGroupIdType IpduGroupId);
void Com_EnableReceptionDM(Com_IpduGroupIdType IpduGroupId);
void Com_DisableReceptionDM(Com_IpduGroupIdType IpduGroupId);
Com_StatusType Com_GetStatus(void);
void Com_GetVersionInfo(Std_VersionInfoType* versioninfo);

uint8 Com_SendSignal(Com_SignalIdType SignalId, const void* SignalDataPtr);
uint8 Com_ReceiveSignal(Com_SignalIdType SignalId, void* SignalDataPtr);
uint8 Com_SendSignalGroup(Com_SignalGroupIdType SignalGroupId);
uint8 Com_ReceiveSignalGroup(Com_SignalGroupIdType SignalGroupId);
uint8 Com_SendSignalGroupArray(Com_SignalGroupIdType SignalGroupId, const uint8* SignalGroupArrayPtr);
uint8 Com_ReceiveSignalGroupArray(Com_SignalGroupIdType SignalGroupId, uint8* SignalGroupArrayPtr);
uint8 Com_InvalidateSignal(Com_SignalIdType SignalId);
uint8 Com_InvalidateSignalGroup(Com_SignalGroupIdType SignalGroupId);
Std_ReturnType Com_TriggerIPDUSend(PduIdType PduId);
void Com_SwitchIpduTxMode(PduIdType PduId, boolean Mode);

void Com_MainFunctionRx(void);
void Com_MainFunctionTx(void);
void Com_MainFunctionRouteSignals(void);

#endif /* COM_H */
