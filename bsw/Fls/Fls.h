/**
 * @file    Fls.h
 * @brief   Flash Driver (SWS_FlashDriver).
 *
 * Asynchronous erase / write / read / compare / blank-check jobs on a flash
 * device that is described by a list of sector ranges.  Jobs are processed in
 * Fls_MainFunction() with a configurable budget per call; the device itself is
 * accessed only through the port interface of Fls_Hw.h.
 *
 * Addresses are offsets from the flash base (0 .. size - 1).
 */
#ifndef FLS_H
#define FLS_H

#include "Std_Types.h"
#include "MemIf_Types.h"

#define FLS_VENDOR_ID                     STD_VENDOR_ID
#define FLS_MODULE_ID                     92u
#define FLS_SW_MAJOR_VERSION              1u
#define FLS_SW_MINOR_VERSION              0u
#define FLS_SW_PATCH_VERSION              0u

/* Service IDs */
#define FLS_SID_INIT                      0x00u
#define FLS_SID_ERASE                     0x01u
#define FLS_SID_WRITE                     0x02u
#define FLS_SID_CANCEL                    0x03u
#define FLS_SID_GET_STATUS                0x04u
#define FLS_SID_GET_JOB_RESULT            0x05u
#define FLS_SID_MAIN_FUNCTION             0x06u
#define FLS_SID_READ                      0x07u
#define FLS_SID_COMPARE                   0x08u
#define FLS_SID_SET_MODE                  0x09u
#define FLS_SID_BLANK_CHECK               0x0Au
#define FLS_SID_GET_VERSION_INFO          0x10u

/* Development errors */
#define FLS_E_PARAM_CONFIG                0x01u
#define FLS_E_PARAM_ADDRESS               0x02u
#define FLS_E_PARAM_LENGTH                0x03u
#define FLS_E_PARAM_DATA                  0x04u
#define FLS_E_UNINIT                      0x05u
#define FLS_E_PARAM_POINTER               0x0Au
#define FLS_E_ALREADY_INITIALIZED         0x0Bu

/* Runtime errors */
#define FLS_E_BUSY                        0x06u
#define FLS_E_VERIFY_ERASE_FAILED         0x07u
#define FLS_E_VERIFY_WRITE_FAILED         0x08u
#define FLS_E_TIMEOUT                     0x09u

/* Transient faults (reported through Det_ReportTransientFault) */
#define FLS_E_ERASE_FAILED                0x01u
#define FLS_E_WRITE_FAILED                0x02u
#define FLS_E_READ_FAILED                 0x03u
#define FLS_E_COMPARE_FAILED              0x04u
#define FLS_E_UNEXPECTED_FLASH_ID         0x05u

/** Content of an erased flash cell. */
#define FLS_ERASED_VALUE                  0xFFu

typedef uint32 Fls_AddressType;
typedef uint32 Fls_LengthType;

typedef void (*Fls_NotificationFnType)(void);

/** A range of equally sized sectors (FlsSector). */
typedef struct {
    Fls_AddressType StartAddress;      /* address of the first sector of the range   */
    Fls_LengthType  SectorSize;        /* erase granularity in bytes                 */
    Fls_LengthType  PageSize;          /* program granularity in bytes               */
    uint16          NumberOfSectors;
} Fls_SectorType;

typedef struct Fls_ConfigType_s {
    const Fls_SectorType*  SectorList;           /* contiguous, ascending ranges              */
    uint8                  SectorListSize;
    Fls_LengthType         MaxReadNormalMode;    /* bytes read / compared per main function   */
    Fls_LengthType         MaxReadFastMode;
    Fls_LengthType         MaxWriteNormalMode;   /* bytes programmed per main function        */
    Fls_LengthType         MaxWriteFastMode;
    uint16                 MaxEraseNormalMode;   /* sectors erased per main function (min. 1) */
    uint16                 MaxEraseFastMode;
    MemIf_ModeType         DefaultMode;
    Fls_NotificationFnType JobEndNotification;   /* may be NULL_PTR (polling)                 */
    Fls_NotificationFnType JobErrorNotification; /* may be NULL_PTR (polling)                 */
} Fls_ConfigType;

/**
 * Initialises the driver and the flash hardware.  May be called again to
 * re-initialise the driver (e.g. after a wake-up); a pending job is dropped.
 */
void Fls_Init(const Fls_ConfigType* ConfigPtr);
/** Erases whole sectors: TargetAddress and TargetAddress + Length must be sector boundaries. */
Std_ReturnType Fls_Erase(Fls_AddressType TargetAddress, Fls_LengthType Length);
/** Programs whole pages: TargetAddress and Length must be multiples of the page size. */
Std_ReturnType Fls_Write(Fls_AddressType TargetAddress, const uint8* SourceAddressPtr, Fls_LengthType Length);
Std_ReturnType Fls_Read(Fls_AddressType SourceAddress, uint8* TargetAddressPtr, Fls_LengthType Length);
/** Job result MEMIF_BLOCK_INCONSISTENT if the flash content differs from the buffer. */
Std_ReturnType Fls_Compare(Fls_AddressType SourceAddress, const uint8* TargetAddressPtr, Fls_LengthType Length);
/** Job result MEMIF_BLOCK_INCONSISTENT if the area is not erased. */
Std_ReturnType Fls_BlankCheck(Fls_AddressType TargetAddress, Fls_LengthType Length);
void Fls_Cancel(void);
MemIf_StatusType Fls_GetStatus(void);
MemIf_JobResultType Fls_GetJobResult(void);
void Fls_SetMode(MemIf_ModeType Mode);
void Fls_MainFunction(void);
void Fls_GetVersionInfo(Std_VersionInfoType* VersioninfoPtr);

#endif /* FLS_H */
