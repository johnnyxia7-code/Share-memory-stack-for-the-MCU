/**
 * @file    Stubs.h
 * @brief   Control interface of the AUTOSAR and hardware mocks used by
 *          tests/test_tc3xx.c.
 */
#ifndef STUBS_H
#define STUBS_H

#include <stdbool.h>
#include <stdint.h>
#include "Std_Types.h"
#include "Os.h"
#include "Csm.h"
#include "Fee.h"
#include "ComStack_Types.h"
#include "Dem.h"
#include "WdgM.h"
#include "Mcu.h"
#include "Gpt.h"
#include "NvM.h"
#include "IdsM.h"

void Stub_Reset(void);

/* --- OS and CPU ----------------------------------------------------------- */
/** Running context: OS-Application of the task / ISR and privilege level. */
void Stub_Os_SetContext(ApplicationType application, bool supervisor);
void Stub_Os_SetTaskApplication(TaskType task, ApplicationType application);
void Stub_Os_SetIsrApplication(ISRType isr, ApplicationType application);
/** MPU configuration of the OS: rights of an OS-Application on a range. */
void Stub_Os_Grant(ApplicationType application, const volatile void *base, uint32_t size,
                   AccessType rights);
void Stub_Os_ClearGrants(void);
/** Fault injection: the given task / ISR gets these rights on everything. */
void Stub_Os_OverrideTask(TaskType task, bool enable, AccessType rights);
void Stub_Os_OverrideIsr(ISRType isr, bool enable, AccessType rights);
uint32_t Stub_Os_MemoryCheckCount(void);
/** Task activation: the body runs inside ActivateTask(), as a task of higher
 *  priority does. With @p defer the task is only made ready. */
void Stub_Os_SetTaskBody(TaskType task, void (*body)(void));
void Stub_Os_DeferActivation(bool defer);
void Stub_Os_SetActivateResult(StatusType result);
uint32_t Stub_Os_ActivationCount(void);
void Stub_Os_FailGetTaskId(bool fail);
/** The OS detects @p error in @p task of the running OS-Application and
 *  calls the ProtectionHook; returns the answer of the hook. */
/* Changes the mode only; returns the previous one. */
bool Stub_Os_SetSupervisor(bool supervisor);
ProtectionReturnType Stub_Os_RaiseProtection(StatusType error, TaskType task);
/** The same for an error in a category 2 ISR that interrupted @p task. */
ProtectionReturnType Stub_Os_RaiseProtectionIsr(StatusType error, ISRType isr, TaskType task);
/** Memory protection traps taken, and the last answer of the ProtectionHook. */
uint32_t Stub_Os_TrapCount(void);
ProtectionReturnType Stub_Os_LastProtectionReturn(void);

void Stub_Hw_SetPswRaw(bool enable, uint32_t psw);
void Stub_Hw_SetSegment(uint32_t segment);
void Stub_Hw_SetSegmentOf(const volatile void *pointer, uint32_t segment);
volatile uint32_t *Stub_Hw_Sfr(uint32_t address);
uint32_t Stub_Hw_DsyncCount(void);
/** Memory protection system: core register (offset as for MFCR), active
 *  protection set in PSW.PRS, and the target address of an object. */
void Stub_Hw_SetCsfr(uint32_t offset, uint32_t value);
uint32_t Stub_Hw_GetCsfr(uint32_t offset);
void Stub_Hw_SetProtectionSet(uint32_t set);
void Stub_Hw_ClearObjects(void);
void Stub_Hw_MapObject(const volatile void *object, uint32_t size, uint32_t address);
uint32_t Stub_Hw_CsfrReadCount(void);
/** Fault injection: the MPU lets every access pass, whatever its registers hold. */
void Stub_Hw_DisableTraps(bool disable);

/* --- Csm ------------------------------------------------------------------ */
void Stub_Csm_SetJobKey(uint32 jobId, const uint8_t *key);
/** The n-th call from now on fails with @p result (0: no failure). */
void Stub_Csm_FailCall(uint32_t nth, Std_ReturnType result);
/** The next @p count calls of the Csm return @p result. */
void Stub_Csm_FailCalls(uint32_t count, Std_ReturnType result);
void Stub_Csm_SetMacLength(uint32 length);
uint32_t Stub_Csm_CallCount(void);
uint32 Stub_Csm_LastJob(void);
uint32 Stub_Csm_LastVerifyBits(void);
/** A Csm that returns E_OK for a verification without writing the result. */
void Stub_Csm_NoVerifyResult(bool none);

/* --- Fee ------------------------------------------------------------------ */
#define STUB_FEE_BLOCKS     (2U)
#define STUB_FEE_BLOCK_LEN  (16U)

typedef enum
{
    STUB_FEE_OP_NONE = 0,
    STUB_FEE_OP_READ,
    STUB_FEE_OP_WRITE
} Stub_Fee_OpType;

