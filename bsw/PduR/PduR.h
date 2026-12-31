/**
 * @file    PduR.h
 * @brief   PDU Router (SWS_PDURouter) - types, configuration and control API.
 *
 * The router is table driven.  Every module that exchanges I-PDUs through the
 * PduR has a fixed module index and a function table (PduR_ModuleApiType) in
 * the configuration.  A routing path connects one source PDU of a module to
 * one or more destination PDUs:
 *
 *   upper -> lower(s)   transmission (interface or transport protocol)
 *   lower -> upper(s)   reception    (interface or transport protocol)
 *   lower -> lower(s)   interface gateway, optionally through a FIFO
 *
 * The module specific entry points (PduR_ComTransmit, PduR_CanIfRxIndication,
 * ...) are declared in PduR_<Module>.h.
 */
#ifndef PDUR_H
#define PDUR_H

#include "ComStack_Types.h"

#define PDUR_VENDOR_ID                        STD_VENDOR_ID
#define PDUR_MODULE_ID                        51u
#define PDUR_SW_MAJOR_VERSION                 1u
#define PDUR_SW_MINOR_VERSION                 0u
#define PDUR_SW_PATCH_VERSION                 0u

/* Service IDs */
#define PDUR_SID_INIT                         0xF0u
#define PDUR_SID_GET_VERSION_INFO             0xF1u
#define PDUR_SID_GET_CONFIGURATION_ID         0xF2u
#define PDUR_SID_ENABLE_ROUTING               0xF3u
#define PDUR_SID_DISABLE_ROUTING              0xF4u
#define PDUR_SID_TRANSMIT                     0x49u
#define PDUR_SID_CANCEL_TRANSMIT              0x4Au
#define PDUR_SID_CANCEL_RECEIVE               0x4Cu
#define PDUR_SID_RX_INDICATION                0x42u
#define PDUR_SID_TX_CONFIRMATION              0x40u
#define PDUR_SID_TRIGGER_TRANSMIT             0x41u
#define PDUR_SID_COPY_RX_DATA                 0x44u
#define PDUR_SID_TP_RX_INDICATION             0x45u
#define PDUR_SID_START_OF_RECEPTION           0x46u
#define PDUR_SID_COPY_TX_DATA                 0x43u
#define PDUR_SID_TP_TX_CONFIRMATION           0x48u

/* Development errors */
#define PDUR_E_INIT_FAILED                    0x00u
#define PDUR_E_UNINIT                         0x01u
#define PDUR_E_PDU_ID_INVALID                 0x02u
#define PDUR_E_ROUTING_PATH_GROUP_ID_INVALID  0x08u
#define PDUR_E_PARAM_POINTER                  0x09u
/* Runtime errors */
#define PDUR_E_TP_GW_TX_REQ_REJECTED          0x03u
#define PDUR_E_PDU_INSTANCES_LOST             0x0Au

/* Module indices (order of PduR_PBConfigType.modules[]) */
#define PDUR_MODULE_COM                       0u
#define PDUR_MODULE_LDCOM                     1u
#define PDUR_MODULE_DCM                       2u
#define PDUR_MODULE_CANIF                     3u
#define PDUR_MODULE_CANTP                     4u
#define PDUR_MODULE_CDDSHM                    5u
#define PDUR_MODULE_COUNT                     6u

#define PDUR_NO_ROUTING_PATH                  0xFFFFu
#define PDUR_NO_ROUTING_PATH_GROUP            0xFFu
#define PDUR_NO_QUEUE                         0xFFu

typedef uint16 PduR_PBConfigIdType;
typedef uint16 PduR_RoutingPathGroupIdType;

typedef enum {
    PDUR_UNINIT = 0x00,
    PDUR_ONLINE = 0x01
} PduR_StateType;

/** How a gateway destination obtains its data. */
typedef enum {
    PDUR_DIRECT          = 0x00,   /**< data handed over with <Lo>_Transmit                */
    PDUR_TRIGGERTRANSMIT = 0x01    /**< data fetched by the lower layer via TriggerTransmit */
} PduR_DataProvisionType;

/**
 * Function table of one module.  Entries a module does not offer are NULL_PTR.
 * Upper layers provide the callback half (RxIndication ... TpTxConfirmation),
 * lower layers the request half (Transmit, CancelTransmit, CancelReceive).
 */
