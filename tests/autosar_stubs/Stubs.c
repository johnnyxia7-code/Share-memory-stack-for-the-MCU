/**
 * @file    Stubs.c
 * @brief   Mocks of the AUTOSAR modules and of the TC3xx hardware used by the
 *          host tests of the TC3xx port, the freshness value manager and the
 *          PduR adapter. Test code, not part of the product.
 */
#include <setjmp.h>
#include <string.h>
#include "Stubs.h"
#include "PduR_ShM.h"
#include "Fls_17_Dmu.h"
#include "ShM_Tc3xx_HwSim.h"
#include "ShM_Cmac.h"

/* ========================================================================= */
/* OS and CPU                                                                */
/* ========================================================================= */
#define STUB_MAX_OBJECTS    (16U)
#define STUB_MAX_GRANTS     (64U)
#define STUB_MAX_SEGMENTS   (8U)

typedef struct
{
    ApplicationType application;
    uintptr_t       base;
    uint32_t        size;
    AccessType      rights;
} Stub_GrantType;

typedef struct
{
    bool       enable;
    AccessType rights;
} Stub_OverrideType;

static ApplicationType Stub_Application;
static bool Stub_Supervisor;
static bool Stub_PswRawEnable;
static uint32_t Stub_PswRaw;
static ApplicationType Stub_TaskApp[STUB_MAX_OBJECTS];
static ApplicationType Stub_IsrApp[STUB_MAX_OBJECTS];
static Stub_OverrideType Stub_TaskOverride[STUB_MAX_OBJECTS];
static Stub_OverrideType Stub_IsrOverride[STUB_MAX_OBJECTS];
static Stub_GrantType Stub_Grants[STUB_MAX_GRANTS];
static uint32_t Stub_NumGrants;
static uint32_t Stub_MemoryChecks;

static uint32_t Stub_Segment;
static const volatile void *Stub_SegmentPtr[STUB_MAX_SEGMENTS];
static uint32_t Stub_SegmentVal[STUB_MAX_SEGMENTS];
static uint32_t Stub_NumSegments;
static uint32_t Stub_Dsyncs;

#define STUB_CSFR_WORDS     (0x4000U)   /* offsets 0x0000 .. 0xFFFC */
#define STUB_MAX_MAPPED     (64U)

typedef struct
{
    uintptr_t base;
    uint32_t  size;
    uint32_t  address;
} Stub_MappedType;

static uint32_t Stub_Csfr[STUB_CSFR_WORDS];
static uint32_t Stub_CsfrReads;
static uint32_t Stub_ProtectionSet;
static Stub_MappedType Stub_Mapped[STUB_MAX_MAPPED];
static uint32_t Stub_NumMapped;

typedef void (*Stub_TaskBodyType)(void);

static Stub_TaskBodyType Stub_TaskBody[STUB_MAX_OBJECTS];
static TaskType Stub_RunningTask;
static ISRType Stub_RunningIsr;
static bool Stub_TaskActive;
static jmp_buf Stub_TaskExit;
static bool Stub_ActivateDeferred;
static StatusType Stub_ActivateResult;
static uint32_t Stub_Activations;
static bool Stub_GetTaskIdFails;
static bool Stub_TrapsDisabled;
static uint32_t Stub_Traps;
static ProtectionReturnType Stub_LastProtection;

volatile uint32_t ShM_HwSim_SfrSpace[SHM_HWSIM_SFR_WORDS];

void Stub_Os_SetContext(ApplicationType application, bool supervisor)
{
    Stub_Application = application;
    Stub_Supervisor = supervisor;
}

bool Stub_Os_SetSupervisor(bool supervisor)
{
    const bool previous = Stub_Supervisor;

    Stub_Supervisor = supervisor;
    return previous;
}

void Stub_Os_SetTaskApplication(TaskType task, ApplicationType application)
{
    Stub_TaskApp[task] = application;
}

void Stub_Os_SetIsrApplication(ISRType isr, ApplicationType application)
{
    Stub_IsrApp[isr] = application;
}

void Stub_Os_Grant(ApplicationType application, const volatile void *base, uint32_t size,
                   AccessType rights)
{
    Stub_GrantType *grant = &Stub_Grants[Stub_NumGrants];

    grant->application = application;
    grant->base = (uintptr_t)base;
    grant->size = size;
    grant->rights = rights;
    Stub_NumGrants++;
}

void Stub_Os_ClearGrants(void)
{
    Stub_NumGrants = 0U;
}

void Stub_Os_OverrideTask(TaskType task, bool enable, AccessType rights)
{
    Stub_TaskOverride[task].enable = enable;
    Stub_TaskOverride[task].rights = rights;
}

void Stub_Os_OverrideIsr(ISRType isr, bool enable, AccessType rights)
{
    Stub_IsrOverride[isr].enable = enable;
    Stub_IsrOverride[isr].rights = rights;
}

uint32_t Stub_Os_MemoryCheckCount(void)
{
    return Stub_MemoryChecks;
}

ApplicationType GetApplicationID(void)
{
    return Stub_Application;
}

/* [SWS_Os_00314]: a right that does not hold for the whole area is not
 * reported. A trusted OS-Application may access everything. */
static AccessType Stub_Rights(ApplicationType application, MemoryStartAddressType address,
                              MemorySizeType size)
{
    const uintptr_t first = (uintptr_t)address;
    AccessType rights = 0U;
    uint32_t i;

    if (application == OsApp_Bsw)
    {
        rights = 0x03U;
    }

    for (i = 0U; i < Stub_NumGrants; i++)
    {
        const Stub_GrantType *grant = &Stub_Grants[i];

        if ((grant->application == application) && (first >= grant->base) &&
            ((first + size) <= (grant->base + grant->size)))
        {
            rights |= grant->rights;
        }
    }

    return rights;
}

AccessType CheckTaskMemoryAccess(TaskType TaskID, MemoryStartAddressType Address,
                                 MemorySizeType Size)
{
    AccessType rights = 0U;

    Stub_MemoryChecks++;

    if (TaskID < STUB_MAX_OBJECTS)
    {
        rights = Stub_TaskOverride[TaskID].enable
                     ? Stub_TaskOverride[TaskID].rights
                     : Stub_Rights(Stub_TaskApp[TaskID], Address, Size);
    }

    return rights;
}

AccessType CheckISRMemoryAccess(ISRType ISRID, MemoryStartAddressType Address,
                                MemorySizeType Size)
{
    AccessType rights = 0U;

    Stub_MemoryChecks++;

    if (ISRID < STUB_MAX_OBJECTS)
    {
        rights = Stub_IsrOverride[ISRID].enable
                     ? Stub_IsrOverride[ISRID].rights
                     : Stub_Rights(Stub_IsrApp[ISRID], Address, Size);
    }

    return rights;
}

void Stub_Hw_SetPswRaw(bool enable, uint32_t psw)
{
    Stub_PswRawEnable = enable;
    Stub_PswRaw = psw;
}

void Stub_Hw_SetSegment(uint32_t segment)
{
    Stub_Segment = segment;
}

void Stub_Hw_SetSegmentOf(const volatile void *pointer, uint32_t segment)
{
    Stub_SegmentPtr[Stub_NumSegments] = pointer;
    Stub_SegmentVal[Stub_NumSegments] = segment;
    Stub_NumSegments++;
}

volatile uint32_t *Stub_Hw_Sfr(uint32_t address)
{
    return &ShM_HwSim_SfrSpace[SHM_HWSIM_SFR_INDEX(address)];
}

uint32_t Stub_Hw_DsyncCount(void)
{
    return Stub_Dsyncs;
}

void Stub_Os_SetTaskBody(TaskType task, void (*body)(void))
{
    Stub_TaskBody[task] = body;
}

void Stub_Os_DeferActivation(bool defer)
{
    Stub_ActivateDeferred = defer;
}

void Stub_Os_SetActivateResult(StatusType result)
{
    Stub_ActivateResult = result;
}

uint32_t Stub_Os_ActivationCount(void)
{
    return Stub_Activations;
}