void Stub_Fee_SetBlock(uint32_t index, const uint8_t *data, MemIf_JobResultType readResult);
const uint8_t *Stub_Fee_Block(uint32_t index);
MemIf_JobResultType Stub_Fee_BlockState(uint32_t index);
/** Number of main function calls a job needs. */
void Stub_Fee_SetJobCycles(uint32_t cycles);
/** The n-th accepted request of kind @p op from now on ends with @p result. */
void Stub_Fee_FailJob(Stub_Fee_OpType op, uint32_t nth, MemIf_JobResultType result);
/** The n-th request of kind @p op from now on is rejected with E_NOT_OK. */
void Stub_Fee_RejectRequest(Stub_Fee_OpType op, uint32_t nth);
/** The n-th write reports success but stores data with one bit flipped. */
void Stub_Fee_CorruptWrite(uint32_t nth);
/** The n-th write reports success but leaves the block as it was. */
void Stub_Fee_LoseWrite(uint32_t nth);
uint32_t Stub_Fee_WriteCount(void);
uint32_t Stub_Fee_CancelCount(void);
uint32_t Stub_Fee_FlsMainCount(void);

/* --- NvM (model of one redundant block: the history of the ECU reaction) -- */
#define STUB_NVM_BLOCK_LEN  (36U)
#define STUB_NVM_COPIES     (2U)

typedef enum
{
    STUB_NVM_OP_NONE = 0,
    STUB_NVM_OP_READ,
    STUB_NVM_OP_WRITE
} Stub_NvM_OpType;

/** Content of the non-volatile memory; NULL: the block was never written
 *  (a read ends with NVM_REQ_NV_INVALIDATED). Empty after Stub_Reset().
 *  The fault injections below last until they are used up or Stub_Reset();
 *  Stub_Mcu_Reset() keeps them. */
void Stub_NvM_SetBlock(const void *data);
/** What a read job would deliver: the first copy the NVRAM Manager finds in
 *  order, else the second; NULL if there is none. */
const void *Stub_NvM_Block(void);
/** One of the two NV blocks (0, 1): its content (NULL: never written), a
 *  fault that the CRC of the NVRAM Manager finds, and its content if it is
 *  in order (else NULL). */
void Stub_NvM_SetCopy(uint32_t copy, const void *data);
void Stub_NvM_DamageCopy(uint32_t copy);
const void *Stub_NvM_Copy(uint32_t copy);
/** Whether a read job that had to use the second copy writes it back to the
 *  first one [SWS_NvM_00531] (true after Stub_Reset()), and how often it did. */
void Stub_NvM_Recover(bool recover);
uint32_t Stub_NvM_Recoveries(void);
/** Number of main function calls a job needs (2 after Stub_Reset()). */
void Stub_NvM_SetJobCycles(uint32_t cycles);
/** The next @p count accepted requests of kind @p op end with @p result; a
 *  write then leaves the block as it was. */
void Stub_NvM_FailJobs(Stub_NvM_OpType op, uint32_t count, NvM_RequestResultType result);
/** The next @p count requests of kind @p op are rejected with E_NOT_OK. */
void Stub_NvM_RejectRequests(Stub_NvM_OpType op, uint32_t count);
/** A read job that fails hands out what the memory holds all the same, as an
 *  NVRAM Manager may do when the CRC of the block does not fit. */
void Stub_NvM_FailedReadCopies(bool copies);
/** A read job reports success and delivers no data: the destination keeps
 *  what it held. */
void Stub_NvM_ReadWithoutData(bool none);
/** Jobs make no progress. */
void Stub_NvM_Stall(bool stall);
/** An accepted read request fills the buffer of the caller with
 *  STUB_NVM_BUFFER_MARK: the NVRAM Manager uses it before the job ends. */
#define STUB_NVM_BUFFER_MARK    (0xC3)
void Stub_NvM_MarkBuffer(bool mark);
/** A job makes no progress in the next @p runs runs of NvM_MainFunction()
 *  in which there is one; then it goes on. Kept by Stub_Mcu_Reset(). */
void Stub_NvM_StallFor(uint32_t runs);
/** NvM_GetErrorStatus() returns E_NOT_OK. */
void Stub_NvM_FailStatus(bool fail);
/** NvM_GetErrorStatus() returns E_NOT_OK from call @p calls + 1 on, counted
 *  from this call; 0: off. */
void Stub_NvM_FailStatusAfter(uint32_t calls);
/** A write job that a reset interrupts leaves the copy it was writing half
 *  new, which the NVRAM Manager finds damaged. */
void Stub_NvM_TearOnReset(bool tear);
/** What a reset does to the NVRAM Manager alone: a pending job is dropped,
 *  the counters start again, the block is kept. Part of Stub_Mcu_Reset(). */
void Stub_NvM_Reset(void);
uint32_t Stub_NvM_Requests(Stub_NvM_OpType op);     /* accepted, since the last reset */
uint32_t Stub_NvM_Refused(void);                    /* while a job was pending, or unknown block */
uint32_t Stub_NvM_Rejected(void);                   /* by Stub_NvM_RejectRequests() */
uint32_t Stub_NvM_MainCount(void);
bool Stub_NvM_Pending(void);
/** Times the caller changed the data of a write between request and end of
 *  the job, or requested a job while one was pending. Never reset. */
uint32_t Stub_NvM_Violations(void);

