/**
 * @file    Fls.c
 * @brief   Flash Driver implementation.
 *
 * One job at a time.  A job is accepted by the request function and processed
 * in slices by Fls_MainFunction(): the read / write budgets are byte counts,
 * the erase budget is a sector count.  When the job has finished the driver is
 * idle again *before* the notification is called, so the callee may start the
 * next job from within the notification.
 */
#include <string.h>

#include "Fls.h"
#include "Fls_Hw.h"
#include "Fls_Cfg.h"
#include "SchM_Fls.h"
#include "Det.h"

#if (FLS_DEV_ERROR_DETECT == STD_ON)
#define FLS_DET_REPORT(api, err)    (void)Det_ReportError(FLS_MODULE_ID, 0u, (api), (err))
#else
#define FLS_DET_REPORT(api, err)
#endif
#define FLS_RUNTIME_ERROR(api, err) (void)Det_ReportRuntimeError(FLS_MODULE_ID, 0u, (api), (err))
#define FLS_TRANSIENT(api, err)     (void)Det_ReportTransientFault(FLS_MODULE_ID, 0u, (api), (err))

/* Size of the stack buffer used by compare, blank check and verification. */
#define FLS_SCRATCH_SIZE            32u

typedef enum {
    FLS_JOB_NONE = 0,
    FLS_JOB_ERASE,
    FLS_JOB_WRITE,
    FLS_JOB_READ,
    FLS_JOB_COMPARE,
    FLS_JOB_BLANK_CHECK
} Fls_JobType;

static const Fls_ConfigType* Fls_ConfigPtr;
static MemIf_StatusType      Fls_Status = MEMIF_UNINIT;
static MemIf_JobResultType   Fls_JobResult = MEMIF_JOB_OK;
static MemIf_ModeType        Fls_Mode;
static Fls_JobType           Fls_Job;
static Fls_AddressType       Fls_JobAddress;      /* next flash address to process */
static Fls_LengthType        Fls_JobRemaining;    /* bytes still to process        */
static const uint8*          Fls_JobSource;       /* write / compare               */
static uint8*                Fls_JobTarget;       /* read                          */
static Fls_AddressType       Fls_TotalStart;      /* first valid address           */
static Fls_AddressType       Fls_TotalEnd;        /* one past the last valid one   */

/* ------------------------------------------------------------------------- */
/* Geometry helpers                                                           */
/* ------------------------------------------------------------------------- */

/* Returns the sector range that contains Address, or NULL_PTR. */
static const Fls_SectorType* Fls_FindRange(Fls_AddressType Address)
{
    const Fls_SectorType* retVal;
    boolean retDone = FALSE;
    uint8 i;

    for (i = 0u; (retDone == FALSE) && (i < Fls_ConfigPtr->SectorListSize); i++) {
        const Fls_SectorType* range = &Fls_ConfigPtr->SectorList[i];
        Fls_AddressType end = range->StartAddress + ((Fls_LengthType)range->NumberOfSectors * range->SectorSize);

        if ((Address >= range->StartAddress) && (Address < end)) {
            retVal = range;
            retDone = TRUE;
        }
    }
    if (retDone == FALSE) {
        retVal = NULL_PTR;
    }

    return retVal;
}

static boolean Fls_IsSectorStart(Fls_AddressType Address)
{
    const Fls_SectorType* range = Fls_FindRange(Address);

    return (boolean)((range != NULL_PTR) && (((Address - range->StartAddress) % range->SectorSize) == 0u));
}

/* TRUE if Address is the address directly behind the last byte of a sector. */
static boolean Fls_IsSectorEnd(Fls_AddressType Address)
{
    boolean retVal;

    if (Address == Fls_TotalEnd) {
        retVal = TRUE;
    } else {
        retVal = Fls_IsSectorStart(Address);
    }

    return retVal;
}

static boolean Fls_IsPageStart(Fls_AddressType Address)
{
    const Fls_SectorType* range = Fls_FindRange(Address);

    return (boolean)((range != NULL_PTR) && (((Address - range->StartAddress) % range->PageSize) == 0u));
}

/* TRUE if Address is the address directly behind the last byte of a page. */
static boolean Fls_IsPageEnd(Fls_AddressType Address)
{
    boolean retVal;

    if (Address == Fls_TotalEnd) {
        retVal = TRUE;
    } else {
        retVal = Fls_IsPageStart(Address);
    }

    return retVal;
}

