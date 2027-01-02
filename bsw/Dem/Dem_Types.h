/**
 * @file    Dem_Types.h
 * @brief   Diagnostic Event Manager - data types and configuration structures.
 */
#ifndef DEM_TYPES_H
#define DEM_TYPES_H

#include "Std_Types.h"

/* ------------------------------------------------------------------------- */
/* Basic types                                                                */
/* ------------------------------------------------------------------------- */
typedef uint16 Dem_EventIdType;                 /* 1..n, 0 is invalid */
#define DEM_EVENT_ID_INVALID                    ((Dem_EventIdType)0u)

typedef uint8 Dem_EventStatusType;
#define DEM_EVENT_STATUS_PASSED                 0x00u
#define DEM_EVENT_STATUS_FAILED                 0x01u
#define DEM_EVENT_STATUS_PREPASSED              0x02u
#define DEM_EVENT_STATUS_PREFAILED              0x03u
#define DEM_EVENT_STATUS_FDC_THRESHOLD_REACHED  0x04u

typedef uint8 Dem_UdsStatusByteType;
#define DEM_UDS_STATUS_TF                       0x01u   /* testFailed                         */
#define DEM_UDS_STATUS_TFTOC                    0x02u   /* testFailedThisOperationCycle       */
#define DEM_UDS_STATUS_PDTC                     0x04u   /* pendingDTC                         */
#define DEM_UDS_STATUS_CDTC                     0x08u   /* confirmedDTC                       */
#define DEM_UDS_STATUS_TNCSLC                   0x10u   /* testNotCompletedSinceLastClear     */
#define DEM_UDS_STATUS_TFSLC                    0x20u   /* testFailedSinceLastClear           */
#define DEM_UDS_STATUS_TNCTOC                   0x40u   /* testNotCompletedThisOperationCycle */
#define DEM_UDS_STATUS_WIR                      0x80u   /* warningIndicatorRequested          */

typedef uint8 Dem_MonitorStatusType;
#define DEM_MONITOR_STATUS_TF                   0x01u
#define DEM_MONITOR_STATUS_TNCTOC               0x02u

typedef uint8 Dem_DTCFormatType;
#define DEM_DTC_FORMAT_OBD                      0u
#define DEM_DTC_FORMAT_UDS                      1u
#define DEM_DTC_FORMAT_J1939                    2u
#define DEM_DTC_FORMAT_OBD_3BYTE                3u

typedef uint16 Dem_DTCOriginType;
#define DEM_DTC_ORIGIN_PRIMARY_MEMORY           0x0001u
#define DEM_DTC_ORIGIN_MIRROR_MEMORY            0x0002u
#define DEM_DTC_ORIGIN_PERMANENT_MEMORY         0x0003u
#define DEM_DTC_ORIGIN_OBD_RELEVANT_MEMORY      0x0004u

typedef uint8 Dem_DTCSeverityType;
#define DEM_SEVERITY_NO_SEVERITY                0x00u
#define DEM_SEVERITY_WWHOBD_CLASS_NO_CLASS      0x01u
#define DEM_SEVERITY_WWHOBD_CLASS_A             0x02u
#define DEM_SEVERITY_WWHOBD_CLASS_B1            0x04u
#define DEM_SEVERITY_WWHOBD_CLASS_B2            0x08u
#define DEM_SEVERITY_WWHOBD_CLASS_C             0x10u
#define DEM_SEVERITY_MAINTENANCE_ONLY           0x20u
#define DEM_SEVERITY_CHECK_AT_NEXT_HALT         0x40u
#define DEM_SEVERITY_CHECK_IMMEDIATELY          0x80u

typedef uint8 Dem_DTCTranslationFormatType;
#define DEM_DTC_TRANSLATION_ISO15031_6          0x00u
#define DEM_DTC_TRANSLATION_ISO14229_1          0x01u
#define DEM_DTC_TRANSLATION_SAEJ1939_73         0x02u
#define DEM_DTC_TRANSLATION_ISO11992_4          0x03u
#define DEM_DTC_TRANSLATION_J2012DA_FORMAT_04   0x04u

typedef uint8 Dem_DebounceResetStatusType;
#define DEM_DEBOUNCE_STATUS_FREEZE              0x00u
#define DEM_DEBOUNCE_STATUS_RESET               0x01u

typedef uint8 Dem_DebouncingStateType;
#define DEM_TEMPORARILY_DEFECTIVE               0x01u
#define DEM_FINALLY_DEFECTIVE                   0x02u
#define DEM_TEMPORARILY_HEALED                  0x04u
#define DEM_TEST_COMPLETE                       0x08u
#define DEM_DTR_UPDATE                          0x10u

