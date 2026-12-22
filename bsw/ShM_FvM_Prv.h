/**
 * @file    ShM_FvM_Prv.h
 * @brief   Internals of the freshness value manager (record format and
 *          state). Included by ShM_FvM.c and by the unit tests only.
 */
#ifndef SHM_FVM_PRV_H
#define SHM_FVM_PRV_H

#include "ShM_Types.h"

#define SHM_FVM_MAGIC           (0x53465631U)   /* "SFV1" */

/* byte offsets inside a record, little endian */
#define SHM_FVM_OFS_MAGIC       (0U)
#define SHM_FVM_OFS_TRIP        (4U)
#define SHM_FVM_OFS_TRIP_INV    (8U)
#define SHM_FVM_OFS_CRC         (12U)

typedef struct
{
    ShM_Red32Type trip;         /**< trip counter of this start         */
    ShM_Red32Type status;       /**< ShM_FvM_StatusType                 */
} ShM_FvM_StateType;

extern ShM_FvM_StateType ShM_FvM_State;

#endif /* SHM_FVM_PRV_H */
