/**
 * @file    Det.c
 * @brief   Default Error Tracer implementation.
 */
#include "Det.h"

#ifndef DET_LOG_SIZE
#define DET_LOG_SIZE                  16u
#endif

#define DET_NUM_KINDS                 3u

static Det_LogEntryType  Det_Log[DET_LOG_SIZE];
static uint8             Det_LogHead;                 /* next slot to write   */
static uint8             Det_LogCount;                /* valid entries        */
static uint32            Det_Counters[DET_NUM_KINDS];
static Det_CalloutFnType Det_Callouts[DET_NUM_KINDS];

static Std_ReturnType Det_Record(Det_ErrorKindType Kind, uint16 ModuleId, uint8 InstanceId,
                                 uint8 ApiId, uint8 ErrorId)
{
    Det_LogEntryType* entry = &Det_Log[Det_LogHead];

    entry->ModuleId   = ModuleId;
    entry->InstanceId = InstanceId;
    entry->ApiId      = ApiId;
    entry->ErrorId    = ErrorId;
    entry->Kind       = Kind;

    Det_LogHead = (uint8)((Det_LogHead + 1u) % DET_LOG_SIZE);
    if (Det_LogCount < DET_LOG_SIZE) {
        Det_LogCount++;
    }
    if (Det_Counters[Kind] < 0xFFFFFFFFu) {
        Det_Counters[Kind]++;
    }
    if (Det_Callouts[Kind] != NULL_PTR) {
        (void)Det_Callouts[Kind](ModuleId, InstanceId, ApiId, ErrorId);
    }
    return E_OK;
}

void Det_Init(const Det_ConfigType* ConfigPtr)
{
    uint8 i;

    (void)ConfigPtr;
    Det_LogHead  = 0u;
    Det_LogCount = 0u;
    for (i = 0u; i < DET_NUM_KINDS; i++) {
        Det_Counters[i] = 0u;
    }
    /* Callouts survive a re-initialisation on purpose: they are installed by
     * integration code before the BSW is started.                            */
}

void Det_Start(void)
{
    /* Nothing to do: the log is kept in RAM only. */
}

Std_ReturnType Det_ReportError(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId)
{
    return Det_Record(DET_KIND_DEVELOPMENT, ModuleId, InstanceId, ApiId, ErrorId);
}

Std_ReturnType Det_ReportRuntimeError(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId)
{
    return Det_Record(DET_KIND_RUNTIME, ModuleId, InstanceId, ApiId, ErrorId);
}

Std_ReturnType Det_ReportTransientFault(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 FaultId)
{
    return Det_Record(DET_KIND_TRANSIENT, ModuleId, InstanceId, ApiId, FaultId);
}

void Det_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        (void)Det_ReportError(DET_MODULE_ID, 0u, DET_SID_GET_VERSION_INFO, DET_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = DET_VENDOR_ID;
        versioninfo->moduleID         = DET_MODULE_ID;
        versioninfo->sw_major_version = DET_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = DET_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = DET_SW_PATCH_VERSION;
    }
}

void Det_SetCallout(Det_ErrorKindType Kind, Det_CalloutFnType Callout)
{
    if ((uint8)Kind < DET_NUM_KINDS) {
        Det_Callouts[Kind] = Callout;
    }
}

uint32 Det_GetCount(Det_ErrorKindType Kind)
{
    return ((uint8)Kind < DET_NUM_KINDS) ? Det_Counters[Kind] : 0u;
}

uint8 Det_GetLogSize(void)
{
    return Det_LogCount;
}

Std_ReturnType Det_GetLogEntry(uint8 Index, Det_LogEntryType* EntryPtr)
{
    Std_ReturnType retVal;

    if ((EntryPtr == NULL_PTR) || (Index >= Det_LogCount)) {
        retVal = E_NOT_OK;
    } else {
        uint8 oldest;

        oldest    = (uint8)((Det_LogHead + DET_LOG_SIZE - Det_LogCount) % DET_LOG_SIZE);
        *EntryPtr = Det_Log[(uint8)((oldest + Index) % DET_LOG_SIZE)];
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Det_GetLastEntry(Det_LogEntryType* EntryPtr)
{
    Std_ReturnType retVal;

    if (Det_LogCount == 0u) {
        retVal = E_NOT_OK;
    } else {
        retVal = Det_GetLogEntry((uint8)(Det_LogCount - 1u), EntryPtr);
    }

    return retVal;
}
