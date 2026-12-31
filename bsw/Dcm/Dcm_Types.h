/**
 * @file    Dcm_Types.h
 * @brief   Diagnostic Communication Manager - types.
 */
#ifndef DCM_TYPES_H
#define DCM_TYPES_H

#include "ComStack_Types.h"

/** Communication mode requested through UDS 0x28 CommunicationControl. */
typedef uint8 Dcm_CommunicationModeType;
#define DCM_ENABLE_RX_TX_NORM                   0x00u
#define DCM_ENABLE_RX_DISABLE_TX_NORM           0x01u
#define DCM_DISABLE_RX_ENABLE_TX_NORM           0x02u
#define DCM_DISABLE_RX_TX_NORMAL                0x03u
#define DCM_ENABLE_RX_TX_NM                     0x04u
#define DCM_ENABLE_RX_DISABLE_TX_NM             0x05u
#define DCM_DISABLE_RX_ENABLE_TX_NM             0x06u
#define DCM_DISABLE_RX_TX_NM                    0x07u
#define DCM_ENABLE_RX_TX_NORM_NM                0x08u
#define DCM_ENABLE_RX_DISABLE_TX_NORM_NM        0x09u
#define DCM_DISABLE_RX_ENABLE_TX_NORM_NM        0x0Au
#define DCM_DISABLE_RX_TX_NORM_NM               0x0Bu

#endif /* DCM_TYPES_H */