static boolean Fls_IsRangeValid(Fls_AddressType Address, Fls_LengthType Length)
{
    return (boolean)((Address >= Fls_TotalStart) && (Address < Fls_TotalEnd) &&
                     (Length <= (Fls_TotalEnd - Address)));
}

static boolean Fls_IsConfigValid(const Fls_ConfigType* ConfigPtr)
{
    boolean retVal;
    boolean retDone = FALSE;
    Fls_AddressType expected;
    uint8 i;

    if ((ConfigPtr == NULL_PTR) || (ConfigPtr->SectorList == NULL_PTR) || (ConfigPtr->SectorListSize == 0u)) {
        retVal = FALSE;
    } else if ((ConfigPtr->MaxReadNormalMode == 0u) || (ConfigPtr->MaxReadFastMode == 0u) ||
        (ConfigPtr->MaxWriteNormalMode == 0u) || (ConfigPtr->MaxWriteFastMode == 0u)) {
        retVal = FALSE;
    } else {
        expected = ConfigPtr->SectorList[0].StartAddress;
        for (i = 0u; (retDone == FALSE) && (i < ConfigPtr->SectorListSize); i++) {
            const Fls_SectorType* range = &ConfigPtr->SectorList[i];

            if ((range->SectorSize == 0u) || (range->PageSize == 0u) || (range->NumberOfSectors == 0u) ||
                ((range->SectorSize % range->PageSize) != 0u) || (range->StartAddress != expected)) {
                retVal = FALSE;
                retDone = TRUE;
            } else {
                expected = range->StartAddress + ((Fls_LengthType)range->NumberOfSectors * range->SectorSize);
            }
        }
        if (retDone == FALSE) {
            retVal = (boolean)(expected <= Fls_Hw_GetSize());
        }
    }

    return retVal;
}

/* ------------------------------------------------------------------------- */
/* Job handling                                                               */
/* ------------------------------------------------------------------------- */

static void Fls_FinishJob(MemIf_JobResultType Result)
{
    Fls_NotificationFnType notification;

    SchM_Enter_Fls_FLS_EXCLUSIVE_AREA_0();
    Fls_Job       = FLS_JOB_NONE;
    Fls_JobResult = Result;
    Fls_Status    = MEMIF_IDLE;
    SchM_Exit_Fls_FLS_EXCLUSIVE_AREA_0();

    notification = (Result == MEMIF_JOB_OK) ? Fls_ConfigPtr->JobEndNotification
                                            : Fls_ConfigPtr->JobErrorNotification;
    if (notification != NULL_PTR) {
        notification();
    }
}

/* Common part of all request functions; returns E_OK if the job was taken. */
static Std_ReturnType Fls_StartJob(uint8 ServiceId, Fls_JobType Job, Fls_AddressType Address,
                                   Fls_LengthType Length, const uint8* Source, uint8* Target)
{
    Std_ReturnType result = E_NOT_OK;

    SchM_Enter_Fls_FLS_EXCLUSIVE_AREA_0();
    if (Fls_Status == MEMIF_IDLE) {
        Fls_Job          = Job;
        Fls_JobAddress   = Address;
        Fls_JobRemaining = Length;
        Fls_JobSource    = Source;
        Fls_JobTarget    = Target;
        Fls_JobResult    = MEMIF_JOB_PENDING;
        Fls_Status       = MEMIF_BUSY;
        result           = E_OK;
    }
    SchM_Exit_Fls_FLS_EXCLUSIVE_AREA_0();

    if (result != E_OK) {
        FLS_RUNTIME_ERROR(ServiceId, FLS_E_BUSY);
    }
    return result;
}

/* Returns TRUE if the given flash area holds only erased cells. */
static Std_ReturnType Fls_CheckBlank(Fls_AddressType Address, Fls_LengthType Length, boolean* IsBlank)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8 scratch[FLS_SCRATCH_SIZE];
    Fls_LengthType done = 0u;

    *IsBlank = TRUE;
    while ((retDone == FALSE) && (done < Length)) {
        Fls_LengthType chunk = Length - done;

        if (chunk > FLS_SCRATCH_SIZE) {
            chunk = FLS_SCRATCH_SIZE;
        }
        if (Fls_Hw_Read(Address + done, scratch, chunk) != E_OK) {
            retVal = E_NOT_OK;
            retDone = TRUE;
        } else {
            Fls_LengthType i;

            for (i = 0u; (retDone == FALSE) && (i < chunk); i++) {
                if (scratch[i] != FLS_ERASED_VALUE) {
                    *IsBlank = FALSE;
                    retVal = E_OK;
                    retDone = TRUE;
                }
            }
            if (retDone == FALSE) {
                done += chunk;
            }
        }
    }
    if (retDone == FALSE) {
        retVal = E_OK;
    }

    return retVal;
}

