/**
 * @file    Fls_Hw.h
 * @brief   Flash Driver - hardware port interface.
 *
 * The functions below are the only access of the stack to the flash device.
 * They are implemented once per MCU / flash device (platform/<port>/) and by
 * platform/sim/Fls_Hw_Sim.c for host simulation.  All functions are blocking
 * and work on address offsets from the flash base; Fls limits the amount of
 * work per call through its job budgets.
 */
#ifndef FLS_HW_H
#define FLS_HW_H

#include "Fls.h"

/** Prepares the flash controller; returns E_NOT_OK if the device is not usable. */
Std_ReturnType Fls_Hw_Init(void);
/** Number of bytes the device provides (addresses 0 .. size - 1). */
Fls_LengthType Fls_Hw_GetSize(void);
/** Erases one sector that starts at @p Address and is @p Length bytes long. */
Std_ReturnType Fls_Hw_EraseSector(Fls_AddressType Address, Fls_LengthType Length);
/** Programs @p Length bytes (a multiple of the page size) into erased pages. */
Std_ReturnType Fls_Hw_Program(Fls_AddressType Address, const uint8* DataPtr, Fls_LengthType Length);
/** Reads @p Length bytes. */
Std_ReturnType Fls_Hw_Read(Fls_AddressType Address, uint8* DataPtr, Fls_LengthType Length);

#endif /* FLS_HW_H */
