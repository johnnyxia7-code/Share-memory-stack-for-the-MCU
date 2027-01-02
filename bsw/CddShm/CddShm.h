/**
 * @file    CddShm.h
 * @brief   Complex Device Driver: I-PDU transport over a shared memory channel.
 *
 * Towards the PduR the module behaves like a communication interface
 * (CddShm_Transmit, PduR_CddShmRxIndication, PduR_CddShmTxConfirmation), so
 * any I-PDU - Com signals, LdCom / SOME/IP serialized data, gatewayed CAN
 * frames - can be routed to the other core.  Each I-PDU is identified on the
 * channel by a 16 bit wire ID that both sides agree on.
 */
#ifndef CDDSHM_H
#define CDDSHM_H

#include "ComStack_Types.h"
#include "ShmChannel.h"

#define CDDSHM_VENDOR_ID                  STD_VENDOR_ID
#define CDDSHM_MODULE_ID                  255u    /* Complex Device Driver */
#define CDDSHM_INSTANCE_ID                1u
#define CDDSHM_SW_MAJOR_VERSION           1u
#define CDDSHM_SW_MINOR_VERSION           0u
#define CDDSHM_SW_PATCH_VERSION           0u

/* Service IDs */
#define CDDSHM_SID_INIT                   0x01u
#define CDDSHM_SID_DEINIT                 0x02u
#define CDDSHM_SID_GET_VERSION_INFO       0x03u
#define CDDSHM_SID_TRANSMIT               0x49u
#define CDDSHM_SID_MAIN_FUNCTION          0x10u

/* Development errors */
#define CDDSHM_E_UNINIT                   0x01u
#define CDDSHM_E_INIT_FAILED              0x02u
#define CDDSHM_E_PARAM                    0x03u
#define CDDSHM_E_PARAM_POINTER            0x04u
/* Runtime errors */
#define CDDSHM_E_CHANNEL_FULL             0x10u   /* transmit ring full, frame rejected        */
#define CDDSHM_E_CHANNEL_CORRUPT          0x11u   /* receive ring inconsistent, content dropped */
#define CDDSHM_E_UNKNOWN_FRAME            0x12u   /* wire ID without Rx PDU or frame too long   */

typedef struct {
    uint16    wireId;               /**< identifier of the PDU on the channel             */
    PduIdType confirmationPduId;    /**< handle for PduR_CddShmTxConfirmation             */
    boolean   txConfirmation;       /**< confirm from CddShm_MainFunction                 */
} CddShm_TxPduType;

typedef struct {
    uint16    wireId;
    PduIdType upperPduId;           /**< handle for PduR_CddShmRxIndication               */
} CddShm_RxPduType;

typedef struct CddShm_ConfigType_s {
    void*                   region;             /**< shared memory region                         */
    uint32                  regionSize;
    uint8                   side;               /**< 0 or 1, the peer uses the other value        */
    boolean                 formatOnInit;       /**< this side owns the region and formats it     */
    const CddShm_TxPduType* txPdus;             /**< index = Tx PDU handle of the CddShm          */
    uint16                  numTxPdus;
    const CddShm_RxPduType* rxPdus;
    uint16                  numRxPdus;
    uint8*                  rxBuffer;           /**< scratch buffer for one received frame        */
    uint16                  rxBufferSize;
    uint8                   maxRxPerMainFunction;   /**< bound on frames handled per call         */
    void (*notifyPeer)(void);                   /**< optional: raise the inter-core interrupt     */
} CddShm_ConfigType;

void CddShm_Init(const CddShm_ConfigType* ConfigPtr);
void CddShm_DeInit(void);
void CddShm_GetVersionInfo(Std_VersionInfoType* versioninfo);
Std_ReturnType CddShm_Transmit(PduIdType TxPduId, const PduInfoType* PduInfoPtr);

/** Cyclic processing: delivers received frames and pending transmit confirmations. */
void CddShm_MainFunction(void);

/** Optional entry for the inter-core interrupt: processes received frames at once. */
void CddShm_RxNotification(void);

#endif /* CDDSHM_H */
