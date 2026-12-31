/**
 * @file    Rte.h
 * @brief   Run-Time Environment - definitions that are independent of the ECU
 *          configuration (SWS_RTE chapter 5.5).
 *
 * The component specific part of the RTE (Rte_<Swc>.h, Rte_Type.h, Rte.c) is
 * generated for each ECU; see examples/demo_ecu/rte for the layout used here.
 */
#ifndef RTE_H
#define RTE_H

#include "Std_Types.h"
#include "TransformerTypes.h"

#define RTE_VENDOR_ID                         STD_VENDOR_ID
#define RTE_MODULE_ID                         2u

/* Std_ReturnType values of the RTE API.  Bit 7 marks an infrastructure error,
 * bit 6 an immediate infrastructure error ("overlayed" on the application
 * part in bits 0..5).                                                        */
#define RTE_E_OK                              ((Std_ReturnType)0u)
#define RTE_E_INVALID                         ((Std_ReturnType)1u)
#define RTE_E_COM_STOPPED                     ((Std_ReturnType)128u)
#define RTE_E_TIMEOUT                         ((Std_ReturnType)129u)
#define RTE_E_LIMIT                           ((Std_ReturnType)130u)
#define RTE_E_NO_DATA                         ((Std_ReturnType)131u)
#define RTE_E_TRANSMIT_ACK                    ((Std_ReturnType)132u)
#define RTE_E_NEVER_RECEIVED                  ((Std_ReturnType)133u)
#define RTE_E_UNCONNECTED                     ((Std_ReturnType)134u)
#define RTE_E_IN_EXCLUSIVE_AREA               ((Std_ReturnType)135u)
#define RTE_E_SEG_FAULT                       ((Std_ReturnType)136u)
#define RTE_E_OUT_OF_RANGE                    ((Std_ReturnType)137u)
#define RTE_E_SERIALIZATION_ERROR             ((Std_ReturnType)138u)
#define RTE_E_HARD_TRANSFORMER_ERROR          ((Std_ReturnType)138u)
#define RTE_E_SERIALIZATION_LIMIT             ((Std_ReturnType)139u)
#define RTE_E_TRANSFORMER_LIMIT               ((Std_ReturnType)139u)
#define RTE_E_SOFT_TRANSFORMER_ERROR          ((Std_ReturnType)140u)
#define RTE_E_COM_BUSY                        ((Std_ReturnType)141u)
#define RTE_E_LOST_DATA                       ((Std_ReturnType)64u)     /* overlayed error */
#define RTE_E_MAX_AGE_EXCEEDED                ((Std_ReturnType)64u)     /* overlayed error */

#define Rte_IsInfrastructureError(status)     (((status) & 128u) != 0u)
#define Rte_HasOverlayedError(status)         (((status) & 64u) != 0u)
#define Rte_ApplicationError(status)          ((status) & 63u)

#endif /* RTE_H */
