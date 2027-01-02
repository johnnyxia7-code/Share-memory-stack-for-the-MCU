/**
 * @file    FiM.c
 * @brief   Function Inhibition Manager implementation.
 *
 * The permission of every FID is kept as a status bit and recalculated when
 * the Dem reports a monitor status change (or cyclically in polling mode), so
 * that FiM_GetFunctionPermission() answers without calling the Dem.
 */
#include "FiM.h"
#include "FiM_Cfg.h"
#include "SchM_FiM.h"

#if (FIM_DEV_ERROR_DETECT == STD_ON)
#include "Det.h"
#define FIM_DET(api, err)   (void)Det_ReportError(FIM_MODULE_ID, 0u, (api), (err))
#else
#define FIM_DET(api, err)   do { } while (0)
#endif

#define FIM_FLAG_INHIBITED          0x01u
#define FIM_FLAG_UNAVAILABLE        0x02u

typedef enum {
    FIM_STATE_UNINIT = 0,
    FIM_STATE_INIT,             /* FiM_Init() done, waiting for the Dem */
    FIM_STATE_READY
} FiM_StateType;

static FiM_StateType         FiM_State = FIM_STATE_UNINIT;
static const FiM_ConfigType* FiM_Cfg;
static uint8                 FiM_FidFlags[FIM_MAX_NUMBER_OF_FIDS];

static boolean FiM_InhibitionActive(const FiM_InhibitionCfgType* inhibition)
{
    boolean retVal;
    Dem_MonitorStatusType status = 0u;

    if (Dem_GetMonitorStatus(inhibition->EventId, &status) != E_OK) {
        retVal = FALSE;       /* event not available: not considered */
    } else {
        boolean failed;
        boolean notTested;
        boolean active;

        failed    = (boolean)((status & DEM_MONITOR_STATUS_TF) != 0u);
        notTested = (boolean)((status & DEM_MONITOR_STATUS_TNCTOC) != 0u);

        switch (inhibition->Mask) {
        case FIM_LAST_FAILED:
            active = failed;
            break;
        case FIM_NOT_TESTED:
            active = notTested;
            break;
        case FIM_TESTED:
            active = (boolean)(notTested == FALSE);
            break;
        case FIM_TESTED_AND_FAILED:
            active = (boolean)((failed == TRUE) && (notTested == FALSE));
            break;
        default:
            active = FALSE;
            break;
        }
        retVal = active;
    }

    return retVal;
}

static void FiM_CalculateFid(FiM_FunctionIdType fid)
{
    const FiM_FidCfgType* cfg = &FiM_Cfg->Fids[fid];
    boolean inhibited = FALSE;
    uint16  i;

    for (i = 0u; (i < cfg->NumInhibitions) && (!inhibited); i++) {
        inhibited = FiM_InhibitionActive(&cfg->Inhibitions[i]);
    }

    SchM_Enter_FiM_FIM_EXCLUSIVE_AREA_0();
    if (inhibited) {
        FiM_FidFlags[fid] |= FIM_FLAG_INHIBITED;
    } else {
        FiM_FidFlags[fid] &= (uint8)~FIM_FLAG_INHIBITED;
    }
    SchM_Exit_FiM_FIM_EXCLUSIVE_AREA_0();
}

static void FiM_CalculateAll(void)
{
    FiM_FunctionIdType fid;

    for (fid = 0u; fid < FiM_Cfg->NumFids; fid++) {
        FiM_CalculateFid(fid);
    }
}

void FiM_Init(const FiM_ConfigType* FiMConfigPtr)
{
    FiM_FunctionIdType fid;

    FiM_State = FIM_STATE_UNINIT;
    if (FiMConfigPtr == NULL_PTR) {
        FIM_DET(FIM_SID_INIT, FIM_E_PARAM_POINTER);
    } else if ((FiMConfigPtr->NumFids > FIM_MAX_NUMBER_OF_FIDS) ||
        ((FiMConfigPtr->NumFids > 0u) && (FiMConfigPtr->Fids == NULL_PTR))) {
        FIM_DET(FIM_SID_INIT, FIM_E_INIT_FAILED);
    } else {
        FiM_Cfg = FiMConfigPtr;
        for (fid = 0u; fid < FIM_MAX_NUMBER_OF_FIDS; fid++) {
            FiM_FidFlags[fid] = 0u;
        }
        FiM_State = FIM_STATE_INIT;
    }
}