/* Returns TRUE if the given flash area equals the buffer. */
static Std_ReturnType Fls_CheckEqual(Fls_AddressType Address, const uint8* Data, Fls_LengthType Length,
                                     boolean* IsEqual)
{
    Std_ReturnType retVal;
    boolean retDone = FALSE;
    uint8 scratch[FLS_SCRATCH_SIZE];
    Fls_LengthType done = 0u;

    *IsEqual = TRUE;
    while ((retDone == FALSE) && (done < Length)) {
        Fls_LengthType chunk = Length - done;

        if (chunk > FLS_SCRATCH_SIZE) {
            chunk = FLS_SCRATCH_SIZE;
        }
        if (Fls_Hw_Read(Address + done, scratch, chunk) != E_OK) {
            retVal = E_NOT_OK;
            retDone = TRUE;
        } else if (memcmp(scratch, &Data[done], (size_t)chunk) != 0) {
            *IsEqual = FALSE;
            retVal = E_OK;
            retDone = TRUE;
        } else {
            done += chunk;
        }
    }
    if (retDone == FALSE) {
        retVal = E_OK;
    }

    return retVal;
}

/* TRUE if an erased area is blank; always TRUE without erase verification. */
static boolean Fls_EraseVerified(Fls_AddressType address, Fls_LengthType length)
{
    boolean verified = TRUE;

#if (FLS_ERASE_VERIFICATION_ENABLED == STD_ON)
    boolean isBlank = FALSE;

    if ((Fls_CheckBlank(address, length, &isBlank) != E_OK) || (isBlank == FALSE)) {
        FLS_RUNTIME_ERROR(FLS_SID_MAIN_FUNCTION, FLS_E_VERIFY_ERASE_FAILED);
        verified = FALSE;
    }
#else
    (void)address;
    (void)length;
#endif
    return verified;
}

/* TRUE if a programmed area holds the source data; always TRUE without write verification. */
static boolean Fls_WriteVerified(Fls_AddressType address, const uint8* source, Fls_LengthType length)
{
    boolean verified = TRUE;

#if (FLS_WRITE_VERIFICATION_ENABLED == STD_ON)
    boolean isEqual = FALSE;

    if ((Fls_CheckEqual(address, source, length, &isEqual) != E_OK) || (isEqual == FALSE)) {
        FLS_RUNTIME_ERROR(FLS_SID_MAIN_FUNCTION, FLS_E_VERIFY_WRITE_FAILED);
        verified = FALSE;
    }
#else
    (void)address;
    (void)source;
    (void)length;
#endif
    return verified;
}

static void Fls_ProcessErase(void)
{
    boolean retDone = FALSE;
    uint16 budget = (Fls_Mode == MEMIF_MODE_FAST) ? Fls_ConfigPtr->MaxEraseFastMode
                                                  : Fls_ConfigPtr->MaxEraseNormalMode;

    if (budget == 0u) {
        budget = 1u;
    }
    while ((retDone == FALSE) && ((budget > 0u) && (Fls_JobRemaining > 0u))) {
        const Fls_SectorType* range = Fls_FindRange(Fls_JobAddress);
        Fls_LengthType sectorSize = range->SectorSize;

        if (Fls_Hw_EraseSector(Fls_JobAddress, sectorSize) != E_OK) {
            FLS_TRANSIENT(FLS_SID_MAIN_FUNCTION, FLS_E_ERASE_FAILED);
            Fls_FinishJob(MEMIF_JOB_FAILED);
            retDone = TRUE;
        } else if (Fls_EraseVerified(Fls_JobAddress, sectorSize) == FALSE) {
            Fls_FinishJob(MEMIF_JOB_FAILED);
            retDone = TRUE;
        } else {
            Fls_JobAddress   += sectorSize;
            Fls_JobRemaining -= sectorSize;
            budget--;
        }
    }
    if (retDone == FALSE) {
        if (Fls_JobRemaining == 0u) {
            Fls_FinishJob(MEMIF_JOB_OK);
        }
    }
}