void Stub_Os_FailGetTaskId(bool fail)
{
    Stub_GetTaskIdFails = fail;
}

uint32_t Stub_Os_TrapCount(void)
{
    return Stub_Traps;
}

ProtectionReturnType Stub_Os_LastProtectionReturn(void)
{
    return Stub_LastProtection;
}

void Stub_Hw_DisableTraps(bool disable)
{
    Stub_TrapsDisabled = disable;
}

/* The activated task has the higher priority: it runs to its end, or until
 * the OS terminates it, before ActivateTask returns. */
static void Stub_Os_RunTask(TaskType task)
{
    Stub_RunningTask = task;
    Stub_TaskActive = true;

    if (setjmp(Stub_TaskExit) == 0)
    {
        Stub_TaskBody[task]();
    }

    Stub_TaskActive = false;
    Stub_RunningTask = INVALID_TASK;
}

StatusType ActivateTask(TaskType TaskID)
{
    StatusType result = Stub_ActivateResult;

    if (result == E_OK)
    {
        if ((TaskID >= STUB_MAX_OBJECTS) || (Stub_TaskBody[TaskID] == NULL))
        {
            result = E_OS_ID;
        }
        else
        {
            Stub_Activations++;

            if (!Stub_ActivateDeferred)
            {
                Stub_Os_RunTask(TaskID);
            }
        }
    }

    return result;
}

StatusType GetTaskID(TaskRefType TaskID)
{
    StatusType result = E_OS_ID;

    if (!Stub_GetTaskIdFails)
    {
        *TaskID = Stub_RunningTask;
        result = E_OK;
    }

    return result;
}

/* The OS part of a protection error: the hook runs in supervisor mode and
 * sees the task and OS-Application in which the error occurred. */
static void Stub_Os_CallProtectionHook(StatusType error)
{
    const bool supervisor = Stub_Supervisor;

    Stub_Supervisor = true;
    Stub_LastProtection = ProtectionHook(error);
    Stub_Supervisor = supervisor;
}

ISRType GetISRID(void)
{
    return Stub_RunningIsr;
}

ProtectionReturnType Stub_Os_RaiseProtectionIsr(StatusType error, ISRType isr, TaskType task)
{
    const TaskType running = Stub_RunningTask;

    Stub_RunningTask = task;
    Stub_RunningIsr = isr;
    Stub_Os_CallProtectionHook(error);
    Stub_RunningIsr = INVALID_ISR;
    Stub_RunningTask = running;

    return Stub_LastProtection;
}

ProtectionReturnType Stub_Os_RaiseProtection(StatusType error, TaskType task)
{
    return Stub_Os_RaiseProtectionIsr(error, INVALID_ISR, task);
}

/* What the MPU of the core does with a data access of the running context:
 * its own evaluation of the protection registers, independent of the port. */
static bool Stub_Hw_MpuAllows(const volatile void *target, bool write)
{
    const uint32_t address = ShM_HwSim_Address(target);
    const uint32_t set = Stub_ProtectionSet;
    bool allowed = Stub_TrapsDisabled || ((Stub_Hw_GetCsfr(0xFE14U) & 0x2U) == 0U);

    if ((!allowed) && (set < 6U))
    {
        const uint32_t enableBase = write ? 0xE020U : 0xE010U;
        const uint32_t enable = Stub_Hw_GetCsfr((set < 4U) ? (enableBase + (4U * set))
                                                           : (enableBase + 0x40U + (4U * (set - 4U))));
        uint32_t range;

        for (range = 0U; range < 18U; range++)
        {
            const uint32_t lower = Stub_Hw_GetCsfr(0xC000U + (8U * range)) & ~7U;
            const uint32_t upper = Stub_Hw_GetCsfr(0xC004U + (8U * range)) & ~7U;

            if ((((enable >> range) & 1U) != 0U) && (address >= lower) && (address < upper))
            {
                allowed = true;
            }
        }
    }

    return allowed;
}

/* Memory protection trap: the OS calls the hook; whatever it answers, the
 * faulting task does not continue. */
static void Stub_Hw_Trap(void)
{
    Stub_Traps++;
    Stub_Os_CallProtectionHook(E_OS_PROTECTION_MEMORY);

    if (Stub_TaskActive)
    {
        longjmp(Stub_TaskExit, 1);
    }
}

void ShM_HwSim_ProbeWrite(volatile uint32_t *target, uint32_t value)
{
    if (Stub_Hw_MpuAllows(target, true))
    {
        *target = value;
    }
    else
    {
        Stub_Hw_Trap();
    }
}

uint32_t ShM_HwSim_ProbeRead(const volatile uint32_t *target)
{
    uint32_t value = 0U;

    if (Stub_Hw_MpuAllows(target, false))
    {
        value = *target;
    }
    else
    {
        Stub_Hw_Trap();
    }

    return value;
}

void Stub_Hw_SetCsfr(uint32_t offset, uint32_t value)
{
    Stub_Csfr[(offset >> 2U) % STUB_CSFR_WORDS] = value;
}

uint32_t Stub_Hw_GetCsfr(uint32_t offset)
{
    return Stub_Csfr[(offset >> 2U) % STUB_CSFR_WORDS];
}

void Stub_Hw_SetProtectionSet(uint32_t set)
{
    Stub_ProtectionSet = set;
}

void Stub_Hw_ClearObjects(void)
{
    Stub_NumMapped = 0U;
}

void Stub_Hw_MapObject(const volatile void *object, uint32_t size, uint32_t address)
{
    if (Stub_NumMapped >= STUB_MAX_MAPPED)
    {
        return;     /* the object keeps address 0, which every check rejects */
    }

    Stub_Mapped[Stub_NumMapped].base = (uintptr_t)object;
    Stub_Mapped[Stub_NumMapped].size = size;
    Stub_Mapped[Stub_NumMapped].address = address;
    Stub_NumMapped++;
}

uint32_t Stub_Hw_CsfrReadCount(void)
{
    return Stub_CsfrReads;
}

uint32_t ShM_HwSim_ReadCsfr(uint32_t offset)
{
    Stub_CsfrReads++;

    return Stub_Hw_GetCsfr(offset);
}

/* Address of an object on the target; 0 for an object the test did not place. */
uint32_t ShM_HwSim_Address(const volatile void *pointer)
{
    const uintptr_t value = (uintptr_t)pointer;
    uint32_t address = 0U;
    uint32_t i;

    for (i = 0U; i < Stub_NumMapped; i++)
    {
        if ((value >= Stub_Mapped[i].base) && ((value - Stub_Mapped[i].base) < Stub_Mapped[i].size))
        {
            address = Stub_Mapped[i].address + (uint32_t)(value - Stub_Mapped[i].base);
        }
    }

    return address;
}

uint32_t ShM_HwSim_ReadPsw(void)
{
    /* PSW.IO = 2 (supervisor) or 0 (user-0), PSW.PRS / PRS2 = active
     * protection set, some other bits set */
    const uint32_t psw = (Stub_Supervisor ? 0x00000981U : 0x00000181U) |
                         ((Stub_ProtectionSet & 0x3U) << 12U) |
                         ((Stub_ProtectionSet & 0x4U) << 13U);

    return Stub_PswRawEnable ? Stub_PswRaw : psw;
}

void ShM_HwSim_Dsync(void)
{
    Stub_Dsyncs++;
}

uint32_t ShM_HwSim_Segment(const volatile void *pointer)
{
    uint32_t segment = Stub_Segment;
    uint32_t i;

    for (i = 0U; i < Stub_NumSegments; i++)
    {
        if (Stub_SegmentPtr[i] == pointer)
        {
            segment = Stub_SegmentVal[i];
        }
    }

    return segment;
}

/* ========================================================================= */
/* Csm: AES-128 CMAC, streaming, synchronous                                 */
/* ========================================================================= */
#define STUB_CSM_JOBS       (16U)

typedef struct
{
    bool            hasKey;
    bool            active;
    uint8_t         key[16];
    ShM_CmacCtxType ctx;
} Stub_CsmJobType;