typedef struct {
    Std_ReturnType (*Transmit)(PduIdType TxPduId, const PduInfoType* PduInfoPtr);
    Std_ReturnType (*CancelTransmit)(PduIdType TxPduId);
    Std_ReturnType (*CancelReceive)(PduIdType RxPduId);
    void (*RxIndication)(PduIdType RxPduId, const PduInfoType* PduInfoPtr);
    void (*TxConfirmation)(PduIdType TxPduId, Std_ReturnType result);
    Std_ReturnType (*TriggerTransmit)(PduIdType TxPduId, PduInfoType* PduInfoPtr);
    BufReq_ReturnType (*StartOfReception)(PduIdType id, const PduInfoType* info, PduLengthType TpSduLength,
                                          PduLengthType* bufferSizePtr);
    BufReq_ReturnType (*CopyRxData)(PduIdType id, const PduInfoType* info, PduLengthType* bufferSizePtr);
    void (*TpRxIndication)(PduIdType id, Std_ReturnType result);
    BufReq_ReturnType (*CopyTxData)(PduIdType id, const PduInfoType* info, const RetryInfoType* retry,
                                    PduLengthType* availableDataPtr);
    void (*TpTxConfirmation)(PduIdType id, Std_ReturnType result);
} PduR_ModuleApiType;

/** One destination of a routing path. */
typedef struct {
    uint8                  destModule;        /**< PDUR_MODULE_x                                         */
    PduIdType              destPduId;         /**< handle passed to the destination module               */
    boolean                txConfirmation;    /**< lower-layer destination confirms its transmissions    */
    uint8                  routingPathGroup;  /**< PDUR_NO_ROUTING_PATH_GROUP = always enabled           */
    uint8                  queueIdx;          /**< gateway FIFO, PDUR_NO_QUEUE = forward unbuffered      */
    PduR_DataProvisionType dataProvision;     /**< gateway destinations only                             */
} PduR_DestPduType;

/** One routing path: source PDU of a module and its destinations. */
typedef struct {
    uint8                   srcModule;        /**< PDUR_MODULE_x                                         */
    PduIdType               srcConfPduId;     /**< handle passed back to the source module: upper layer
                                                   TxConfirmation / TriggerTransmit / CopyTxData /
                                                   TpTxConfirmation, lower layer CancelReceive           */
    uint8                   numDests;
    const PduR_DestPduType* dests;
} PduR_RoutingPathType;

/** Reference from a lower-layer confirmation handle to a routing path destination. */
typedef struct {
    uint16 pathIdx;
    uint8  destIdx;
} PduR_DestRefType;

/** Per module: function table and the two handle lookup tables. */
typedef struct {
    const PduR_ModuleApiType* api;            /**< NULL_PTR when the module is not part of the ECU       */
    const uint16*             srcPathTable;   /**< [source PDU handle] -> routing path index             */
    PduIdType                 numSrcPdus;
    const PduR_DestRefType*   destRefTable;   /**< [confirmation handle] -> path destination             */
    PduIdType                 numDestPdus;
} PduR_ModuleCfgType;

/** FIFO of a gateway destination. Depth 1 with PDUR_TRIGGERTRANSMIT is a last-is-best buffer. */
typedef struct {
    uint8*         storage;                   /**< depth * maxLength bytes                               */
    PduLengthType* lengths;                   /**< depth entries                                         */
    uint8          depth;
    PduLengthType  maxLength;
} PduR_QueueCfgType;

typedef struct PduR_PBConfigType_s {
    PduR_PBConfigIdType         configId;
    const PduR_RoutingPathType* paths;
    uint16                      numPaths;
    PduR_ModuleCfgType          modules[PDUR_MODULE_COUNT];
    const PduR_QueueCfgType*    queues;
    uint8                       numQueues;
    const boolean*              groupEnabledAtInit;   /**< [routing path group]                      */
    uint8                       numGroups;
} PduR_PBConfigType;

void PduR_Init(const PduR_PBConfigType* ConfigPtr);
void PduR_GetVersionInfo(Std_VersionInfoType* versionInfo);
PduR_PBConfigIdType PduR_GetConfigurationId(void);
void PduR_EnableRouting(PduR_RoutingPathGroupIdType id);
void PduR_DisableRouting(PduR_RoutingPathGroupIdType id, boolean initialize);

#endif /* PDUR_H */
