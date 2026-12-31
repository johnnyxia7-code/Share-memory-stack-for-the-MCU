/**
 * @file    FiM.h
 * @brief   Function Inhibition Manager (SWS_FunctionInhibitionManager).
 *
 * A function identifier (FID) is permitted unless one of its inhibition
 * sources is active.  An inhibition source is a Dem event together with a
 * mask that is compared with the monitor status of the event.
 *
 * Initialisation order (SWS_Fim_00102): Dem_PreInit -> NvM read ->
 * FiM_Init -> Dem_Init (which calls FiM_DemInit).
 */
#ifndef FIM_H
#define FIM_H

#include "Std_Types.h"
#include "Dem.h"

#define FIM_VENDOR_ID                 STD_VENDOR_ID
#define FIM_MODULE_ID                 11u
#define FIM_SW_MAJOR_VERSION          1u
#define FIM_SW_MINOR_VERSION          0u
#define FIM_SW_PATCH_VERSION          0u

/* Service IDs */
#define FIM_SID_INIT                          0x00u
#define FIM_SID_GETFUNCTIONPERMISSION         0x01u
#define FIM_SID_DEMTRIGGERONMONITORSTATUS     0x02u
#define FIM_SID_DEMINIT                       0x03u
#define FIM_SID_GETVERSIONINFO                0x04u
#define FIM_SID_MAINFUNCTION                  0x05u
#define FIM_SID_SETFUNCTIONAVAILABLE          0x07u

/* Development errors */
#define FIM_E_UNINIT                          0x01u
#define FIM_E_FID_OUT_OF_RANGE                0x02u
#define FIM_E_EVENTID_OUT_OF_RANGE            0x03u
#define FIM_E_PARAM_POINTER                   0x04u
#define FIM_E_INIT_FAILED                     0x05u

typedef uint16 FiM_FunctionIdType;

/** FiMInhInhibitionMask: monitor status of the event that inhibits the function. */
typedef enum {
    FIM_LAST_FAILED = 0,        /* last test result was FAILED                       */
    FIM_NOT_TESTED,             /* not tested in the current operation cycle         */
    FIM_TESTED,                 /* tested in the current operation cycle             */
    FIM_TESTED_AND_FAILED       /* tested in the current operation cycle and FAILED  */
} FiM_InhibitionMaskType;

/** FiMInhibitionConfiguration: one inhibition source of a FID. */
typedef struct {
    Dem_EventIdType        EventId;
    FiM_InhibitionMaskType Mask;
} FiM_InhibitionCfgType;

/** FiMFID.  The function identifier is the index in the table. */
typedef struct {
    const FiM_InhibitionCfgType* Inhibitions;
    uint16                       NumInhibitions;
} FiM_FidCfgType;

typedef struct FiM_ConfigType_s {
    const FiM_FidCfgType* Fids;
    uint16                NumFids;
    /** TRUE: recalculated on FiM_DemTriggerOnMonitorStatus(); FALSE: polled in FiM_MainFunction(). */
    boolean               EventUpdateTriggeredByDem;
} FiM_ConfigType;

void FiM_Init(const FiM_ConfigType* FiMConfigPtr);
/** Called by Dem_Init(): calculates all permissions from the restored monitor status. */
void FiM_DemInit(void);
Std_ReturnType FiM_GetFunctionPermission(FiM_FunctionIdType FID, boolean* Permission);
Std_ReturnType FiM_SetFunctionAvailable(FiM_FunctionIdType FID, boolean Availability);
void FiM_DemTriggerOnMonitorStatus(Dem_EventIdType EventId);
void FiM_MainFunction(void);
void FiM_GetVersionInfo(Std_VersionInfoType* versioninfo);

#endif /* FIM_H */
