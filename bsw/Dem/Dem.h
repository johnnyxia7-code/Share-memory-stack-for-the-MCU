/**
 * @file    Dem.h
 * @brief   Diagnostic Event Manager (SWS_DiagnosticEventManager) - public API.
 *
 * Implemented feature set
 *   - counter based and monitor internal debouncing
 *   - complete UDS status byte handling over operation cycles
 *   - fault confirmation, aging, warning indicator (failure / healing cycles)
 *   - primary event memory with displacement, freeze frames, extended data
 *   - several events per DTC (combination on storage)
 *   - enable / storage conditions, DTC setting control
 *   - client based access API for the Dcm (filter, selection, clear)
 *   - persistence through two NvM blocks (see Dem_NvData.h)
 */
#ifndef DEM_H
#define DEM_H

#include "Std_Types.h"
#include "Dem_Types.h"

#define DEM_VENDOR_ID                 STD_VENDOR_ID
#define DEM_MODULE_ID                 54u
#define DEM_SW_MAJOR_VERSION          1u
#define DEM_SW_MINOR_VERSION          0u
#define DEM_SW_PATCH_VERSION          0u

/* Service IDs */
#define DEM_SID_GETVERSIONINFO                      0x00u
#define DEM_SID_PREINIT                             0x01u
#define DEM_SID_INIT                                0x02u
#define DEM_SID_SHUTDOWN                            0x03u
#define DEM_SID_SETEVENTSTATUS                      0x04u
#define DEM_SID_RESETEVENTSTATUS                    0x05u
#define DEM_SID_RESTARTOPERATIONCYCLE               0x08u
#define DEM_SID_RESETEVENTDEBOUNCESTATUS            0x09u
#define DEM_SID_GETEVENTFAILED                      0x0Bu
#define DEM_SID_GETEVENTTESTED                      0x0Cu
#define DEM_SID_GETDTCOFEVENT                       0x0Du
#define DEM_SID_GETSEVERITYOFDTC                    0x0Eu
#define DEM_SID_SETDTCFILTER                        0x13u
#define DEM_SID_GETSTATUSOFDTC                      0x15u
#define DEM_SID_GETDTCSTATUSAVAILABILITYMASK        0x16u
#define DEM_SID_GETNUMBEROFFILTEREDDTC              0x17u
#define DEM_SID_GETNEXTFILTEREDDTC                  0x18u
#define DEM_SID_DISABLEDTCRECORDUPDATE              0x1Au
#define DEM_SID_ENABLEDTCRECORDUPDATE               0x1Bu
#define DEM_SID_GETNEXTFREEZEFRAMEDATA              0x1Du
#define DEM_SID_GETSIZEOFFREEZEFRAMESELECTION       0x1Fu
#define DEM_SID_GETNEXTEXTENDEDDATARECORD           0x20u
#define DEM_SID_GETSIZEOFEXTENDEDDATARECORDSELECTION 0x21u
#define DEM_SID_CLEARDTC                            0x23u
#define DEM_SID_DISABLEDTCSETTING                   0x24u
#define DEM_SID_ENABLEDTCSETTING                    0x25u
#define DEM_SID_GETINDICATORSTATUS                  0x29u
#define DEM_SID_GETEVENTMEMORYOVERFLOW              0x32u
#define DEM_SID_GETFUNCTIONALUNITOFDTC              0x34u
#define DEM_SID_GETNUMBEROFEVENTMEMORYENTRIES       0x35u
#define DEM_SID_SETEVENTAVAILABLE                   0x37u
#define DEM_SID_SETSTORAGECONDITION                 0x38u
#define DEM_SID_SETENABLECONDITION                  0x39u
#define DEM_SID_GETNEXTFILTEREDDTCANDFDC            0x3Bu
#define DEM_SID_GETTRANSLATIONTYPE                  0x3Cu
#define DEM_SID_GETNEXTFILTEREDDTCANDSEVERITY       0x3Du
#define DEM_SID_GETFAULTDETECTIONCOUNTER            0x3Eu
#define DEM_SID_MAINFUNCTION                        0x55u
#define DEM_SID_GETEVENTEXTENDEDDATARECORDEX        0x6Du
#define DEM_SID_GETEVENTFREEZEFRAMEDATAEX           0x6Eu
#define DEM_SID_SETWIRSTATUS                        0x7Au
#define DEM_SID_GETDEBOUNCINGOFEVENT                0x9Fu
#define DEM_SID_GETMONITORSTATUS                    0xB5u
#define DEM_SID_GETEVENTUDSSTATUS                   0xB6u
#define DEM_SID_SELECTDTC                           0xB7u
#define DEM_SID_GETDTCSELECTIONRESULT               0xB8u
#define DEM_SID_SELECTFREEZEFRAMEDATA               0xB9u
#define DEM_SID_SELECTEXTENDEDDATARECORD            0xBAu
#define DEM_SID_GETDTCSELECTIONRESULTFORCLEARDTC    0xBBu
#define DEM_SID_GETEVENTAVAILABLE                   0xBEu

