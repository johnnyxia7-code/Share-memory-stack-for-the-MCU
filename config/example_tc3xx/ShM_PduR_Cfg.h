/**
 * @file    ShM_PduR_Cfg.h
 * @brief   Example configuration of the PduR adapter: symbolic names.
 */
#ifndef SHM_PDUR_CFG_H
#define SHM_PDUR_CFG_H

#include "ComStack_Types.h"

/** Handle the PduR passes to ShM_Transmit(). */
#define ShMConf_ShMTxPdu_ComCommand             ((PduIdType)0U)
#define ShMConf_ShMTxPdu_ComCommandUnconfirmed  ((PduIdType)1U)
#define SHM_PDUR_NUM_TX_PDUS                    (2U)

#define SHM_PDUR_NUM_RX_PDUS                    (2U)

#endif /* SHM_PDUR_CFG_H */
