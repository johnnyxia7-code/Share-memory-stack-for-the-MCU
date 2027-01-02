/**
 * @file    Fls_Hw_Sim.c
 * @brief   Simulated NOR flash device (implements bsw/Fls/Fls_Hw.h on RAM).
 */
#include <string.h>

#include "Fls_Hw.h"
#include "Fls_Hw_Sim.h"

static uint8   Sim_Image[FLS_HW_SIM_SIZE];
static uint8   Sim_Used[FLS_HW_SIM_SIZE];      /* 1 = programmed since the last erase */
static boolean Sim_ImageReady;
static uint32  Sim_PageSize = 1u;

static uint32  Sim_FailErase;
static uint32  Sim_FailProgram;
static uint32  Sim_FailRead;

static boolean Sim_PowerLost;
static boolean Sim_ProgramLossArmed;
static uint32  Sim_ProgramLossBytes;
static uint32  Sim_EraseLossCountdown;         /* 0 = not armed */

static uint32  Sim_EraseCount;
static uint32  Sim_ProgrammedBytes;
static uint32  Sim_ViolationCount;

static boolean Sim_IsRangeValid(Fls_AddressType Address, Fls_LengthType Length)
{
    return (boolean)((Address < FLS_HW_SIM_SIZE) && (Length <= (FLS_HW_SIM_SIZE - Address)));
}

void Fls_Hw_Sim_Reset(void)
{
    (void)memset(Sim_Image, FLS_ERASED_VALUE, sizeof(Sim_Image));
    (void)memset(Sim_Used, 0, sizeof(Sim_Used));
    Sim_ImageReady         = TRUE;
    Sim_PageSize           = 1u;
    Sim_FailErase          = 0u;
    Sim_FailProgram        = 0u;
    Sim_FailRead           = 0u;
    Sim_PowerLost          = FALSE;
    Sim_ProgramLossArmed   = FALSE;
    Sim_ProgramLossBytes   = 0u;
    Sim_EraseLossCountdown = 0u;
    Sim_EraseCount         = 0u;
    Sim_ProgrammedBytes    = 0u;
    Sim_ViolationCount     = 0u;
}

uint8* Fls_Hw_Sim_GetImage(void)
{
    return Sim_Image;
}

uint32 Fls_Hw_Sim_GetSize(void)
{
    return FLS_HW_SIM_SIZE;
}

void Fls_Hw_Sim_SetPageSize(uint32 PageSize)
{
    Sim_PageSize = (PageSize == 0u) ? 1u : PageSize;
}

void Fls_Hw_Sim_FailErase(uint32 Count)
{
    Sim_FailErase = Count;
}

void Fls_Hw_Sim_FailProgram(uint32 Count)
{
    Sim_FailProgram = Count;
}

void Fls_Hw_Sim_FailRead(uint32 Count)
{
    Sim_FailRead = Count;
}

void Fls_Hw_Sim_PowerLossAfterProgramBytes(uint32 Bytes)
{
    Sim_ProgramLossArmed = TRUE;
    Sim_ProgramLossBytes = Bytes;
}

void Fls_Hw_Sim_PowerLossAtErase(uint32 Nth)
{
    Sim_EraseLossCountdown = Nth;
}

void Fls_Hw_Sim_PowerOn(void)
{
    Sim_PowerLost          = FALSE;
    Sim_ProgramLossArmed   = FALSE;
    Sim_EraseLossCountdown = 0u;
}

boolean Fls_Hw_Sim_IsPowerLost(void)
{
    return Sim_PowerLost;
}

uint32 Fls_Hw_Sim_GetEraseCount(void)
{
    return Sim_EraseCount;
}

uint32 Fls_Hw_Sim_GetProgrammedBytes(void)
{
    return Sim_ProgrammedBytes;
}

uint32 Fls_Hw_Sim_GetViolationCount(void)
{
    return Sim_ViolationCount;
}

/* ------------------------------------------------------------------------- */
/* Port interface                                                             */
/* ------------------------------------------------------------------------- */

