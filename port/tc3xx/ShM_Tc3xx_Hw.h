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

/* Memory protection system of the TriCore TC1.6.2 core (offsets and bit
 * positions from Infineon's IfxCpu_reg.h / IfxCpu_bf.h for TC3xx). */
#define SHM_TC3XX_CSFR_SYSCON       (0xFE14U)
#define SHM_TC3XX_SYSCON_PROTEN     (0x00000002U)   /**< memory protection enabled   */
#define SHM_TC3XX_PSW_PRS_SHIFT     (12U)           /**< PSW.PRS[1:0], bits 13:12    */
#define SHM_TC3XX_PSW_PRS_MASK      (0x3U)
#define SHM_TC3XX_PSW_PRS2_SHIFT    (13U)           /**< PSW.PRS2 (bit 15) to bit 2  */
#define SHM_TC3XX_PSW_PRS2_MASK     (0x4U)
#define SHM_TC3XX_PRS_COUNT         (6U)            /**< protection register sets    */
#define SHM_TC3XX_DPR_COUNT         (18U)           /**< data protection ranges      */
#define SHM_TC3XX_DPR_ENABLE_MASK   (0x0003FFFFU)   /**< one bit per range           */
#define SHM_TC3XX_DPR_BOUND_MASK    (0xFFFFFFF8U)   /**< bounds have 8 byte steps    */
/** Lower / upper bound of data protection range @p range (0 .. 17). */
#define SHM_TC3XX_CSFR_DPR_L(range) (0xC000U + ((range) * 8U))
#define SHM_TC3XX_CSFR_DPR_U(range) (0xC004U + ((range) * 8U))
/** Read / write enable of protection set @p set: sets 0 .. 3 from 0xE010 /
 *  0xE020, sets 4 and 5 from 0xE050 / 0xE060. */
#define SHM_TC3XX_CSFR_DPRE(set)    (((set) < 4U) ? (0xE010U + ((set) * 4U)) \
                                                  : (0xE040U + ((set) * 4U)))
#define SHM_TC3XX_CSFR_DPWE(set)    (((set) < 4U) ? (0xE020U + ((set) * 4U)) \
                                                  : (0xE050U + ((set) * 4U)))

/* Safety Management Unit (SMU_core), module base 0xF0036800: command, status,
 * debug (state machine) and alarm status of alarm group 10, which holds the
 * software alarms. Addresses and bit positions as in the register files of
 * the TC39x (IfxSmu_reg.h, IfxSmu_regdef.h); to be confirmed for the
 * derivative in use. */
#define SHM_TC3XX_SMU_CMD           (0xF0036820U)
#define SHM_TC3XX_SMU_STS           (0xF0036824U)
#define SHM_TC3XX_SMU_DBG           (0xF0036838U)
#define SHM_TC3XX_SMU_AG10          (0xF00369E8U)

#if defined(SHM_TC3XX_HOST_TEST)

/* Host simulation of the hardware, used by tests/test_tc3xx.c */
#include "ShM_Tc3xx_HwSim.h"

#elif defined(__TASKING__)

#define SHM_TC3XX_DSYNC()       __dsync()
#define SHM_TC3XX_SFR(address)  ((const volatile uint32_t *)(address))
#define SHM_TC3XX_SEGMENT(ptr)  ((uint32_t)((uintptr_t)(ptr) >> 28U))
#define SHM_TC3XX_ADDRESS(ptr)  ((uint32_t)(uintptr_t)(ptr))
/* The deliberate illegal accesses of the MPU trap test. A memory protection
 * trap is synchronous: with a working MPU the instruction after the access
 * is not reached. */
#define SHM_TC3XX_PROBE_WRITE(target, value)    (*(target) = (value))
#define SHM_TC3XX_PROBE_READ(target)            (*(target))
/* SMU registers: readable in every mode, SMU_CMD writable in supervisor
 * mode by a master the access protection of the SMU admits. */
#define SHM_TC3XX_SMU_READ(address)             (*(const volatile uint32_t *)(address))
#define SHM_TC3XX_SMU_WRITE(address, value)     (*(volatile uint32_t *)(address) = (value))
#define SHM_TC3XX_MFCR(value, offset)    ((value) = (uint32_t)__mfcr(offset))

#elif defined(__GNUC__)

#define SHM_TC3XX_DSYNC()       __asm__ volatile ("dsync" : : : "memory")
#define SHM_TC3XX_SFR(address)  ((const volatile uint32_t *)(address))
#define SHM_TC3XX_SEGMENT(ptr)  ((uint32_t)((uintptr_t)(ptr) >> 28U))
#define SHM_TC3XX_ADDRESS(ptr)  ((uint32_t)(uintptr_t)(ptr))
/* The deliberate illegal accesses of the MPU trap test. A memory protection
 * trap is synchronous: with a working MPU the instruction after the access
 * is not reached. */
#define SHM_TC3XX_PROBE_WRITE(target, value)    (*(target) = (value))
#define SHM_TC3XX_PROBE_READ(target)            (*(target))
/* SMU registers: readable in every mode, SMU_CMD writable in supervisor
 * mode by a master the access protection of the SMU admits. */
#define SHM_TC3XX_SMU_READ(address)             (*(const volatile uint32_t *)(address))
#define SHM_TC3XX_SMU_WRITE(address, value)     (*(volatile uint32_t *)(address) = (value))
#define SHM_TC3XX_MFCR(value, offset)    \
    __asm__ volatile ("mfcr %0,%1" : "=d" (value) : "i" (offset) : "memory")

