/**
 * @file    Fls_Hw_Sim.h
 * @brief   Simulated flash device for host builds: control and inspection API.
 *
 * Fls_Hw_Sim.c implements the port interface of bsw/Fls/Fls_Hw.h on a RAM
 * image and enforces the rules of NOR flash:
 *   - erased cells read 0xFF,
 *   - a page may be programmed only once after it was erased.
 * The functions below let a test inject faults, cut the power in the middle
 * of an operation and look at (or damage) the raw image.  The image survives
 * a re-initialisation of the stack, which is how a power cycle is simulated.
 */
#ifndef FLS_HW_SIM_H
#define FLS_HW_SIM_H

#include "Std_Types.h"

/** Size of the simulated device in bytes (override with -DFLS_HW_SIM_SIZE=<n>). */
#ifndef FLS_HW_SIM_SIZE
#define FLS_HW_SIM_SIZE               65536u
#endif

/** Erases the whole image and clears all faults, statistics and settings. */
void Fls_Hw_Sim_Reset(void);

/** Raw device content (FLS_HW_SIM_SIZE bytes). */
uint8* Fls_Hw_Sim_GetImage(void);
uint32 Fls_Hw_Sim_GetSize(void);

/**
 * Program granularity used for the "program once" check (default 1 = byte).
 * With a page size of n, touching any byte of an already programmed page is a
 * violation, as on flash devices with ECC.
 */
void Fls_Hw_Sim_SetPageSize(uint32 PageSize);

/** The next @p Count erase / program / read operations fail without effect. */
void Fls_Hw_Sim_FailErase(uint32 Count);
void Fls_Hw_Sim_FailProgram(uint32 Count);
void Fls_Hw_Sim_FailRead(uint32 Count);

/**
 * Cuts the power after @p Bytes further bytes have been programmed: the
 * running program operation stops at that byte and every later operation
 * fails until Fls_Hw_Sim_PowerOn().  0 cuts the power before the next byte.
 */
void Fls_Hw_Sim_PowerLossAfterProgramBytes(uint32 Bytes);
/**
 * Cuts the power in the middle of the @p Nth erase operation from now
 * (1 = the next one): the first half of the sector is erased, the rest keeps
 * its content.
 */
void Fls_Hw_Sim_PowerLossAtErase(uint32 Nth);
/** Restores power and disarms pending power-loss triggers; the image is kept. */
void Fls_Hw_Sim_PowerOn(void);
boolean Fls_Hw_Sim_IsPowerLost(void);

/* Statistics since Fls_Hw_Sim_Reset() */
uint32 Fls_Hw_Sim_GetEraseCount(void);        /* completed sector erases          */
uint32 Fls_Hw_Sim_GetProgrammedBytes(void);   /* bytes programmed                 */
uint32 Fls_Hw_Sim_GetViolationCount(void);    /* attempts to program a used page  */

#endif /* FLS_HW_SIM_H */