static void Fls_ProcessWrite(void)
{
    const Fls_SectorType* range = Fls_FindRange(Fls_JobAddress);
    Fls_LengthType budget = (Fls_Mode == MEMIF_MODE_FAST) ? Fls_ConfigPtr->MaxWriteFastMode
                                                          : Fls_ConfigPtr->MaxWriteNormalMode;
    Fls_LengthType rangeLeft = (range->StartAddress + ((Fls_LengthType)range->NumberOfSectors * range->SectorSize))
                               - Fls_JobAddress;
    Fls_LengthType chunk;

    /* Whole pages only, at least one page per call, never across a range boundary. */
    budget -= budget % range->PageSize;
    if (budget == 0u) {
        budget = range->PageSize;
    }
    chunk = Fls_JobRemaining;
    if (chunk > budget) {
        chunk = budget;
    }
    if (chunk > rangeLeft) {
        chunk = rangeLeft;
    }

    if (Fls_Hw_Program(Fls_JobAddress, Fls_JobSource, chunk) != E_OK) {
        FLS_TRANSIENT(FLS_SID_MAIN_FUNCTION, FLS_E_WRITE_FAILED);
        Fls_FinishJob(MEMIF_JOB_FAILED);
    } else if (Fls_WriteVerified(Fls_JobAddress, Fls_JobSource, chunk) == FALSE) {
        Fls_FinishJob(MEMIF_JOB_FAILED);
    } else {
        Fls_JobAddress   += chunk;
        Fls_JobSource     = &Fls_JobSource[chunk];
        Fls_JobRemaining -= chunk;
        if (Fls_JobRemaining == 0u) {
            Fls_FinishJob(MEMIF_JOB_OK);
        }
    }
}