void FiM_DemInit(void)
{
    if (FiM_State == FIM_STATE_UNINIT) {
        FIM_DET(FIM_SID_DEMINIT, FIM_E_UNINIT);
    } else {
        FiM_CalculateAll();
        FiM_State = FIM_STATE_READY;
    }
}

Std_ReturnType FiM_GetFunctionPermission(FiM_FunctionIdType FID, boolean* Permission)
{
    Std_ReturnType retVal;

    if (Permission == NULL_PTR) {
        FIM_DET(FIM_SID_GETFUNCTIONPERMISSION, FIM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *Permission = FALSE;
        if (FiM_State != FIM_STATE_READY) {
            if (FiM_State == FIM_STATE_UNINIT) {
                FIM_DET(FIM_SID_GETFUNCTIONPERMISSION, FIM_E_UNINIT);
            }
            retVal = E_NOT_OK;
        } else if (FID >= FiM_Cfg->NumFids) {
            FIM_DET(FIM_SID_GETFUNCTIONPERMISSION, FIM_E_FID_OUT_OF_RANGE);
            retVal = E_NOT_OK;
        } else {
            *Permission = (boolean)(FiM_FidFlags[FID] == 0u);
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType FiM_SetFunctionAvailable(FiM_FunctionIdType FID, boolean Availability)
{
    Std_ReturnType retVal;

    if (FiM_State == FIM_STATE_UNINIT) {
        FIM_DET(FIM_SID_SETFUNCTIONAVAILABLE, FIM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (FID >= FiM_Cfg->NumFids) {
        FIM_DET(FIM_SID_SETFUNCTIONAVAILABLE, FIM_E_FID_OUT_OF_RANGE);
        retVal = E_NOT_OK;
    } else {
        SchM_Enter_FiM_FIM_EXCLUSIVE_AREA_0();
        if (Availability) {
            FiM_FidFlags[FID] &= (uint8)~FIM_FLAG_UNAVAILABLE;
        } else {
            FiM_FidFlags[FID] |= FIM_FLAG_UNAVAILABLE;
        }
        SchM_Exit_FiM_FIM_EXCLUSIVE_AREA_0();
        retVal = E_OK;
    }

    return retVal;
}

void FiM_DemTriggerOnMonitorStatus(Dem_EventIdType EventId)
{
    FiM_FunctionIdType fid;

    if (FiM_State == FIM_STATE_UNINIT) {
        FIM_DET(FIM_SID_DEMTRIGGERONMONITORSTATUS, FIM_E_UNINIT);
    } else if (EventId == DEM_EVENT_ID_INVALID) {
        FIM_DET(FIM_SID_DEMTRIGGERONMONITORSTATUS, FIM_E_EVENTID_OUT_OF_RANGE);
    } else if ((FiM_State != FIM_STATE_READY) || (!FiM_Cfg->EventUpdateTriggeredByDem)) {
        /* FiM_DemInit() or FiM_MainFunction() evaluates the complete status */
    } else {
        for (fid = 0u; fid < FiM_Cfg->NumFids; fid++) {
            const FiM_FidCfgType* cfg = &FiM_Cfg->Fids[fid];
            uint16 i;

            for (i = 0u; i < cfg->NumInhibitions; i++) {
                if (cfg->Inhibitions[i].EventId == EventId) {
                    FiM_CalculateFid(fid);
                    break;
                }
            }
        }
    }
}

void FiM_MainFunction(void)
{
    if ((FiM_State == FIM_STATE_READY) && (!FiM_Cfg->EventUpdateTriggeredByDem)) {
        FiM_CalculateAll();
    }
}

void FiM_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        FIM_DET(FIM_SID_GETVERSIONINFO, FIM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = FIM_VENDOR_ID;
        versioninfo->moduleID         = FIM_MODULE_ID;
        versioninfo->sw_major_version = FIM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = FIM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = FIM_SW_PATCH_VERSION;
    }
}
