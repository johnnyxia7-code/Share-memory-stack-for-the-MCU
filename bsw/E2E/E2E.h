/**
 * @file    E2E.h
 * @brief   E2E library (SWS_E2ELibrary / PRS_E2EProtocol, R22-11) - the single
 *          public include.
 *
 * Supported: profiles 1, 2, 4, 5, 6, 7, 11 and 22 (protect, check, status
 * mapping) and the E2E state machine.  The library is configuration-free:
 * every function works on caller-provided configuration and state objects and
 * calls nothing but the CRC library.
 */
#ifndef E2E_H
#define E2E_H

#include "E2E_Types.h"
#include "E2E_P01.h"
#include "E2E_P02.h"
#include "E2E_P04.h"
#include "E2E_P05.h"
#include "E2E_P06.h"
#include "E2E_P07.h"
#include "E2E_P11.h"
#include "E2E_P22.h"
#include "E2E_SM.h"

#define E2E_VENDOR_ID                     STD_VENDOR_ID
#define E2E_MODULE_ID                     207u
#define E2E_AR_RELEASE_MAJOR_VERSION      4u
#define E2E_AR_RELEASE_MINOR_VERSION      8u
#define E2E_AR_RELEASE_REVISION_VERSION   0u
#define E2E_SW_MAJOR_VERSION              1u
#define E2E_SW_MINOR_VERSION              0u
#define E2E_SW_PATCH_VERSION              0u

/** Returns the version information of the E2E library (a NULL pointer is ignored). */
void E2E_GetVersionInfo(Std_VersionInfoType* VersionInfo);

#endif /* E2E_H */