#else
#error "ShM_Tc3xx_Hw.h: add the intrinsics of your compiler"
#endif

#if !defined(SHM_TC3XX_HOST_TEST)
/* MFCR takes its register as a constant: one case per register of the memory
 * protection system that the port reads (PSW, SYSCON, DPRE_0..5, DPWE_0..5,
 * DPR0_L .. DPR17_U). NOT COMPILED OR TESTED ON THE HOST. */
static inline uint32_t ShM_Tc3xx_ReadCsfr(uint32_t offset)
{
    uint32_t value = 0U;

    switch (offset)
    {
        case 0xFE04U: SHM_TC3XX_MFCR(value, 0xFE04U); break;
        case 0xFE14U: SHM_TC3XX_MFCR(value, 0xFE14U); break;
        case 0xE010U: SHM_TC3XX_MFCR(value, 0xE010U); break;
        case 0xE014U: SHM_TC3XX_MFCR(value, 0xE014U); break;
        case 0xE018U: SHM_TC3XX_MFCR(value, 0xE018U); break;
        case 0xE01CU: SHM_TC3XX_MFCR(value, 0xE01CU); break;
        case 0xE050U: SHM_TC3XX_MFCR(value, 0xE050U); break;
        case 0xE054U: SHM_TC3XX_MFCR(value, 0xE054U); break;
        case 0xE020U: SHM_TC3XX_MFCR(value, 0xE020U); break;
        case 0xE024U: SHM_TC3XX_MFCR(value, 0xE024U); break;
        case 0xE028U: SHM_TC3XX_MFCR(value, 0xE028U); break;
        case 0xE02CU: SHM_TC3XX_MFCR(value, 0xE02CU); break;
        case 0xE060U: SHM_TC3XX_MFCR(value, 0xE060U); break;
        case 0xE064U: SHM_TC3XX_MFCR(value, 0xE064U); break;
        case 0xC000U: SHM_TC3XX_MFCR(value, 0xC000U); break;
        case 0xC004U: SHM_TC3XX_MFCR(value, 0xC004U); break;
        case 0xC008U: SHM_TC3XX_MFCR(value, 0xC008U); break;
        case 0xC00CU: SHM_TC3XX_MFCR(value, 0xC00CU); break;
        case 0xC010U: SHM_TC3XX_MFCR(value, 0xC010U); break;
        case 0xC014U: SHM_TC3XX_MFCR(value, 0xC014U); break;
        case 0xC018U: SHM_TC3XX_MFCR(value, 0xC018U); break;
        case 0xC01CU: SHM_TC3XX_MFCR(value, 0xC01CU); break;
        case 0xC020U: SHM_TC3XX_MFCR(value, 0xC020U); break;
        case 0xC024U: SHM_TC3XX_MFCR(value, 0xC024U); break;
        case 0xC028U: SHM_TC3XX_MFCR(value, 0xC028U); break;
        case 0xC02CU: SHM_TC3XX_MFCR(value, 0xC02CU); break;
        case 0xC030U: SHM_TC3XX_MFCR(value, 0xC030U); break;
        case 0xC034U: SHM_TC3XX_MFCR(value, 0xC034U); break;
        case 0xC038U: SHM_TC3XX_MFCR(value, 0xC038U); break;
        case 0xC03CU: SHM_TC3XX_MFCR(value, 0xC03CU); break;
        case 0xC040U: SHM_TC3XX_MFCR(value, 0xC040U); break;
        case 0xC044U: SHM_TC3XX_MFCR(value, 0xC044U); break;
        case 0xC048U: SHM_TC3XX_MFCR(value, 0xC048U); break;
        case 0xC04CU: SHM_TC3XX_MFCR(value, 0xC04CU); break;
        case 0xC050U: SHM_TC3XX_MFCR(value, 0xC050U); break;
        case 0xC054U: SHM_TC3XX_MFCR(value, 0xC054U); break;
        case 0xC058U: SHM_TC3XX_MFCR(value, 0xC058U); break;
        case 0xC05CU: SHM_TC3XX_MFCR(value, 0xC05CU); break;
        case 0xC060U: SHM_TC3XX_MFCR(value, 0xC060U); break;
        case 0xC064U: SHM_TC3XX_MFCR(value, 0xC064U); break;
        case 0xC068U: SHM_TC3XX_MFCR(value, 0xC068U); break;
        case 0xC06CU: SHM_TC3XX_MFCR(value, 0xC06CU); break;
        case 0xC070U: SHM_TC3XX_MFCR(value, 0xC070U); break;
        case 0xC074U: SHM_TC3XX_MFCR(value, 0xC074U); break;
        case 0xC078U: SHM_TC3XX_MFCR(value, 0xC078U); break;
        case 0xC07CU: SHM_TC3XX_MFCR(value, 0xC07CU); break;
        case 0xC080U: SHM_TC3XX_MFCR(value, 0xC080U); break;
        case 0xC084U: SHM_TC3XX_MFCR(value, 0xC084U); break;
        case 0xC088U: SHM_TC3XX_MFCR(value, 0xC088U); break;
        case 0xC08CU: SHM_TC3XX_MFCR(value, 0xC08CU); break;
        default:
            /* not a register of the list: reads as 0, and the check fails */
            break;
    }

    return value;
}

#define SHM_TC3XX_READ_CSFR(offset) (ShM_Tc3xx_ReadCsfr(offset))
#define SHM_TC3XX_READ_PSW()        (ShM_Tc3xx_ReadCsfr(SHM_TC3XX_CSFR_PSW))
#endif

#endif /* SHM_TC3XX_HW_H */