static Stub_CsmJobType Stub_CsmJobs[STUB_CSM_JOBS];
static uint32_t Stub_CsmCalls;
static uint32_t Stub_CsmFailNth;
static Std_ReturnType Stub_CsmFailResult;
static uint32_t Stub_CsmFailRun;
static uint32_t Stub_CsmReadyAt;
static uint32_t Stub_NvMReadyAt;
static Std_ReturnType Stub_CsmFailRunResult;
static uint32 Stub_CsmMacLength;
static uint32 Stub_CsmLastJob;
static uint32 Stub_CsmLastVerifyBits;
static bool Stub_CsmNoVerifyResult;

void Stub_Csm_SetJobKey(uint32 jobId, const uint8_t *key)
{
    Stub_CsmJobs[jobId].hasKey = true;
    (void)memcpy(Stub_CsmJobs[jobId].key, key, 16U);
}

void Stub_Csm_FailCall(uint32_t nth, Std_ReturnType result)
{
    Stub_CsmFailNth = nth;
    Stub_CsmFailResult = result;
}

void Stub_Csm_ReadyAt(uint32_t ticks)
{
    Stub_CsmReadyAt = ticks;
}

void Stub_NvM_ReadyAt(uint32_t ticks)
{
    Stub_NvMReadyAt = ticks;
}

void Stub_Csm_FailCalls(uint32_t count, Std_ReturnType result)
{
    Stub_CsmFailRun = count;
    Stub_CsmFailRunResult = result;
}

void Stub_Csm_SetMacLength(uint32 length)
{
    Stub_CsmMacLength = length;
}

uint32_t Stub_Csm_CallCount(void)
{
    return Stub_CsmCalls;
}

uint32 Stub_Csm_LastJob(void)
{
    return Stub_CsmLastJob;
}

uint32 Stub_Csm_LastVerifyBits(void)
{
    return Stub_CsmLastVerifyBits;
}

void Stub_Csm_NoVerifyResult(bool none)
{
    Stub_CsmNoVerifyResult = none;
}

/* Common part of generate and verify. Returns E_OK and the tag at FINISH. */
static Std_ReturnType Stub_Csm_Process(uint32 jobId, Crypto_OperationModeType mode,
                                       const uint8 *dataPtr, uint32 dataLength, uint8_t *tag)
{
    Std_ReturnType ret = E_NOT_OK;

    Stub_CsmCalls++;
    Stub_CsmLastJob = jobId;

    if (Stub_Gpt_Now() < Stub_CsmReadyAt)
    {
        /* the HSM has not started yet */
        return E_NOT_OK;
    }

    if (Stub_CsmFailRun != 0U)
    {
        Stub_CsmFailRun--;
        return Stub_CsmFailRunResult;
    }

    if (Stub_CsmFailNth != 0U)
    {
        Stub_CsmFailNth--;

        if (Stub_CsmFailNth == 0U)
        {
            return Stub_CsmFailResult;
        }
    }

    if ((jobId < STUB_CSM_JOBS) && Stub_CsmJobs[jobId].hasKey)
    {
        Stub_CsmJobType *job = &Stub_CsmJobs[jobId];

        ret = E_OK;

        if ((mode & CRYPTO_OPERATIONMODE_START) != 0U)
        {
            ShM_Cmac_Start(&job->ctx, job->key);
            job->active = true;
        }

        if (!job->active)
        {
            ret = E_NOT_OK;
        }
        else
        {
            if ((mode & CRYPTO_OPERATIONMODE_UPDATE) != 0U)
            {
                ShM_Cmac_Update(&job->ctx, dataPtr, (uint32_t)dataLength);
            }

            if ((mode & CRYPTO_OPERATIONMODE_FINISH) != 0U)
            {
                ShM_Cmac_Finish(&job->ctx, tag);
                job->active = false;
            }
        }
    }

    return ret;
}

Std_ReturnType Csm_MacGenerate(uint32 jobId, Crypto_OperationModeType mode,
                               const uint8 *dataPtr, uint32 dataLength,
                               uint8 *macPtr, uint32 *macLengthPtr)
{
    uint8_t tag[16];
    const Std_ReturnType ret = Stub_Csm_Process(jobId, mode, dataPtr, dataLength, tag);

    if ((ret == E_OK) && ((mode & CRYPTO_OPERATIONMODE_FINISH) != 0U))
    {
        const uint32 length = (Stub_CsmMacLength < *macLengthPtr) ? Stub_CsmMacLength
                                                                  : *macLengthPtr;

        (void)memcpy(macPtr, tag, (size_t)length);
        *macLengthPtr = length;
    }

    return ret;
}

Std_ReturnType Csm_MacVerify(uint32 jobId, Crypto_OperationModeType mode,
                             const uint8 *dataPtr, uint32 dataLength,
                             const uint8 *macPtr, const uint32 macLength,
                             Crypto_VerifyResultType *verifyPtr)
{
    uint8_t tag[16];
    const Std_ReturnType ret = Stub_Csm_Process(jobId, mode, dataPtr, dataLength, tag);

    if ((ret == E_OK) && ((mode & CRYPTO_OPERATIONMODE_FINISH) != 0U))
    {
        Stub_CsmLastVerifyBits = macLength;

        if (!Stub_CsmNoVerifyResult)
        {
            *verifyPtr = ((macLength == 128U) && (memcmp(tag, macPtr, 16U) == 0))
                             ? CRYPTO_E_VER_OK : CRYPTO_E_VER_NOT_OK;
        }
    }

    return ret;
}

/* ========================================================================= */
/* Fee: two blocks, asynchronous jobs                                        */
/* ========================================================================= */
static uint8_t Stub_FeeData[STUB_FEE_BLOCKS][STUB_FEE_BLOCK_LEN];
static MemIf_JobResultType Stub_FeeState[STUB_FEE_BLOCKS];
static MemIf_StatusType Stub_FeeStatus;
static MemIf_JobResultType Stub_FeeResult;
static Stub_Fee_OpType Stub_FeeOp;
static uint32_t Stub_FeeBlockIndex;
static uint8 *Stub_FeeReadPtr;
static uint16 Stub_FeeReadLen;
static uint8_t Stub_FeeWriteData[STUB_FEE_BLOCK_LEN];
static uint32_t Stub_FeeRemaining;
static uint32_t Stub_FeeJobCycles;
static uint32_t Stub_FeeFailNth[3];
static MemIf_JobResultType Stub_FeeFailResult[3];
static uint32_t Stub_FeeRejectNth[3];
static uint32_t Stub_FeeCorruptNth;
static uint32_t Stub_FeeLoseNth;
static uint32_t Stub_FeeWrites;
static uint32_t Stub_FeeCancels;
static uint32_t Stub_FlsMains;
static MemIf_JobResultType Stub_FeeForced;
static bool Stub_FeeForce;

void Stub_Fee_SetBlock(uint32_t index, const uint8_t *data, MemIf_JobResultType readResult)
{
    if (data != NULL)
    {
        (void)memcpy(Stub_FeeData[index], data, STUB_FEE_BLOCK_LEN);
    }

    Stub_FeeState[index] = readResult;
}

const uint8_t *Stub_Fee_Block(uint32_t index)
{
    return Stub_FeeData[index];
}

MemIf_JobResultType Stub_Fee_BlockState(uint32_t index)
{
    return Stub_FeeState[index];
}

void Stub_Fee_SetJobCycles(uint32_t cycles)
{
    Stub_FeeJobCycles = cycles;
}

void Stub_Fee_FailJob(Stub_Fee_OpType op, uint32_t nth, MemIf_JobResultType result)
{
    Stub_FeeFailNth[op] = nth;
    Stub_FeeFailResult[op] = result;
}

void Stub_Fee_RejectRequest(Stub_Fee_OpType op, uint32_t nth)
{
    Stub_FeeRejectNth[op] = nth;
}

void Stub_Fee_CorruptWrite(uint32_t nth)
{
    Stub_FeeCorruptNth = nth;
}

void Stub_Fee_LoseWrite(uint32_t nth)
{
    Stub_FeeLoseNth = nth;
}

uint32_t Stub_Fee_WriteCount(void)
{
    return Stub_FeeWrites;
}

