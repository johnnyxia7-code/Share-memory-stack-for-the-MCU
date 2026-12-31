/**
 * @file    Dem.h
 * @brief   Diagnostic Event Manager (SWS_DiagnosticEventManager) - public API.
 */
#ifndef DEM_H
#define DEM_H

#include "Std_Types.h"

#define DEM_VENDOR_ID                 STD_VENDOR_ID
#define DEM_MODULE_ID                 54u

typedef uint16 Dem_EventIdType;

typedef uint8 Dem_EventStatusType;
#define DEM_EVENT_STATUS_PASSED                 0x00u
#define DEM_EVENT_STATUS_FAILED                 0x01u
#define DEM_EVENT_STATUS_PREPASSED              0x02u
#define DEM_EVENT_STATUS_PREFAILED              0x03u
#define DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED  0x04u

/** Reports a monitor result for the event (callable by BSW modules and, via RTE, by SWCs). */
Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus);

#endif /* DEM_H */
