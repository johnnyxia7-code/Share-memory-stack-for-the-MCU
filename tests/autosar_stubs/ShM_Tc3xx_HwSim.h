/**
 * @file    ShM_Tc3xx_HwSim.h
 * @brief   Host simulation of the hardware accesses of the TC3xx port
 *          (selected by SHM_TC3XX_HOST_TEST in ShM_Tc3xx_Hw.h).
 */
#ifndef SHM_TC3XX_HWSIM_H
#define SHM_TC3XX_HWSIM_H

#include <stdint.h>

uint32_t ShM_HwSim_ReadPsw(void);
void ShM_HwSim_Dsync(void);

/** Simulated register space: one word per register, selected by address bits
 *  9..2, so that a register address stays a constant expression. */
#define SHM_HWSIM_SFR_WORDS     (256U)
#define SHM_HWSIM_SFR_INDEX(address)    ((((uint32_t)(address)) >> 2U) & 0xFFU)
extern volatile uint32_t ShM_HwSim_SfrSpace[SHM_HWSIM_SFR_WORDS];

uint32_t ShM_HwSim_Segment(const volatile void *pointer);

/* Core registers of the memory protection system (read with MFCR on the
 * target) and the address an object has on the target. */
uint32_t ShM_HwSim_ReadCsfr(uint32_t offset);
uint32_t ShM_HwSim_Address(const volatile void *pointer);

/* An access that the simulated MPU judges: if the protection registers do
 * not allow it, the OS is entered as for a memory protection trap and the
 * call does not return to the running task. */
void ShM_HwSim_ProbeWrite(volatile uint32_t *target, uint32_t value);
uint32_t ShM_HwSim_ProbeRead(const volatile uint32_t *target);

/* Model of the SMU_core command interface (Stubs.c). */
uint32_t ShM_HwSim_SmuRead(uint32_t address);
void ShM_HwSim_SmuWrite(uint32_t address, uint32_t value);

#define SHM_TC3XX_READ_PSW()    (ShM_HwSim_ReadPsw())
#define SHM_TC3XX_DSYNC()       ShM_HwSim_Dsync()
#define SHM_TC3XX_SFR(address)  (&ShM_HwSim_SfrSpace[SHM_HWSIM_SFR_INDEX(address)])
#define SHM_TC3XX_SEGMENT(ptr)  (ShM_HwSim_Segment(ptr))
#define SHM_TC3XX_READ_CSFR(offset) (ShM_HwSim_ReadCsfr(offset))
#define SHM_TC3XX_ADDRESS(ptr)  (ShM_HwSim_Address(ptr))
#define SHM_TC3XX_PROBE_WRITE(target, value)    ShM_HwSim_ProbeWrite((target), (value))
#define SHM_TC3XX_PROBE_READ(target)            (ShM_HwSim_ProbeRead(target))
#define SHM_TC3XX_SMU_READ(address)             (ShM_HwSim_SmuRead(address))
#define SHM_TC3XX_SMU_WRITE(address, value)     ShM_HwSim_SmuWrite((address), (value))

#endif /* SHM_TC3XX_HWSIM_H */
