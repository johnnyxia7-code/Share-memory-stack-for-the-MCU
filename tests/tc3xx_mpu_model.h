/**
 * @file    tc3xx_mpu_model.h
 * @brief   TEST HELPER: programs the simulated memory protection registers of
 *          the TC3xx the way a correct OS and linker configuration does for
 *          the ShM configuration under test.
 *
 * Objects with the same access rights for every partition share one "linker
 * section", and each section is one data protection range. Partition p runs
 * with protection set p + 1; set 0 is left to the OS.
 */
#ifndef TC3XX_MPU_MODEL_H
#define TC3XX_MPU_MODEL_H

#include <stdint.h>
#include "ShM_Types.h"

/** Places every area and private object of ShM_Config, programs the ranges
 *  and the protection sets, and enables the memory protection. */
void MpuModel_Program(void);
/** Makes the protection set of @p partition the active one (PSW.PRS). */
void MpuModel_Enter(ShM_PartitionIdType partition);
/** Protection set of @p partition. */
uint32_t MpuModel_SetOf(ShM_PartitionIdType partition);
/** Data protection range that holds @p object. */
uint32_t MpuModel_RangeOf(const volatile void *object);
/** Number of ranges in use. */
uint32_t MpuModel_NumRanges(void);

#endif /* TC3XX_MPU_MODEL_H */