uint32_t Stub_Fee_CancelCount(void)
{
    return Stub_FeeCancels;
}

uint32_t Stub_Fee_FlsMainCount(void)
{
    return Stub_FlsMains;
}

static bool Stub_Fee_BlockIndex(uint16 blockNumber, uint32_t *index)
{
    bool known = true;

    if (blockNumber == FeeConf_FeeBlockConfiguration_ShM_FvM_A)
    {
        *index = 0U;
    }
    else if (blockNumber == FeeConf_FeeBlockConfiguration_ShM_FvM_B)
    {
        *index = 1U;
    }
    else
    {
        known = false;
    }

    return known;
}

/* true if the request is accepted [SWS_Fee_00022, SWS_Fee_00172] */
static bool Stub_Fee_Accept(Stub_Fee_OpType op, uint16 blockNumber)
{
    bool accept = ((Stub_FeeStatus == MEMIF_IDLE) &&
                   Stub_Fee_BlockIndex(blockNumber, &Stub_FeeBlockIndex));

    if (Stub_FeeRejectNth[op] != 0U)
    {
        Stub_FeeRejectNth[op]--;

        if (Stub_FeeRejectNth[op] == 0U)
        {
            accept = false;
        }
    }

    if (accept)
    {
        Stub_FeeOp = op;
        Stub_FeeStatus = MEMIF_BUSY;
        Stub_FeeResult = MEMIF_JOB_PENDING;
        Stub_FeeRemaining = Stub_FeeJobCycles;
        Stub_FeeForce = false;

        if (Stub_FeeFailNth[op] != 0U)
        {
            Stub_FeeFailNth[op]--;

            if (Stub_FeeFailNth[op] == 0U)
            {
                Stub_FeeForce = true;
                Stub_FeeForced = Stub_FeeFailResult[op];
            }
        }
    }

    return accept;
}

Std_ReturnType Fee_Read(uint16 BlockNumber, uint16 BlockOffset, uint8 *DataBufferPtr,
                        uint16 Length)
{
    Std_ReturnType ret = E_NOT_OK;

    if ((BlockOffset == 0U) && (Length == STUB_FEE_BLOCK_LEN) &&
        Stub_Fee_Accept(STUB_FEE_OP_READ, BlockNumber))
    {
        Stub_FeeReadPtr = DataBufferPtr;
        Stub_FeeReadLen = Length;
        ret = E_OK;
    }

    return ret;
}

Std_ReturnType Fee_Write(uint16 BlockNumber, const uint8 *DataBufferPtr)
{
    Std_ReturnType ret = E_NOT_OK;

    if (Stub_Fee_Accept(STUB_FEE_OP_WRITE, BlockNumber))
    {
        (void)memcpy(Stub_FeeWriteData, DataBufferPtr, STUB_FEE_BLOCK_LEN);
        ret = E_OK;
    }

    return ret;
}

void Fee_Cancel(void)
{
    Stub_FeeCancels++;

    if (Stub_FeeStatus == MEMIF_BUSY)
    {
        Stub_FeeStatus = MEMIF_IDLE;
        Stub_FeeResult = MEMIF_JOB_CANCELED;
        Stub_FeeOp = STUB_FEE_OP_NONE;
    }
}

MemIf_StatusType Fee_GetStatus(void)
{
    return Stub_FeeStatus;
}

MemIf_JobResultType Fee_GetJobResult(void)
{
    return Stub_FeeResult;
}

static void Stub_Fee_Finish(void)
{
    const uint32_t index = Stub_FeeBlockIndex;

    if (Stub_FeeForce)
    {
        Stub_FeeResult = Stub_FeeForced;

        if (Stub_FeeOp == STUB_FEE_OP_WRITE)
        {
            /* interrupted write: the old instance of the block is lost */
            Stub_FeeState[index] = MEMIF_BLOCK_INCONSISTENT;
        }
    }
    else if (Stub_FeeOp == STUB_FEE_OP_READ)
    {
        Stub_FeeResult = Stub_FeeState[index];

        if (Stub_FeeResult == MEMIF_JOB_OK)
        {
            (void)memcpy(Stub_FeeReadPtr, Stub_FeeData[index], (size_t)Stub_FeeReadLen);
        }
    }
    else
    {
        bool lost = false;

        if (Stub_FeeLoseNth != 0U)
        {
            Stub_FeeLoseNth--;
            lost = (Stub_FeeLoseNth == 0U);
        }

        if (!lost)
        {
            (void)memcpy(Stub_FeeData[index], Stub_FeeWriteData, STUB_FEE_BLOCK_LEN);
            Stub_FeeState[index] = MEMIF_JOB_OK;
        }

        Stub_FeeResult = MEMIF_JOB_OK;
        Stub_FeeWrites++;

        if (Stub_FeeCorruptNth != 0U)
        {
            Stub_FeeCorruptNth--;

            if (Stub_FeeCorruptNth == 0U)
            {
                Stub_FeeData[index][5] ^= 0x10U;
            }
        }
    }

    Stub_FeeStatus = MEMIF_IDLE;
    Stub_FeeOp = STUB_FEE_OP_NONE;
}

void Fee_MainFunction(void)
{
    if (Stub_FeeStatus == MEMIF_BUSY)
    {
        if (Stub_FeeRemaining > 1U)
        {
            Stub_FeeRemaining--;
        }
        else
        {
            Stub_Fee_Finish();
        }
    }
}

void Fls_17_Dmu_MainFunction(void)
{
    Stub_FlsMains++;
}

/* ========================================================================= */
/* PduR                                                                      */
/* ========================================================================= */
static Stub_PduR_RxType Stub_PduRRx[STUB_PDUR_LOG];
static uint32_t Stub_PduRRxCount;
static uint32_t Stub_PduRTxConfCount;
static PduIdType Stub_PduRTxConfId;
static Std_ReturnType Stub_PduRTxConfResult;

void PduR_ShMRxIndication(PduIdType RxPduId, const PduInfoType *PduInfoPtr)
{
    if (Stub_PduRRxCount < STUB_PDUR_LOG)
    {
        Stub_PduR_RxType *entry = &Stub_PduRRx[Stub_PduRRxCount];

        entry->id = RxPduId;
        entry->length = PduInfoPtr->SduLength;
        entry->hasMetaData = (PduInfoPtr->MetaDataPtr != NULL);
        (void)memcpy(entry->data, PduInfoPtr->SduDataPtr,
                     (PduInfoPtr->SduLength < STUB_PDUR_DATA) ? PduInfoPtr->SduLength
                                                              : STUB_PDUR_DATA);
    }

    Stub_PduRRxCount++;
}

void PduR_ShMTxConfirmation(PduIdType TxPduId, Std_ReturnType result)
{
    Stub_PduRTxConfCount++;
    Stub_PduRTxConfId = TxPduId;
    Stub_PduRTxConfResult = result;
}

uint32_t Stub_PduR_RxCount(void)
{
    return Stub_PduRRxCount;
}

const Stub_PduR_RxType *Stub_PduR_Rx(uint32_t index)
{
    return &Stub_PduRRx[index];
}

uint32_t Stub_PduR_TxConfCount(void)
{
    return Stub_PduRTxConfCount;
}

PduIdType Stub_PduR_LastTxConfId(void)
{
    return Stub_PduRTxConfId;
}

Std_ReturnType Stub_PduR_LastTxConfResult(void)
{
    return Stub_PduRTxConfResult;
}

void Stub_PduR_Clear(void)
{
    (void)memset(Stub_PduRRx, 0, sizeof(Stub_PduRRx));
    Stub_PduRRxCount = 0U;
    Stub_PduRTxConfCount = 0U;
    Stub_PduRTxConfId = 0xFFFFU;
    Stub_PduRTxConfResult = E_NOT_OK;
}

/* ========================================================================= */
/* SMU                                                                       */
/* ========================================================================= */

#define STUB_SMU_ADDR_CMD   (0xF0036820U)
#define STUB_SMU_ADDR_STS   (0xF0036824U)
#define STUB_SMU_ADDR_DBG   (0xF0036838U)
#define STUB_SMU_ADDR_AG10  (0xF00369E8U)
#define STUB_SMU_COMMANDS   (16U)

