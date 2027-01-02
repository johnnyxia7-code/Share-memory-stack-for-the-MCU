/**
 * @file    LdCom.h
 * @brief   Large Data COM (SWS_LargeDataCOM).
 *
 * LdCom hands complete, already serialised I-PDUs between the RTE and the
 * PduR without interpreting them.  It is the path used for transformed
 * (SOME/IP serialised) data: interface I-PDUs are exchanged with one call,
 * transport protocol I-PDUs through the streaming callbacks.
 */
#ifndef LDCOM_H
#define LDCOM_H

#include "ComStack_Types.h"

#define LDCOM_VENDOR_ID                   STD_VENDOR_ID
#define LDCOM_MODULE_ID                   49u
#define LDCOM_SW_MAJOR_VERSION            1u
#define LDCOM_SW_MINOR_VERSION            0u
#define LDCOM_SW_PATCH_VERSION            0u

/* Service IDs */
#define LDCOM_SID_INIT                    0x01u
#define LDCOM_SID_DEINIT                  0x02u
#define LDCOM_SID_GET_VERSION_INFO        0x03u
#define LDCOM_SID_TRANSMIT                0x49u
#define LDCOM_SID_COPY_TX_DATA            0x43u
#define LDCOM_SID_TP_TX_CONFIRMATION      0x48u
#define LDCOM_SID_START_OF_RECEPTION      0x46u
#define LDCOM_SID_COPY_RX_DATA            0x44u
#define LDCOM_SID_TP_RX_INDICATION        0x45u
#define LDCOM_SID_RX_INDICATION           0x42u
#define LDCOM_SID_TX_CONFIRMATION         0x40u
#define LDCOM_SID_TRIGGER_TRANSMIT        0x41u

/* Development errors */
#define LDCOM_E_UNINIT                    0x02u
#define LDCOM_E_PARAM_POINTER             0x03u
#define LDCOM_E_INVALID_PDU_SDU_ID        0x04u
#define LDCOM_E_INVALID_SIGNAL_ID         0x05u
#define LDCOM_E_INIT_FAILED               0x06u

typedef enum {
    LDCOM_RECEIVE = 0,
    LDCOM_SEND
} LdCom_IpduDirectionType;

typedef enum {
    LDCOM_IF = 0,
    LDCOM_TP
} LdCom_ApiTypeType;

/** One LdCom I-PDU with the callbacks of its user (the RTE). Unused callbacks are NULL_PTR. */
typedef struct {
    LdCom_IpduDirectionType direction;
    LdCom_ApiTypeType       apiType;
    PduIdType               pduRHandleId;       /**< Tx: handle for PduR_LdComTransmit */
    void (*rxIndication)(const PduInfoType* info);
    void (*txConfirmation)(Std_ReturnType result);
    Std_ReturnType (*triggerTransmit)(PduInfoType* info);
    BufReq_ReturnType (*startOfReception)(const PduInfoType* info, PduLengthType TpSduLength,
                                          PduLengthType* bufferSizePtr);
    BufReq_ReturnType (*copyRxData)(const PduInfoType* info, PduLengthType* bufferSizePtr);
    void (*tpRxIndication)(Std_ReturnType result);
    BufReq_ReturnType (*copyTxData)(const PduInfoType* info, const RetryInfoType* retry,
                                    PduLengthType* availableDataPtr);
    void (*tpTxConfirmation)(Std_ReturnType result);
} LdCom_IpduType;

typedef struct LdCom_ConfigType_s {
    const LdCom_IpduType* ipdus;
    uint16                numIpdus;
} LdCom_ConfigType;

void LdCom_Init(const LdCom_ConfigType* config);
void LdCom_DeInit(void);
void LdCom_GetVersionInfo(Std_VersionInfoType* versioninfo);
Std_ReturnType LdCom_Transmit(PduIdType Id, const PduInfoType* InfoPtr);

#endif /* LDCOM_H */