typedef uint8 Dem_InitMonitorReasonType;
#define DEM_INIT_MONITOR_CLEAR                  0x01u
#define DEM_INIT_MONITOR_RESTART                0x02u
#define DEM_INIT_MONITOR_REENABLED              0x03u
#define DEM_INIT_MONITOR_STORAGE_REENABLED      0x04u

typedef uint8 Dem_IndicatorStatusType;
#define DEM_INDICATOR_OFF                       0x00u
#define DEM_INDICATOR_CONTINUOUS                0x01u
#define DEM_INDICATOR_BLINKING                  0x02u
#define DEM_INDICATOR_BLINK_CONT                0x03u
#define DEM_INDICATOR_SLOW_FLASH                0x04u
#define DEM_INDICATOR_FAST_FLASH                0x05u
#define DEM_INDICATOR_ON_DEMAND                 0x06u
#define DEM_INDICATOR_SHORT                     0x07u

/* Extensions of Std_ReturnType */
#define DEM_PENDING                             4u
#define DEM_CLEAR_BUSY                          5u
#define DEM_CLEAR_MEMORY_ERROR                  6u
#define DEM_CLEAR_FAILED                        7u
#define DEM_WRONG_DTC                           8u
#define DEM_WRONG_DTCORIGIN                     9u
#define DEM_E_NO_DTC_AVAILABLE                  10u
#define DEM_E_NO_FDC_AVAILABLE                  14u
#define DEM_BUFFER_TOO_SMALL                    21u
#define DEM_BUSY                                22u
#define DEM_NO_SUCH_ELEMENT                     48u

/* DTC group / record selectors */
#define DEM_DTC_GROUP_ALL_DTCS                  0x00FFFFFFu
#define DEM_RECORD_NUMBER_ALL                   0xFFu
#define DEM_RECORD_NUMBER_ALL_OBD               0xFEu

/* "not used" markers of the configuration */
#define DEM_DTC_INDEX_NONE                      ((uint16)0xFFFFu)
#define DEM_INDICATOR_NONE                      ((uint8)0xFFu)
#define DEM_NVM_BLOCK_NONE                      ((uint16)0u)

/* ------------------------------------------------------------------------- */
/* Callback signatures (Dem_Externals)                                        */
/* ------------------------------------------------------------------------- */
/** <Module>_DemRead<DataElement>: writes the configured number of bytes. */
typedef Std_ReturnType (*Dem_ReadDataElementFncType)(uint8* Buffer);
/** <Module>_DemGetFaultDetectionCounter<ForEvent> (monitor-internal debouncing). */
typedef Std_ReturnType (*Dem_GetFdcFncType)(sint8* FaultDetectionCounter);
/** <Module>_DemInitMonitorFor<EventName>. */
typedef Std_ReturnType (*Dem_InitMonitorFncType)(Dem_InitMonitorReasonType InitMonitorReason);
/** <Module>_DemTriggerOnEventUdsStatus (one per event). */
typedef Std_ReturnType (*Dem_EventStatusChangedFncType)(Dem_UdsStatusByteType EventStatusByteOld,
                                                        Dem_UdsStatusByteType EventStatusByteNew);
/** <Module>_DemGeneralTriggerOnEventUdsStatus (all events). */
typedef Std_ReturnType (*Dem_GeneralEventStatusChangedFncType)(Dem_EventIdType EventId,
                                                               Dem_UdsStatusByteType EventStatusByteOld,
                                                               Dem_UdsStatusByteType EventStatusByteNew);
/** <Module>_DemTriggerOnDTCStatus, e.g. Dcm_DemTriggerOnDTCStatus. */
typedef Std_ReturnType (*Dem_DtcStatusChangedFncType)(uint32 DTC, Dem_UdsStatusByteType DTCStatusOld,
                                                      Dem_UdsStatusByteType DTCStatusNew);
/** <Module>_DemTriggerOnEventData. */
typedef Std_ReturnType (*Dem_EventDataChangedFncType)(Dem_EventIdType EventId);
/** <Module>_DemClearEventAllowed<ForCondition>. */
typedef Std_ReturnType (*Dem_ClearEventAllowedFncType)(boolean* Allowed);
/** <Module>_ClearDtcNotification. */
typedef Std_ReturnType (*Dem_ClearDtcNotificationFncType)(uint32 DTC, Dem_DTCFormatType DTCFormat,
                                                          Dem_DTCOriginType DTCOrigin);