/* --- PduR ----------------------------------------------------------------- */
#define STUB_PDUR_LOG       (16U)
#define STUB_PDUR_DATA      (128U)

typedef struct
{
    PduIdType id;
    uint32_t  length;
    uint8_t   data[STUB_PDUR_DATA];
    bool      hasMetaData;
} Stub_PduR_RxType;

uint32_t Stub_PduR_RxCount(void);
const Stub_PduR_RxType *Stub_PduR_Rx(uint32_t index);
uint32_t Stub_PduR_TxConfCount(void);
PduIdType Stub_PduR_LastTxConfId(void);
Std_ReturnType Stub_PduR_LastTxConfResult(void);
void Stub_PduR_Clear(void);

/* --- SMU (model of the command interface of SMU_core) --------------------- */
#define STUB_SMU_START      (0U)
#define STUB_SMU_RUN        (1U)
#define STUB_SMU_FAULT      (2U)
#define STUB_SMU_CMD_FSP    (1U)
#define STUB_SMU_CMD_ALARM  (6U)
/* State of the SMU state machine (SMU_DBG.SSM); RUN after Stub_Reset(). */
void Stub_Smu_SetState(uint32_t state);
uint32_t Stub_Smu_State(void);
/* true: the first accepted alarm moves the SMU to the FAULT state (default). */
void Stub_Smu_AlarmLeadsToFault(bool enable);
/* The command is answered with RES = 1 and has no effect. */
void Stub_Smu_FailCommand(uint32_t command, bool fail);
/* The alarm command is accepted but the alarm status bit does not appear. */
void Stub_Smu_LoseAlarm(bool lose);
uint32_t Stub_Smu_Alarms(void);             /* SMU_AG10 */
bool Stub_Smu_FspActive(void);
uint32_t Stub_Smu_Commands(uint32_t command);
/* Writes in user mode, or to a register that is not SMU_CMD: ignored, counted. */
uint32_t Stub_Smu_IllegalWrites(void);

/** Called at every alarm command, before the model evaluates it. */
void Stub_Smu_OnAlarm(void (*hook)(void));

/* --- Gpt: one one-shot channel, polled --------------------------------------
 * Time passes only while the channel runs and is asked for its elapsed time:
 * each call of Gpt_GetTimeElapsed() takes the step set here. Stub_Gpt_Now()
 * is the time waited since the last reset, in ticks. */
#define STUB_GPT_TICKS_PER_MS   (1000U)
/** Ticks per call of Gpt_GetTimeElapsed(); 250 after Stub_Reset(). */
void Stub_Gpt_SetStep(Gpt_ValueType ticks);
/** The timer does not count. */
void Stub_Gpt_Stuck(bool stuck);
uint32_t Stub_Gpt_Now(void);
uint32_t Stub_Gpt_Starts(void);
uint32_t Stub_Gpt_Stops(void);
uint32_t Stub_Gpt_Reads(void);
Gpt_ValueType Stub_Gpt_LastTarget(void);
bool Stub_Gpt_Running(void);
/** Start of a running channel, stop of one that does not run, a target of 0,
 *  another channel. */
uint32_t Stub_Gpt_Violations(void);
/** The Csm returns E_NOT_OK, and the NVRAM Manager accepts no read request,
 *  until that much time was waited since the reset. Kept by Stub_Mcu_Reset().
 *  0: ready at once. */
void Stub_Csm_ReadyAt(uint32_t ticks);
void Stub_NvM_ReadyAt(uint32_t ticks);

/* --- Mcu, reset ----------------------------------------------------------- */
void Stub_Mcu_SetResetReason(Mcu_ResetType reason);
/** What a reset does to the models: the SMU is back in the RUN state without
 *  alarm, the Watchdog Manager, Dem and IdsM start again, a job of the NVRAM
 *  Manager is lost, the timer of the GPT driver is stopped and its time is 0, the core is in supervisor mode outside every
 *  OS-Application. Everything else, the content of the non-volatile memory
 *  and the RAM of the software under test included, is left as it is. */
void Stub_Mcu_Reset(Mcu_ResetType reason);

/* --- WdgM ----------------------------------------------------------------- */
uint32_t Stub_WdgM_Indications(WdgM_SupervisedEntityIdType entity);
uint32_t Stub_WdgM_Resets(void);
void Stub_WdgM_SetResult(Std_ReturnType result);
/* Alive supervision without tolerance: the entity must report at least once
 * between two calls of Stub_WdgM_SupervisionCycle(). */
void Stub_WdgM_Supervise(WdgM_SupervisedEntityIdType entity);
/* One supervision cycle. Returns true while the watchdog is still served:
 * every supervised entity reported and no reset was requested. A false
 * result is final. */
bool Stub_WdgM_SupervisionCycle(void);

/* --- Dem / IdsM ----------------------------------------------------------- */
uint32_t Stub_Dem_Count(Dem_EventIdType event);
uint32_t Stub_Dem_Total(void);
uint32_t Stub_IdsM_Count(IdsM_SecurityEventIdType event);
uint32_t Stub_IdsM_Total(void);
const uint8_t *Stub_IdsM_LastContext(void);

#endif /* STUBS_H */