static uint32_t Stub_SmuState;
static uint32_t Stub_SmuStatus;
static uint32_t Stub_SmuAlarms;
static bool Stub_SmuFsp;
static bool Stub_SmuToFault;
static bool Stub_SmuLoseAlarm;
static bool Stub_SmuFail[STUB_SMU_COMMANDS];
static uint32_t Stub_SmuCount[STUB_SMU_COMMANDS];
static uint32_t Stub_SmuIllegal;

uint32_t ShM_HwSim_SmuRead(uint32_t address)
{
    uint32_t value = 0U;

    if (address == STUB_SMU_ADDR_DBG)
    {
        value = Stub_SmuState;
    }
    else if (address == STUB_SMU_ADDR_STS)
    {
        value = Stub_SmuStatus;
    }
    else if (address == STUB_SMU_ADDR_AG10)
    {
        value = Stub_SmuAlarms;
    }
    else
    {
        /* SMU_CMD and everything else read as 0 */
    }
    return value;
}

static void (*Stub_SmuHook)(void);

void Stub_Smu_OnAlarm(void (*hook)(void))
{
    Stub_SmuHook = hook;
}

void ShM_HwSim_SmuWrite(uint32_t address, uint32_t value)
{
    if ((address != STUB_SMU_ADDR_CMD) || !Stub_Supervisor)
    {
        Stub_SmuIllegal++;
    }
    else
    {
        const uint32_t command = value & 0xFU;
        const uint32_t argument = (value >> 4U) & 0xFU;
        bool failed = Stub_SmuFail[command];

        Stub_SmuCount[command]++;

        if ((command == STUB_SMU_CMD_ALARM) && (Stub_SmuHook != NULL))
        {
            Stub_SmuHook();
        }

        if (!failed)
        {
            if (command == STUB_SMU_CMD_ALARM)
            {
                /* by command only in the RUN and in the FAULT state */
                if (Stub_SmuState == STUB_SMU_START)
                {
                    failed = true;
                }
                else if (!Stub_SmuLoseAlarm)
                {
                    Stub_SmuAlarms |= ((uint32_t)1U << argument);
                    if (Stub_SmuToFault)
                    {
                        Stub_SmuState = STUB_SMU_FAULT;
                        Stub_SmuFsp = true;
                    }
                }
                else
                {
                    /* accepted, no alarm */
                }
            }
            else if (command == STUB_SMU_CMD_FSP)
            {
                Stub_SmuFsp = true;
            }
            else
            {
                failed = true;
            }
        }

        Stub_SmuStatus = (value & 0xFFU) | (failed ? 0x100U : 0U);
    }
}

void Stub_Smu_SetState(uint32_t state)
{
    Stub_SmuState = state;
}

uint32_t Stub_Smu_State(void)
{
    return Stub_SmuState;
}

void Stub_Smu_AlarmLeadsToFault(bool enable)
{
    Stub_SmuToFault = enable;
}

void Stub_Smu_FailCommand(uint32_t command, bool fail)
{
    Stub_SmuFail[command & 0xFU] = fail;
}

void Stub_Smu_LoseAlarm(bool lose)
{
    Stub_SmuLoseAlarm = lose;
}

uint32_t Stub_Smu_Alarms(void)
{
    return Stub_SmuAlarms;
}

bool Stub_Smu_FspActive(void)
{
    return Stub_SmuFsp;
}

uint32_t Stub_Smu_Commands(uint32_t command)
{
    return Stub_SmuCount[command & 0xFU];
}

uint32_t Stub_Smu_IllegalWrites(void)
{
    return Stub_SmuIllegal;
}

/* ========================================================================= */
/* WdgM                                                                      */
/* ========================================================================= */

#define STUB_WDGM_ENTITIES  (8U)

static uint32_t Stub_WdgMCount[STUB_WDGM_ENTITIES];
static uint32_t Stub_WdgMSince[STUB_WDGM_ENTITIES];
static bool Stub_WdgMSupervised[STUB_WDGM_ENTITIES];
static uint32_t Stub_WdgMResets;
static bool Stub_WdgMExpired;
static Std_ReturnType Stub_WdgMResult;

Std_ReturnType WdgM_CheckpointReached(WdgM_SupervisedEntityIdType SEID,
                                      WdgM_CheckpointIdType CheckpointID)
{
    (void)CheckpointID;
    Stub_WdgMCount[SEID % STUB_WDGM_ENTITIES]++;
    Stub_WdgMSince[SEID % STUB_WDGM_ENTITIES]++;
    return Stub_WdgMResult;
}

void WdgM_PerformReset(void)
{
    Stub_WdgMResets++;
}

uint32_t Stub_WdgM_Indications(WdgM_SupervisedEntityIdType entity)
{
    return Stub_WdgMCount[entity % STUB_WDGM_ENTITIES];
}

uint32_t Stub_WdgM_Resets(void)
{
    return Stub_WdgMResets;
}

void Stub_WdgM_SetResult(Std_ReturnType result)
{
    Stub_WdgMResult = result;
}

void Stub_WdgM_Supervise(WdgM_SupervisedEntityIdType entity)
{
    Stub_WdgMSupervised[entity % STUB_WDGM_ENTITIES] = true;
}

bool Stub_WdgM_SupervisionCycle(void)
{
    uint32_t i;

    if (Stub_WdgMResets != 0U)
    {
        Stub_WdgMExpired = true;
    }
    for (i = 0U; i < STUB_WDGM_ENTITIES; i++)
    {
        if (Stub_WdgMSupervised[i] && (Stub_WdgMSince[i] == 0U))
        {
            Stub_WdgMExpired = true;
        }
        Stub_WdgMSince[i] = 0U;
    }
    return !Stub_WdgMExpired;
}

/* ========================================================================= */
/* Dem / IdsM                                                                */
/* ========================================================================= */
#define STUB_DIAG_IDS       (16U)

static uint32_t Stub_DemCount[STUB_DIAG_IDS];
static uint32_t Stub_DemTotal;
static uint32_t Stub_IdsMCount[STUB_DIAG_IDS];
static uint32_t Stub_IdsMTotal;
static uint8_t Stub_IdsMContext[4];

Std_ReturnType Dem_SetEventStatus(Dem_EventIdType EventId, Dem_EventStatusType EventStatus)
{
    if (EventStatus == DEM_EVENT_STATUS_FAILED)
    {
        Stub_DemCount[EventId & 0xFU]++;
        Stub_DemTotal++;
    }

    return E_OK;
}

void IdsM_SetSecurityEvent(IdsM_SecurityEventIdType securityEventId)
{
    Stub_IdsMCount[securityEventId & 0xFU]++;
    Stub_IdsMTotal++;
}

void IdsM_SetSecurityEventWithContextData(IdsM_SecurityEventIdType securityEventId,
                                          const uint8 *contextData, uint16 contextDataSize)
{
    Stub_IdsMCount[securityEventId & 0xFU]++;
    Stub_IdsMTotal++;

    if (contextDataSize == sizeof(Stub_IdsMContext))
    {
        (void)memcpy(Stub_IdsMContext, contextData, sizeof(Stub_IdsMContext));
    }
}

uint32_t Stub_Dem_Count(Dem_EventIdType event)
{
    return Stub_DemCount[event & 0xFU];
}

uint32_t Stub_Dem_Total(void)
{
    return Stub_DemTotal;
}

uint32_t Stub_IdsM_Count(IdsM_SecurityEventIdType event)
{
    return Stub_IdsMCount[event & 0xFU];
}

uint32_t Stub_IdsM_Total(void)
{
    return Stub_IdsMTotal;
}

const uint8_t *Stub_IdsM_LastContext(void)
{
    return Stub_IdsMContext;
}

/* ========================================================================= */
/* ========================================================================= */
/* Mcu, reset                                                                */
/* ========================================================================= */

/* ------------------------------------------------------------------------- */
/* NvM: one block of management type NVM_BLOCK_REDUNDANT (two NV blocks with */
/* a CRC of the NVRAM Manager), one job at a time, the data is taken when    */
/* a copy is written                                                         */
/* ------------------------------------------------------------------------- */

