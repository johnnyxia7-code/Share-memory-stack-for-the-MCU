/**
 * @file    Dem.c
 * @brief   Diagnostic Event Manager implementation.
 *
 * Processing model
 *   Monitor reports are debounced and qualified in the context of
 *   Dem_SetEventStatus().  The UDS status byte, the fault confirmation and the
 *   event memory are updated synchronously; data element callbacks and all
 *   notifications run outside of the exclusive area.  Dem_MainFunction() only
 *   performs the deferred immediate NV storage.
 */
#include <string.h>

#include "Dem.h"
#include "Dem_Cfg.h"
#include "Dem_NvData.h"
#include "SchM_Dem.h"
#include "Det.h"

#if (DEM_NVM_SUPPORT == STD_ON)
#include "NvM.h"
#endif
#if (DEM_TRIGGER_FIM_REPORTS == STD_ON)
#include "FiM.h"
#endif

#if (DEM_DEV_ERROR_DETECT == STD_ON)
#define DEM_DET(api, err)   (void)Det_ReportError(DEM_MODULE_ID, 0u, (api), (err))
#else
#define DEM_DET(api, err)   do { } while (0)
#endif

#define DEM_EVENT_INDEX_NONE        ((uint16)0xFFFFu)

#define DEM_STATUS_AFTER_CLEAR      (DEM_UDS_STATUS_TNCSLC | DEM_UDS_STATUS_TNCTOC)

/* Status transitions that act as storage triggers */
#define DEM_TRIG_TF                 0x01u
#define DEM_TRIG_PDTC               0x02u
#define DEM_TRIG_CDTC               0x04u

/* Volatile per-event flags */
#define DEM_RAM_FLAG_USER_WIR       0x01u
#define DEM_RAM_FLAG_UNAVAILABLE    0x02u

/* Debounce result */
#define DEM_QUAL_NONE               0u
#define DEM_QUAL_PASSED             1u
#define DEM_QUAL_FAILED             2u
#define DEM_QUAL_REJECTED           3u

typedef enum {
    DEM_STATE_UNINIT = 0,
    DEM_STATE_PREINIT,
    DEM_STATE_INIT,
    DEM_STATE_SHUTDOWN
} Dem_StateType;

typedef struct {
    sint16                DebounceCounter;
    sint8                 MaxFdcThisCycle;
    Dem_MonitorStatusType MonitorStatus;
    uint8                 Flags;
    uint16                NextSameDtc;      /* next event of the same DTC */
} Dem_EventRamType;

typedef struct {
    /* Dem_SelectDTC */
    boolean             SelValid;
    uint32              SelDtc;
    Dem_DTCFormatType   SelFormat;
    Dem_DTCOriginType   SelOrigin;
    /* Dem_SetDTCFilter */
    boolean             FilterValid;
    boolean             FilterChrono;
    boolean             FilterSeverity;
    boolean             FilterFdc;
    uint8               FilterMask;
    Dem_DTCSeverityType FilterSeverityMask;
    uint8               FilterPhase;        /* chronological mode: 0 = stored entries, 1 = the rest */
    uint16              FilterNext;
    uint32              FilterLastSequence;
    /* Dem_SelectFreezeFrameData / Dem_SelectExtendedDataRecord */
    boolean             FfSelValid;
    uint8               FfSelRecord;
    uint8               FfSelNext;
    boolean             EdSelValid;
    uint8               EdSelRecord;
    uint8               EdSelNext;
    /* Locks */
    boolean             DtcSettingDisabled;
    uint16              RecordUpdateDisabledDtc;
} Dem_ClientType;

typedef struct {
    Dem_EventIdType     EventId;
    Dem_EventStatusType EventStatus;
} Dem_QueuedReportType;

/* ------------------------------------------------------------------------- */
/* Data                                                                       */
/* ------------------------------------------------------------------------- */
Dem_NvStatusDataType    Dem_NvStatusData;
Dem_NvPrimaryMemoryType Dem_NvPrimaryMemory;

static Dem_StateType          Dem_State = DEM_STATE_UNINIT;
static const Dem_ConfigType*  Dem_Cfg;

static Dem_EventRamType       Dem_EventRam[DEM_MAX_NUMBER_OF_EVENTS];
static uint16                 Dem_DtcFirstEvent[DEM_MAX_NUMBER_OF_DTCS];
static Dem_ClientType         Dem_Clients[DEM_MAX_NUMBER_OF_CLIENTS];
static Dem_QueuedReportType   Dem_PreInitQueue[DEM_BSW_ERROR_BUFFER_SIZE];
static uint8                  Dem_PreInitQueueCount;

static uint32                 Dem_EnableConditions;
static uint32                 Dem_StorageConditions;
static uint32                 Dem_CycleStartedMask;

static boolean                Dem_NvStatusDirty;
static boolean                Dem_NvMemoryDirty;
static boolean                Dem_NvStatusWritePending;
static boolean                Dem_NvMemoryWritePending;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                              */
/* ------------------------------------------------------------------------- */
static uint32 Dem_BitMask(uint8 count)
{
    return (count >= 32u) ? 0xFFFFFFFFu : (((uint32)1u << count) - 1u);
}

static boolean Dem_EventIdValid(Dem_EventIdType EventId)
{
    return (boolean)((EventId != DEM_EVENT_ID_INVALID) && (EventId <= Dem_Cfg->NumEvents));
}

static boolean Dem_EventUsable(Dem_EventIdType EventId, uint8 sid)
{
    boolean retVal;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(sid, DEM_E_UNINIT);
        retVal = FALSE;
    } else if (!Dem_EventIdValid(EventId)) {
        DEM_DET(sid, DEM_E_WRONG_CONFIGURATION);
        retVal = FALSE;
    } else {
        (void)sid;
        retVal = (boolean)((Dem_EventRam[EventId - 1u].Flags & DEM_RAM_FLAG_UNAVAILABLE) == 0u);
    }

    return retVal;
}

static Dem_ClientType* Dem_GetClient(uint8 ClientId, uint8 sid)
{
    Dem_ClientType* retVal;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(sid, DEM_E_UNINIT);
        retVal = NULL_PTR;
    } else if (ClientId >= Dem_Cfg->NumClients) {
        DEM_DET(sid, DEM_E_WRONG_CONFIGURATION);
        retVal = NULL_PTR;
    } else {
        (void)sid;
        retVal = &Dem_Clients[ClientId];
    }

    return retVal;
}

