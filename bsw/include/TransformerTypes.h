/**
 * @file    TransformerTypes.h
 * @brief   Return codes and types common to all transformers
 *          (ASWS_TransformerGeneral, chapter 7.3).
 *
 * A transformer returns E_OK, a soft error (0x01..0x7F: output usable) or a
 * hard error (0x80..0xFF: no output produced).
 */
#ifndef TRANSFORMER_TYPES_H
#define TRANSFORMER_TYPES_H

#include "Std_Types.h"

#define XFRM_IS_HARD_ERROR(code)              (((code) & 0x80u) != 0u)
#define XFRM_IS_SOFT_ERROR(code)              (((code) != 0u) && (((code) & 0x80u) == 0u))

/* --- Serializer transformers --------------------------------------------- */
#define E_NO_DATA                             0x01u
#define E_SER_GENERIC_ERROR                   0x81u
#define E_SER_WRONG_PROTOCOL_VERSION          0x87u
#define E_SER_WRONG_INTERFACE_VERSION         0x88u
#define E_SER_MALFORMED_MESSAGE               0x89u
#define E_SER_WRONG_MESSAGE_TYPE              0x8Au

/* --- Safety transformers ------------------------------------------------- */
/* High nibble: E2E state machine state, low nibble: status of the last check. */
#define E_SAFETY_VALID_REP                    0x01u
#define E_SAFETY_VALID_SEQ                    0x02u
#define E_SAFETY_VALID_ERR                    0x03u
#define E_SAFETY_VALID_NND                    0x05u
#define E_SAFETY_NODATA_OK                    0x20u
#define E_SAFETY_NODATA_REP                   0x21u
#define E_SAFETY_NODATA_SEQ                   0x22u
#define E_SAFETY_NODATA_ERR                   0x23u
#define E_SAFETY_NODATA_NND                   0x25u
#define E_SAFETY_INIT_OK                      0x30u
#define E_SAFETY_INIT_REP                     0x31u
#define E_SAFETY_INIT_SEQ                     0x32u
#define E_SAFETY_INIT_ERR                     0x33u
#define E_SAFETY_INIT_NND                     0x35u
#define E_SAFETY_INVALID_OK                   0x40u
#define E_SAFETY_INVALID_REP                  0x41u
#define E_SAFETY_INVALID_SEQ                  0x42u
#define E_SAFETY_INVALID_ERR                  0x43u
#define E_SAFETY_INVALID_NND                  0x45u
#define E_SAFETY_NOSM_OK                      0x60u
#define E_SAFETY_NOSM_REP                     0x61u
#define E_SAFETY_NOSM_SEQ                     0x62u
#define E_SAFETY_NOSM_ERR                     0x63u
#define E_SAFETY_NOSM_NND                     0x65u
#define E_SAFETY_NOSM_DEC                     0x66u
#define E_SAFETY_SOFT_RUNTIMEERROR            0x77u
#define E_E2E_HARD_SAFETY_ERR                 0x8Du
#define E_SAFETY_HARD_RUNTIMEERROR            0xFFu

/** Transaction handle of an inter-ECU client/server call (SWS_Rte_08732). */
#ifndef RTE_CS_TRANSACTIONHANDLETYPE_DEFINED
#define RTE_CS_TRANSACTIONHANDLETYPE_DEFINED
typedef struct {
    uint16 clientId;
    uint16 sequenceCounter;
} Rte_Cs_TransactionHandleType;
#endif

#endif /* TRANSFORMER_TYPES_H */