#define STUB_NVM_OPS    (3U)

#define STUB_NVM_EMPTY   (0U)   /* never written                              */
#define STUB_NVM_VALID   (1U)
#define STUB_NVM_DEFECT  (2U)   /* the NVRAM Manager finds it damaged         */

static uint8_t Stub_NvMBlock[STUB_NVM_COPIES][STUB_NVM_BLOCK_LEN];
static uint8_t Stub_NvMState[STUB_NVM_COPIES];
static uint32_t Stub_NvMLastRead;      /* the copy the last read job delivered */
static uint32_t Stub_NvMPhase;         /* copies the write job has written     */
static bool Stub_NvMRecover;
static uint32_t Stub_NvMRecoveries;
static Stub_NvM_OpType Stub_NvMJob;
static uint32_t Stub_NvMRemaining;
static uint32_t Stub_NvMJobCycles;
static const uint8_t *Stub_NvMSource;
static uint8_t *Stub_NvMDestination;
static uint8_t Stub_NvMShadow[STUB_NVM_BLOCK_LEN];
static NvM_RequestResultType Stub_NvMResult;
static NvM_RequestResultType Stub_NvMJobResult;
static uint32_t Stub_NvMFailCount[STUB_NVM_OPS];
static NvM_RequestResultType Stub_NvMFailResult[STUB_NVM_OPS];
static uint32_t Stub_NvMRejectCount[STUB_NVM_OPS];
static uint32_t Stub_NvMRequests[STUB_NVM_OPS];
static uint32_t Stub_NvMRefused;
static uint32_t Stub_NvMRejected;
static uint32_t Stub_NvMMainCount;
static uint32_t Stub_NvMViolations;
static bool Stub_NvMStall;
static bool Stub_NvMMarkBuffer;
static uint32_t Stub_NvMStallRuns;
static bool Stub_NvMFailedReadCopies;
static bool Stub_NvMReadWithoutData;
static bool Stub_NvMFailStatus;
static uint32_t Stub_NvMFailStatusAfter;
static uint32_t Stub_NvMStatusCalls;
static bool Stub_NvMTear;

void Stub_NvM_SetBlock(const void *data)
{
    Stub_NvM_SetCopy(0U, data);
    Stub_NvM_SetCopy(1U, data);
    Stub_NvMLastRead = 0U;
}

void Stub_NvM_SetCopy(uint32_t copy, const void *data)
{
    Stub_NvMState[copy] = (data != NULL) ? STUB_NVM_VALID : STUB_NVM_EMPTY;

    if (data != NULL)
    {
        (void)memcpy(Stub_NvMBlock[copy], data, STUB_NVM_BLOCK_LEN);
    }
}

void Stub_NvM_DamageCopy(uint32_t copy)
{
    Stub_NvMBlock[copy][5] ^= 0x40U;
    Stub_NvMState[copy] = STUB_NVM_DEFECT;
}

const void *Stub_NvM_Copy(uint32_t copy)
{
    return (Stub_NvMState[copy] == STUB_NVM_VALID) ? Stub_NvMBlock[copy] : NULL;
}

void Stub_NvM_Recover(bool recover)
{
    Stub_NvMRecover = recover;
}

uint32_t Stub_NvM_Recoveries(void)
{
    return Stub_NvMRecoveries;
}

const void *Stub_NvM_Block(void)
{
    const void *block = Stub_NvM_Copy(0U);

    return (block != NULL) ? block : Stub_NvM_Copy(1U);
}

void Stub_NvM_SetJobCycles(uint32_t cycles)
{
    Stub_NvMJobCycles = cycles;
}

void Stub_NvM_FailJobs(Stub_NvM_OpType op, uint32_t count, NvM_RequestResultType result)
{
    Stub_NvMFailCount[op] = count;
    Stub_NvMFailResult[op] = result;
}

void Stub_NvM_RejectRequests(Stub_NvM_OpType op, uint32_t count)
{
    Stub_NvMRejectCount[op] = count;
}

void Stub_NvM_Stall(bool stall)
{
    Stub_NvMStall = stall;
}

void Stub_NvM_FailStatusAfter(uint32_t calls)
{
    Stub_NvMFailStatusAfter = calls;
    Stub_NvMStatusCalls = 0U;
}

void Stub_NvM_MarkBuffer(bool mark)
{
    Stub_NvMMarkBuffer = mark;
}

void Stub_NvM_StallFor(uint32_t runs)
{
    Stub_NvMStallRuns = runs;
}

void Stub_NvM_FailedReadCopies(bool copies)
{
    Stub_NvMFailedReadCopies = copies;
}

void Stub_NvM_ReadWithoutData(bool none)
{
    Stub_NvMReadWithoutData = none;
}

void Stub_NvM_FailStatus(bool fail)
{
    Stub_NvMFailStatus = fail;
}

void Stub_NvM_TearOnReset(bool tear)
{
    Stub_NvMTear = tear;
}

uint32_t Stub_NvM_Requests(Stub_NvM_OpType op)
{
    return Stub_NvMRequests[op];
}

uint32_t Stub_NvM_Refused(void)
{
    return Stub_NvMRefused;
}

uint32_t Stub_NvM_Rejected(void)
{
    return Stub_NvMRejected;
}

uint32_t Stub_NvM_MainCount(void)
{
    return Stub_NvMMainCount;
}

bool Stub_NvM_Pending(void)
{
    return Stub_NvMJob != STUB_NVM_OP_NONE;
}

uint32_t Stub_NvM_Violations(void)
{
    return Stub_NvMViolations;
}

/* @return true if the request was accepted and the job set up */
static bool Stub_NvM_Accept(NvM_BlockIdType block, Stub_NvM_OpType op)
{
    bool accepted = false;

    if (Stub_NvMJob != STUB_NVM_OP_NONE)
    {
        /* this block has a job already: the caller must not ask */
        Stub_NvMViolations++;
        Stub_NvMRefused++;
    }
    else if (block != NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory)
    {
        Stub_NvMRefused++;
    }
    else if ((op == STUB_NVM_OP_READ) && (Stub_Gpt_Now() < Stub_NvMReadyAt))
    {
        /* the memory stack is still busy with its own start-up */
        Stub_NvMRejected++;
    }
    else if (Stub_NvMRejectCount[op] > 0U)
    {
        Stub_NvMRejectCount[op]--;
        Stub_NvMRejected++;
    }
    else
    {
        Stub_NvMJobResult = NVM_REQ_OK;

        if (Stub_NvMFailCount[op] > 0U)
        {
            Stub_NvMFailCount[op]--;
            Stub_NvMJobResult = Stub_NvMFailResult[op];
        }

        Stub_NvMRequests[op]++;
        Stub_NvMJob = op;
        Stub_NvMRemaining = Stub_NvMJobCycles;
        Stub_NvMPhase = 0U;
        Stub_NvMResult = NVM_REQ_PENDING;
        accepted = true;
    }

    return accepted;
}

Std_ReturnType NvM_ReadBlock(NvM_BlockIdType BlockId, void *NvM_DstPtr)
{
    const bool accepted = Stub_NvM_Accept(BlockId, STUB_NVM_OP_READ);

    if (accepted)
    {
        Stub_NvMDestination = (uint8_t *)NvM_DstPtr;

        if (Stub_NvMMarkBuffer)
        {
            /* the buffer belongs to the NVRAM Manager from now on */
            (void)memset(Stub_NvMDestination, STUB_NVM_BUFFER_MARK, STUB_NVM_BLOCK_LEN);
        }
    }

    return accepted ? E_OK : E_NOT_OK;
}

Std_ReturnType NvM_WriteBlock(NvM_BlockIdType BlockId, const void *NvM_SrcPtr)
{
    const bool accepted = Stub_NvM_Accept(BlockId, STUB_NVM_OP_WRITE);

    if (accepted)
    {
        Stub_NvMSource = (const uint8_t *)NvM_SrcPtr;
        (void)memcpy(Stub_NvMShadow, Stub_NvMSource, STUB_NVM_BLOCK_LEN);
    }

    return accepted ? E_OK : E_NOT_OK;
}

