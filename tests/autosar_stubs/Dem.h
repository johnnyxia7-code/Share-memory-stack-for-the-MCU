/**
 * @file    Dem.h
 * @brief   TEST STUB of the Diagnostic Event Manager interface used by the
 *          example event callout.
 */
#ifndef DEM_H
#define DEM_H

#include "Std_Types.h"

typedef uint16 Dem_EventIdType;
typedef uint8  Dem_EventStatusType;

#define DEM_EVENT_STATUS_PASSED     ((Dem_EventStatusType)0x00U)
#define DEM_EVENT_STATUS_FAILED     ((Dem_EventStatusType)0x01U)

Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus);

/* --- generated event identifiers of the example system -------------------- */
#define DemConf_DemEventParameter_ShM_DataIntegrity     ((Dem_EventIdType)0x0101U)
#define DemConf_DemEventParameter_ShM_Communication     ((Dem_EventIdType)0x0102U)
#define DemConf_DemEventParameter_ShM_MemoryProtection  ((Dem_EventIdType)0x0103U)
#define DemConf_DemEventParameter_ShM_Crypto            ((Dem_EventIdType)0x0104U)
#define DemConf_DemEventParameter_ShM_InternalFault     ((Dem_EventIdType)0x0105U)
#define DemConf_DemEventParameter_ShM_SafeStateReset    ((Dem_EventIdType)0x0106U)
#define DemConf_DemEventParameter_ShM_ResetLimit        ((Dem_EventIdType)0x0107U)
#define DemConf_DemEventParameter_ShM_HistoryStorage    ((Dem_EventIdType)0x0108U)
#define DemConf_DemEventParameter_ShM_HistoryRead       ((Dem_EventIdType)0x0109U)

#endif /* DEM_H */
