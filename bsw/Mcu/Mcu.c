/**
 * @file    Mcu.c
 * @brief   MCU driver implementation.
 */
#include "Mcu.h"
#include "Mcu_Hw.h"
#include "Mcu_Cfg.h"

#if (MCU_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define MCU_DET_REPORT(api, err)    (void)Det_ReportError(MCU_MODULE_ID, 0u, (api), (err))
#else
#define MCU_DET_REPORT(api, err)
#endif

static const Mcu_ConfigType* Mcu_ConfigPtr = NULL_PTR;
static Mcu_ResetType         Mcu_ResetReason = MCU_RESET_UNDEFINED;
static Mcu_RawResetType      Mcu_ResetRaw;

void Mcu_Init(const Mcu_ConfigType* ConfigPtr)
{
    if (ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_INIT, MCU_E_INIT_FAILED);
    } else {
        Mcu_ConfigPtr   = ConfigPtr;
        Mcu_ResetReason = Mcu_Hw_GetResetReason(&Mcu_ResetRaw);     /* latched once: reading may clear it */
    }
}

Std_ReturnType Mcu_InitClock(Mcu_ClockType ClockSetting)
{
    Std_ReturnType retVal;

    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_INIT_CLOCK, MCU_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (ClockSetting >= Mcu_ConfigPtr->numClockSettings) {
        MCU_DET_REPORT(MCU_SID_INIT_CLOCK, MCU_E_PARAM_CLOCK);
        retVal = E_NOT_OK;
    } else {
        retVal = Mcu_Hw_InitClock(ClockSetting);
    }

    return retVal;
}

Std_ReturnType Mcu_DistributePllClock(void)
{
    Std_ReturnType retVal;

    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_DISTRIBUTE_PLL_CLOCK, MCU_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Mcu_Hw_PllLocked() == FALSE) {
        MCU_DET_REPORT(MCU_SID_DISTRIBUTE_PLL_CLOCK, MCU_E_PLL_NOT_LOCKED);
        retVal = E_NOT_OK;
    } else {
        Mcu_Hw_DistributePllClock();
        retVal = E_OK;
    }

    return retVal;
}

Mcu_PllStatusType Mcu_GetPllStatus(void)
{
    Mcu_PllStatusType retVal;

    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_GET_PLL_STATUS, MCU_E_UNINIT);
        retVal = MCU_PLL_STATUS_UNDEFINED;
    } else {
        retVal = (Mcu_Hw_PllLocked() == TRUE) ? MCU_PLL_LOCKED : MCU_PLL_UNLOCKED;
    }

    return retVal;
}

Mcu_ResetType Mcu_GetResetReason(void)
{
    Mcu_ResetType retVal;

    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_GET_RESET_REASON, MCU_E_UNINIT);
        retVal = MCU_RESET_UNDEFINED;
    } else {
        retVal = Mcu_ResetReason;
    }

    return retVal;
}

Mcu_RawResetType Mcu_GetResetRawValue(void)
{
    Mcu_RawResetType retVal;

    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_GET_RESET_RAW_VALUE, MCU_E_UNINIT);
        retVal = 0u;
    } else {
        retVal = Mcu_ResetRaw;
    }

    return retVal;
}

void Mcu_PerformReset(void)
{
    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_PERFORM_RESET, MCU_E_UNINIT);
    } else {
        Mcu_Hw_PerformReset();
    }
}

void Mcu_SetMode(Mcu_ModeType McuMode)
{
    if (Mcu_ConfigPtr == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_SET_MODE, MCU_E_UNINIT);
    } else if (McuMode >= Mcu_ConfigPtr->numModes) {
        MCU_DET_REPORT(MCU_SID_SET_MODE, MCU_E_PARAM_MODE);
    } else {
        Mcu_Hw_SetMode(McuMode);
    }
}

void Mcu_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        MCU_DET_REPORT(MCU_SID_GET_VERSION_INFO, MCU_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = MCU_VENDOR_ID;
        versioninfo->moduleID         = MCU_MODULE_ID;
        versioninfo->sw_major_version = MCU_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = MCU_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = MCU_SW_PATCH_VERSION;
    }
}