/* ------------------------------------------------------------------------- */
/* Event related data                                                         */
/* ------------------------------------------------------------------------- */
typedef enum {
    DEM_DATA_EXTERNAL = 0,              /* read through ReadFnc when the record is captured */
    DEM_DATA_OCCCTR,                    /* occurrence counter of the event memory entry      */
    DEM_DATA_AGINGCTR_UPCNT,            /* aging counter, counting up                         */
    DEM_DATA_AGINGCTR_DOWNCNT,          /* aging counter, counting down from the threshold    */
    DEM_DATA_CURRENT_FDC,               /* current fault detection counter                    */
    DEM_DATA_MAX_FDC_SINCE_LAST_CLEAR,
    DEM_DATA_MAX_FDC_DURING_CURRENT_CYCLE,
    DEM_DATA_OVFLIND,                   /* event memory overflow indication                   */
    DEM_DATA_PRIORITY                   /* configured DTC priority                            */
} Dem_DataElementKindType;

/** One data element.  All internal kinds are one byte wide and report the
 *  value valid at read-out time; external elements are frozen when captured. */
typedef struct {
    Dem_DataElementKindType    Kind;
    uint8                      Size;       /* bytes */
    Dem_ReadDataElementFncType ReadFnc;    /* DEM_DATA_EXTERNAL only */
} Dem_DataElementCfgType;

/** DemDidClass: a DID and the data elements it is composed of. */
typedef struct {
    uint16                        Did;
    const Dem_DataElementCfgType* Elements;
    uint8                         NumElements;
} Dem_DidCfgType;

/** DemFreezeFrameClass: the DIDs captured in every freeze frame record. */
typedef struct {
    const Dem_DidCfgType* Dids;
    uint8                 NumDids;
} Dem_FreezeFrameClassCfgType;

typedef enum {
    DEM_TRIGGER_ON_TEST_FAILED = 0,
    DEM_TRIGGER_ON_PENDING,
    DEM_TRIGGER_ON_CONFIRMED
} Dem_TriggerType;

typedef enum {
    DEM_UPDATE_RECORD_NO = 0,           /* keep the first capture         */
    DEM_UPDATE_RECORD_YES               /* overwrite at every new trigger */
} Dem_RecordUpdateType;

/** DemFreezeFrameRecordClass. */
typedef struct {
    uint8                RecordNumber;  /* 0x01..0xFE */
    Dem_TriggerType      Trigger;
    Dem_RecordUpdateType Update;
} Dem_FreezeFrameRecordCfgType;

/** DemExtendedDataRecordClass. */
typedef struct {
    uint8                         RecordNumber;   /* 0x01..0xEF */
    Dem_TriggerType               Trigger;
    Dem_RecordUpdateType          Update;
    const Dem_DataElementCfgType* Elements;
    uint8                         NumElements;
} Dem_ExtendedDataRecordCfgType;

/* ------------------------------------------------------------------------- */
/* DTC and event configuration                                                */
/* ------------------------------------------------------------------------- */
/** DemDTC together with its DemDTCAttributes. */
typedef struct {
    uint32                               UdsDtc;          /* 3-byte value */
    Dem_DTCSeverityType                  Severity;
    uint8                                FunctionalUnit;
    uint8                                Priority;        /* 1 = highest */
    boolean                              AgingAllowed;
    uint8                                AgingCycleId;    /* operation cycle that drives aging */
    uint8                                AgingThreshold;  /* completed aging cycles until deletion */
    boolean                              ImmediateNvStorage;
    const Dem_FreezeFrameClassCfgType*   FreezeFrameClass;        /* NULL_PTR: none */
    const Dem_FreezeFrameRecordCfgType*  FreezeFrameRecords;
    uint8                                NumFreezeFrameRecords;
    const Dem_ExtendedDataRecordCfgType* ExtendedDataRecords;     /* NULL_PTR: none */
    uint8                                NumExtendedDataRecords;
} Dem_DtcCfgType;

typedef enum {
    DEM_DEBOUNCE_COUNTER_BASED = 0,
    DEM_DEBOUNCE_MONITOR_INTERNAL
} Dem_DebounceAlgorithmType;

typedef enum {
    DEM_DEBOUNCE_FREEZE = 0,            /* keep the counter while reports are blocked */
    DEM_DEBOUNCE_RESET                  /* reset the counter while reports are blocked */
} Dem_DebounceBehaviorType;

/** DemDebounceCounterBased. */
typedef struct {
    sint16                   IncrementStepSize;   /* > 0 */
    sint16                   DecrementStepSize;   /* > 0 */
    sint16                   FailedThreshold;     /* > 0 */
    sint16                   PassedThreshold;     /* < 0 */
    boolean                  JumpUp;
    sint16                   JumpUpValue;
    boolean                  JumpDown;
    sint16                   JumpDownValue;
    Dem_DebounceBehaviorType Behavior;
} Dem_DebounceCounterCfgType;

