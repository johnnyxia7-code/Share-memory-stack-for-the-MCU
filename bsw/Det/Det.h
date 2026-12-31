/**
 * @file    Det.h
 * @brief   Default Error Tracer (SWS_DefaultErrorTracer).
 *
 * Development errors, runtime errors and transient faults reported by the BSW
 * are counted, kept in a small ring log and forwarded to an optional callout.
 * The module has no configuration header: the log depth can be overridden with
 * -DDET_LOG_SIZE=<n>.
 */
#ifndef DET_H
#define DET_H

#include "Std_Types.h"

#define DET_VENDOR_ID                 STD_VENDOR_ID
#define DET_MODULE_ID                 15u
#define DET_SW_MAJOR_VERSION          1u
#define DET_SW_MINOR_VERSION          0u
#define DET_SW_PATCH_VERSION          0u

/* Service IDs */
#define DET_SID_INIT                  0x00u
#define DET_SID_REPORT_ERROR          0x01u
#define DET_SID_START                 0x02u
#define DET_SID_GET_VERSION_INFO      0x03u
#define DET_SID_REPORT_RUNTIME_ERROR  0x04u
#define DET_SID_REPORT_TRANSIENT_FAULT 0x05u

/* Development errors of the Det itself */
#define DET_E_PARAM_POINTER           0x01u

typedef struct Det_ConfigType_s {
    uint8 dummy;
} Det_ConfigType;

typedef enum {
    DET_KIND_DEVELOPMENT = 0,
    DET_KIND_RUNTIME     = 1,
    DET_KIND_TRANSIENT   = 2
} Det_ErrorKindType;

typedef struct {
    uint16            ModuleId;
    uint8             InstanceId;
    uint8             ApiId;
    uint8             ErrorId;
    Det_ErrorKindType Kind;
} Det_LogEntryType;

/** Callout signature (DetErrorHook / DetReportRuntimeErrorCallout). */
typedef Std_ReturnType (*Det_CalloutFnType)(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId);

void Det_Init(const Det_ConfigType* ConfigPtr);
void Det_Start(void);
Std_ReturnType Det_ReportError(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId);
Std_ReturnType Det_ReportRuntimeError(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 ErrorId);
Std_ReturnType Det_ReportTransientFault(uint16 ModuleId, uint8 InstanceId, uint8 ApiId, uint8 FaultId);
void Det_GetVersionInfo(Std_VersionInfoType* versioninfo);

/* --- Extensions used by integration code and tests ----------------------- */

/** Installs the callout invoked for every report of the given kind (NULL_PTR removes it). */
void Det_SetCallout(Det_ErrorKindType Kind, Det_CalloutFnType Callout);
/** Number of reports of the given kind since Det_Init(). */
uint32 Det_GetCount(Det_ErrorKindType Kind);
/** Most recent report (any kind); returns E_NOT_OK when nothing was reported. */
Std_ReturnType Det_GetLastEntry(Det_LogEntryType* EntryPtr);
/** Entry @p Index of the ring log, 0 = oldest retained entry. */
Std_ReturnType Det_GetLogEntry(uint8 Index, Det_LogEntryType* EntryPtr);
/** Number of entries currently held in the ring log. */
uint8 Det_GetLogSize(void);

#endif /* DET_H */
