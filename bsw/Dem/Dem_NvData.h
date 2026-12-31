/**
 * @file    Dem_NvData.h
 * @brief   Diagnostic Event Manager - non-volatile data images.
 *
 * The Dem keeps everything that has to survive a power cycle in the two
 * structures declared here.  Configure them as permanent RAM blocks of two
 * NvM blocks (NvStatusBlockId / NvPrimaryMemoryBlockId of the Dem
 * configuration):
 *
 *   RAM address  &Dem_NvStatusData      length sizeof(Dem_NvStatusDataType)
 *   RAM address  &Dem_NvPrimaryMemory   length sizeof(Dem_NvPrimaryMemoryType)
 *
 * NvM_ReadAll() must have finished before Dem_Init().  The Dem validates the
 * images (magic number, layout) and falls back to cleared data if a block is
 * invalid, so no ROM default block is needed.
 *
 * This header depends on the sizing limits of Dem_Cfg.h and is therefore only
 * included by Dem.c and by ECU configuration sources.
 */
#ifndef DEM_NVDATA_H
#define DEM_NVDATA_H

#include "Dem_Types.h"
#include "Dem_Cfg.h"

#if (DEM_MAX_FF_RECORDS_PER_ENTRY < 1u) || (DEM_MAX_FF_RECORDS_PER_ENTRY > 8u)
#error "DEM_MAX_FF_RECORDS_PER_ENTRY must be in the range 1..8"
#endif
#if (DEM_MAX_ED_RECORDS_PER_ENTRY < 1u) || (DEM_MAX_ED_RECORDS_PER_ENTRY > 8u)
#error "DEM_MAX_ED_RECORDS_PER_ENTRY must be in the range 1..8"
#endif
#if (DEM_MAX_FF_RECORD_SIZE < 1u) || (DEM_MAX_ED_RECORD_SIZE < 1u)
#error "DEM_MAX_FF_RECORD_SIZE and DEM_MAX_ED_RECORD_SIZE must be at least 1"
#endif

#define DEM_NV_MAGIC_STATUS           0x44454D53u     /* "DEMS" */
#define DEM_NV_MAGIC_MEMORY           0x44454D4Du     /* "DEMM" */

#define DEM_NV_FLAG_WIR_INDICATOR     0x01u           /* indicator requests the WIR bit */

typedef struct {
    Dem_UdsStatusByteType UdsStatus;
    uint8                 FailureCounter;             /* failed cycles towards confirmation */
    uint8                 IndicatorFailureCounter;
    uint8                 IndicatorHealingCounter;
    sint8                 MaxFdcSinceLastClear;
    uint8                 Flags;
} Dem_NvEventType;

typedef struct {
    uint32          Magic;
    uint16          NumEvents;                        /* layout check */
    uint8           OverflowPrimary;
    uint8           Reserved;
    uint32          NextSequence;                     /* chronological order stamp */
    Dem_NvEventType Events[DEM_MAX_NUMBER_OF_EVENTS];
} Dem_NvStatusDataType;

typedef struct {
    uint16 DtcIndex;                                  /* DEM_DTC_INDEX_NONE: free */
    uint8  OccurrenceCounter;
    uint8  AgingCounter;
    uint8  FfStoredMask;                              /* bit n: freeze frame record n stored */
    uint8  EdStoredMask;                              /* bit n: extended data record n stored */
    uint16 Reserved;
    uint32 Sequence;
    uint8  FfData[DEM_MAX_FF_RECORDS_PER_ENTRY][DEM_MAX_FF_RECORD_SIZE];
    uint8  EdData[DEM_MAX_ED_RECORDS_PER_ENTRY][DEM_MAX_ED_RECORD_SIZE];
} Dem_NvEntryType;

typedef struct {
    uint32          Magic;
    uint16          NumDtcs;                          /* layout check */
    uint16          NumEntries;                       /* layout check */
    Dem_NvEntryType Entries[DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY];
} Dem_NvPrimaryMemoryType;

extern Dem_NvStatusDataType    Dem_NvStatusData;
extern Dem_NvPrimaryMemoryType Dem_NvPrimaryMemory;

#endif /* DEM_NVDATA_H */