Std_ReturnType NvM_GetErrorStatus(NvM_BlockIdType BlockId, NvM_RequestResultType *RequestResultPtr)
{
    Std_ReturnType result = E_NOT_OK;

    Stub_NvMStatusCalls++;

    if ((Stub_NvMFailStatusAfter != 0U) && (Stub_NvMStatusCalls > Stub_NvMFailStatusAfter))
    {
        /* the NVRAM Manager has stopped telling its state */
    }
    else if ((BlockId == NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory) && (!Stub_NvMFailStatus))
    {
        *RequestResultPtr = Stub_NvMResult;
        result = E_OK;
    }

    return result;
}

/* One copy of the write job: the data is taken now. */
static void Stub_NvM_WriteCopy(uint32_t copy)
{
    if (memcmp(Stub_NvMShadow, Stub_NvMSource, STUB_NVM_BLOCK_LEN) != 0)
    {
        Stub_NvMViolations++;
    }

    if (Stub_NvMJobResult == NVM_REQ_OK)
    {
        (void)memcpy(Stub_NvMBlock[copy], Stub_NvMSource, STUB_NVM_BLOCK_LEN);
        Stub_NvMState[copy] = STUB_NVM_VALID;
    }
}

/* The first copy the NVRAM Manager finds in order, the second one only if
 * the first is not [SWS_NvM_00199]; then it tries to recover the first from
 * it [SWS_NvM_00531]. */
static void Stub_NvM_ReadCopies(void)
{
    const uint32_t copy = (Stub_NvMState[0] == STUB_NVM_VALID) ? 0U : 1U;

    if (Stub_NvMState[copy] == STUB_NVM_VALID)
    {
        if ((Stub_NvMJobResult == NVM_REQ_OK) && Stub_NvMReadWithoutData)
        {
            /* a faulty NVRAM Manager: success, and the destination untouched */
        }
        else if (Stub_NvMJobResult == NVM_REQ_OK)
        {
            (void)memcpy(Stub_NvMDestination, Stub_NvMBlock[copy], STUB_NVM_BLOCK_LEN);
            Stub_NvMLastRead = copy;

            if ((copy == 1U) && Stub_NvMRecover)
            {
                (void)memcpy(Stub_NvMBlock[0], Stub_NvMBlock[1], STUB_NVM_BLOCK_LEN);
                Stub_NvMState[0] = STUB_NVM_VALID;
                Stub_NvMRecoveries++;
            }
        }
        else if (Stub_NvMFailedReadCopies)
        {
            (void)memcpy(Stub_NvMDestination, Stub_NvMBlock[copy], STUB_NVM_BLOCK_LEN);
        }
        else
        {
            /* a failed read leaves the destination as it is */
        }
    }
    else if (Stub_NvMJobResult == NVM_REQ_OK)
    {
        const bool empty = (Stub_NvMState[0] == STUB_NVM_EMPTY)
                        && (Stub_NvMState[1] == STUB_NVM_EMPTY);

        Stub_NvMJobResult = empty ? NVM_REQ_NV_INVALIDATED : NVM_REQ_INTEGRITY_FAILED;

        if ((!empty) && Stub_NvMFailedReadCopies)
        {
            (void)memcpy(Stub_NvMDestination, Stub_NvMBlock[0], STUB_NVM_BLOCK_LEN);
        }
    }
    else
    {
        /* an injected failure and nothing to hand out */
    }
}

void NvM_MainFunction(void)
{
    Stub_NvMMainCount++;

    if ((Stub_NvMJob != STUB_NVM_OP_NONE) && (Stub_NvMStallRuns > 0U))
    {
        /* the job does not get on yet */
        Stub_NvMStallRuns--;
    }
    else if ((Stub_NvMJob != STUB_NVM_OP_NONE) && (!Stub_NvMStall))
    {
        if (Stub_NvMRemaining > 0U)
        {
            Stub_NvMRemaining--;
        }

        if (Stub_NvMJob == STUB_NVM_OP_WRITE)
        {
            /* first the copy that was not read, then the other one
             * [SWS_NvM_00761]; half of the job time each */
            if ((Stub_NvMPhase == 0U) && (Stub_NvMRemaining <= (Stub_NvMJobCycles / 2U)))
            {
                Stub_NvM_WriteCopy(1U - Stub_NvMLastRead);
                Stub_NvMPhase = 1U;
            }

            if (Stub_NvMRemaining == 0U)
            {
                Stub_NvM_WriteCopy(Stub_NvMLastRead);
            }
        }
        else if (Stub_NvMRemaining == 0U)
        {
            Stub_NvM_ReadCopies();
        }
        else
        {
            /* the read job takes its time */
        }

        if (Stub_NvMRemaining == 0U)
        {
            Stub_NvMResult = Stub_NvMJobResult;
            Stub_NvMJob = STUB_NVM_OP_NONE;
        }
    }
}

/* A reset ends the job of the NVRAM Manager where it is. */
void Stub_NvM_Reset(void)
{
    if ((Stub_NvMJob == STUB_NVM_OP_WRITE) && Stub_NvMTear)
    {
        /* the copy the job was writing is left half new: damaged */
        const uint32_t copy = (Stub_NvMPhase == 0U) ? (1U - Stub_NvMLastRead) : Stub_NvMLastRead;

        (void)memcpy(Stub_NvMBlock[copy], Stub_NvMShadow, STUB_NVM_BLOCK_LEN / 2U);
        Stub_NvMState[copy] = STUB_NVM_DEFECT;
    }

    /* the fault injections stay: they are meant for the start that follows */
    Stub_NvMJob = STUB_NVM_OP_NONE;
    Stub_NvMPhase = 0U;
    Stub_NvMLastRead = 0U;
    Stub_NvMResult = NVM_REQ_OK;
    (void)memset(Stub_NvMRequests, 0, sizeof(Stub_NvMRequests));
    Stub_NvMRefused = 0U;
    Stub_NvMRejected = 0U;
    Stub_NvMMainCount = 0U;
}

/* --- Gpt ------------------------------------------------------------------ */
static bool Stub_GptRunning;
static bool Stub_GptStuck;
static Gpt_ValueType Stub_GptTarget;
static Gpt_ValueType Stub_GptElapsed;
static Gpt_ValueType Stub_GptStep = 250U;
static uint32_t Stub_GptNow;
static uint32_t Stub_GptStarts;
static uint32_t Stub_GptStops;
static uint32_t Stub_GptReads;
static uint32_t Stub_GptViolations;

void Gpt_StartTimer(Gpt_ChannelType Channel, Gpt_ValueType Value)
{
    /* a running channel is not started again [SWS_Gpt_00084]; the target
     * time is not 0 [SWS_Gpt_00218] */
    if ((Channel != GptConf_GptChannelConfiguration_ShM_StartupWait) || Stub_GptRunning
     || (Value == 0U))
    {
        Stub_GptViolations++;
    }
    else
    {
        Stub_GptRunning = true;
        Stub_GptTarget = Value;
        Stub_GptElapsed = 0U;
        Stub_GptStarts++;
    }
}

void Gpt_StopTimer(Gpt_ChannelType Channel)
{
    if ((Channel != GptConf_GptChannelConfiguration_ShM_StartupWait) || (!Stub_GptRunning))
    {
        Stub_GptViolations++;
    }
    else
    {
        Stub_GptRunning = false;
        Stub_GptStops++;
    }
}

Gpt_ValueType Gpt_GetTimeElapsed(Gpt_ChannelType Channel)
{
    Stub_GptReads++;

    if (Channel != GptConf_GptChannelConfiguration_ShM_StartupWait)
    {
        Stub_GptViolations++;
    }
    else if (Stub_GptRunning && (!Stub_GptStuck) && (Stub_GptElapsed < Stub_GptTarget))
    {
        /* one-shot: the channel stops at its target time [SWS_Gpt_00185] and
         * returns it from then on [SWS_Gpt_00299] */
        const Gpt_ValueType left = Stub_GptTarget - Stub_GptElapsed;
        const Gpt_ValueType step = (Stub_GptStep < left) ? Stub_GptStep : left;

        Stub_GptElapsed += step;
        Stub_GptNow += step;
    }
    else
    {
        /* stopped, expired or not counting: the value stays [SWS_Gpt_00297] */
    }

    return Stub_GptElapsed;
}