static uint16 Dem_FindDtc(uint32 dtcValue)
{
    uint16 retVal;
    boolean retDone = FALSE;
    uint16 i;

    for (i = 0u; (retDone == FALSE) && (i < Dem_Cfg->NumDtcs); i++) {
        if (Dem_Cfg->Dtcs[i].UdsDtc == dtcValue) {
            retVal = i;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = DEM_DTC_INDEX_NONE;
    }

    return retVal;
}

/** Combined UDS status of all events mapped to the DTC (not yet masked). */
static Dem_UdsStatusByteType Dem_CalcDtcStatus(uint16 dtcIdx)
{
    Dem_UdsStatusByteType status = 0u;
    uint16 ev = Dem_DtcFirstEvent[dtcIdx];

    while (ev != DEM_EVENT_INDEX_NONE) {
        status |= Dem_NvStatusData.Events[ev].UdsStatus;
        ev = Dem_EventRam[ev].NextSameDtc;
    }
    if ((status & DEM_UDS_STATUS_TFSLC) != 0u) {
        status &= (Dem_UdsStatusByteType)~DEM_UDS_STATUS_TNCSLC;
    }
    if ((status & DEM_UDS_STATUS_TFTOC) != 0u) {
        status &= (Dem_UdsStatusByteType)~DEM_UDS_STATUS_TNCTOC;
    }
    return status;
}

static Dem_UdsStatusByteType Dem_ApplyWir(Dem_UdsStatusByteType status, uint16 evIdx)
{
    Dem_UdsStatusByteType retVal;

    if (((Dem_NvStatusData.Events[evIdx].Flags & DEM_NV_FLAG_WIR_INDICATOR) != 0u) ||
        ((Dem_EventRam[evIdx].Flags & DEM_RAM_FLAG_USER_WIR) != 0u)) {
        retVal = (Dem_UdsStatusByteType)(status | DEM_UDS_STATUS_WIR);
    } else {
        retVal = (Dem_UdsStatusByteType)(status & (Dem_UdsStatusByteType)~DEM_UDS_STATUS_WIR);
    }

    return retVal;
}

static boolean Dem_DtcSettingDisabled(void)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Dem_Cfg->NumClients); i++) {
        if (Dem_Clients[i].DtcSettingDisabled) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

static boolean Dem_RecordUpdateDisabled(uint16 dtcIdx, const Dem_ClientType* except)
{
    boolean retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Dem_Cfg->NumClients); i++) {
        if ((&Dem_Clients[i] != except) && (Dem_Clients[i].RecordUpdateDisabledDtc == dtcIdx)) {
            retVal = TRUE;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = FALSE;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Non-volatile data handling                                                 */
/* ------------------------------------------------------------------------- */
static void Dem_NvInitStatusData(void)
{
    uint16 i;

    (void)memset(&Dem_NvStatusData, 0, sizeof(Dem_NvStatusData));
    Dem_NvStatusData.Magic     = DEM_NV_MAGIC_STATUS;
    Dem_NvStatusData.NumEvents = Dem_Cfg->NumEvents;
    for (i = 0u; i < DEM_MAX_NUMBER_OF_EVENTS; i++) {
        Dem_NvStatusData.Events[i].UdsStatus = DEM_STATUS_AFTER_CLEAR;
    }
    Dem_NvStatusDirty = TRUE;
}

static void Dem_NvInitPrimaryMemory(void)
{
    uint8 i;

    (void)memset(&Dem_NvPrimaryMemory, 0, sizeof(Dem_NvPrimaryMemory));
    Dem_NvPrimaryMemory.Magic      = DEM_NV_MAGIC_MEMORY;
    Dem_NvPrimaryMemory.NumDtcs    = Dem_Cfg->NumDtcs;
    Dem_NvPrimaryMemory.NumEntries = Dem_Cfg->MaxNumberEventEntryPrimary;
    for (i = 0u; i < DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY; i++) {
        Dem_NvPrimaryMemory.Entries[i].DtcIndex = DEM_DTC_INDEX_NONE;
    }
    Dem_NvMemoryDirty = TRUE;
}

static boolean Dem_NvBlockRestored(uint16 blockId)
{
    boolean restored = TRUE;        /* RAM only: the image itself decides */

#if (DEM_NVM_SUPPORT == STD_ON)
    if (blockId != DEM_NVM_BLOCK_NONE) {
        NvM_RequestResultType result = NVM_REQ_NOT_OK;

        if (NvM_GetErrorStatus(blockId, &result) != E_OK) {
            restored = FALSE;
        } else {
            restored = (boolean)(result == NVM_REQ_OK);
        }
    }
#else
    (void)blockId;
#endif
    return restored;
}

#if (DEM_NVM_SUPPORT == STD_ON)
/* TRUE if the NvM accepts a request for the block now.  While a job of the
 * block is pending the NvM rejects further requests, so the caller keeps its
 * request and repeats it from the next Dem_MainFunction().                    */
static boolean Dem_NvBlockIdle(uint16 blockId)
{
    NvM_RequestResultType result = NVM_REQ_NOT_OK;

    return (boolean)((NvM_GetErrorStatus(blockId, &result) == E_OK) && (result != NVM_REQ_PENDING));
}
#endif

/** Tells the NvM about modified images.  Never called from an exclusive area. */
static void Dem_NvFlushDirty(void)
{
#if (DEM_NVM_SUPPORT == STD_ON)
    if (Dem_NvStatusDirty) {
        if ((Dem_Cfg->NvStatusBlockId == DEM_NVM_BLOCK_NONE) ||
            ((Dem_NvBlockIdle(Dem_Cfg->NvStatusBlockId) == TRUE) &&
             (NvM_SetRamBlockStatus(Dem_Cfg->NvStatusBlockId, TRUE) == E_OK))) {
            Dem_NvStatusDirty = FALSE;
        }
    }
    if (Dem_NvMemoryDirty) {
        if ((Dem_Cfg->NvPrimaryMemoryBlockId == DEM_NVM_BLOCK_NONE) ||
            ((Dem_NvBlockIdle(Dem_Cfg->NvPrimaryMemoryBlockId) == TRUE) &&
             (NvM_SetRamBlockStatus(Dem_Cfg->NvPrimaryMemoryBlockId, TRUE) == E_OK))) {
            Dem_NvMemoryDirty = FALSE;
        }
    }
#else
    Dem_NvStatusDirty = FALSE;
    Dem_NvMemoryDirty = FALSE;
#endif
}

static void Dem_NvRequestImmediateWrite(void)
{
    Dem_NvStatusWritePending = TRUE;
    Dem_NvMemoryWritePending = TRUE;
}

/* ------------------------------------------------------------------------- */
/* Notifications                                                              */
/* ------------------------------------------------------------------------- */
static void Dem_NotifyEventStatus(uint16 evIdx, Dem_UdsStatusByteType oldStatus, Dem_UdsStatusByteType newStatus)
{
    const Dem_EventCfgType* ev = &Dem_Cfg->Events[evIdx];

    if (oldStatus == newStatus) {
        /* nothing to do */
    } else {
        uint8 i;

        if (ev->StatusChangedFnc != NULL_PTR) {
            (void)ev->StatusChangedFnc(oldStatus, newStatus);
        }
        for (i = 0u; i < Dem_Cfg->NumGeneralStatusChangedFncs; i++) {
            if (Dem_Cfg->GeneralStatusChangedFncs[i] != NULL_PTR) {
                (void)Dem_Cfg->GeneralStatusChangedFncs[i]((Dem_EventIdType)(evIdx + 1u), oldStatus, newStatus);
            }
        }
    }
}

static void Dem_NotifyDtcStatus(uint16 dtcIdx, Dem_UdsStatusByteType oldRaw, Dem_UdsStatusByteType newRaw)
{
    const Dem_UdsStatusByteType oldStatus = oldRaw & Dem_Cfg->DtcStatusAvailabilityMask;
    const Dem_UdsStatusByteType newStatus = newRaw & Dem_Cfg->DtcStatusAvailabilityMask;

    if (oldStatus == newStatus) {
        /* nothing to do */
    } else {
        uint8 i;

        for (i = 0u; i < Dem_Cfg->NumDtcStatusChangedFncs; i++) {
            if (Dem_Cfg->DtcStatusChangedFncs[i] != NULL_PTR) {
                (void)Dem_Cfg->DtcStatusChangedFncs[i](Dem_Cfg->Dtcs[dtcIdx].UdsDtc, oldStatus, newStatus);
            }
        }
    }
}

static void Dem_NotifyMonitorStatus(uint16 evIdx)
{
#if (DEM_TRIGGER_FIM_REPORTS == STD_ON)
    FiM_DemTriggerOnMonitorStatus((Dem_EventIdType)(evIdx + 1u));
#else
    (void)evIdx;
#endif
}

static void Dem_NotifyInitMonitor(uint16 evIdx, Dem_InitMonitorReasonType reason)
{
    if (Dem_Cfg->Events[evIdx].InitMonitorFnc != NULL_PTR) {
        (void)Dem_Cfg->Events[evIdx].InitMonitorFnc(reason);
    }
}

/* ------------------------------------------------------------------------- */
/* Fault detection counter                                                    */
/* ------------------------------------------------------------------------- */
static Std_ReturnType Dem_CalcFdc(uint16 evIdx, sint8* fdc)
{
    Std_ReturnType retVal;
    const Dem_EventCfgType* ev = &Dem_Cfg->Events[evIdx];

    if (ev->DebounceAlgorithm == DEM_DEBOUNCE_COUNTER_BASED) {
        sint32 counter = Dem_EventRam[evIdx].DebounceCounter;
        sint32 value;

        if (counter >= 0) {
            value = (counter * 127) / (sint32)ev->DebounceCounter->FailedThreshold;
        } else {
            value = -(((-counter) * 128) / (-(sint32)ev->DebounceCounter->PassedThreshold));
        }
        if (value > 127) {
            value = 127;
        } else if (value < -128) {
            value = -128;
        } else {
            /* in range */
        }
        *fdc = (sint8)value;
        retVal = E_OK;
    } else if (ev->GetFdcFnc != NULL_PTR) {
        if (ev->GetFdcFnc(fdc) == E_OK) {
            retVal = E_OK;
        } else {
            retVal = E_NOT_OK;
        }
    } else {
        retVal = DEM_E_NO_FDC_AVAILABLE;
    }

    return retVal;
}

/** Highest fault detection counter of all events of the DTC (0 if unknown). */
static sint8 Dem_CalcDtcFdc(uint16 dtcIdx)
{
    sint8   best  = 0;
    boolean found = FALSE;
    uint16  ev    = Dem_DtcFirstEvent[dtcIdx];

    while (ev != DEM_EVENT_INDEX_NONE) {
        sint8 fdc = 0;

        if (Dem_CalcFdc(ev, &fdc) == E_OK) {
            if ((!found) || (fdc > best)) {
                best  = fdc;
                found = TRUE;
            }
        }
        ev = Dem_EventRam[ev].NextSameDtc;
    }
    return best;
}

static void Dem_TrackMaxFdc(uint16 evIdx)
{
    sint8 fdc = 0;

    if (Dem_CalcFdc(evIdx, &fdc) != E_OK) {
        /* nothing to do */
    } else {
        if (fdc > Dem_EventRam[evIdx].MaxFdcThisCycle) {
            Dem_EventRam[evIdx].MaxFdcThisCycle = fdc;
        }
        if (fdc > Dem_NvStatusData.Events[evIdx].MaxFdcSinceLastClear) {
            Dem_NvStatusData.Events[evIdx].MaxFdcSinceLastClear = fdc;
            Dem_NvStatusDirty = TRUE;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Event related data                                                         */
/* ------------------------------------------------------------------------- */
static uint16 Dem_ElementsSize(const Dem_DataElementCfgType* elements, uint8 count)
{
    uint16 size = 0u;
    uint8  i;

    for (i = 0u; i < count; i++) {
        size = (uint16)(size + elements[i].Size);
    }
    return size;
}

static uint16 Dem_FfRawSize(const Dem_FreezeFrameClassCfgType* ffClass)
{
    uint16 size = 0u;
    uint8  i;

    for (i = 0u; i < ffClass->NumDids; i++) {
        size = (uint16)(size + Dem_ElementsSize(ffClass->Dids[i].Elements, ffClass->Dids[i].NumElements));
    }
    return size;
}

/** Size of one freeze frame record in the Dcm buffer format. */
static uint16 Dem_FfOutSize(const Dem_FreezeFrameClassCfgType* ffClass)
{
    return (uint16)(2u + (2u * (uint16)ffClass->NumDids) + Dem_FfRawSize(ffClass));
}

/** Reads the external data elements into @p buffer (internal ones are left 0). */
static void Dem_CaptureElements(const Dem_DataElementCfgType* elements, uint8 count, uint8* buffer)
{
    uint16 offset = 0u;
    uint8  i;

    for (i = 0u; i < count; i++) {
        if ((elements[i].Kind == DEM_DATA_EXTERNAL) && (elements[i].ReadFnc != NULL_PTR)) {
            if (elements[i].ReadFnc(&buffer[offset]) != E_OK) {
                (void)memset(&buffer[offset], 0xFF, elements[i].Size);
                (void)Det_ReportRuntimeError(DEM_MODULE_ID, 0u, DEM_SID_SETEVENTSTATUS, DEM_E_NODATAAVAILABLE);
            }
        } else {
            (void)memset(&buffer[offset], 0, elements[i].Size);
        }
        offset = (uint16)(offset + elements[i].Size);
    }
}

static void Dem_CaptureFreezeFrame(const Dem_FreezeFrameClassCfgType* ffClass, uint8* buffer)
{
    uint16 offset = 0u;
    uint8  i;

    for (i = 0u; i < ffClass->NumDids; i++) {
        Dem_CaptureElements(ffClass->Dids[i].Elements, ffClass->Dids[i].NumElements, &buffer[offset]);
        offset = (uint16)(offset + Dem_ElementsSize(ffClass->Dids[i].Elements, ffClass->Dids[i].NumElements));
    }
}

static uint8 Dem_InternalElementValue(Dem_DataElementKindType kind, uint16 dtcIdx, const Dem_NvEntryType* entry)
{
    uint8 retVal;
    const Dem_DtcCfgType* dtc = &Dem_Cfg->Dtcs[dtcIdx];
    sint8  best = -128;
    uint16 ev;

    switch (kind) {
    case DEM_DATA_OCCCTR:
        retVal = entry->OccurrenceCounter;
        break;
    case DEM_DATA_AGINGCTR_UPCNT:
        retVal = entry->AgingCounter;
        break;
    case DEM_DATA_AGINGCTR_DOWNCNT:
        retVal = (entry->AgingCounter >= dtc->AgingThreshold) ? 0u
               : (uint8)(dtc->AgingThreshold - entry->AgingCounter);
        break;
    case DEM_DATA_CURRENT_FDC:
        retVal = (uint8)Dem_CalcDtcFdc(dtcIdx);
        break;
    case DEM_DATA_MAX_FDC_SINCE_LAST_CLEAR:
    case DEM_DATA_MAX_FDC_DURING_CURRENT_CYCLE:
        for (ev = Dem_DtcFirstEvent[dtcIdx]; ev != DEM_EVENT_INDEX_NONE; ev = Dem_EventRam[ev].NextSameDtc) {
            sint8 value = (kind == DEM_DATA_MAX_FDC_SINCE_LAST_CLEAR)
                          ? Dem_NvStatusData.Events[ev].MaxFdcSinceLastClear
                          : Dem_EventRam[ev].MaxFdcThisCycle;
            if (value > best) {
                best = value;
            }
        }
        retVal = (uint8)best;
        break;
    case DEM_DATA_OVFLIND:
        retVal = Dem_NvStatusData.OverflowPrimary;
        break;
    case DEM_DATA_PRIORITY:
        retVal = dtc->Priority;
        break;
    case DEM_DATA_EXTERNAL:
    default:
        retVal = 0u;
        break;
    }

    return retVal;
}

/** Copies stored element data to @p out, replacing internal elements by their current value. */
static uint16 Dem_WriteElements(const Dem_DataElementCfgType* elements, uint8 count, const uint8* stored,
                                uint8* out, uint16 dtcIdx, const Dem_NvEntryType* entry)
{
    uint16 offset = 0u;
    uint8  i;

    for (i = 0u; i < count; i++) {
        (void)memcpy(&out[offset], &stored[offset], elements[i].Size);
        if ((elements[i].Kind != DEM_DATA_EXTERNAL) && (elements[i].Size > 0u)) {
            out[offset] = Dem_InternalElementValue(elements[i].Kind, dtcIdx, entry);
        }
        offset = (uint16)(offset + elements[i].Size);
    }
    return offset;
}

/** Writes one freeze frame record in the Dcm buffer format; returns the size. */
static uint16 Dem_WriteFfRecord(uint16 dtcIdx, const Dem_NvEntryType* entry, uint8 recIdx, uint8* out)
{
    const Dem_DtcCfgType*              dtc     = &Dem_Cfg->Dtcs[dtcIdx];
    const Dem_FreezeFrameClassCfgType* ffClass = dtc->FreezeFrameClass;
    const uint8*                       stored  = entry->FfData[recIdx];
    uint16 pos = 0u;
    uint16 raw = 0u;
    uint8  i;

    out[pos] = dtc->FreezeFrameRecords[recIdx].RecordNumber;
    pos++;
    out[pos] = ffClass->NumDids;
    pos++;
    for (i = 0u; i < ffClass->NumDids; i++) {
        uint16 written;

        out[pos] = (uint8)(ffClass->Dids[i].Did >> 8);
        pos++;
        out[pos] = (uint8)(ffClass->Dids[i].Did & 0xFFu);
        pos++;
        written = Dem_WriteElements(ffClass->Dids[i].Elements, ffClass->Dids[i].NumElements,
                                    &stored[raw], &out[pos], dtcIdx, entry);
        pos = (uint16)(pos + written);
        raw = (uint16)(raw + written);
    }
    return pos;
}

/* ------------------------------------------------------------------------- */
/* Event memory                                                               */
/* ------------------------------------------------------------------------- */
static Dem_NvEntryType* Dem_FindEntry(uint16 dtcIdx)
{
    Dem_NvEntryType* retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Dem_Cfg->MaxNumberEventEntryPrimary); i++) {
        if (Dem_NvPrimaryMemory.Entries[i].DtcIndex == dtcIdx) {
            retVal = &Dem_NvPrimaryMemory.Entries[i];
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

static void Dem_FreeEntry(Dem_NvEntryType* entry)
{
    (void)memset(entry, 0, sizeof(*entry));
    entry->DtcIndex   = DEM_DTC_INDEX_NONE;
    Dem_NvMemoryDirty = TRUE;
}

/** Selects the entry that has to make room for a DTC of @p priority. */
static Dem_NvEntryType* Dem_SelectDisplacement(uint8 priority)
{
    Dem_NvEntryType* retVal;
    Dem_NvEntryType* victim      = NULL_PTR;

    if (Dem_Cfg->DisplacementStrategy == DEM_DISPLACEMENT_NONE) {
        retVal = NULL_PTR;
    } else {
        uint8 victimClass = 0u;  /* higher value = better candidate */
        uint8 victimPrio = 0u;
        uint8 i;

        for (i = 0u; i < Dem_Cfg->MaxNumberEventEntryPrimary; i++) {
            Dem_NvEntryType*      entry  = &Dem_NvPrimaryMemory.Entries[i];
            const Dem_DtcCfgType* dtc    = &Dem_Cfg->Dtcs[entry->DtcIndex];
            Dem_UdsStatusByteType status = Dem_CalcDtcStatus(entry->DtcIndex);
            uint8   candClass;
            boolean better;

            if (Dem_RecordUpdateDisabled(entry->DtcIndex, NULL_PTR)) {
                continue;
            }
            if (dtc->Priority > priority) {
                candClass = 3u;                                     /* lower priority than the new DTC */
            } else if (dtc->Priority < priority) {
                continue;                                           /* more important: keep */
            } else if ((Dem_Cfg->DisplacementStrategy == DEM_DISPLACEMENT_FULL) &&
                       ((status & DEM_UDS_STATUS_TF) == 0u)) {
                candClass = 2u;                                     /* same priority, passive */
            } else if ((status & DEM_UDS_STATUS_TNCTOC) != 0u) {
                candClass = 1u;                                     /* same priority, not tested this cycle */
            } else {
                continue;
            }

            if (victim == NULL_PTR) {
                better = TRUE;
            } else if (candClass != victimClass) {
                better = (boolean)(candClass > victimClass);
            } else if ((candClass == 3u) && (dtc->Priority != victimPrio)) {
                better = (boolean)(dtc->Priority > victimPrio);     /* least important first */
            } else if ((candClass == 3u) && (Dem_Cfg->DisplacementStrategy == DEM_DISPLACEMENT_FULL) &&
                       (((status & DEM_UDS_STATUS_TF) == 0u) !=
                        ((Dem_CalcDtcStatus(victim->DtcIndex) & DEM_UDS_STATUS_TF) == 0u))) {
                better = (boolean)((status & DEM_UDS_STATUS_TF) == 0u);   /* passive before active */
            } else {
                better = (boolean)(entry->Sequence < victim->Sequence);  /* oldest first */
            }
            if (better) {
                victim      = entry;
                victimClass = candClass;
                victimPrio  = dtc->Priority;
            }
        }
        retVal = victim;
    }

    return retVal;
}

/** Returns a free entry, displacing another DTC if necessary (exclusive area held). */
static Dem_NvEntryType* Dem_AllocEntry(uint16 dtcIdx, uint16* displacedDtc)
{
    Dem_NvEntryType* retVal;
    boolean retDone = FALSE;
    Dem_NvEntryType* entry = Dem_FindEntry(DEM_DTC_INDEX_NONE);

    if (entry == NULL_PTR) {
        if (Dem_NvStatusData.OverflowPrimary == 0u) {
            Dem_NvStatusData.OverflowPrimary = 1u;
            Dem_NvStatusDirty = TRUE;
        }
        entry = Dem_SelectDisplacement(Dem_Cfg->Dtcs[dtcIdx].Priority);
        if (entry == NULL_PTR) {
            retVal = NULL_PTR;
            retDone = TRUE;
        } else {
            *displacedDtc = entry->DtcIndex;
            Dem_FreeEntry(entry);
        }
    }
    if (retDone == FALSE) {
        entry->DtcIndex          = dtcIdx;
        entry->OccurrenceCounter = 1u;
        entry->AgingCounter      = 0u;
        entry->Sequence          = Dem_NvStatusData.NextSequence;
        Dem_NvStatusData.NextSequence++;
        Dem_NvStatusDirty = TRUE;
        Dem_NvMemoryDirty = TRUE;
        retVal = entry;
    }

    return retVal;
}

/** Clears status bits of every event of the DTC and issues the notifications. */
static void Dem_ClearBitsOfDtc(uint16 dtcIdx, Dem_UdsStatusByteType bits, boolean resetFailureCounter)
{
    Dem_UdsStatusByteType dtcOld = Dem_CalcDtcStatus(dtcIdx);
    uint16 ev;

    for (ev = Dem_DtcFirstEvent[dtcIdx]; ev != DEM_EVENT_INDEX_NONE; ev = Dem_EventRam[ev].NextSameDtc) {
        Dem_UdsStatusByteType oldStatus;
        Dem_UdsStatusByteType newStatus;

        SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
        oldStatus = Dem_NvStatusData.Events[ev].UdsStatus;
        newStatus = (Dem_UdsStatusByteType)(oldStatus & (Dem_UdsStatusByteType)~bits);
        Dem_NvStatusData.Events[ev].UdsStatus = newStatus;
        if (resetFailureCounter) {
            Dem_NvStatusData.Events[ev].FailureCounter = 0u;
        }
        Dem_NvStatusDirty = TRUE;
        SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

        Dem_NotifyEventStatus(ev, oldStatus, newStatus);
    }
    Dem_NotifyDtcStatus(dtcIdx, dtcOld, Dem_CalcDtcStatus(dtcIdx));
}

static void Dem_HandleDisplacedDtc(uint16 dtcIdx)
{
    if (!Dem_Cfg->ResetConfirmedBitOnOverflow) {
        /* nothing to do */
    } else {
        Dem_UdsStatusByteType bits;

        bits = DEM_UDS_STATUS_PDTC | DEM_UDS_STATUS_CDTC;
        if (Dem_Cfg->StatusBitHandlingTfslc == DEM_STATUS_BIT_AGING_AND_DISPLACEMENT) {
            bits |= DEM_UDS_STATUS_TFSLC;
        }
        Dem_ClearBitsOfDtc(dtcIdx, bits, TRUE);
    }
}

static boolean Dem_TriggerFired(Dem_TriggerType trigger, uint8 transitions)
{
    uint8 mask;

    switch (trigger) {
    case DEM_TRIGGER_ON_PENDING:
        mask = DEM_TRIG_PDTC;
        break;
    case DEM_TRIGGER_ON_CONFIRMED:
        mask = DEM_TRIG_CDTC;
        break;
    case DEM_TRIGGER_ON_TEST_FAILED:
    default:
        mask = DEM_TRIG_TF;
        break;
    }
    return (boolean)((transitions & mask) != 0u);
}

static boolean Dem_TriggerSatisfied(Dem_TriggerType trigger, Dem_UdsStatusByteType status)
{
    Dem_UdsStatusByteType mask;

    switch (trigger) {
    case DEM_TRIGGER_ON_PENDING:
        mask = DEM_UDS_STATUS_PDTC;
        break;
    case DEM_TRIGGER_ON_CONFIRMED:
        mask = DEM_UDS_STATUS_CDTC;
        break;
    case DEM_TRIGGER_ON_TEST_FAILED:
    default:
        mask = DEM_UDS_STATUS_TF;
        break;
    }
    return (boolean)((status & mask) != 0u);
}

/** A record is (re)captured when its trigger fired and it is new or updatable. */
static boolean Dem_RecordNeedsCapture(const Dem_NvEntryType* entry, uint8 storedMask, uint8 recIdx,
                                      Dem_TriggerType trigger, Dem_RecordUpdateType update,
                                      uint8 transitions, Dem_UdsStatusByteType dtcStatus)
{
    boolean retVal;

    if (entry == NULL_PTR) {
        retVal = Dem_TriggerSatisfied(trigger, dtcStatus);    /* entry is about to be created */
    } else if (!Dem_TriggerFired(trigger, transitions)) {
        retVal = FALSE;
    } else {
        retVal = (boolean)(((storedMask & (uint8)(1u << recIdx)) == 0u) || (update == DEM_UPDATE_RECORD_YES));
    }

    return retVal;
}

/**
 * Updates the event memory after a status transition of the DTC.
 * @return TRUE when the event related data changed.
 */
static boolean Dem_UpdateEventMemory(uint16 evIdx, uint16 dtcIdx, uint8 transitions,
                                     Dem_UdsStatusByteType dtcStatus, uint16* displacedDtc)
{
    const Dem_DtcCfgType*   dtc = &Dem_Cfg->Dtcs[dtcIdx];
    const Dem_EventCfgType* ev  = &Dem_Cfg->Events[evIdx];
    Dem_NvEntryType* entry;
    boolean storageOk;
    boolean allocAllowed;
    boolean isNew     = FALSE;
    boolean changed   = FALSE;
    uint8   ffCapture = 0u;
    uint8   edCapture = 0u;
    uint8   i;
    uint8   ffBuffer[DEM_MAX_FF_RECORD_SIZE] = { 0 };
    uint8   edBuffer[DEM_MAX_ED_RECORDS_PER_ENTRY][DEM_MAX_ED_RECORD_SIZE] = { { 0 } };

    storageOk = (boolean)(((Dem_StorageConditions & ev->StorageConditionMask) == ev->StorageConditionMask) &&
                          (!Dem_RecordUpdateDisabled(dtcIdx, NULL_PTR)));
    allocAllowed = (boolean)(storageOk &&
                             ((Dem_Cfg->EventMemoryEntryStorageTrigger != DEM_TRIGGER_ON_CONFIRMED) ||
                              ((dtcStatus & DEM_UDS_STATUS_CDTC) != 0u)));

    /* Step 1: capture the event related data outside of the exclusive area. */
    entry = Dem_FindEntry(dtcIdx);
    if (storageOk && ((entry != NULL_PTR) || allocAllowed)) {
        uint8 ffMask = (entry != NULL_PTR) ? entry->FfStoredMask : 0u;
        uint8 edMask = (entry != NULL_PTR) ? entry->EdStoredMask : 0u;

        if (dtc->FreezeFrameClass != NULL_PTR) {
            for (i = 0u; i < dtc->NumFreezeFrameRecords; i++) {
                if (Dem_RecordNeedsCapture(entry, ffMask, i, dtc->FreezeFrameRecords[i].Trigger,
                                           dtc->FreezeFrameRecords[i].Update, transitions, dtcStatus)) {
                    ffCapture |= (uint8)(1u << i);
                }
            }
            if (ffCapture != 0u) {
                Dem_CaptureFreezeFrame(dtc->FreezeFrameClass, ffBuffer);
            }
        }
        for (i = 0u; i < dtc->NumExtendedDataRecords; i++) {
            if (Dem_RecordNeedsCapture(entry, edMask, i, dtc->ExtendedDataRecords[i].Trigger,
                                       dtc->ExtendedDataRecords[i].Update, transitions, dtcStatus)) {
                edCapture |= (uint8)(1u << i);
                Dem_CaptureElements(dtc->ExtendedDataRecords[i].Elements,
                                    dtc->ExtendedDataRecords[i].NumElements, edBuffer[i]);
            }
        }
    }

    /* Step 2: commit. */
    SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
    entry = Dem_FindEntry(dtcIdx);
    if ((entry == NULL_PTR) && allocAllowed) {
        entry = Dem_AllocEntry(dtcIdx, displacedDtc);
        if (entry != NULL_PTR) {
            isNew   = TRUE;
            changed = TRUE;
        }
    }
    if (entry != NULL_PTR) {
        if ((!isNew) && ((transitions & DEM_TRIG_TF) != 0u)) {
            if ((Dem_Cfg->OccurrenceCounterProcessing == DEM_PROCESS_OCCCTR_TF) ||
                ((dtcStatus & DEM_UDS_STATUS_CDTC) != 0u)) {
                if (entry->OccurrenceCounter < 0xFFu) {
                    entry->OccurrenceCounter++;
                }
            }
            entry->AgingCounter = 0u;
            entry->Sequence     = Dem_NvStatusData.NextSequence;
            Dem_NvStatusData.NextSequence++;
            Dem_NvStatusDirty   = TRUE;
            changed = TRUE;
        }
        if (storageOk) {
            uint16 ffSize = (dtc->FreezeFrameClass != NULL_PTR) ? Dem_FfRawSize(dtc->FreezeFrameClass) : 0u;

            for (i = 0u; i < dtc->NumFreezeFrameRecords; i++) {
                uint8 bit = (uint8)(1u << i);

                if (((ffCapture & bit) != 0u) &&
                    (isNew || ((entry->FfStoredMask & bit) == 0u) ||
                     (dtc->FreezeFrameRecords[i].Update == DEM_UPDATE_RECORD_YES))) {
                    (void)memcpy(entry->FfData[i], ffBuffer, ffSize);
                    entry->FfStoredMask |= bit;
                    changed = TRUE;
                }
            }
            for (i = 0u; i < dtc->NumExtendedDataRecords; i++) {
                uint8 bit = (uint8)(1u << i);

                if (((edCapture & bit) != 0u) &&
                    (isNew || ((entry->EdStoredMask & bit) == 0u) ||
                     (dtc->ExtendedDataRecords[i].Update == DEM_UPDATE_RECORD_YES))) {
                    (void)memcpy(entry->EdData[i], edBuffer[i],
                                 Dem_ElementsSize(dtc->ExtendedDataRecords[i].Elements,
                                                  dtc->ExtendedDataRecords[i].NumElements));
                    entry->EdStoredMask |= bit;
                    changed = TRUE;
                }
            }
        }
        if (changed) {
            Dem_NvMemoryDirty = TRUE;
        }
    }
    SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

    if (changed && dtc->ImmediateNvStorage) {
        Dem_NvRequestImmediateWrite();
    }
    return changed;
}

/* ------------------------------------------------------------------------- */
/* Event status processing                                                    */
/* ------------------------------------------------------------------------- */
static void Dem_ProcessQualified(uint16 evIdx, boolean failed)
{
    const Dem_EventCfgType* ev  = &Dem_Cfg->Events[evIdx];
    Dem_NvEventType*        nv  = &Dem_NvStatusData.Events[evIdx];
    Dem_EventRamType*       ram = &Dem_EventRam[evIdx];
    uint16 dtcIdx    = ev->DtcIndex;
    uint16 displaced = DEM_DTC_INDEX_NONE;
    Dem_UdsStatusByteType evOld;
    Dem_UdsStatusByteType evNew;
    Dem_UdsStatusByteType dtcOld = 0u;
    Dem_UdsStatusByteType dtcNew = 0u;
    Dem_MonitorStatusType monOld;
    Dem_MonitorStatusType monNew;
    uint8   transitions = 0u;
    boolean dataChanged = FALSE;

    SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
    monOld = ram->MonitorStatus;
    evOld  = nv->UdsStatus;
    evNew  = evOld;
    if (dtcIdx != DEM_DTC_INDEX_NONE) {
        dtcOld = Dem_CalcDtcStatus(dtcIdx);
    }

    if (failed) {
        monNew = DEM_MONITOR_STATUS_TF;
        evNew |= (Dem_UdsStatusByteType)(DEM_UDS_STATUS_TF | DEM_UDS_STATUS_TFTOC | DEM_UDS_STATUS_PDTC |
                                         DEM_UDS_STATUS_TFSLC);
        evNew &= (Dem_UdsStatusByteType)~(DEM_UDS_STATUS_TNCSLC | DEM_UDS_STATUS_TNCTOC);
        if ((evOld & DEM_UDS_STATUS_TFTOC) == 0u) {
            /* First failure in this operation cycle: one more failed cycle. */
            if (nv->FailureCounter < 0xFFu) {
                nv->FailureCounter++;
            }
            nv->IndicatorHealingCounter = 0u;
            if (ev->IndicatorId != DEM_INDICATOR_NONE) {
                if (nv->IndicatorFailureCounter < 0xFFu) {
                    nv->IndicatorFailureCounter++;
                }
                if (nv->IndicatorFailureCounter >= ev->IndicatorFailureCycleThreshold) {
                    nv->Flags |= DEM_NV_FLAG_WIR_INDICATOR;
                }
            }
        }
        if (nv->FailureCounter >= ev->ConfirmationThreshold) {
            evNew |= DEM_UDS_STATUS_CDTC;
        }
    } else {
        monNew = 0u;
        evNew &= (Dem_UdsStatusByteType)~(DEM_UDS_STATUS_TF | DEM_UDS_STATUS_TNCSLC | DEM_UDS_STATUS_TNCTOC);
        if ((ev->IndicatorId != DEM_INDICATOR_NONE) && (ev->IndicatorHealingCycleThreshold == 0u)) {
            nv->Flags &= (uint8)~DEM_NV_FLAG_WIR_INDICATOR;
            nv->IndicatorFailureCounter = 0u;
        }
    }
    evNew = Dem_ApplyWir(evNew, evIdx);
    nv->UdsStatus      = evNew;
    ram->MonitorStatus = monNew;
    if (evNew != evOld) {
        Dem_NvStatusDirty = TRUE;
    }

    if (dtcIdx != DEM_DTC_INDEX_NONE) {
        Dem_UdsStatusByteType rising;

        dtcNew = Dem_CalcDtcStatus(dtcIdx);
        rising = (Dem_UdsStatusByteType)(dtcNew & (Dem_UdsStatusByteType)~dtcOld);
        if ((rising & DEM_UDS_STATUS_TF) != 0u) {
            transitions |= DEM_TRIG_TF;
        }
        if ((rising & DEM_UDS_STATUS_PDTC) != 0u) {
            transitions |= DEM_TRIG_PDTC;
        }
        if ((rising & DEM_UDS_STATUS_CDTC) != 0u) {
            transitions |= DEM_TRIG_CDTC;
        }
    }
    SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

    if (transitions != 0u) {
        dataChanged = Dem_UpdateEventMemory(evIdx, dtcIdx, transitions, dtcNew, &displaced);
    }
    if (displaced != DEM_DTC_INDEX_NONE) {
        Dem_HandleDisplacedDtc(displaced);
    }

    if (monOld != monNew) {
        Dem_NotifyMonitorStatus(evIdx);
    }
    Dem_NotifyEventStatus(evIdx, evOld, evNew);
    if (dtcIdx != DEM_DTC_INDEX_NONE) {
        Dem_NotifyDtcStatus(dtcIdx, dtcOld, dtcNew);
    }
    if (dataChanged && (ev->DataChangedFnc != NULL_PTR)) {
        (void)ev->DataChangedFnc((Dem_EventIdType)(evIdx + 1u));
    }
}

/** Runs the debouncing for one report and returns the qualification result. */
static uint8 Dem_Debounce(uint16 evIdx, Dem_EventStatusType status)
{
    uint8 retVal;
    boolean retDone = FALSE;
    const Dem_EventCfgType*           ev = &Dem_Cfg->Events[evIdx];
    const Dem_DebounceCounterCfgType* db = ev->DebounceCounter;
    uint8  result = DEM_QUAL_NONE;

    if (ev->DebounceAlgorithm == DEM_DEBOUNCE_MONITOR_INTERNAL) {
        switch (status) {
        case DEM_EVENT_STATUS_PASSED:
            result = DEM_QUAL_PASSED;
            break;
        case DEM_EVENT_STATUS_FAILED:
            result = DEM_QUAL_FAILED;
            break;
        case DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED:
            result = DEM_QUAL_NONE;
            break;
        default:
            result = DEM_QUAL_REJECTED;
            break;
        }
        retVal = result;
    } else {
        sint32 counter;

        counter = Dem_EventRam[evIdx].DebounceCounter;
        switch (status) {
        case DEM_EVENT_STATUS_PASSED:
            counter = db->PassedThreshold;
            break;
        case DEM_EVENT_STATUS_FAILED:
            counter = db->FailedThreshold;
            break;
        case DEM_EVENT_STATUS_PREPASSED:
            if (db->JumpDown && (counter > db->JumpDownValue)) {
                counter = db->JumpDownValue;
            }
            counter -= db->DecrementStepSize;
            break;
        case DEM_EVENT_STATUS_PREFAILED:
            if (db->JumpUp && (counter < db->JumpUpValue)) {
                counter = db->JumpUpValue;
            }
            counter += db->IncrementStepSize;
            break;
        default:
            retVal = DEM_QUAL_REJECTED;
            retDone = TRUE;
            break;
        }
        if (retDone == FALSE) {
            if (counter >= db->FailedThreshold) {
                counter = db->FailedThreshold;
                result  = DEM_QUAL_FAILED;
            } else if (counter <= db->PassedThreshold) {
                counter = db->PassedThreshold;
                result  = DEM_QUAL_PASSED;
            } else {
                /* still debouncing */
            }
            Dem_EventRam[evIdx].DebounceCounter = (sint16)counter;
            retVal = result;
        }
    }

    return retVal;
}

static Std_ReturnType Dem_ReportInternal(Dem_EventIdType EventId, Dem_EventStatusType EventStatus)
{
    Std_ReturnType retVal;
    uint16                  evIdx = (uint16)(EventId - 1u);
    const Dem_EventCfgType* ev    = &Dem_Cfg->Events[evIdx];
    uint8 qualification;

    if ((Dem_EventRam[evIdx].Flags & DEM_RAM_FLAG_UNAVAILABLE) != 0u) {
        retVal = E_NOT_OK;
    } else if ((Dem_CycleStartedMask & ((uint32)1u << ev->OperationCycleId)) == 0u) {
        retVal = E_NOT_OK;
    } else if (((Dem_EnableConditions & ev->EnableConditionMask) != ev->EnableConditionMask) ||
        ((ev->DtcIndex != DEM_DTC_INDEX_NONE) && Dem_DtcSettingDisabled())) {
        /* Report ignored; the debounce counter is frozen or reset. */
        if ((ev->DebounceAlgorithm == DEM_DEBOUNCE_COUNTER_BASED) &&
            (ev->DebounceCounter->Behavior == DEM_DEBOUNCE_RESET)) {
            Dem_EventRam[evIdx].DebounceCounter = 0;
        }
        retVal = E_NOT_OK;
    } else {
        qualification = Dem_Debounce(evIdx, EventStatus);
        if (qualification == DEM_QUAL_REJECTED) {
            DEM_DET(DEM_SID_SETEVENTSTATUS, DEM_E_PARAM_DATA);
            retVal = E_NOT_OK;
        } else {
            Dem_TrackMaxFdc(evIdx);
            if (qualification == DEM_QUAL_FAILED) {
                Dem_ProcessQualified(evIdx, TRUE);
                if (ev->DebounceAlgorithm == DEM_DEBOUNCE_MONITOR_INTERNAL) {
                    if (Dem_EventRam[evIdx].MaxFdcThisCycle < 127) {
                        Dem_EventRam[evIdx].MaxFdcThisCycle = 127;
                    }
                    if (Dem_NvStatusData.Events[evIdx].MaxFdcSinceLastClear < 127) {
                        Dem_NvStatusData.Events[evIdx].MaxFdcSinceLastClear = 127;
                        Dem_NvStatusDirty = TRUE;
                    }
                }
            } else if (qualification == DEM_QUAL_PASSED) {
                Dem_ProcessQualified(evIdx, FALSE);
            } else {
                /* not qualified yet */
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Operation cycles                                                           */
/* ------------------------------------------------------------------------- */
static void Dem_ProcessAging(Dem_NvEntryType* entry)
{
    uint16                dtcIdx = entry->DtcIndex;
    const Dem_DtcCfgType* dtc    = &Dem_Cfg->Dtcs[dtcIdx];
    Dem_UdsStatusByteType status = Dem_CalcDtcStatus(dtcIdx);
    Dem_UdsStatusByteType bits;
    boolean aged;

    if ((!dtc->AgingAllowed) || Dem_RecordUpdateDisabled(dtcIdx, NULL_PTR)) {
        /* nothing to do */
    } else {
        /* Aging counts cycles without a failure, after the indicator healed. */
        if ((status & (DEM_UDS_STATUS_TF | DEM_UDS_STATUS_TFTOC | DEM_UDS_STATUS_WIR)) != 0u) {
            /* nothing to do */
        } else if (Dem_Cfg->AgingRequiresTestedCycle && ((status & DEM_UDS_STATUS_TNCTOC) != 0u)) {
            /* nothing to do */
        } else {
            SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
            if (entry->AgingCounter < 0xFFu) {
                entry->AgingCounter++;
            }
            aged = (boolean)(entry->AgingCounter >= dtc->AgingThreshold);
            if (aged) {
                Dem_FreeEntry(entry);
            }
            Dem_NvMemoryDirty = TRUE;
            SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

            if (aged) {
                bits = DEM_UDS_STATUS_CDTC;
                if (Dem_Cfg->StatusBitHandlingTfslc == DEM_STATUS_BIT_AGING_AND_DISPLACEMENT) {
                    bits |= DEM_UDS_STATUS_TFSLC;
                }
                Dem_ClearBitsOfDtc(dtcIdx, bits, FALSE);
            }
            if (dtc->ImmediateNvStorage) {
                Dem_NvRequestImmediateWrite();
            }
        }
    }
}

static void Dem_EventCycleRestart(uint16 evIdx)
{
    const Dem_EventCfgType* ev  = &Dem_Cfg->Events[evIdx];
    Dem_NvEventType*        nv  = &Dem_NvStatusData.Events[evIdx];
    Dem_EventRamType*       ram = &Dem_EventRam[evIdx];
    Dem_UdsStatusByteType oldStatus;
    Dem_UdsStatusByteType newStatus;
    Dem_MonitorStatusType monOld;

    SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
    oldStatus = nv->UdsStatus;
    newStatus = oldStatus;
    monOld    = ram->MonitorStatus;

    /* End of the previous cycle: tested and never failed. */
    if ((oldStatus & (DEM_UDS_STATUS_TFTOC | DEM_UDS_STATUS_TNCTOC)) == 0u) {
        newStatus &= (Dem_UdsStatusByteType)~DEM_UDS_STATUS_PDTC;
        nv->FailureCounter = 0u;
        if ((nv->Flags & DEM_NV_FLAG_WIR_INDICATOR) == 0u) {
            /* Indicator not requested yet: the failed cycles must be consecutive. */
            nv->IndicatorFailureCounter = 0u;
        } else if (ev->IndicatorHealingCycleThreshold > 0u) {
            if (nv->IndicatorHealingCounter < 0xFFu) {
                nv->IndicatorHealingCounter++;
            }
            if (nv->IndicatorHealingCounter >= ev->IndicatorHealingCycleThreshold) {
                nv->Flags &= (uint8)~DEM_NV_FLAG_WIR_INDICATOR;
                nv->IndicatorFailureCounter = 0u;
                nv->IndicatorHealingCounter = 0u;
            }
        } else {
            /* healing threshold 0: the indicator is released by the first PASSED report */
        }
    }
    /* Start of the new cycle. */
    newStatus &= (Dem_UdsStatusByteType)~DEM_UDS_STATUS_TFTOC;
    newStatus |= DEM_UDS_STATUS_TNCTOC;
    newStatus  = Dem_ApplyWir(newStatus, evIdx);
    nv->UdsStatus        = newStatus;
    ram->DebounceCounter = 0;
    ram->MaxFdcThisCycle = 0;
    ram->MonitorStatus  |= DEM_MONITOR_STATUS_TNCTOC;
    Dem_NvStatusDirty = TRUE;
    SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

    if (monOld != ram->MonitorStatus) {
        Dem_NotifyMonitorStatus(evIdx);
    }
    Dem_NotifyEventStatus(evIdx, oldStatus, newStatus);
}

static void Dem_DoRestartCycle(uint8 cycleId)
{
    static Dem_UdsStatusByteType  Dem_DtcStatusScratch[DEM_MAX_NUMBER_OF_DTCS];
    uint16 i;

    for (i = 0u; i < Dem_Cfg->NumDtcs; i++) {
        Dem_DtcStatusScratch[i] = Dem_CalcDtcStatus(i);
    }

    /* Aging is evaluated with the status of the cycle that ends now. */
    for (i = 0u; i < Dem_Cfg->MaxNumberEventEntryPrimary; i++) {
        Dem_NvEntryType* entry = &Dem_NvPrimaryMemory.Entries[i];

        if ((entry->DtcIndex != DEM_DTC_INDEX_NONE) && (Dem_Cfg->Dtcs[entry->DtcIndex].AgingCycleId == cycleId)) {
            Dem_ProcessAging(entry);
        }
    }

    for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
        if (Dem_Cfg->Events[i].OperationCycleId == cycleId) {
            Dem_EventCycleRestart(i);
        }
    }
    Dem_CycleStartedMask |= ((uint32)1u << cycleId);

    for (i = 0u; i < Dem_Cfg->NumDtcs; i++) {
        Dem_NotifyDtcStatus(i, Dem_DtcStatusScratch[i], Dem_CalcDtcStatus(i));
    }
    for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
        if (Dem_Cfg->Events[i].OperationCycleId == cycleId) {
            Dem_NotifyInitMonitor(i, DEM_INIT_MONITOR_RESTART);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Configuration check                                                        */
/* ------------------------------------------------------------------------- */
static boolean Dem_ConfigValid(const Dem_ConfigType* cfg)
{
    boolean retVal;
    boolean retDone = FALSE;

    if ((cfg->NumEvents > DEM_MAX_NUMBER_OF_EVENTS) || (cfg->NumDtcs > DEM_MAX_NUMBER_OF_DTCS) ||
        (cfg->MaxNumberEventEntryPrimary > DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY) ||
        (cfg->NumClients > DEM_MAX_NUMBER_OF_CLIENTS) || (cfg->NumOperationCycles > 32u) ||
        (cfg->NumEnableConditions > 32u) || (cfg->NumStorageConditions > 32u) ||
        ((cfg->NumEvents > 0u) && (cfg->Events == NULL_PTR)) ||
        ((cfg->NumDtcs > 0u) && (cfg->Dtcs == NULL_PTR))) {
        retVal = FALSE;
    } else {
        uint16 i;
        uint8 r;

        for (i = 0u; (retDone == FALSE) && (i < cfg->NumDtcs); i++) {
            const Dem_DtcCfgType* dtc = &cfg->Dtcs[i];

            if ((dtc->NumFreezeFrameRecords > DEM_MAX_FF_RECORDS_PER_ENTRY) ||
                (dtc->NumExtendedDataRecords > DEM_MAX_ED_RECORDS_PER_ENTRY) ||
                (dtc->AgingCycleId >= cfg->NumOperationCycles) ||
                ((dtc->NumFreezeFrameRecords > 0u) && (dtc->FreezeFrameRecords == NULL_PTR)) ||
                ((dtc->NumExtendedDataRecords > 0u) && (dtc->ExtendedDataRecords == NULL_PTR))) {
                retVal = FALSE;
                retDone = TRUE;
            } else if ((dtc->FreezeFrameClass != NULL_PTR) && (Dem_FfRawSize(dtc->FreezeFrameClass) > DEM_MAX_FF_RECORD_SIZE)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                for (r = 0u; (retDone == FALSE) && (r < dtc->NumExtendedDataRecords); r++) {
                    if (Dem_ElementsSize(dtc->ExtendedDataRecords[r].Elements, dtc->ExtendedDataRecords[r].NumElements) >
                        DEM_MAX_ED_RECORD_SIZE) {
                        retVal = FALSE;
                        retDone = TRUE;
                    }
                }
            }
        }
        if (retDone == FALSE) {
            for (i = 0u; (retDone == FALSE) && (i < cfg->NumEvents); i++) {
                const Dem_EventCfgType* ev = &cfg->Events[i];

                if (((ev->DtcIndex != DEM_DTC_INDEX_NONE) && (ev->DtcIndex >= cfg->NumDtcs)) ||
                    (ev->OperationCycleId >= cfg->NumOperationCycles) || (ev->ConfirmationThreshold == 0u) ||
                    ((ev->EnableConditionMask & ~Dem_BitMask(cfg->NumEnableConditions)) != 0u) ||
                    ((ev->StorageConditionMask & ~Dem_BitMask(cfg->NumStorageConditions)) != 0u)) {
                    retVal = FALSE;
                    retDone = TRUE;
                } else {
                    if (ev->DebounceAlgorithm == DEM_DEBOUNCE_COUNTER_BASED) {
                        const Dem_DebounceCounterCfgType* db = ev->DebounceCounter;

                        if ((db == NULL_PTR) || (db->FailedThreshold <= 0) || (db->PassedThreshold >= 0) ||
                            (db->IncrementStepSize <= 0) || (db->DecrementStepSize <= 0)) {
                            retVal = FALSE;
                            retDone = TRUE;
                        }
                    }
                    if (retDone == FALSE) {
                        if ((ev->IndicatorId != DEM_INDICATOR_NONE) &&
                            ((ev->IndicatorId >= cfg->NumIndicators) || (ev->IndicatorFailureCycleThreshold == 0u))) {
                            retVal = FALSE;
                            retDone = TRUE;
                        }
                    }
                }
            }
            if (retDone == FALSE) {
                retVal = TRUE;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Life cycle                                                                 */
/* ------------------------------------------------------------------------- */
void Dem_PreInit(void)
{
    Dem_PreInitQueueCount = 0u;
    Dem_State = DEM_STATE_PREINIT;
}

void Dem_Init(const Dem_ConfigType* ConfigPtr)
{
    uint16 i;
    uint8  c;

    if (ConfigPtr == NULL_PTR) {
        DEM_DET(DEM_SID_INIT, DEM_E_PARAM_POINTER);
    } else if (!Dem_ConfigValid(ConfigPtr)) {
        DEM_DET(DEM_SID_INIT, DEM_E_WRONG_CONFIGURATION);
    } else {
        Dem_Cfg = ConfigPtr;

        /* Event <-> DTC relation */
        for (i = 0u; i < DEM_MAX_NUMBER_OF_DTCS; i++) {
            Dem_DtcFirstEvent[i] = DEM_EVENT_INDEX_NONE;
        }
        for (i = Dem_Cfg->NumEvents; i > 0u; i--) {
            uint16 evIdx  = (uint16)(i - 1u);
            uint16 dtcIdx = Dem_Cfg->Events[evIdx].DtcIndex;

            Dem_EventRam[evIdx].NextSameDtc = DEM_EVENT_INDEX_NONE;
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                Dem_EventRam[evIdx].NextSameDtc = Dem_DtcFirstEvent[dtcIdx];
                Dem_DtcFirstEvent[dtcIdx]       = evIdx;
            }
        }

        /* Non-volatile data: accept the restored images or start from cleared data. */
        Dem_NvStatusDirty = FALSE;
        Dem_NvMemoryDirty = FALSE;
        Dem_NvStatusWritePending = FALSE;
        Dem_NvMemoryWritePending = FALSE;
        if ((!Dem_NvBlockRestored(Dem_Cfg->NvStatusBlockId)) || (Dem_NvStatusData.Magic != DEM_NV_MAGIC_STATUS) ||
            (Dem_NvStatusData.NumEvents != Dem_Cfg->NumEvents)) {
            Dem_NvInitStatusData();
        }
        if ((!Dem_NvBlockRestored(Dem_Cfg->NvPrimaryMemoryBlockId)) ||
            (Dem_NvPrimaryMemory.Magic != DEM_NV_MAGIC_MEMORY) ||
            (Dem_NvPrimaryMemory.NumDtcs != Dem_Cfg->NumDtcs) ||
            (Dem_NvPrimaryMemory.NumEntries != Dem_Cfg->MaxNumberEventEntryPrimary)) {
            Dem_NvInitPrimaryMemory();
        }
        for (c = 0u; c < DEM_MAX_NUMBER_EVENT_ENTRY_PRIMARY; c++) {
            Dem_NvEntryType* entry = &Dem_NvPrimaryMemory.Entries[c];

            if ((entry->DtcIndex != DEM_DTC_INDEX_NONE) &&
                ((entry->DtcIndex >= Dem_Cfg->NumDtcs) || (c >= Dem_Cfg->MaxNumberEventEntryPrimary))) {
                Dem_FreeEntry(entry);
            }
            /* The two images are stored independently: keep the order stamp ahead of all entries. */
            if ((entry->DtcIndex != DEM_DTC_INDEX_NONE) && (entry->Sequence >= Dem_NvStatusData.NextSequence)) {
                Dem_NvStatusData.NextSequence = entry->Sequence + 1u;
                Dem_NvStatusDirty = TRUE;
            }
        }

        /* Volatile data */
        for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
            Dem_NvEventType* nv = &Dem_NvStatusData.Events[i];

            Dem_EventRam[i].DebounceCounter = 0;
            Dem_EventRam[i].MaxFdcThisCycle = 0;
            Dem_EventRam[i].Flags           = 0u;
            if (!Dem_Cfg->StatusBitStorageTestFailed) {
                nv->UdsStatus &= (Dem_UdsStatusByteType)~DEM_UDS_STATUS_TF;
            }
            nv->UdsStatus = Dem_ApplyWir(nv->UdsStatus, i);
            Dem_EventRam[i].MonitorStatus = DEM_MONITOR_STATUS_TNCTOC;
            if ((nv->UdsStatus & DEM_UDS_STATUS_TF) != 0u) {
                Dem_EventRam[i].MonitorStatus |= DEM_MONITOR_STATUS_TF;
            }
        }
        (void)memset(Dem_Clients, 0, sizeof(Dem_Clients));
        for (c = 0u; c < DEM_MAX_NUMBER_OF_CLIENTS; c++) {
            Dem_Clients[c].RecordUpdateDisabledDtc = DEM_DTC_INDEX_NONE;
        }
        Dem_EnableConditions  = Dem_Cfg->EnableConditionInitMask & Dem_BitMask(Dem_Cfg->NumEnableConditions);
        Dem_StorageConditions = Dem_Cfg->StorageConditionInitMask & Dem_BitMask(Dem_Cfg->NumStorageConditions);
        Dem_CycleStartedMask  = 0u;

        Dem_State = DEM_STATE_INIT;

        for (c = 0u; c < Dem_Cfg->NumOperationCycles; c++) {
            if ((Dem_Cfg->OperationCycleAutostartMask & ((uint32)1u << c)) != 0u) {
                Dem_DoRestartCycle(c);
            }
        }

        /* Replay the BSW reports received since Dem_PreInit(). */
        for (c = 0u; c < Dem_PreInitQueueCount; c++) {
            if (Dem_EventIdValid(Dem_PreInitQueue[c].EventId)) {
                (void)Dem_ReportInternal(Dem_PreInitQueue[c].EventId, Dem_PreInitQueue[c].EventStatus);
            }
        }
        Dem_PreInitQueueCount = 0u;

        Dem_NvFlushDirty();

#if (DEM_TRIGGER_FIM_REPORTS == STD_ON)
        FiM_DemInit();
#endif
    }
}

void Dem_Shutdown(void)
{
    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_SHUTDOWN, DEM_E_UNINIT);
    } else {
        /* Everything is written by NvM_WriteAll() during shutdown.  A block with a
         * pending job cannot be marked now: its flag stays set and the mark follows
         * from Dem_NvM_JobFinished() or Dem_MainFunction().                       */
        Dem_NvStatusDirty = TRUE;
        Dem_NvMemoryDirty = TRUE;
        Dem_NvFlushDirty();
        Dem_NvStatusWritePending = FALSE;
        Dem_NvMemoryWritePending = FALSE;
        Dem_State = DEM_STATE_SHUTDOWN;
    }
}

#if (DEM_NVM_SUPPORT == STD_ON)
Std_ReturnType Dem_NvM_JobFinished(NvM_BlockRequestType BlockRequest, NvM_RequestResultType JobResult)
{
    (void)BlockRequest;
    (void)JobResult;
    if ((Dem_State == DEM_STATE_INIT) || (Dem_State == DEM_STATE_SHUTDOWN)) {
        Dem_NvFlushDirty();         /* the block is idle now: set a mark that had to wait */
    }
    return E_OK;
}
#endif

void Dem_MainFunction(void)
{
    if (Dem_State == DEM_STATE_SHUTDOWN) {
        /* A block that was busy during Dem_Shutdown() still has to be marked for NvM_WriteAll(). */
        Dem_NvFlushDirty();
    } else if (Dem_State != DEM_STATE_INIT) {
        /* nothing to do */
    } else {
#if (DEM_NVM_SUPPORT == STD_ON)
        if (Dem_NvMemoryWritePending) {
            if ((Dem_Cfg->NvPrimaryMemoryBlockId == DEM_NVM_BLOCK_NONE) ||
                ((Dem_NvBlockIdle(Dem_Cfg->NvPrimaryMemoryBlockId) == TRUE) &&
                 (NvM_WriteBlock(Dem_Cfg->NvPrimaryMemoryBlockId, NULL_PTR) == E_OK))) {
                Dem_NvMemoryWritePending = FALSE;
            }
        }
        if (Dem_NvStatusWritePending) {
            if ((Dem_Cfg->NvStatusBlockId == DEM_NVM_BLOCK_NONE) ||
                ((Dem_NvBlockIdle(Dem_Cfg->NvStatusBlockId) == TRUE) &&
                 (NvM_WriteBlock(Dem_Cfg->NvStatusBlockId, NULL_PTR) == E_OK))) {
                Dem_NvStatusWritePending = FALSE;
            }
        }
#else
        Dem_NvMemoryWritePending = FALSE;
        Dem_NvStatusWritePending = FALSE;
#endif
        Dem_NvFlushDirty();
    }
}

void Dem_GetVersionInfo(Std_VersionInfoType* versioninfo)
{
    if (versioninfo == NULL_PTR) {
        DEM_DET(DEM_SID_GETVERSIONINFO, DEM_E_PARAM_POINTER);
    } else {
        versioninfo->vendorID         = DEM_VENDOR_ID;
        versioninfo->moduleID         = DEM_MODULE_ID;
        versioninfo->sw_major_version = DEM_SW_MAJOR_VERSION;
        versioninfo->sw_minor_version = DEM_SW_MINOR_VERSION;
        versioninfo->sw_patch_version = DEM_SW_PATCH_VERSION;
    }
}

/* ------------------------------------------------------------------------- */
/* Monitor interface                                                          */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus)
{
    Std_ReturnType retVal;
    Std_ReturnType result;

    if (Dem_State == DEM_STATE_PREINIT) {
        /* BSW error buffer: the reports are processed in Dem_Init(). */
        Std_ReturnType queued = E_NOT_OK;

        SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
        if ((Dem_PreInitQueueCount < DEM_BSW_ERROR_BUFFER_SIZE) && (EventId != DEM_EVENT_ID_INVALID) &&
            (EventStatus <= DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED)) {
            Dem_PreInitQueue[Dem_PreInitQueueCount].EventId     = EventId;
            Dem_PreInitQueue[Dem_PreInitQueueCount].EventStatus = EventStatus;
            Dem_PreInitQueueCount++;
            queued = E_OK;
        }
        SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();
        retVal = queued;
    } else if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_SETEVENTSTATUS, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (!Dem_EventIdValid(EventId)) {
        DEM_DET(DEM_SID_SETEVENTSTATUS, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else if (EventStatus > DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED) {
        DEM_DET(DEM_SID_SETEVENTSTATUS, DEM_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else {
        result = Dem_ReportInternal(EventId, EventStatus);
        Dem_NvFlushDirty();
        retVal = result;
    }

    return retVal;
}

Std_ReturnType Dem_ResetEventStatus(Dem_EventIdType EventId)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_RESETEVENTSTATUS)) {
        retVal = E_NOT_OK;
    } else {
        uint16 evIdx;
        uint16 dtcIdx;

        evIdx  = (uint16)(EventId - 1u);
        dtcIdx = Dem_Cfg->Events[evIdx].DtcIndex;

        /* Only allowed while the event has not been tested in this operation cycle. */
        if ((Dem_NvStatusData.Events[evIdx].UdsStatus & DEM_UDS_STATUS_TNCTOC) == 0u) {
            retVal = E_NOT_OK;
        } else {
            Dem_UdsStatusByteType oldStatus;
            Dem_UdsStatusByteType newStatus;
            Dem_UdsStatusByteType dtcOld = 0u;
            Dem_MonitorStatusType monOld;

            SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                dtcOld = Dem_CalcDtcStatus(dtcIdx);
            }
            oldStatus = Dem_NvStatusData.Events[evIdx].UdsStatus;
            newStatus = (Dem_UdsStatusByteType)(oldStatus & (Dem_UdsStatusByteType)~DEM_UDS_STATUS_TF);
            monOld    = Dem_EventRam[evIdx].MonitorStatus;
            Dem_NvStatusData.Events[evIdx].UdsStatus = newStatus;
            Dem_EventRam[evIdx].DebounceCounter      = 0;
            Dem_EventRam[evIdx].MonitorStatus       &= (Dem_MonitorStatusType)~DEM_MONITOR_STATUS_TF;
            Dem_NvStatusDirty = TRUE;
            SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

            if (monOld != Dem_EventRam[evIdx].MonitorStatus) {
                Dem_NotifyMonitorStatus(evIdx);
            }
            Dem_NotifyEventStatus(evIdx, oldStatus, newStatus);
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                Dem_NotifyDtcStatus(dtcIdx, dtcOld, Dem_CalcDtcStatus(dtcIdx));
            }
            Dem_NvFlushDirty();
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_ResetEventDebounceStatus(Dem_EventIdType EventId,
                                            Dem_DebounceResetStatusType DebounceResetStatus)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_RESETEVENTDEBOUNCESTATUS)) {
        retVal = E_NOT_OK;
    } else if (DebounceResetStatus > DEM_DEBOUNCE_STATUS_RESET) {
        DEM_DET(DEM_SID_RESETEVENTDEBOUNCESTATUS, DEM_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else if (Dem_Cfg->Events[EventId - 1u].DebounceAlgorithm != DEM_DEBOUNCE_COUNTER_BASED) {
        retVal = E_NOT_OK;
    } else {
        if (DebounceResetStatus == DEM_DEBOUNCE_STATUS_RESET) {
            Dem_EventRam[EventId - 1u].DebounceCounter = 0;
        }
        /* DEM_DEBOUNCE_STATUS_FREEZE: a counter does not advance without reports. */
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetEventUdsStatus(Dem_EventIdType EventId, Dem_UdsStatusByteType* UDSStatusByte)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_GETEVENTUDSSTATUS)) {
        retVal = E_NOT_OK;
    } else if (UDSStatusByte == NULL_PTR) {
        DEM_DET(DEM_SID_GETEVENTUDSSTATUS, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *UDSStatusByte = Dem_NvStatusData.Events[EventId - 1u].UdsStatus;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetMonitorStatus(Dem_EventIdType EventID, Dem_MonitorStatusType* MonitorStatus)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventID, DEM_SID_GETMONITORSTATUS)) {
        retVal = E_NOT_OK;
    } else if (MonitorStatus == NULL_PTR) {
        DEM_DET(DEM_SID_GETMONITORSTATUS, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *MonitorStatus = Dem_EventRam[EventID - 1u].MonitorStatus;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetEventFailed(Dem_EventIdType EventId, boolean* EventFailed)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_GETEVENTFAILED)) {
        retVal = E_NOT_OK;
    } else if (EventFailed == NULL_PTR) {
        DEM_DET(DEM_SID_GETEVENTFAILED, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *EventFailed = (boolean)((Dem_NvStatusData.Events[EventId - 1u].UdsStatus & DEM_UDS_STATUS_TF) != 0u);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetEventTested(Dem_EventIdType EventId, boolean* EventTested)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_GETEVENTTESTED)) {
        retVal = E_NOT_OK;
    } else if (EventTested == NULL_PTR) {
        DEM_DET(DEM_SID_GETEVENTTESTED, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *EventTested = (boolean)((Dem_NvStatusData.Events[EventId - 1u].UdsStatus & DEM_UDS_STATUS_TNCTOC) == 0u);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetDebouncingOfEvent(Dem_EventIdType EventId, Dem_DebouncingStateType* DebouncingState)
{
    Std_ReturnType retVal;
    const Dem_EventCfgType* ev;
    Dem_DebouncingStateType state = 0u;
    sint16 counter;

    if (!Dem_EventUsable(EventId, DEM_SID_GETDEBOUNCINGOFEVENT)) {
        retVal = E_NOT_OK;
    } else if (DebouncingState == NULL_PTR) {
        DEM_DET(DEM_SID_GETDEBOUNCINGOFEVENT, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        ev = &Dem_Cfg->Events[EventId - 1u];
        if (ev->DebounceAlgorithm != DEM_DEBOUNCE_COUNTER_BASED) {
            retVal = E_NOT_OK;
        } else {
            counter = Dem_EventRam[EventId - 1u].DebounceCounter;
            if (counter >= ev->DebounceCounter->FailedThreshold) {
                state = DEM_FINALLY_DEFECTIVE | DEM_TEST_COMPLETE;
            } else if (counter > 0) {
                state = DEM_TEMPORARILY_DEFECTIVE;
            } else if (counter <= ev->DebounceCounter->PassedThreshold) {
                state = DEM_TEST_COMPLETE;
            } else if (counter < 0) {
                state = DEM_TEMPORARILY_HEALED;
            } else {
                /* counter is zero: nothing reported yet */
            }
            *DebouncingState = state;
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetDTCOfEvent(Dem_EventIdType EventId, Dem_DTCFormatType DTCFormat, uint32* DTCOfEvent)
{
    Std_ReturnType retVal;
    uint16 dtcIdx;

    if (!Dem_EventUsable(EventId, DEM_SID_GETDTCOFEVENT)) {
        retVal = E_NOT_OK;
    } else if (DTCOfEvent == NULL_PTR) {
        DEM_DET(DEM_SID_GETDTCOFEVENT, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_Cfg->Events[EventId - 1u].DtcIndex;
        if ((dtcIdx == DEM_DTC_INDEX_NONE) || (DTCFormat != DEM_DTC_FORMAT_UDS)) {
            retVal = DEM_E_NO_DTC_AVAILABLE;
        } else {
            *DTCOfEvent = Dem_Cfg->Dtcs[dtcIdx].UdsDtc;
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetFaultDetectionCounter(Dem_EventIdType EventId, sint8* FaultDetectionCounter)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_GETFAULTDETECTIONCOUNTER)) {
        retVal = E_NOT_OK;
    } else if (FaultDetectionCounter == NULL_PTR) {
        DEM_DET(DEM_SID_GETFAULTDETECTIONCOUNTER, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        retVal = Dem_CalcFdc((uint16)(EventId - 1u), FaultDetectionCounter);
    }

    return retVal;
}

Std_ReturnType Dem_SetEventAvailable(Dem_EventIdType EventId, boolean AvailableStatus)
{
    Std_ReturnType retVal;
    uint16 evIdx;
    uint16 dtcIdx;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_SETEVENTAVAILABLE, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (!Dem_EventIdValid(EventId)) {
        DEM_DET(DEM_SID_SETEVENTAVAILABLE, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else {
        evIdx  = (uint16)(EventId - 1u);
        dtcIdx = Dem_Cfg->Events[evIdx].DtcIndex;
        if (AvailableStatus) {
            Dem_EventRam[evIdx].Flags &= (uint8)~DEM_RAM_FLAG_UNAVAILABLE;
            retVal = E_OK;
        } else {
            /* An event with stored information cannot be made unavailable. */
            if (((Dem_NvStatusData.Events[evIdx].UdsStatus &
                  (DEM_UDS_STATUS_TF | DEM_UDS_STATUS_PDTC | DEM_UDS_STATUS_CDTC | DEM_UDS_STATUS_WIR)) != 0u) ||
                ((dtcIdx != DEM_DTC_INDEX_NONE) && (Dem_FindEntry(dtcIdx) != NULL_PTR))) {
                retVal = E_NOT_OK;
            } else {
                Dem_EventRam[evIdx].Flags |= DEM_RAM_FLAG_UNAVAILABLE;
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetEventAvailable(Dem_EventIdType EventId, boolean* AvailableStatus)
{
    Std_ReturnType retVal;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_GETEVENTAVAILABLE, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (!Dem_EventIdValid(EventId)) {
        DEM_DET(DEM_SID_GETEVENTAVAILABLE, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else if (AvailableStatus == NULL_PTR) {
        DEM_DET(DEM_SID_GETEVENTAVAILABLE, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        *AvailableStatus = (boolean)((Dem_EventRam[EventId - 1u].Flags & DEM_RAM_FLAG_UNAVAILABLE) == 0u);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_SetWIRStatus(Dem_EventIdType EventId, boolean WIRStatus)
{
    Std_ReturnType retVal;

    if (!Dem_EventUsable(EventId, DEM_SID_SETWIRSTATUS)) {
        retVal = E_NOT_OK;
    } else {
        uint16 evIdx;
        uint16 dtcIdx;

        evIdx  = (uint16)(EventId - 1u);
        dtcIdx = Dem_Cfg->Events[evIdx].DtcIndex;
        if ((dtcIdx != DEM_DTC_INDEX_NONE) && Dem_DtcSettingDisabled()) {
            retVal = E_NOT_OK;
        } else {
            Dem_UdsStatusByteType oldStatus;
            Dem_UdsStatusByteType newStatus;
            Dem_UdsStatusByteType dtcOld = 0u;

            SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                dtcOld = Dem_CalcDtcStatus(dtcIdx);
            }
            if (WIRStatus) {
                Dem_EventRam[evIdx].Flags |= DEM_RAM_FLAG_USER_WIR;
            } else {
                Dem_EventRam[evIdx].Flags &= (uint8)~DEM_RAM_FLAG_USER_WIR;
            }
            oldStatus = Dem_NvStatusData.Events[evIdx].UdsStatus;
            newStatus = Dem_ApplyWir(oldStatus, evIdx);
            Dem_NvStatusData.Events[evIdx].UdsStatus = newStatus;
            SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

            Dem_NotifyEventStatus(evIdx, oldStatus, newStatus);
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                Dem_NotifyDtcStatus(dtcIdx, dtcOld, Dem_CalcDtcStatus(dtcIdx));
            }
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetIndicatorStatus(uint8 IndicatorId, Dem_IndicatorStatusType* IndicatorStatus)
{
    Std_ReturnType retVal;
    Dem_IndicatorStatusType status = DEM_INDICATOR_OFF;
    uint16 i;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_GETINDICATORSTATUS, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (IndicatorId >= Dem_Cfg->NumIndicators) {
        DEM_DET(DEM_SID_GETINDICATORSTATUS, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else if (IndicatorStatus == NULL_PTR) {
        DEM_DET(DEM_SID_GETINDICATORSTATUS, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
            const Dem_EventCfgType* ev = &Dem_Cfg->Events[i];

            if ((ev->IndicatorId == IndicatorId) &&
                ((Dem_NvStatusData.Events[i].Flags & DEM_NV_FLAG_WIR_INDICATOR) != 0u)) {
                if (status == DEM_INDICATOR_OFF) {
                    status = ev->IndicatorBehaviour;
                } else if (status != ev->IndicatorBehaviour) {
                    status = DEM_INDICATOR_BLINK_CONT;
                } else {
                    /* same behaviour requested again */
                }
            }
        }
        *IndicatorStatus = status;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetEventFreezeFrameDataEx(Dem_EventIdType EventId, uint8 RecordNumber, uint16 DataId,
                                             uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dem_DtcCfgType*  dtc;
    const Dem_NvEntryType* entry;
    uint16 dtcIdx;
    uint16 raw = 0u;
    uint8  recIdx = 0xFFu;
    uint8  i;

    if (!Dem_EventUsable(EventId, DEM_SID_GETEVENTFREEZEFRAMEDATAEX)) {
        retVal = E_NOT_OK;
    } else if ((DestBuffer == NULL_PTR) || (BufSize == NULL_PTR)) {
        DEM_DET(DEM_SID_GETEVENTFREEZEFRAMEDATAEX, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_Cfg->Events[EventId - 1u].DtcIndex;
        if (dtcIdx == DEM_DTC_INDEX_NONE) {
            retVal = DEM_NO_SUCH_ELEMENT;
        } else {
            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);
            if ((entry == NULL_PTR) || (dtc->FreezeFrameClass == NULL_PTR)) {
                retVal = DEM_NO_SUCH_ELEMENT;
            } else {
                /* 0xFF selects the most recently configured record that is stored. */
                for (i = 0u; i < dtc->NumFreezeFrameRecords; i++) {
                    if (((entry->FfStoredMask & (uint8)(1u << i)) != 0u) &&
                        ((RecordNumber == DEM_RECORD_NUMBER_ALL) || (dtc->FreezeFrameRecords[i].RecordNumber == RecordNumber))) {
                        recIdx = i;
                    }
                }
                if (recIdx == 0xFFu) {
                    retVal = DEM_NO_SUCH_ELEMENT;
                } else {
                    for (i = 0u; (retDone == FALSE) && (i < dtc->FreezeFrameClass->NumDids); i++) {
                        const Dem_DidCfgType* did  = &dtc->FreezeFrameClass->Dids[i];
                        uint16                size = Dem_ElementsSize(did->Elements, did->NumElements);

                        if (did->Did == DataId) {
                            if (*BufSize < size) {
                                retVal = DEM_BUFFER_TOO_SMALL;
                                retDone = TRUE;
                            } else {
                                *BufSize = Dem_WriteElements(did->Elements, did->NumElements, &entry->FfData[recIdx][raw],
                                                             DestBuffer, dtcIdx, entry);
                                retVal = E_OK;
                                retDone = TRUE;
                            }
                        } else {
                            raw = (uint16)(raw + size);
                        }
                    }
                    if (retDone == FALSE) {
                        retVal = DEM_NO_SUCH_ELEMENT;
                    }
                }
            }
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetEventExtendedDataRecordEx(Dem_EventIdType EventId, uint8 RecordNumber,
                                                uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    const Dem_DtcCfgType*  dtc;
    const Dem_NvEntryType* entry;
    uint16 dtcIdx;
    uint8  i;

    if (!Dem_EventUsable(EventId, DEM_SID_GETEVENTEXTENDEDDATARECORDEX)) {
        retVal = E_NOT_OK;
    } else if ((DestBuffer == NULL_PTR) || (BufSize == NULL_PTR)) {
        DEM_DET(DEM_SID_GETEVENTEXTENDEDDATARECORDEX, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_Cfg->Events[EventId - 1u].DtcIndex;
        if (dtcIdx == DEM_DTC_INDEX_NONE) {
            retVal = DEM_NO_SUCH_ELEMENT;
        } else {
            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);
            for (i = 0u; (retDone == FALSE) && (i < dtc->NumExtendedDataRecords); i++) {
                const Dem_ExtendedDataRecordCfgType* rec = &dtc->ExtendedDataRecords[i];

                if (rec->RecordNumber == RecordNumber) {
                    uint16 size = Dem_ElementsSize(rec->Elements, rec->NumElements);

                    if ((entry == NULL_PTR) || ((entry->EdStoredMask & (uint8)(1u << i)) == 0u)) {
                        retVal = DEM_NO_SUCH_ELEMENT;
                        retDone = TRUE;
                    } else if (*BufSize < size) {
                        retVal = DEM_BUFFER_TOO_SMALL;
                        retDone = TRUE;
                    } else {
                        *BufSize = Dem_WriteElements(rec->Elements, rec->NumElements, entry->EdData[i], DestBuffer,
                                                     dtcIdx, entry);
                        retVal = E_OK;
                        retDone = TRUE;
                    }
                }
            }
            if (retDone == FALSE) {
                retVal = DEM_NO_SUCH_ELEMENT;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Cycles and conditions                                                      */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_RestartOperationCycle(uint8 OperationCycleId)
{
    Std_ReturnType retVal;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(DEM_SID_RESTARTOPERATIONCYCLE, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (OperationCycleId >= Dem_Cfg->NumOperationCycles) {
        DEM_DET(DEM_SID_RESTARTOPERATIONCYCLE, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else {
        Dem_DoRestartCycle(OperationCycleId);
        Dem_NvFlushDirty();
        retVal = E_OK;
    }

    return retVal;
}

static Std_ReturnType Dem_SetCondition(uint32* conditions, uint8 count, uint8 id, boolean fulfilled,
                                       boolean isEnableCondition, uint8 sid)
{
    Std_ReturnType retVal;
    uint32 oldMask;
    uint32 newMask;
    uint16 i;

    if (Dem_State != DEM_STATE_INIT) {
        DEM_DET(sid, DEM_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (id >= count) {
        DEM_DET(sid, DEM_E_WRONG_CONFIGURATION);
        retVal = E_NOT_OK;
    } else {
        (void)sid;

        SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
        oldMask = *conditions;
        newMask = fulfilled ? (oldMask | ((uint32)1u << id)) : (oldMask & ~((uint32)1u << id));
        *conditions = newMask;
        SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

        for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
            const Dem_EventCfgType* ev   = &Dem_Cfg->Events[i];
            uint32                  need = isEnableCondition ? ev->EnableConditionMask : ev->StorageConditionMask;

            if ((need & ((uint32)1u << id)) == 0u) {
                continue;
            }
            if (fulfilled && ((oldMask & need) != need) && ((newMask & need) == need)) {
                Dem_NotifyInitMonitor(i, isEnableCondition ? DEM_INIT_MONITOR_REENABLED
                                                           : DEM_INIT_MONITOR_STORAGE_REENABLED);
            }
            if ((!fulfilled) && isEnableCondition && (ev->DebounceAlgorithm == DEM_DEBOUNCE_COUNTER_BASED) &&
                (ev->DebounceCounter->Behavior == DEM_DEBOUNCE_RESET)) {
                Dem_EventRam[i].DebounceCounter = 0;
            }
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_SetEnableCondition(uint8 EnableConditionID, boolean ConditionFulfilled)
{
    return Dem_SetCondition(&Dem_EnableConditions, (Dem_State == DEM_STATE_INIT) ? Dem_Cfg->NumEnableConditions : 0u,
                            EnableConditionID, ConditionFulfilled, TRUE, DEM_SID_SETENABLECONDITION);
}

Std_ReturnType Dem_SetStorageCondition(uint8 StorageConditionID, boolean ConditionFulfilled)
{
    return Dem_SetCondition(&Dem_StorageConditions,
                            (Dem_State == DEM_STATE_INIT) ? Dem_Cfg->NumStorageConditions : 0u,
                            StorageConditionID, ConditionFulfilled, FALSE, DEM_SID_SETSTORAGECONDITION);
}

/* ------------------------------------------------------------------------- */
/* Client interface: DTC selection and clearing                               */
/* ------------------------------------------------------------------------- */
/** Resolves the selection of the client into a DTC index (DEM_DTC_INDEX_NONE = all DTCs). */
static Std_ReturnType Dem_ResolveSelection(const Dem_ClientType* client, boolean allowGroup, uint16* dtcIdx)
{
    Std_ReturnType retVal;

    if (client->SelOrigin != DEM_DTC_ORIGIN_PRIMARY_MEMORY) {
        retVal = DEM_WRONG_DTCORIGIN;
    } else if (client->SelFormat != DEM_DTC_FORMAT_UDS) {
        retVal = DEM_WRONG_DTC;
    } else if (client->SelDtc == DEM_DTC_GROUP_ALL_DTCS) {
        *dtcIdx = DEM_DTC_INDEX_NONE;
        retVal = allowGroup ? E_OK : DEM_WRONG_DTC;
    } else {
        *dtcIdx = Dem_FindDtc(client->SelDtc);
        retVal = (*dtcIdx == DEM_DTC_INDEX_NONE) ? DEM_WRONG_DTC : E_OK;
    }

    return retVal;
}

/** Common entry checks of the APIs that work on the DTC selected by Dem_SelectDTC(). */
static Std_ReturnType Dem_SelectedDtc(uint8 ClientId, uint8 sid, boolean allowGroup, Dem_ClientType** client,
                                      uint16* dtcIdx)
{
    Std_ReturnType retVal;
    *client = Dem_GetClient(ClientId, sid);
    if (*client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (!(*client)->SelValid) {
        DEM_DET(sid, DEM_E_WRONG_CONDITION);
        retVal = E_NOT_OK;
    } else {
        retVal = Dem_ResolveSelection(*client, allowGroup, dtcIdx);
    }

    return retVal;
}

Std_ReturnType Dem_SelectDTC(uint8 ClientId, uint32 DTC, Dem_DTCFormatType DTCFormat,
                             Dem_DTCOriginType DTCOrigin)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, DEM_SID_SELECTDTC);

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        client->SelValid   = TRUE;
        client->SelDtc     = DTC;
        client->SelFormat  = DTCFormat;
        client->SelOrigin  = DTCOrigin;
        client->FfSelValid = FALSE;
        client->EdSelValid = FALSE;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetDTCSelectionResult(uint8 ClientId)
{
    Dem_ClientType* client;
    uint16 dtcIdx;

    return Dem_SelectedDtc(ClientId, DEM_SID_GETDTCSELECTIONRESULT, TRUE, &client, &dtcIdx);
}

Std_ReturnType Dem_GetDTCSelectionResultForClearDTC(uint8 ClientId)
{
    Dem_ClientType* client;
    uint16 dtcIdx;

    return Dem_SelectedDtc(ClientId, DEM_SID_GETDTCSELECTIONRESULTFORCLEARDTC, TRUE, &client, &dtcIdx);
}

/** Clears one event; returns FALSE if the application vetoed the clearing. */
static boolean Dem_ClearEvent(uint16 evIdx)
{
    boolean retVal;
    const Dem_EventCfgType* ev = &Dem_Cfg->Events[evIdx];
    Dem_NvEventType*        nv = &Dem_NvStatusData.Events[evIdx];
    boolean allowed = TRUE;

    if (ev->ClearAllowedFnc != NULL_PTR) {
        boolean answer = TRUE;

        if ((ev->ClearAllowedFnc(&answer) == E_OK) && (!answer)) {
            allowed = FALSE;
        }
    }
    if (!allowed) {
        retVal = FALSE;
    } else {
        Dem_UdsStatusByteType oldStatus;
        Dem_UdsStatusByteType newStatus;
        Dem_MonitorStatusType monOld;

        SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
        oldStatus = nv->UdsStatus;
        monOld    = Dem_EventRam[evIdx].MonitorStatus;
        nv->FailureCounter          = 0u;
        nv->IndicatorFailureCounter = 0u;
        nv->IndicatorHealingCounter = 0u;
        nv->MaxFdcSinceLastClear    = 0;
        nv->Flags                   = 0u;
        newStatus     = Dem_ApplyWir(DEM_STATUS_AFTER_CLEAR, evIdx);
        nv->UdsStatus = newStatus;
        Dem_EventRam[evIdx].DebounceCounter = 0;
        Dem_EventRam[evIdx].MaxFdcThisCycle = 0;
        Dem_EventRam[evIdx].MonitorStatus   = DEM_MONITOR_STATUS_TNCTOC;
        Dem_NvStatusDirty = TRUE;
        SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();

        if (monOld != Dem_EventRam[evIdx].MonitorStatus) {
            Dem_NotifyMonitorStatus(evIdx);
        }
        Dem_NotifyEventStatus(evIdx, oldStatus, newStatus);
        Dem_NotifyInitMonitor(evIdx, DEM_INIT_MONITOR_CLEAR);
        retVal = TRUE;
    }

    return retVal;
}

static void Dem_ClearDtcByIndex(uint16 dtcIdx)
{
    Dem_UdsStatusByteType dtcOld     = Dem_CalcDtcStatus(dtcIdx);
    boolean               allCleared = TRUE;
    uint16 ev;

    for (ev = Dem_DtcFirstEvent[dtcIdx]; ev != DEM_EVENT_INDEX_NONE; ev = Dem_EventRam[ev].NextSameDtc) {
        if (!Dem_ClearEvent(ev)) {
            allCleared = FALSE;
        }
    }
    if (allCleared) {
        Dem_NvEntryType* entry;

        SchM_Enter_Dem_DEM_EXCLUSIVE_AREA_0();
        entry = Dem_FindEntry(dtcIdx);
        if (entry != NULL_PTR) {
            Dem_FreeEntry(entry);
        }
        SchM_Exit_Dem_DEM_EXCLUSIVE_AREA_0();
    }
    Dem_NotifyDtcStatus(dtcIdx, dtcOld, Dem_CalcDtcStatus(dtcIdx));
}

Std_ReturnType Dem_ClearDTC(uint8 ClientId)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;
    Std_ReturnType  result = Dem_SelectedDtc(ClientId, DEM_SID_CLEARDTC, TRUE, &client, &dtcIdx);

    if (result != E_OK) {
        retVal = result;
    } else {
        uint16 i;

        /* Data that another client is reading must not disappear underneath it. */
        for (i = 0u; (retDone == FALSE) && (i < Dem_Cfg->NumDtcs); i++) {
            if (((dtcIdx == DEM_DTC_INDEX_NONE) || (dtcIdx == i)) && Dem_RecordUpdateDisabled(i, client)) {
                retVal = DEM_CLEAR_BUSY;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            if (Dem_Cfg->ClearDtcNotificationStartFnc != NULL_PTR) {
                (void)Dem_Cfg->ClearDtcNotificationStartFnc(client->SelDtc, client->SelFormat, client->SelOrigin);
            }
            if (dtcIdx != DEM_DTC_INDEX_NONE) {
                Dem_ClearDtcByIndex(dtcIdx);
            } else {
                for (i = 0u; i < Dem_Cfg->NumDtcs; i++) {
                    Dem_ClearDtcByIndex(i);
                }
                for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
                    if (Dem_Cfg->Events[i].DtcIndex == DEM_DTC_INDEX_NONE) {
                        (void)Dem_ClearEvent(i);
                    }
                }
                Dem_NvStatusData.OverflowPrimary = 0u;
                Dem_NvStatusDirty = TRUE;
            }
            if (Dem_Cfg->ClearDtcNotificationFinishFnc != NULL_PTR) {
                (void)Dem_Cfg->ClearDtcNotificationFinishFnc(client->SelDtc, client->SelFormat, client->SelOrigin);
            }

            Dem_NvRequestImmediateWrite();
            Dem_NvFlushDirty();
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Client interface: DTC status information                                   */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_GetStatusOfDTC(uint8 ClientId, uint8* DTCStatus)
{
    Std_ReturnType retVal;
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;

    if (DTCStatus == NULL_PTR) {
        DEM_DET(DEM_SID_GETSTATUSOFDTC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_SelectedDtc(ClientId, DEM_SID_GETSTATUSOFDTC, FALSE, &client, &dtcIdx);
        if (result == E_OK) {
            *DTCStatus = (uint8)(Dem_CalcDtcStatus(dtcIdx) & Dem_Cfg->DtcStatusAvailabilityMask);
        }
        retVal = result;
    }

    return retVal;
}

Std_ReturnType Dem_GetSeverityOfDTC(Dem_DTCSeverityType* DTCSeverity, uint8 ClientId)
{
    Std_ReturnType retVal;
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;

    if (DTCSeverity == NULL_PTR) {
        DEM_DET(DEM_SID_GETSEVERITYOFDTC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_SelectedDtc(ClientId, DEM_SID_GETSEVERITYOFDTC, FALSE, &client, &dtcIdx);
        if (result == E_OK) {
            *DTCSeverity = Dem_Cfg->Dtcs[dtcIdx].Severity;
        }
        retVal = result;
    }

    return retVal;
}

Std_ReturnType Dem_GetFunctionalUnitOfDTC(uint8 ClientId, uint8* DTCFunctionalUnit)
{
    Std_ReturnType retVal;
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;

    if (DTCFunctionalUnit == NULL_PTR) {
        DEM_DET(DEM_SID_GETFUNCTIONALUNITOFDTC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_SelectedDtc(ClientId, DEM_SID_GETFUNCTIONALUNITOFDTC, FALSE, &client, &dtcIdx);
        if (result == E_OK) {
            *DTCFunctionalUnit = Dem_Cfg->Dtcs[dtcIdx].FunctionalUnit;
        }
        retVal = result;
    }

    return retVal;
}

Std_ReturnType Dem_GetDTCStatusAvailabilityMask(uint8 ClientId, Dem_UdsStatusByteType* DTCStatusMask,
                                                Dem_DTCOriginType DTCOrigin)
{
    Std_ReturnType retVal;

    if (Dem_GetClient(ClientId, DEM_SID_GETDTCSTATUSAVAILABILITYMASK) == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (DTCStatusMask == NULL_PTR) {
        DEM_DET(DEM_SID_GETDTCSTATUSAVAILABILITYMASK, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (DTCOrigin != DEM_DTC_ORIGIN_PRIMARY_MEMORY) {
        retVal = E_NOT_OK;
    } else {
        *DTCStatusMask = Dem_Cfg->DtcStatusAvailabilityMask;
        retVal = E_OK;
    }

    return retVal;
}

Dem_DTCTranslationFormatType Dem_GetTranslationType(uint8 ClientId)
{
    Dem_DTCTranslationFormatType retVal;

    if (Dem_GetClient(ClientId, DEM_SID_GETTRANSLATIONTYPE) == NULL_PTR) {
        retVal = DEM_DTC_TRANSLATION_ISO14229_1;
    } else {
        retVal = Dem_Cfg->TypeOfDtcSupported;
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Client interface: DTC filter                                               */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_SetDTCFilter(uint8 ClientId, uint8 DTCStatusMask, Dem_DTCFormatType DTCFormat,
                                Dem_DTCOriginType DTCOrigin, boolean FilterWithSeverity,
                                Dem_DTCSeverityType DTCSeverityMask, boolean FilterForFaultDetectionCounter)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, DEM_SID_SETDTCFILTER);

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if ((DTCFormat != DEM_DTC_FORMAT_UDS) || (DTCOrigin != DEM_DTC_ORIGIN_PRIMARY_MEMORY)) {
        client->FilterValid = FALSE;
        retVal = E_NOT_OK;
    } else {
        client->FilterValid        = TRUE;
        client->FilterMask         = DTCStatusMask;
        client->FilterSeverity     = FilterWithSeverity;
        client->FilterSeverityMask = DTCSeverityMask;
        client->FilterFdc          = FilterForFaultDetectionCounter;
        client->FilterPhase        = 0u;
        client->FilterNext         = 0u;
        client->FilterLastSequence = 0xFFFFFFFFu;
        /* Pending / confirmed only: report in chronological order, newest first. */
        client->FilterChrono = (boolean)((DTCStatusMask != 0u) &&
                                         ((DTCStatusMask & (uint8)~(DEM_UDS_STATUS_PDTC | DEM_UDS_STATUS_CDTC)) == 0u) &&
                                         Dem_Cfg->ResetConfirmedBitOnOverflow && (!FilterForFaultDetectionCounter));
        retVal = E_OK;
    }

    return retVal;
}

static boolean Dem_FilterMatches(const Dem_ClientType* client, uint16 dtcIdx)
{
    boolean retVal;
    boolean retDone = FALSE;
    Dem_UdsStatusByteType status = (Dem_UdsStatusByteType)(Dem_CalcDtcStatus(dtcIdx) &
                                                           Dem_Cfg->DtcStatusAvailabilityMask);

    if ((client->FilterMask != 0u) && ((status & client->FilterMask) == 0u)) {
        retVal = FALSE;
    } else if (client->FilterSeverity && ((Dem_Cfg->Dtcs[dtcIdx].Severity & client->FilterSeverityMask) == 0u)) {
        retVal = FALSE;
    } else {
        if (client->FilterFdc) {
            sint8 fdc = Dem_CalcDtcFdc(dtcIdx);

            if ((fdc < 1) || (fdc > 126)) {
                retVal = FALSE;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = TRUE;
        }
    }

    return retVal;
}

/** Advances the filter iterator; returns the next matching DTC index or DEM_DTC_INDEX_NONE. */
static uint16 Dem_FilterNext(Dem_ClientType* client)
{
    uint16 retVal;
    boolean retDone = FALSE;

    if (client->FilterChrono && (client->FilterPhase == 0u)) {
        const Dem_NvEntryType* best = NULL_PTR;
        uint8 i;

        for (i = 0u; i < Dem_Cfg->MaxNumberEventEntryPrimary; i++) {
            const Dem_NvEntryType* entry = &Dem_NvPrimaryMemory.Entries[i];

            if ((entry->DtcIndex != DEM_DTC_INDEX_NONE) && (entry->Sequence < client->FilterLastSequence) &&
                ((best == NULL_PTR) || (entry->Sequence > best->Sequence)) &&
                Dem_FilterMatches(client, entry->DtcIndex)) {
                best = entry;
            }
        }
        if (best != NULL_PTR) {
            client->FilterLastSequence = best->Sequence;
            retVal = best->DtcIndex;
            retDone = TRUE;
        } else {
            client->FilterPhase = 1u;
            client->FilterNext  = 0u;
        }
    }
    if (retDone == FALSE) {
        while ((retDone == FALSE) && (client->FilterNext < Dem_Cfg->NumDtcs)) {
            uint16 dtcIdx = client->FilterNext;

            client->FilterNext++;
            if (client->FilterChrono && (Dem_FindEntry(dtcIdx) != NULL_PTR)) {
                continue;       /* already reported in the chronological phase */
            }
            if (Dem_FilterMatches(client, dtcIdx)) {
                retVal = dtcIdx;
                retDone = TRUE;
            }
        }
        if (retDone == FALSE) {
            retVal = DEM_DTC_INDEX_NONE;
        }
    }

    return retVal;
}

static Dem_ClientType* Dem_GetFilterClient(uint8 ClientId, uint8 sid)
{
    Dem_ClientType* retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, sid);

    if ((client != NULL_PTR) && (!client->FilterValid)) {
        DEM_DET(sid, DEM_E_WRONG_CONDITION);
        retVal = NULL_PTR;
    } else {
        retVal = client;
    }

    return retVal;
}

Std_ReturnType Dem_GetNumberOfFilteredDTC(uint8 ClientId, uint16* NumberOfFilteredDTC)
{
    Std_ReturnType retVal;
    const Dem_ClientType* client = Dem_GetFilterClient(ClientId, DEM_SID_GETNUMBEROFFILTEREDDTC);
    uint16 count = 0u;
    uint16 i;

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (NumberOfFilteredDTC == NULL_PTR) {
        DEM_DET(DEM_SID_GETNUMBEROFFILTEREDDTC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        for (i = 0u; i < Dem_Cfg->NumDtcs; i++) {
            if (Dem_FilterMatches(client, i)) {
                count++;
            }
        }
        *NumberOfFilteredDTC = count;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetNextFilteredDTC(uint8 ClientId, uint32* DTC, uint8* DTCStatus)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetFilterClient(ClientId, DEM_SID_GETNEXTFILTEREDDTC);
    uint16 dtcIdx;

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if ((DTC == NULL_PTR) || (DTCStatus == NULL_PTR)) {
        DEM_DET(DEM_SID_GETNEXTFILTEREDDTC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_FilterNext(client);
        if (dtcIdx == DEM_DTC_INDEX_NONE) {
            retVal = DEM_NO_SUCH_ELEMENT;
        } else {
            *DTC       = Dem_Cfg->Dtcs[dtcIdx].UdsDtc;
            *DTCStatus = (uint8)(Dem_CalcDtcStatus(dtcIdx) & Dem_Cfg->DtcStatusAvailabilityMask);
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetNextFilteredDTCAndFDC(uint8 ClientId, uint32* DTC, sint8* DTCFaultDetectionCounter)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetFilterClient(ClientId, DEM_SID_GETNEXTFILTEREDDTCANDFDC);
    uint16 dtcIdx;

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if ((DTC == NULL_PTR) || (DTCFaultDetectionCounter == NULL_PTR)) {
        DEM_DET(DEM_SID_GETNEXTFILTEREDDTCANDFDC, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_FilterNext(client);
        if (dtcIdx == DEM_DTC_INDEX_NONE) {
            retVal = DEM_NO_SUCH_ELEMENT;
        } else {
            *DTC                      = Dem_Cfg->Dtcs[dtcIdx].UdsDtc;
            *DTCFaultDetectionCounter = Dem_CalcDtcFdc(dtcIdx);
            retVal = E_OK;
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetNextFilteredDTCAndSeverity(uint8 ClientId, uint32* DTC, uint8* DTCStatus,
                                                 Dem_DTCSeverityType* DTCSeverity, uint8* DTCFunctionalUnit)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetFilterClient(ClientId, DEM_SID_GETNEXTFILTEREDDTCANDSEVERITY);
    uint16 dtcIdx;

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if ((DTC == NULL_PTR) || (DTCStatus == NULL_PTR) || (DTCSeverity == NULL_PTR) ||
        (DTCFunctionalUnit == NULL_PTR)) {
        DEM_DET(DEM_SID_GETNEXTFILTEREDDTCANDSEVERITY, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        dtcIdx = Dem_FilterNext(client);
        if (dtcIdx == DEM_DTC_INDEX_NONE) {
            retVal = DEM_NO_SUCH_ELEMENT;
        } else {
            *DTC               = Dem_Cfg->Dtcs[dtcIdx].UdsDtc;
            *DTCStatus         = (uint8)(Dem_CalcDtcStatus(dtcIdx) & Dem_Cfg->DtcStatusAvailabilityMask);
            *DTCSeverity       = Dem_Cfg->Dtcs[dtcIdx].Severity;
            *DTCFunctionalUnit = Dem_Cfg->Dtcs[dtcIdx].FunctionalUnit;
            retVal = E_OK;
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Client interface: event related data                                       */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_DisableDTCRecordUpdate(uint8 ClientId)
{
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;
    Std_ReturnType  result = Dem_SelectedDtc(ClientId, DEM_SID_DISABLEDTCRECORDUPDATE, FALSE, &client, &dtcIdx);

    if (result == E_OK) {
        client->RecordUpdateDisabledDtc = dtcIdx;
    }
    return result;
}

Std_ReturnType Dem_EnableDTCRecordUpdate(uint8 ClientId)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, DEM_SID_ENABLEDTCRECORDUPDATE);

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        client->RecordUpdateDisabledDtc = DEM_DTC_INDEX_NONE;
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_SelectFreezeFrameData(uint8 ClientId, uint8 RecordNumber)
{
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;
    Std_ReturnType  result = Dem_SelectedDtc(ClientId, DEM_SID_SELECTFREEZEFRAMEDATA, FALSE, &client, &dtcIdx);

    if (result == E_OK) {
        client->FfSelValid  = TRUE;
        client->FfSelRecord = RecordNumber;
        client->FfSelNext   = 0u;
    }
    return result;
}

static boolean Dem_FfRecordSelected(const Dem_ClientType* client, const Dem_DtcCfgType* dtc, uint8 recIdx)
{
    return (boolean)((client->FfSelRecord == DEM_RECORD_NUMBER_ALL) ||
                     (dtc->FreezeFrameRecords[recIdx].RecordNumber == client->FfSelRecord));
}

static Std_ReturnType Dem_FfSelectionChecks(uint8 ClientId, uint8 sid, Dem_ClientType** client, uint16* dtcIdx)
{
    Std_ReturnType result = Dem_SelectedDtc(ClientId, sid, FALSE, client, dtcIdx);

    if ((result == E_OK) && (!(*client)->FfSelValid)) {
        DEM_DET(sid, DEM_E_WRONG_CONDITION);
        result = E_NOT_OK;
    }
    return result;
}

Std_ReturnType Dem_GetNextFreezeFrameData(uint8 ClientId, uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    Dem_ClientType*        client;
    uint16         dtcIdx = DEM_DTC_INDEX_NONE;

    if ((DestBuffer == NULL_PTR) || (BufSize == NULL_PTR)) {
        DEM_DET(DEM_SID_GETNEXTFREEZEFRAMEDATA, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_FfSelectionChecks(ClientId, DEM_SID_GETNEXTFREEZEFRAMEDATA, &client, &dtcIdx);
        if (result != E_OK) {
            retVal = result;
        } else {
            const Dem_DtcCfgType* dtc;
            const Dem_NvEntryType* entry;

            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);

            while ((retDone == FALSE) && (client->FfSelNext < dtc->NumFreezeFrameRecords)) {
                uint8   recIdx = client->FfSelNext;
                boolean stored = (boolean)((entry != NULL_PTR) && (dtc->FreezeFrameClass != NULL_PTR) &&
                                           ((entry->FfStoredMask & (uint8)(1u << recIdx)) != 0u));

                if (!Dem_FfRecordSelected(client, dtc, recIdx)) {
                    client->FfSelNext++;
                    continue;
                }
                if (!stored) {
                    client->FfSelNext++;
                    if (client->FfSelRecord == DEM_RECORD_NUMBER_ALL) {
                        continue;
                    }
                    *BufSize = 0u;      /* configured but not stored: empty record */
                    retVal = E_OK;
                    retDone = TRUE;
                } else if (*BufSize < Dem_FfOutSize(dtc->FreezeFrameClass)) {
                    retVal = DEM_BUFFER_TOO_SMALL;
                    retDone = TRUE;
                } else {
                    *BufSize = Dem_WriteFfRecord(dtcIdx, entry, recIdx, DestBuffer);
                    client->FfSelNext++;
                    retVal = E_OK;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                retVal = DEM_NO_SUCH_ELEMENT;
            }
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetSizeOfFreezeFrameSelection(uint8 ClientId, uint32* SizeOfFreezeFrame)
{
    Std_ReturnType retVal;
    Dem_ClientType*        client;
    uint16         dtcIdx = DEM_DTC_INDEX_NONE;
    boolean        found  = FALSE;

    if (SizeOfFreezeFrame == NULL_PTR) {
        DEM_DET(DEM_SID_GETSIZEOFFREEZEFRAMESELECTION, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_FfSelectionChecks(ClientId, DEM_SID_GETSIZEOFFREEZEFRAMESELECTION, &client, &dtcIdx);
        if (result != E_OK) {
            retVal = result;
        } else {
            const Dem_DtcCfgType* dtc;
            const Dem_NvEntryType* entry;
            uint32 size = 0u;
            uint8 i;

            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);
            for (i = 0u; i < dtc->NumFreezeFrameRecords; i++) {
                if (Dem_FfRecordSelected(client, dtc, i)) {
                    found = TRUE;
                    if ((entry != NULL_PTR) && (dtc->FreezeFrameClass != NULL_PTR) &&
                        ((entry->FfStoredMask & (uint8)(1u << i)) != 0u)) {
                        size += Dem_FfOutSize(dtc->FreezeFrameClass);
                    }
                }
            }
            if ((!found) && (client->FfSelRecord != DEM_RECORD_NUMBER_ALL)) {
                retVal = DEM_NO_SUCH_ELEMENT;     /* record number not configured for this DTC */
            } else {
                *SizeOfFreezeFrame = size;
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

Std_ReturnType Dem_SelectExtendedDataRecord(uint8 ClientId, uint8 ExtendedDataNumber)
{
    Dem_ClientType* client;
    uint16          dtcIdx = DEM_DTC_INDEX_NONE;
    Std_ReturnType  result = Dem_SelectedDtc(ClientId, DEM_SID_SELECTEXTENDEDDATARECORD, FALSE, &client, &dtcIdx);

    if (result == E_OK) {
        client->EdSelValid  = TRUE;
        client->EdSelRecord = ExtendedDataNumber;
        client->EdSelNext   = 0u;
    }
    return result;
}

static boolean Dem_EdRecordSelected(const Dem_ClientType* client, const Dem_DtcCfgType* dtc, uint8 recIdx)
{
    boolean retVal;
    uint8 number = dtc->ExtendedDataRecords[recIdx].RecordNumber;

    if (client->EdSelRecord == DEM_RECORD_NUMBER_ALL) {
        retVal = TRUE;
    } else if (client->EdSelRecord == DEM_RECORD_NUMBER_ALL_OBD) {
        retVal = (boolean)((number >= 0x90u) && (number <= 0xEFu));
    } else {
        retVal = (boolean)(number == client->EdSelRecord);
    }

    return retVal;
}

static Std_ReturnType Dem_EdSelectionChecks(uint8 ClientId, uint8 sid, Dem_ClientType** client, uint16* dtcIdx)
{
    Std_ReturnType result = Dem_SelectedDtc(ClientId, sid, FALSE, client, dtcIdx);

    if ((result == E_OK) && (!(*client)->EdSelValid)) {
        DEM_DET(sid, DEM_E_WRONG_CONDITION);
        result = E_NOT_OK;
    }
    return result;
}

Std_ReturnType Dem_GetNextExtendedDataRecord(uint8 ClientId, uint8* DestBuffer, uint16* BufSize)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    Dem_ClientType*        client;
    const Dem_DtcCfgType*  dtc;
    uint16         dtcIdx = DEM_DTC_INDEX_NONE;

    if ((DestBuffer == NULL_PTR) || (BufSize == NULL_PTR)) {
        DEM_DET(DEM_SID_GETNEXTEXTENDEDDATARECORD, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_EdSelectionChecks(ClientId, DEM_SID_GETNEXTEXTENDEDDATARECORD, &client, &dtcIdx);
        if (result != E_OK) {
            retVal = result;
        } else {
            const Dem_NvEntryType* entry;

            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);

            while ((retDone == FALSE) && (client->EdSelNext < dtc->NumExtendedDataRecords)) {
                uint8                                recIdx = client->EdSelNext;
                const Dem_ExtendedDataRecordCfgType* rec    = &dtc->ExtendedDataRecords[recIdx];
                boolean stored = (boolean)((entry != NULL_PTR) && ((entry->EdStoredMask & (uint8)(1u << recIdx)) != 0u));
                uint16  size   = (uint16)(1u + Dem_ElementsSize(rec->Elements, rec->NumElements));

                if (!Dem_EdRecordSelected(client, dtc, recIdx)) {
                    client->EdSelNext++;
                    continue;
                }
                if (!stored) {
                    client->EdSelNext++;
                    if (client->EdSelRecord >= DEM_RECORD_NUMBER_ALL_OBD) {
                        continue;
                    }
                    *BufSize = 0u;      /* configured but not stored: empty record */
                    retVal = E_OK;
                    retDone = TRUE;
                } else if (*BufSize < size) {
                    retVal = DEM_BUFFER_TOO_SMALL;
                    retDone = TRUE;
                } else {
                    DestBuffer[0] = rec->RecordNumber;
                    (void)Dem_WriteElements(rec->Elements, rec->NumElements, entry->EdData[recIdx], &DestBuffer[1],
                                            dtcIdx, entry);
                    *BufSize = size;
                    client->EdSelNext++;
                    retVal = E_OK;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                retVal = DEM_NO_SUCH_ELEMENT;
            }
        }
    }

    return retVal;
}

Std_ReturnType Dem_GetSizeOfExtendedDataRecordSelection(uint8 ClientId, uint32* SizeOfExtendedDataRecord)
{
    Std_ReturnType retVal;
    Dem_ClientType*        client;
    uint16         dtcIdx = DEM_DTC_INDEX_NONE;
    boolean        found  = FALSE;

    if (SizeOfExtendedDataRecord == NULL_PTR) {
        DEM_DET(DEM_SID_GETSIZEOFEXTENDEDDATARECORDSELECTION, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else {
        Std_ReturnType result;

        result = Dem_EdSelectionChecks(ClientId, DEM_SID_GETSIZEOFEXTENDEDDATARECORDSELECTION, &client, &dtcIdx);
        if (result != E_OK) {
            retVal = result;
        } else {
            const Dem_DtcCfgType* dtc;
            const Dem_NvEntryType* entry;
            uint32 size = 0u;
            uint8 i;

            dtc   = &Dem_Cfg->Dtcs[dtcIdx];
            entry = Dem_FindEntry(dtcIdx);
            for (i = 0u; i < dtc->NumExtendedDataRecords; i++) {
                if (Dem_EdRecordSelected(client, dtc, i)) {
                    found = TRUE;
                    if ((entry != NULL_PTR) && ((entry->EdStoredMask & (uint8)(1u << i)) != 0u)) {
                        size += (uint32)1u + Dem_ElementsSize(dtc->ExtendedDataRecords[i].Elements,
                                                              dtc->ExtendedDataRecords[i].NumElements);
                    }
                }
            }
            if ((!found) && (client->EdSelRecord < DEM_RECORD_NUMBER_ALL_OBD)) {
                retVal = DEM_NO_SUCH_ELEMENT;     /* record number not configured for this DTC */
            } else {
                *SizeOfExtendedDataRecord = size;
                retVal = E_OK;
            }
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Client interface: DTC setting and event memory information                 */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_DisableDTCSetting(uint8 ClientId)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, DEM_SID_DISABLEDTCSETTING);

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        uint16 i;

        client->DtcSettingDisabled = TRUE;
        for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
            const Dem_EventCfgType* ev = &Dem_Cfg->Events[i];

            if ((ev->DtcIndex != DEM_DTC_INDEX_NONE) && (ev->DebounceAlgorithm == DEM_DEBOUNCE_COUNTER_BASED) &&
                (ev->DebounceCounter->Behavior == DEM_DEBOUNCE_RESET)) {
                Dem_EventRam[i].DebounceCounter = 0;
            }
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_EnableDTCSetting(uint8 ClientId)
{
    Std_ReturnType retVal;
    Dem_ClientType* client = Dem_GetClient(ClientId, DEM_SID_ENABLEDTCSETTING);

    if (client == NULL_PTR) {
        retVal = E_NOT_OK;
    } else {
        boolean wasDisabled;

        wasDisabled = Dem_DtcSettingDisabled();
        client->DtcSettingDisabled = FALSE;
        if (wasDisabled && (!Dem_DtcSettingDisabled())) {
            uint16 i;

            for (i = 0u; i < Dem_Cfg->NumEvents; i++) {
                if (Dem_Cfg->Events[i].DtcIndex != DEM_DTC_INDEX_NONE) {
                    Dem_NotifyInitMonitor(i, DEM_INIT_MONITOR_REENABLED);
                }
            }
        }
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetEventMemoryOverflow(uint8 ClientId, Dem_DTCOriginType DTCOrigin,
                                          boolean* OverflowIndication)
{
    Std_ReturnType retVal;

    if (Dem_GetClient(ClientId, DEM_SID_GETEVENTMEMORYOVERFLOW) == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (OverflowIndication == NULL_PTR) {
        DEM_DET(DEM_SID_GETEVENTMEMORYOVERFLOW, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (DTCOrigin != DEM_DTC_ORIGIN_PRIMARY_MEMORY) {
        retVal = E_NOT_OK;
    } else {
        *OverflowIndication = (boolean)(Dem_NvStatusData.OverflowPrimary != 0u);
        retVal = E_OK;
    }

    return retVal;
}

Std_ReturnType Dem_GetNumberOfEventMemoryEntries(uint8 ClientId, Dem_DTCOriginType DTCOrigin,
                                                 uint8* NumberOfEventMemoryEntries)
{
    Std_ReturnType retVal;
    uint8 count = 0u;
    uint8 i;

    if (Dem_GetClient(ClientId, DEM_SID_GETNUMBEROFEVENTMEMORYENTRIES) == NULL_PTR) {
        retVal = E_NOT_OK;
    } else if (NumberOfEventMemoryEntries == NULL_PTR) {
        DEM_DET(DEM_SID_GETNUMBEROFEVENTMEMORYENTRIES, DEM_E_PARAM_POINTER);
        retVal = E_NOT_OK;
    } else if (DTCOrigin != DEM_DTC_ORIGIN_PRIMARY_MEMORY) {
        retVal = E_NOT_OK;
    } else {
        for (i = 0u; i < Dem_Cfg->MaxNumberEventEntryPrimary; i++) {
            if (Dem_NvPrimaryMemory.Entries[i].DtcIndex != DEM_DTC_INDEX_NONE) {
                count++;
            }
        }
        *NumberOfEventMemoryEntries = count;
        retVal = E_OK;
    }

    return retVal;
}