static void Fls_ProcessReadLike(void)
{
    boolean retDone = FALSE;
    Fls_LengthType chunk = (Fls_Mode == MEMIF_MODE_FAST) ? Fls_ConfigPtr->MaxReadFastMode
                                                         : Fls_ConfigPtr->MaxReadNormalMode;

    if (chunk > Fls_JobRemaining) {
        chunk = Fls_JobRemaining;
    }

    if (Fls_Job == FLS_JOB_READ) {
        if (Fls_Hw_Read(Fls_JobAddress, Fls_JobTarget, chunk) != E_OK) {
            FLS_TRANSIENT(FLS_SID_MAIN_FUNCTION, FLS_E_READ_FAILED);
            Fls_FinishJob(MEMIF_JOB_FAILED);
            retDone = TRUE;
        } else {
            Fls_JobTarget = &Fls_JobTarget[chunk];
        }
    } else if (Fls_Job == FLS_JOB_COMPARE) {
        boolean isEqual = FALSE;

        if (Fls_CheckEqual(Fls_JobAddress, Fls_JobSource, chunk, &isEqual) != E_OK) {
            FLS_TRANSIENT(FLS_SID_MAIN_FUNCTION, FLS_E_COMPARE_FAILED);
            Fls_FinishJob(MEMIF_JOB_FAILED);
            retDone = TRUE;
        } else if (isEqual == FALSE) {
            Fls_FinishJob(MEMIF_BLOCK_INCONSISTENT);
            retDone = TRUE;
        } else {
            Fls_JobSource = &Fls_JobSource[chunk];
        }
    } else {
        boolean isBlank = FALSE;

        if (Fls_CheckBlank(Fls_JobAddress, chunk, &isBlank) != E_OK) {
            FLS_TRANSIENT(FLS_SID_MAIN_FUNCTION, FLS_E_READ_FAILED);
            Fls_FinishJob(MEMIF_JOB_FAILED);
            retDone = TRUE;
        } else if (isBlank == FALSE) {
            Fls_FinishJob(MEMIF_BLOCK_INCONSISTENT);
            retDone = TRUE;
        } else {
            /* nothing to do */
        }
    }
    if (retDone == FALSE) {
        Fls_JobAddress   += chunk;
        Fls_JobRemaining -= chunk;
        if (Fls_JobRemaining == 0u) {
            Fls_FinishJob(MEMIF_JOB_OK);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* API                                                                        */
/* ------------------------------------------------------------------------- */

void Fls_Init(const Fls_ConfigType* ConfigPtr)
{
    Fls_Status = MEMIF_UNINIT;
    Fls_Job    = FLS_JOB_NONE;

    if ((Fls_Hw_Init() != E_OK) || (Fls_IsConfigValid(ConfigPtr) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_INIT, FLS_E_PARAM_CONFIG);
    } else {
        Fls_ConfigPtr    = ConfigPtr;
        Fls_TotalStart   = ConfigPtr->SectorList[0].StartAddress;
        Fls_TotalEnd     = ConfigPtr->SectorList[ConfigPtr->SectorListSize - 1u].StartAddress +
                           ((Fls_LengthType)ConfigPtr->SectorList[ConfigPtr->SectorListSize - 1u].NumberOfSectors *
                            ConfigPtr->SectorList[ConfigPtr->SectorListSize - 1u].SectorSize);
        Fls_Mode         = ConfigPtr->DefaultMode;
        Fls_JobRemaining = 0u;
        Fls_JobSource    = NULL_PTR;
        Fls_JobTarget    = NULL_PTR;
        Fls_JobResult    = MEMIF_JOB_OK;
        Fls_Status       = MEMIF_IDLE;
    }
}

Std_ReturnType Fls_Erase(Fls_AddressType TargetAddress, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_ERASE, FLS_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((Fls_IsRangeValid(TargetAddress, 0u) == FALSE) || (Fls_IsSectorStart(TargetAddress) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_ERASE, FLS_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else if ((Length == 0u) || (Fls_IsRangeValid(TargetAddress, Length) == FALSE) ||
        (Fls_IsSectorEnd(TargetAddress + Length) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_ERASE, FLS_E_PARAM_LENGTH);
        retVal = E_NOT_OK;
    } else {
        retVal = Fls_StartJob(FLS_SID_ERASE, FLS_JOB_ERASE, TargetAddress, Length, NULL_PTR, NULL_PTR);
    }

    return retVal;
}

Std_ReturnType Fls_Write(Fls_AddressType TargetAddress, const uint8* SourceAddressPtr, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_WRITE, FLS_E_UNINIT);
        retVal = E_NOT_OK;
    } else if ((Fls_IsRangeValid(TargetAddress, 0u) == FALSE) || (Fls_IsPageStart(TargetAddress) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_WRITE, FLS_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else if ((Length == 0u) || (Fls_IsRangeValid(TargetAddress, Length) == FALSE) ||
        (Fls_IsPageEnd(TargetAddress + Length) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_WRITE, FLS_E_PARAM_LENGTH);
        retVal = E_NOT_OK;
    } else if (SourceAddressPtr == NULL_PTR) {
        FLS_DET_REPORT(FLS_SID_WRITE, FLS_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else {
        retVal = Fls_StartJob(FLS_SID_WRITE, FLS_JOB_WRITE, TargetAddress, Length, SourceAddressPtr, NULL_PTR);
    }

    return retVal;
}

Std_ReturnType Fls_Read(Fls_AddressType SourceAddress, uint8* TargetAddressPtr, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_READ, FLS_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Fls_IsRangeValid(SourceAddress, 0u) == FALSE) {
        FLS_DET_REPORT(FLS_SID_READ, FLS_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else if ((Length == 0u) || (Fls_IsRangeValid(SourceAddress, Length) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_READ, FLS_E_PARAM_LENGTH);
        retVal = E_NOT_OK;
    } else if (TargetAddressPtr == NULL_PTR) {
        FLS_DET_REPORT(FLS_SID_READ, FLS_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else {
        retVal = Fls_StartJob(FLS_SID_READ, FLS_JOB_READ, SourceAddress, Length, NULL_PTR, TargetAddressPtr);
    }

    return retVal;
}

Std_ReturnType Fls_Compare(Fls_AddressType SourceAddress, const uint8* TargetAddressPtr, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_COMPARE, FLS_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Fls_IsRangeValid(SourceAddress, 0u) == FALSE) {
        FLS_DET_REPORT(FLS_SID_COMPARE, FLS_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else if ((Length == 0u) || (Fls_IsRangeValid(SourceAddress, Length) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_COMPARE, FLS_E_PARAM_LENGTH);
        retVal = E_NOT_OK;
    } else if (TargetAddressPtr == NULL_PTR) {
        FLS_DET_REPORT(FLS_SID_COMPARE, FLS_E_PARAM_DATA);
        retVal = E_NOT_OK;
    } else {
        retVal = Fls_StartJob(FLS_SID_COMPARE, FLS_JOB_COMPARE, SourceAddress, Length, TargetAddressPtr, NULL_PTR);
    }

    return retVal;
}

Std_ReturnType Fls_BlankCheck(Fls_AddressType TargetAddress, Fls_LengthType Length)
{
    Std_ReturnType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_BLANK_CHECK, FLS_E_UNINIT);
        retVal = E_NOT_OK;
    } else if (Fls_IsRangeValid(TargetAddress, 0u) == FALSE) {
        FLS_DET_REPORT(FLS_SID_BLANK_CHECK, FLS_E_PARAM_ADDRESS);
        retVal = E_NOT_OK;
    } else if ((Length == 0u) || (Fls_IsRangeValid(TargetAddress, Length) == FALSE)) {
        FLS_DET_REPORT(FLS_SID_BLANK_CHECK, FLS_E_PARAM_LENGTH);
        retVal = E_NOT_OK;
    } else {
        retVal = Fls_StartJob(FLS_SID_BLANK_CHECK, FLS_JOB_BLANK_CHECK, TargetAddress, Length, NULL_PTR, NULL_PTR);
    }

    return retVal;
}

void Fls_Cancel(void)
{
    boolean canceled = FALSE;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_CANCEL, FLS_E_UNINIT);
    } else {
        SchM_Enter_Fls_FLS_EXCLUSIVE_AREA_0();
        if (Fls_Status == MEMIF_BUSY) {
            Fls_Job       = FLS_JOB_NONE;
            Fls_JobResult = MEMIF_JOB_CANCELED;
            Fls_Status    = MEMIF_IDLE;
            canceled      = TRUE;
        }
        SchM_Exit_Fls_FLS_EXCLUSIVE_AREA_0();

        if ((canceled == TRUE) && (Fls_ConfigPtr->JobErrorNotification != NULL_PTR)) {
            Fls_ConfigPtr->JobErrorNotification();
        }
    }
}

MemIf_StatusType Fls_GetStatus(void)
{
    return Fls_Status;
}

MemIf_JobResultType Fls_GetJobResult(void)
{
    MemIf_JobResultType retVal;

    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_GET_JOB_RESULT, FLS_E_UNINIT);
        retVal = MEMIF_JOB_FAILED;
    } else {
        retVal = Fls_JobResult;
    }

    return retVal;
}

void Fls_SetMode(MemIf_ModeType Mode)
{
    if (Fls_Status == MEMIF_UNINIT) {
        FLS_DET_REPORT(FLS_SID_SET_MODE, FLS_E_UNINIT);
    } else if (Fls_Status == MEMIF_BUSY) {
        FLS_RUNTIME_ERROR(FLS_SID_SET_MODE, FLS_E_BUSY);
    } else {
        Fls_Mode = Mode;
    }
}

void Fls_MainFunction(void)
{
    if (Fls_Status != MEMIF_BUSY) {
        /* nothing to do */
    } else {
        switch (Fls_Job) {
        case FLS_JOB_ERASE:
            Fls_ProcessErase();
            break;
        case FLS_JOB_WRITE:
            Fls_ProcessWrite();
            break;
        case FLS_JOB_READ:
        case FLS_JOB_COMPARE:
        case FLS_JOB_BLANK_CHECK:
            Fls_ProcessReadLike();
            break;
        default:
            Fls_FinishJob(MEMIF_JOB_FAILED);
            break;
        }
    }
}

void Fls_GetVersionInfo(Std_VersionInfoType* VersioninfoPtr)
{
    if (VersioninfoPtr == NULL_PTR) {
        FLS_DET_REPORT(FLS_SID_GET_VERSION_INFO, FLS_E_PARAM_POINTER);
    } else {
        VersioninfoPtr->vendorID         = FLS_VENDOR_ID;
        VersioninfoPtr->moduleID         = FLS_MODULE_ID;
        VersioninfoPtr->sw_major_version = FLS_SW_MAJOR_VERSION;
        VersioninfoPtr->sw_minor_version = FLS_SW_MINOR_VERSION;
        VersioninfoPtr->sw_patch_version = FLS_SW_PATCH_VERSION;
    }
}