void Stub_Gpt_SetStep(Gpt_ValueType ticks)
{
    Stub_GptStep = ticks;
}

void Stub_Gpt_Stuck(bool stuck)
{
    Stub_GptStuck = stuck;
}

uint32_t Stub_Gpt_Now(void)
{
    return Stub_GptNow;
}

uint32_t Stub_Gpt_Starts(void)
{
    return Stub_GptStarts;
}

uint32_t Stub_Gpt_Stops(void)
{
    return Stub_GptStops;
}

uint32_t Stub_Gpt_Reads(void)
{
    return Stub_GptReads;
}

Gpt_ValueType Stub_Gpt_LastTarget(void)
{
    return Stub_GptTarget;
}

bool Stub_Gpt_Running(void)
{
    return Stub_GptRunning;
}

uint32_t Stub_Gpt_Violations(void)
{
    return Stub_GptViolations;
}

/* What a reset does to the timer: Gpt_Init() leaves the channel stopped. The
 * counters of the test are kept. */
static void Stub_Gpt_OnReset(void)
{
    Stub_GptRunning = false;
    Stub_GptTarget = 0U;
    Stub_GptElapsed = 0U;
    Stub_GptNow = 0U;
}

static Mcu_ResetType Stub_McuReason = MCU_POWER_ON_RESET;

Mcu_ResetType Mcu_GetResetReason(void)
{
    return Stub_McuReason;
}

void Stub_Mcu_SetResetReason(Mcu_ResetType reason)
{
    Stub_McuReason = reason;
}

void Stub_Mcu_Reset(Mcu_ResetType reason)
{
    Stub_McuReason = reason;
    Stub_Application = INVALID_OSAPPLICATION;
    Stub_Supervisor = true;

    Stub_SmuState = STUB_SMU_RUN;
    Stub_SmuStatus = 0U;
    Stub_SmuAlarms = 0U;
    Stub_SmuFsp = false;
    Stub_SmuToFault = true;
    Stub_SmuLoseAlarm = false;
    (void)memset(Stub_SmuFail, 0, sizeof(Stub_SmuFail));
    (void)memset(Stub_SmuCount, 0, sizeof(Stub_SmuCount));
    Stub_SmuIllegal = 0U;

    (void)memset(Stub_WdgMCount, 0, sizeof(Stub_WdgMCount));
    (void)memset(Stub_WdgMSince, 0, sizeof(Stub_WdgMSince));
    (void)memset(Stub_WdgMSupervised, 0, sizeof(Stub_WdgMSupervised));
    Stub_WdgMResets = 0U;
    Stub_WdgMExpired = false;
    Stub_WdgMResult = E_OK;

    (void)memset(Stub_DemCount, 0, sizeof(Stub_DemCount));
    Stub_DemTotal = 0U;
    (void)memset(Stub_IdsMCount, 0, sizeof(Stub_IdsMCount));
    Stub_IdsMTotal = 0U;
    (void)memset(Stub_IdsMContext, 0, sizeof(Stub_IdsMContext));

    Stub_NvM_Reset();
    Stub_Gpt_OnReset();
}

void Stub_Reset(void)
{
    uint32_t i;

    Stub_Application = INVALID_OSAPPLICATION;
    Stub_Supervisor = true;
    Stub_PswRawEnable = false;
    Stub_NumGrants = 0U;
    Stub_MemoryChecks = 0U;
    Stub_Segment = 0xBU;
    Stub_NumSegments = 0U;
    Stub_Dsyncs = 0U;
    Stub_CsfrReads = 0U;
    Stub_RunningTask = INVALID_TASK;
    Stub_RunningIsr = INVALID_ISR;
    Stub_TaskActive = false;
    Stub_ActivateDeferred = false;
    Stub_ActivateResult = E_OK;
    Stub_Activations = 0U;
    Stub_GetTaskIdFails = false;
    Stub_TrapsDisabled = false;
    Stub_Traps = 0U;
    Stub_LastProtection = PRO_IGNORE;
    (void)memset(Stub_TaskBody, 0, sizeof(Stub_TaskBody));
    Stub_ProtectionSet = 0U;
    Stub_NumMapped = 0U;
    (void)memset(Stub_Csfr, 0, sizeof(Stub_Csfr));
    (void)memset(Stub_TaskOverride, 0, sizeof(Stub_TaskOverride));
    (void)memset(Stub_IsrOverride, 0, sizeof(Stub_IsrOverride));

    for (i = 0U; i < STUB_MAX_OBJECTS; i++)
    {
        Stub_TaskApp[i] = INVALID_OSAPPLICATION;
        Stub_IsrApp[i] = INVALID_OSAPPLICATION;
    }

    for (i = 0U; i < SHM_HWSIM_SFR_WORDS; i++)
    {
        ShM_HwSim_SfrSpace[i] = 0U;
    }

    (void)memset(Stub_CsmJobs, 0, sizeof(Stub_CsmJobs));
    Stub_CsmCalls = 0U;
    Stub_CsmFailNth = 0U;
    Stub_CsmFailResult = E_NOT_OK;
    Stub_CsmFailRun = 0U;
    Stub_CsmReadyAt = 0U;
    Stub_NvMReadyAt = 0U;
    Stub_Gpt_OnReset();
    Stub_GptStuck = false;
    Stub_GptStep = 250U;
    Stub_GptStarts = 0U;
    Stub_GptStops = 0U;
    Stub_GptReads = 0U;
    Stub_GptViolations = 0U;
    Stub_CsmFailRunResult = E_NOT_OK;
    Stub_CsmMacLength = 16U;
    Stub_CsmLastJob = 0xFFFFFFFFU;
    Stub_CsmLastVerifyBits = 0U;
    Stub_CsmNoVerifyResult = false;

    (void)memset(Stub_FeeData, 0xFF, sizeof(Stub_FeeData));
    Stub_FeeState[0] = MEMIF_BLOCK_INVALID;
    Stub_FeeState[1] = MEMIF_BLOCK_INVALID;
    Stub_FeeStatus = MEMIF_IDLE;
    Stub_FeeResult = MEMIF_JOB_OK;
    Stub_FeeOp = STUB_FEE_OP_NONE;
    Stub_FeeJobCycles = 3U;
    (void)memset(Stub_FeeFailNth, 0, sizeof(Stub_FeeFailNth));
    (void)memset(Stub_FeeRejectNth, 0, sizeof(Stub_FeeRejectNth));
    Stub_FeeCorruptNth = 0U;
    Stub_FeeLoseNth = 0U;
    Stub_FeeWrites = 0U;
    Stub_FeeCancels = 0U;
    Stub_FlsMains = 0U;
    Stub_FeeForce = false;

    Stub_PduR_Clear();

    Stub_SmuHook = NULL;
    (void)memset(Stub_NvMState, 0, sizeof(Stub_NvMState));
    (void)memset(Stub_NvMBlock, 0, sizeof(Stub_NvMBlock));
    Stub_NvMRecover = true;
    Stub_NvMRecoveries = 0U;
    Stub_NvMJobCycles = 2U;
    Stub_NvMTear = false;
    Stub_NvMStall = false;
    Stub_NvMStallRuns = 0U;
    Stub_NvMMarkBuffer = false;
    Stub_NvMFailedReadCopies = false;
    Stub_NvMReadWithoutData = false;
    Stub_NvMFailStatus = false;
    Stub_NvMFailStatusAfter = 0U;
    Stub_NvMStatusCalls = 0U;
    (void)memset(Stub_NvMFailCount, 0, sizeof(Stub_NvMFailCount));
    (void)memset(Stub_NvMRejectCount, 0, sizeof(Stub_NvMRejectCount));
    Stub_Mcu_Reset(MCU_POWER_ON_RESET);
}
