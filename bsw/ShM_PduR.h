/**
 * @file    ShM_PduR.h
 * @brief   Adapter between the AUTOSAR PDU Router and the Shared Memory
 *          Manager.
 *
 * Towards the PduR, ShM is a lower layer Complex Driver with a communication
 * interface API (SWS PduR R22-11, chapter 7.7; PduRBswModules with
 * PduRLowerModule = true, PduRCommunicationInterface = true and, where
 * confirmations are wanted, PduRTxConfirmation = true). With the service
 * prefix "ShM" [SWS_PduR_00504] the interfaces are:
 *
 *   provided   Std_ReturnType ShM_Transmit(PduIdType, const PduInfoType *)
 *   required   void PduR_ShMRxIndication(PduIdType, const PduInfoType *)
 *   required   void PduR_ShMTxConfirmation(PduIdType, Std_ReturnType)
 *
 * so an I-PDU can be routed between a bus (CanIf, FrIf, SoAd ...) or Com and
 * another core through a shared memory channel, like through any other
 * interface module.
 *
 * Integrity: the adapter runs in the context and with the integrity of the
 * partition that calls it. Data that passes the PduR is protected by ShM only
 * between ShM_Write() and ShM_Read(). A safety related receiver either calls
 * ShM_Read() directly or protects its data end to end above the PduR.
 */
#ifndef SHM_PDUR_H
#define SHM_PDUR_H

#include "Std_Types.h"
#include "ComStack_Types.h"
#include "ShM_Types.h"

/** Outstanding transmit confirmations of one PDU = accepted - confirmed
 *  (modulo 2^16). Two free running counters with one writer each:
 *  ShM_Transmit() counts the accepted PDUs, ShM_PduR_MainFunctionTx() the
 *  confirmations it has issued, so the two services may preempt each other. */
typedef struct
{
    uint16 accepted;
    uint16 confirmed;
} ShM_PduR_TxStateType;

/** One PDU the PduR transmits through ShM. Index = TxPduId of ShM_Transmit. */
typedef struct
{
    ShM_ChannelIdType   channel;        /**< channel written by the partition         */
    ShM_PartitionIdType partition;      /**< partition in which the PduR calls us     */
    PduIdType           confirmationId; /**< id for PduR_ShMTxConfirmation            */
    boolean             txConfirmation; /**< TRUE: confirm after a successful write   */
    ShM_PduR_TxStateType *state;        /**< private RAM of the partition; NULL_PTR
                                             without confirmation                     */
} ShM_PduR_TxPduCfgType;

/** One PDU received from ShM and indicated to the PduR. */
typedef struct
{
    ShM_ChannelIdType   channel;        /**< channel read by the partition            */
    ShM_PartitionIdType partition;      /**< partition whose PduR receives the PDU    */
    PduIdType           indicationId;   /**< id for PduR_ShMRxIndication              */
    uint8              *buffer;         /**< private RAM of the partition             */
    uint32              bufferSize;     /**< >= maximum length of the channel         */
    uint32              maxPerCycle;    /**< PDUs taken per main function call (>= 1) */
} ShM_PduR_RxPduCfgType;

typedef struct
{
    const ShM_PduR_TxPduCfgType *txPdus;
    uint32                       numTxPdus;
    const ShM_PduR_RxPduCfgType *rxPdus;
    uint32                       numRxPdus;
} ShM_PduR_ConfigType;

/** The adapter configuration (provided by ShM_PduR_Lcfg.c, located in ROM). */
extern const ShM_PduR_ConfigType ShM_PduR_Config;

/**
 * @brief  Transmit request of the PduR [SWS_PduR_00406 pattern, <Lo>_Transmit].
 *         Publishes the PDU on the configured channel. Service id 0x49.
 * @return E_OK: written. E_NOT_OK: unknown id, invalid pointer, length out of
 *         range, queue full, caller is not the writer or ShM not running.
 */
Std_ReturnType ShM_Transmit(PduIdType TxPduId, const PduInfoType *PduInfoPtr);

/**
 * @brief  Polls the receive channels of the calling partition and indicates
 *         every verified PDU to the PduR. Rejected data is not indicated.
 */
void ShM_PduR_MainFunctionRx(void);

/**
 * @brief  Issues the outstanding transmit confirmations of the calling
 *         partition: one for every PDU ShM_Transmit() accepted since the
 *         last call.
 */
void ShM_PduR_MainFunctionTx(void);

#endif /* SHM_PDUR_H */