/* Development errors */
#define DEM_E_WRONG_CONFIGURATION                   0x10u
#define DEM_E_PARAM_POINTER                         0x11u
#define DEM_E_PARAM_DATA                            0x12u
#define DEM_E_PARAM_LENGTH                          0x13u
#define DEM_E_UNINIT                                0x20u
#define DEM_E_WRONG_CONDITION                       0x40u
/* Runtime errors */
#define DEM_E_UDS_STATUS_PROCESSING_FAILED          0x21u
#define DEM_E_NODATAAVAILABLE                       0x30u

/* ------------------------------------------------------------------------- */
/* Life cycle                                                                 */
/* ------------------------------------------------------------------------- */
/** Enables buffering of BSW event reports until Dem_Init() (no NV data needed). */
void Dem_PreInit(void);
/** Full initialisation; the NvM must have restored the Dem blocks before. */
void Dem_Init(const Dem_ConfigType* ConfigPtr);
/** Marks the NV blocks for NvM_WriteAll() and stops event processing. */
void Dem_Shutdown(void);
/** Deferred work: immediate NV storage of event memory changes. */
void Dem_MainFunction(void);
void Dem_GetVersionInfo(Std_VersionInfoType* versioninfo);

/* ------------------------------------------------------------------------- */
/* Monitor interface (SW-Cs through the RTE, BSW modules directly)            */
/* ------------------------------------------------------------------------- */
/** Reports a monitor result for the event (callable by BSW modules and, via RTE, by SWCs). */
Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus);
Std_ReturnType Dem_ResetEventStatus(Dem_EventIdType EventId);
Std_ReturnType Dem_ResetEventDebounceStatus(Dem_EventIdType EventId,
                                            Dem_DebounceResetStatusType DebounceResetStatus);
Std_ReturnType Dem_GetEventUdsStatus(Dem_EventIdType EventId, Dem_UdsStatusByteType* UDSStatusByte);
Std_ReturnType Dem_GetMonitorStatus(Dem_EventIdType EventID, Dem_MonitorStatusType* MonitorStatus);
Std_ReturnType Dem_GetEventFailed(Dem_EventIdType EventId, boolean* EventFailed);
Std_ReturnType Dem_GetEventTested(Dem_EventIdType EventId, boolean* EventTested);
Std_ReturnType Dem_GetDebouncingOfEvent(Dem_EventIdType EventId, Dem_DebouncingStateType* DebouncingState);
Std_ReturnType Dem_GetDTCOfEvent(Dem_EventIdType EventId, Dem_DTCFormatType DTCFormat, uint32* DTCOfEvent);
Std_ReturnType Dem_GetFaultDetectionCounter(Dem_EventIdType EventId, sint8* FaultDetectionCounter);
Std_ReturnType Dem_SetEventAvailable(Dem_EventIdType EventId, boolean AvailableStatus);
Std_ReturnType Dem_GetEventAvailable(Dem_EventIdType EventId, boolean* AvailableStatus);
Std_ReturnType Dem_SetWIRStatus(Dem_EventIdType EventId, boolean WIRStatus);
Std_ReturnType Dem_GetIndicatorStatus(uint8 IndicatorId, Dem_IndicatorStatusType* IndicatorStatus);
/** Copies the data of one DID of a stored freeze frame record (no header bytes). */
Std_ReturnType Dem_GetEventFreezeFrameDataEx(Dem_EventIdType EventId, uint8 RecordNumber, uint16 DataId,
                                             uint8* DestBuffer, uint16* BufSize);
/** Copies the data of a stored extended data record (no record number byte). */
Std_ReturnType Dem_GetEventExtendedDataRecordEx(Dem_EventIdType EventId, uint8 RecordNumber,
                                                uint8* DestBuffer, uint16* BufSize);

