/**
 * @file    ShM_Tc3xx_Hw.h
 * @brief   CPU and compiler abstraction of the AURIX TC3xx port.
 *
 * Only three hardware accesses are needed:
 *   SHM_TC3XX_READ_PSW()     read the program status word (MFCR)
 *   SHM_TC3XX_DSYNC()        synchronise data accesses (DSYNC)
 *   SHM_TC3XX_SFR(address)   pointer to a memory mapped 32-bit register
 * plus SHM_TC3XX_SEGMENT(pointer), the 4-bit segment number of an address.
 *
 * The TASKING and GNU (HighTec / AURIX GCC) variants follow the intrinsics of
 * the Infineon iLLD (IfxCpu_IntrinsicsTasking.h / IfxCpu_IntrinsicsGnuc.h).
 * They have not been compiled for the target in this repository; see
 * docs/07_TC3xx_AUTOSAR_Integration.md, chapter 10.
 */
#ifndef SHM_TC3XX_HW_H
#define SHM_TC3XX_HW_H

#include <stdint.h>

/** CSFR offset of the program status word (TC1.6.2 core). */
#define SHM_TC3XX_CSFR_PSW          (0xFE04U)
/** PSW.IO, bits 11:10: 0 = user-0, 1 = user-1, 2 = supervisor. */
#define SHM_TC3XX_PSW_IO_MASK       (0x00000C00U)
#define SHM_TC3XX_PSW_IO_SUPERVISOR (0x00000800U)

#if defined(SHM_TC3XX_HOST_TEST)

/* Host simulation of the hardware, used by tests/test_tc3xx.c */
#include "ShM_Tc3xx_HwSim.h"

#elif defined(__TASKING__)

#define SHM_TC3XX_READ_PSW()    ((uint32_t)__mfcr(SHM_TC3XX_CSFR_PSW))
#define SHM_TC3XX_DSYNC()       __dsync()
#define SHM_TC3XX_SFR(address)  ((const volatile uint32_t *)(address))
#define SHM_TC3XX_SEGMENT(ptr)  ((uint32_t)((uintptr_t)(ptr) >> 28U))

#elif defined(__GNUC__)

static inline uint32_t ShM_Tc3xx_ReadPsw(void)
{
    uint32_t value;

    __asm__ volatile ("mfcr %0, 0xFE04" : "=d" (value) : : "memory");

    return value;
}

#define SHM_TC3XX_READ_PSW()    (ShM_Tc3xx_ReadPsw())
#define SHM_TC3XX_DSYNC()       __asm__ volatile ("dsync" : : : "memory")
#define SHM_TC3XX_SFR(address)  ((const volatile uint32_t *)(address))
#define SHM_TC3XX_SEGMENT(ptr)  ((uint32_t)((uintptr_t)(ptr) >> 28U))

#else
#error "ShM_Tc3xx_Hw.h: add the intrinsics of your compiler"
#endif

#endif /* SHM_TC3XX_HW_H */