Std_ReturnType Fls_Hw_Init(void)
{
    if (Sim_ImageReady == FALSE) {
        /* First use without an explicit reset: start with a blank device. */
        Fls_Hw_Sim_Reset();
    }
    return E_OK;
}

Fls_LengthType Fls_Hw_GetSize(void)
{
    return FLS_HW_SIM_SIZE;
}

Std_ReturnType Fls_Hw_EraseSector(Fls_AddressType Address, Fls_LengthType Length)
{
    Std_ReturnType retVal;
    Fls_LengthType eraseLength = Length;

    if ((Sim_PowerLost == TRUE) || (Sim_IsRangeValid(Address, Length) == FALSE)) {
        retVal = E_NOT_OK;
    } else if (Sim_FailErase > 0u) {
        Sim_FailErase--;
        retVal = E_NOT_OK;
    } else {
        if (Sim_EraseLossCountdown > 0u) {
            Sim_EraseLossCountdown--;
            if (Sim_EraseLossCountdown == 0u) {
                Sim_PowerLost = TRUE;
                eraseLength   = Length / 2u;
            }
        }

        (void)memset(&Sim_Image[Address], FLS_ERASED_VALUE, (size_t)eraseLength);
        (void)memset(&Sim_Used[Address], 0, (size_t)eraseLength);

        if (Sim_PowerLost == TRUE) {
            retVal = E_NOT_OK;
        } else {
            Sim_EraseCount++;
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Fls_Hw_Program(Fls_AddressType Address, const uint8* DataPtr, Fls_LengthType Length)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    Fls_AddressType spanStart;
    Fls_AddressType spanEnd;
    Fls_AddressType i;

    if ((Sim_PowerLost == TRUE) || (DataPtr == NULL_PTR) || (Sim_IsRangeValid(Address, Length) == FALSE)) {
        retVal = E_NOT_OK;
    } else if (Sim_FailProgram > 0u) {
        Sim_FailProgram--;
        retVal = E_NOT_OK;
    } else {
        /* A page that was programmed since its last erase must not be touched again. */
        spanStart = Address - (Address % Sim_PageSize);
        spanEnd   = Address + Length;
        if ((spanEnd % Sim_PageSize) != 0u) {
            spanEnd += Sim_PageSize - (spanEnd % Sim_PageSize);
        }
        if (spanEnd > FLS_HW_SIM_SIZE) {
            spanEnd = FLS_HW_SIM_SIZE;
        }
        for (i = spanStart; (retDone == FALSE) && (i < spanEnd); i++) {
            if ((Sim_Used[i] != 0u) || (Sim_Image[i] != FLS_ERASED_VALUE)) {
                Sim_ViolationCount++;
                retVal = E_NOT_OK;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; (retDone == FALSE) && (i < Length); i++) {
                if (Sim_ProgramLossArmed == TRUE) {
                    if (Sim_ProgramLossBytes == 0u) {
                        Sim_ProgramLossArmed = FALSE;
                        Sim_PowerLost        = TRUE;
                        retVal = E_NOT_OK;
                        retDone = TRUE;
                    } else {
                        Sim_ProgramLossBytes--;
                    }
                }
                if (retDone == FALSE) {
                    Sim_Image[Address + i] = DataPtr[i];
                    Sim_Used[Address + i]  = 1u;
                    Sim_ProgrammedBytes++;
                }
            }
            if (retDone == FALSE) {
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

Std_ReturnType Fls_Hw_Read(Fls_AddressType Address, uint8* DataPtr, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if ((Sim_PowerLost == TRUE) || (DataPtr == NULL_PTR) || (Sim_IsRangeValid(Address, Length) == FALSE)) {
        retVal = E_NOT_OK;
    } else if (Sim_FailRead > 0u) {
        Sim_FailRead--;
        retVal = E_NOT_OK;
    } else {
        (void)memcpy(DataPtr, &Sim_Image[Address], (size_t)Length);
        retVal = E_OK;
    }

    return retVal;
}
