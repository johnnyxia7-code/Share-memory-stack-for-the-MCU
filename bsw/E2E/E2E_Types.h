/**
 * @file    E2E_Types.h
 * @brief   E2E library - definitions shared by all profiles and the state
 *          machine (SWS_E2ELibrary, R22-11).
 */
#ifndef E2E_TYPES_H
#define E2E_TYPES_H

#include "Std_Types.h"

/* Return values of the E2E library functions (SWS_E2E_00047). */
#define E2E_E_OK                      0x00u   /* function completed successfully          */
#define E2E_E_INPUTERR_NULL           0x13u   /* at least one pointer parameter is NULL    */
#define E2E_E_INPUTERR_WRONG          0x17u   /* at least one input parameter is erroneous */
#define E2E_E_INTERR                  0x19u   /* internal library error                    */
#define E2E_E_WRONGSTATE              0x1Au   /* function executed in wrong state          */

/**
 * Profile-independent status of the reception of one single Data in one
 * cycle.  It is produced by the E2E_PxxMapStatusToSM() functions and consumed
 * by E2E_SMCheck().
 */
typedef enum {
    E2E_P_OK            = 0x00,   /* checks of the Data in this cycle were successful     */
    E2E_P_REPEATED      = 0x01,   /* Data has a repeated counter                          */
    E2E_P_WRONGSEQUENCE = 0x02,   /* counter jump beyond the allowed tolerance            */
    E2E_P_ERROR         = 0x03,   /* error not related to counters (CRC, Data ID, length) */
    E2E_P_NOTAVAILABLE  = 0x04,   /* no value has been received yet (window filler)       */
    E2E_P_NONEWDATA     = 0x05    /* no new data is available                             */
} E2E_PCheckStatusType;

#endif /* E2E_TYPES_H */