/* ------------------------------------------------------------------------- */
/* Cycles and conditions                                                      */
/* ------------------------------------------------------------------------- */
/** Ends the running operation cycle (if any) and starts the next one. */
Std_ReturnType Dem_RestartOperationCycle(uint8 OperationCycleId);
Std_ReturnType Dem_SetEnableCondition(uint8 EnableConditionID, boolean ConditionFulfilled);
Std_ReturnType Dem_SetStorageCondition(uint8 StorageConditionID, boolean ConditionFulfilled);

/* ------------------------------------------------------------------------- */
/* Client interface (Dcm)                                                     */
/* ------------------------------------------------------------------------- */
Std_ReturnType Dem_SelectDTC(uint8 ClientId, uint32 DTC, Dem_DTCFormatType DTCFormat,
                             Dem_DTCOriginType DTCOrigin);
Std_ReturnType Dem_GetDTCSelectionResult(uint8 ClientId);
Std_ReturnType Dem_GetDTCSelectionResultForClearDTC(uint8 ClientId);
Std_ReturnType Dem_ClearDTC(uint8 ClientId);

Std_ReturnType Dem_GetStatusOfDTC(uint8 ClientId, uint8* DTCStatus);
Std_ReturnType Dem_GetSeverityOfDTC(Dem_DTCSeverityType* DTCSeverity, uint8 ClientId);
Std_ReturnType Dem_GetFunctionalUnitOfDTC(uint8 ClientId, uint8* DTCFunctionalUnit);
Std_ReturnType Dem_GetDTCStatusAvailabilityMask(uint8 ClientId, Dem_UdsStatusByteType* DTCStatusMask,
                                                Dem_DTCOriginType DTCOrigin);
Dem_DTCTranslationFormatType Dem_GetTranslationType(uint8 ClientId);

Std_ReturnType Dem_SetDTCFilter(uint8 ClientId, uint8 DTCStatusMask, Dem_DTCFormatType DTCFormat,
                                Dem_DTCOriginType DTCOrigin, boolean FilterWithSeverity,
                                Dem_DTCSeverityType DTCSeverityMask, boolean FilterForFaultDetectionCounter);
Std_ReturnType Dem_GetNumberOfFilteredDTC(uint8 ClientId, uint16* NumberOfFilteredDTC);
Std_ReturnType Dem_GetNextFilteredDTC(uint8 ClientId, uint32* DTC, uint8* DTCStatus);
Std_ReturnType Dem_GetNextFilteredDTCAndFDC(uint8 ClientId, uint32* DTC, sint8* DTCFaultDetectionCounter);
Std_ReturnType Dem_GetNextFilteredDTCAndSeverity(uint8 ClientId, uint32* DTC, uint8* DTCStatus,
                                                 Dem_DTCSeverityType* DTCSeverity, uint8* DTCFunctionalUnit);

Std_ReturnType Dem_DisableDTCRecordUpdate(uint8 ClientId);
Std_ReturnType Dem_EnableDTCRecordUpdate(uint8 ClientId);
Std_ReturnType Dem_SelectFreezeFrameData(uint8 ClientId, uint8 RecordNumber);
Std_ReturnType Dem_GetNextFreezeFrameData(uint8 ClientId, uint8* DestBuffer, uint16* BufSize);
Std_ReturnType Dem_GetSizeOfFreezeFrameSelection(uint8 ClientId, uint32* SizeOfFreezeFrame);
Std_ReturnType Dem_SelectExtendedDataRecord(uint8 ClientId, uint8 ExtendedDataNumber);
Std_ReturnType Dem_GetNextExtendedDataRecord(uint8 ClientId, uint8* DestBuffer, uint16* BufSize);
Std_ReturnType Dem_GetSizeOfExtendedDataRecordSelection(uint8 ClientId, uint32* SizeOfExtendedDataRecord);

Std_ReturnType Dem_DisableDTCSetting(uint8 ClientId);
Std_ReturnType Dem_EnableDTCSetting(uint8 ClientId);

Std_ReturnType Dem_GetEventMemoryOverflow(uint8 ClientId, Dem_DTCOriginType DTCOrigin,
                                          boolean* OverflowIndication);
Std_ReturnType Dem_GetNumberOfEventMemoryEntries(uint8 ClientId, Dem_DTCOriginType DTCOrigin,
                                                 uint8* NumberOfEventMemoryEntries);

#endif /* DEM_H */