/** DemEventParameter.  The event ID is the index in the table plus one. */
typedef struct {
    uint16                            DtcIndex;               /* DEM_DTC_INDEX_NONE: no DTC */
    uint8                             OperationCycleId;
    uint8                             ConfirmationThreshold;  /* failed cycles until confirmed, >= 1 */
    Dem_DebounceAlgorithmType         DebounceAlgorithm;
    const Dem_DebounceCounterCfgType* DebounceCounter;        /* counter based only */
    Dem_GetFdcFncType                 GetFdcFnc;              /* monitor internal, optional */
    uint32                            EnableConditionMask;    /* bit n: enable condition n required */
    uint32                            StorageConditionMask;   /* bit n: storage condition n required */
    uint8                             IndicatorId;            /* DEM_INDICATOR_NONE: no indicator */
    Dem_IndicatorStatusType           IndicatorBehaviour;
    uint8                             IndicatorFailureCycleThreshold;   /* >= 1 */
    uint8                             IndicatorHealingCycleThreshold;   /* 0: heal with the first PASSED */
    Dem_InitMonitorFncType            InitMonitorFnc;         /* optional */
    Dem_EventStatusChangedFncType     StatusChangedFnc;       /* optional */
    Dem_EventDataChangedFncType       DataChangedFnc;         /* optional */
    Dem_ClearEventAllowedFncType      ClearAllowedFnc;        /* optional */
} Dem_EventCfgType;

typedef enum {
    DEM_DISPLACEMENT_NONE = 0,
    DEM_DISPLACEMENT_PRIO_OCC,          /* priority, then age of the entry            */
    DEM_DISPLACEMENT_FULL               /* priority, passive before active, then age */
} Dem_EventDisplacementStrategyType;

typedef enum {
    DEM_PROCESS_OCCCTR_TF = 0,          /* count every testFailed 0->1 transition       */
    DEM_PROCESS_OCCCTR_CDTC             /* count them only while the DTC is confirmed   */
} Dem_OccurrenceCounterProcessingType;

typedef enum {
    DEM_STATUS_BIT_NORMAL = 0,
    DEM_STATUS_BIT_AGING_AND_DISPLACEMENT   /* aging and displacement also reset bit 5 */
} Dem_StatusBitHandlingTfslcType;

/** Configuration root. */
typedef struct Dem_ConfigType_s {
    const Dem_EventCfgType*                     Events;
    uint16                                      NumEvents;
    const Dem_DtcCfgType*                       Dtcs;
    uint16                                      NumDtcs;

    uint8                                       NumOperationCycles;
    uint32                                      OperationCycleAutostartMask;  /* bit n: cycle n restarts in Dem_Init */
    uint8                                       NumEnableConditions;
    uint32                                      EnableConditionInitMask;      /* bit n: fulfilled after Dem_Init */
    uint8                                       NumStorageConditions;
    uint32                                      StorageConditionInitMask;
    uint8                                       NumIndicators;
    uint8                                       NumClients;

    uint8                                       MaxNumberEventEntryPrimary;
    Dem_TriggerType                             EventMemoryEntryStorageTrigger;
    Dem_EventDisplacementStrategyType           DisplacementStrategy;
    Dem_OccurrenceCounterProcessingType         OccurrenceCounterProcessing;
    boolean                                     ResetConfirmedBitOnOverflow;
    Dem_StatusBitHandlingTfslcType              StatusBitHandlingTfslc;
    boolean                                     StatusBitStorageTestFailed;   /* keep bit 0 over power cycles */
    boolean                                     AgingRequiresTestedCycle;
    Dem_UdsStatusByteType                       DtcStatusAvailabilityMask;
    Dem_DTCTranslationFormatType                TypeOfDtcSupported;

    uint16                                      NvStatusBlockId;          /* NvM block of Dem_NvStatusData    */
    uint16                                      NvPrimaryMemoryBlockId;   /* NvM block of Dem_NvPrimaryMemory */

    const Dem_GeneralEventStatusChangedFncType* GeneralStatusChangedFncs;
    uint8                                       NumGeneralStatusChangedFncs;
    const Dem_DtcStatusChangedFncType*          DtcStatusChangedFncs;
    uint8                                       NumDtcStatusChangedFncs;
    Dem_ClearDtcNotificationFncType             ClearDtcNotificationStartFnc;   /* optional */
    Dem_ClearDtcNotificationFncType             ClearDtcNotificationFinishFnc;  /* optional */
} Dem_ConfigType;

#endif /* DEM_TYPES_H */
