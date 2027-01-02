/**
 * @file    E2E.c
 * @brief   E2E library - auxiliary functions.
 */
#include "E2E.h"

void E2E_GetVersionInfo(Std_VersionInfoType* VersionInfo)
{
    if (VersionInfo != NULL_PTR) {
        VersionInfo->vendorID         = E2E_VENDOR_ID;
        VersionInfo->moduleID         = E2E_MODULE_ID;
        VersionInfo->sw_major_version = E2E_SW_MAJOR_VERSION;
        VersionInfo->sw_minor_version = E2E_SW_MINOR_VERSION;
        VersionInfo->sw_patch_version = E2E_SW_PATCH_VERSION;
    }
}
