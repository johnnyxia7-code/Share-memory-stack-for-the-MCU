# ShM – Integration on AURIX TC3xx with AUTOSAR Classic

| | |
|---|---|
| Target | Infineon AURIX TC3xx (TC1.6.2 cores, HSM), AUTOSAR Classic OS, scalability class 3 or 4, multi-core |
| AUTOSAR modules used | Os, Csm (HSM), Fee, PduR, Dem, IdsM |
| Code | `port/tc3xx/`, `bsw/`, `config/example_tc3xx/` |
| Status | Verified on a PC against stub headers and mocks. **Not compiled for TriCore and not run on a TC3xx**, see chapter 10 |

Interfaces follow the AUTOSAR Classic Platform specifications R22-11 (SWS OS, Csm, Fee, MemIf, PduR,
ComStackTypes, SecOC, IdsM). Register addresses and the memory map are those of the TC39x as
published in the Infineon register definition files; check them for the derivative in use.
Requirement numbers `IR-xxx` refer to [01_Requirements.md](01_Requirements.md), chapter 8.

## 1 Overview

```mermaid
flowchart TB
    subgraph APP["Application"]
        SWC_D["ASIL D software components<br/>ShM_Write / ShM_Read"]
        COM["Com, Dcm, bus interfaces (QM)"]
    end
    PDUR["PduR"]
    subgraph SHM["Shared Memory Manager"]
        ADP["ShM_PduR<br/>bsw/ShM_PduR.c"]
        CORE["ShM core<br/>src/"]
        FVM["ShM_FvM<br/>bsw/ShM_FvM.c"]
        PORT["TC3xx port<br/>port/tc3xx/"]
    end
    subgraph BSW["AUTOSAR basic software"]
        OS["Os"]
        CSM["Csm, CryIf, Crypto driver"]
        FEE["Fee, Fls_17_Dmu"]
        DIAG["Dem, IdsM"]
    end
    subgraph HW["AURIX TC3xx"]
        MPU["CPU MPU, bus protection"]
        RAM["DLMU / DSPR, ECC"]
        HSM["HSM"]
        DF["Data flash"]
        STM["STM"]
    end
    SWC_D --> CORE
    COM --> PDUR
    PDUR <--> ADP
    ADP --> CORE
    CORE --> PORT
    PORT --> FVM
    PORT --> OS
    PORT --> CSM
    FVM --> FEE
    PORT -. "latched events" .-> DIAG
    OS --> MPU
    CORE --> RAM
    CSM --> HSM
    FEE --> DF
    PORT --> STM
```

| Unit | File | Purpose | Integrity |
|---|---|---|---|
| TC3xx port | `port/tc3xx/ShM_Port_Tc3xx.c` | implements `include/ShM_Port.h` | ASIL D, security relevant |
| CPU abstraction | `port/tc3xx/ShM_Tc3xx_Hw.h` | PSW read, DSYNC, register pointer for TASKING and GNU compilers | ASIL D |
| Freshness value manager | `bsw/ShM_FvM.c` | trip counter in data flash through Fee | security relevant; safety: fail closed |
| PduR adapter | `bsw/ShM_PduR.c` | lower layer communication interface for the PduR | integrity of the calling partition |
| Example configuration | `config/example_tc3xx/` | memory sections, port tables, PduR routing, event callout, start-up | – |

The ShM core in `src/` is unchanged. Nothing in the core depends on AUTOSAR or on the TC3xx.

## 2 Port functions

| `ShM_Port.h` | Realisation | Reference | Requirement |
|---|---|---|---|
| `ShM_Port_GetCallerPartition` | `GetApplicationID()` mapped to the partition through the port configuration. It names the OS-Application the running task or ISR is configured for and does not change inside a trusted function, so identity cannot be borrowed. | SWS_Os_00261 | IR-001 |
| `ShM_Port_IsTrustedContext` | `PSW.IO == 2` (supervisor), read with MFCR. No OS service, so it also works before `StartOS`. | TC1.6.2 PSW, CSFR 0xFE04 | IR-002 |
| `ShM_Port_GetTick` | One read of a window register of the system timer, e.g. `STM0_TIM4` (bits 47…16). A single register read is coherent on every core without the capture register. | STM0_TIM4 0xF0001020 | IR-003 |
| `ShM_Port_GetEpoch` | Trip counter of `ShM_FvM`, 0 if not available | chapter 4 | IR-010, IR-012 |
| `ShM_Port_AtomicLoad32` / `Store32` | aligned 32-bit access; DSYNC before the load and after the store | AoU-T10 | IR-004 |
| `ShM_Port_MacGenerate` / `MacVerify` | `Csm_MacGenerate` / `Csm_MacVerify` in streaming mode with the job that is configured for key, calling partition and direction | SWS Csm 8.3.3, chapter 5 | IR-005 |
| `ShM_Port_MemProtApply` | Nothing is programmed: the MPU belongs to the OS and is configured statically. Checks the address of the area and the protection registers. | chapter 3 | IR-006 |
| `ShM_Port_MemProtVerify` | `CheckTaskMemoryAccess` / `CheckISRMemoryAccess` for every task and ISR of the partition, plus the checks of `MemProtApply`. If the partition itself calls from user mode: also the MPU registers of the core (3.4) | SWS_Os_00513, SWS_Os_00512, TC1.6.2 memory protection system | IR-006, IR-007, IR-020 |
| `ShM_Port_ReportEvent` | stores the event in a latch in the private RAM of the caller; no call into Dem or IdsM. For the events configured for it: safe state callout | chapters 3.6, 6 | IR-009, IR-023 |

Additional services of the port (`port/tc3xx/ShM_Tc3xx.h`):

| Service | Purpose |
|---|---|
| `ShM_Tc3xx_CheckIsolation()` | checks the complete access matrix in the tables of the OS, see 3.3 |
| `ShM_Tc3xx_CheckMpu()` | checks the MPU registers of the core for the calling partition against the configuration, see 3.4 |
| `ShM_Tc3xx_MpuTrapTest()`, `ShM_Tc3xx_MpuTrapProbe()` | show that the MPU refuses an illegal access of the calling partition, see 3.5 |
| `ShM_Tc3xx_ProtectionHook()` | to be called from the ProtectionHook of the OS: separates the trap test from a violation and returns the reaction, see 3.6 |
| `ShM_Tc3xx_Cbk_SafeState()` | callout of the integrator: request for the safe state of the ECU, see 3.6 |
| `ShM_Tc3xx_DispatchEvents()` | hands latched events to the callout `ShM_Tc3xx_Cbk_Event` (Dem / IdsM) |
| `ShM_Tc3xx_TakeEvent()` | reads and clears one latched event |

The port has no variables of its own. Its configuration `ShM_Tc3xx_Config` is a constant in flash;
the event latches and the state of the trap test are objects of the integrator named in it.

## 3 Memory and protection

### 3.1 Where the shared areas may be

| Address range (TC39x) | Memory | Shared areas |
|---|---|---|
| `0xB000 0000` … | DLMU of CPU0–CPU3 and LMU, **non-cached** view | **yes** |
| `0x7000 0000`, `0x6000 0000`, `0x5000 0000`, `0x4000 0000`, `0x3000 0000`, `0x1000 0000` | DSPR of CPU0 … CPU5, global view | yes |
| `0x9000 0000` … | DLMU / LMU, **cached** view | **no** – each core has its own data cache, a reader could see stale data |
| `0xD000 0000` … | DSPR, core local view | **no** – the same address is different memory on each core |
| `0x8000 0000`, `0xA000 0000` | program flash | no |

The port refuses every area whose address is not word aligned or not in an allowed segment
(`segmentMask`, default segments 1, 3–7 and B). `ShM_Init` then fails (IR-006). Use RAM with ECC
and place areas that carry ASIL D data in the DLMU or DSPR of a lockstep core (AoU-T01).

### 3.2 Sections and MPU ranges

`config/example_tc3xx/ShM_MemMap.h` and `ShM_Sections.lsl` put every group of areas with the same
owner and the same readers into one linker section. One section is one data protection range.
TC3xx data ranges have a granularity of 8 bytes, so every section is aligned to 8 bytes and holds
nothing else.

| Section | Content in the example | `OsApp_Safety` | `OsApp_Ctrl` | `OsApp_Com` |
|---|---|---|---|---|
| `shm_shared_safety_to_ctrl_com` | VEHICLE_STATE | RW | R | R |
| `shm_shared_safety_to_com` | DIAG_EVENT (slots, head), COM_COMMAND (tail) | RW | – | R |
| `shm_shared_ctrl_to_safety` | TORQUE_REQUEST | R | RW | – |
| `shm_shared_com_to_safety` | COM_COMMAND (slots, head), DIAG_EVENT (tail) | R | – | RW |
| `shm_private_safety` / `_ctrl` / `_com` | endpoint contexts, partition state, event latch, PduR adapter data | RW for the owner, no access for the others |||
| `shm_privileged` | trip counter of `ShM_FvM`, latch of privileged callers | no write access for non-trusted OS-Applications |||

Range budget of the example: 4 ranges for `OsApp_Safety`, 2 for `OsApp_Ctrl`, 3 for `OsApp_Com`,
plus one private range each. A TC3xx core has 18 data ranges. If the budget is short and
confidentiality between partitions is not needed, areas of one owner can share one section and
`readIsolation` is set to `false`; write isolation is never relaxed.

### 3.3 What is verified, and when

| Check | By | When |
|---|---|---|
| address of every area: aligned, allowed segment | `ShM_Port_MemProtApply` | `ShM_Init` |
| configured protection registers have the expected content (`regChecks`, e.g. bus level protection `CPUx_DLMU_SPROT_*`, `CPUx_SPR_SPROT_*`) | `MemProtApply`, `MemProtVerify`, `CheckIsolation` | `ShM_Init`, every `ShM_MainFunction`, every `CheckIsolation` |
| every task and ISR of the calling partition has exactly the access its role needs on its own channels (owner RW, peer R) | `ShM_Port_MemProtVerify` | every `ShM_MainFunction` |
| complete matrix: every area × every task and ISR of every partition. Partitions without relation to a channel have no write access and, with `readIsolation`, no read access | `ShM_Tc3xx_CheckIsolation` | once after `StartOS` before data is exchanged, then cyclically at a low rate |
| private objects of the stack (module state of every partition, context of every endpoint) × every task and ISR: the owner can write, no other partition can. Read access of others is not checked, the objects hold no payload | `ShM_Tc3xx_CheckIsolation` | as above |
| MPU registers of the core for the areas of the calling partition (3.4) | `ShM_Port_MemProtVerify` | every `ShM_MainFunction` of a partition with `userMode` |
| MPU registers of the core for every area and every private object, as the calling partition sees them; memory protection enabled; user mode (3.4) | `ShM_Tc3xx_CheckMpu` | in every partition with `userMode`: once after `StartOS` before data is exchanged, then cyclically at a low rate |
| the MPU refuses a write and a read access of the calling partition to a word outside its ranges, and the OS reaches the ProtectionHook (3.5) | `ShM_Tc3xx_MpuTrapTest` | in every partition with a trap test: once after `StartOS`, then cyclically at a low rate |

A partition for which no task and no ISR is configured cannot be verified; that is reported as a
fault, not as a pass (IR-007). The checks of the first five rows use the access rights the OS has
in its tables. They find configuration errors and corruption of those tables, for every task and
ISR, from one place. The next two rows read the registers of the MPU itself (3.4). The last row
is the only one that makes the MPU act (3.5).

Second layer (recommended): the bus level protection of DSPR and DLMU limits write access per
master tag, independent of the CPU MPU. It is set by the start-up code under Safety ENDINIT. List
those registers in `regChecks` so that ShM reads them back.

### 3.4 Read-back of the MPU registers

The tables of the OS say what the MPU should hold. `ShM_Tc3xx_CheckMpu` reads what it holds, with
MFCR, which is allowed in user mode:

| Register | Use |
|---|---|
| `SYSCON.PROTEN` | the memory protection is enabled |
| `PSW.IO` | the caller runs in user mode; in supervisor mode it could reprogram the MPU |
| `PSW.PRS`, `PSW.PRS2` | protection set that is active for the caller (0 … 5) |
| `DPRE_x`, `DPWE_x` | data ranges this set may read and write |
| `DPRn_L`, `DPRn_U` | bounds of each enabled range (18 ranges, steps of 8 bytes) |

From these it works out, for every object of the ShM configuration, whether the caller can read
or write all of it, part of it or nothing, and compares that with the role of the calling
partition:

| Object | Required | Forbidden |
|---|---|---|
| area the partition owns, own module state, own endpoint context | every byte readable and writable | – |
| area of a peer (it reads the channel, or it is the writer of a queue and reads the tail) | every byte readable | any byte writable |
| area of a channel it has no relation to | – | any byte writable; with `readIsolation` any byte readable |
| module state or endpoint context of another partition | – | any byte writable |

"Every byte" may be spread over several adjacent ranges. "Any byte" means that a range that
reaches 8 bytes into a foreign object is a finding, so a section that is not aligned to the range
granularity is found at the first call. The numbering of the ranges and of the protection sets
does not matter: the check needs no knowledge of how the OS assigns them, and it also works with
an OS that reprograms the ranges at every context switch, because a task always sees its own
setting when it runs.

What it finds that the query of the OS cannot: a bit flip in an enable or bound register, a
generated MPU configuration that differs from the tables the OS answers from, a linker layout that
does not match the ranges, a memory protection that was never switched on, a partition that was
started in supervisor mode.

Limits:

- The registers show the setting of the running context only. Each partition checks itself, and
  if tasks and ISRs of a partition run with different protection sets, the check is called from
  each of them (AoU-T13). `ShM_Tc3xx_CheckIsolation` remains the view across all partitions.
- A partition configured with `userMode = false` (trusted OS-Application) is not confined by the
  MPU and has nothing to compare; the service returns `SHM_E_ACCESS` for it.
- It is a comparison of register contents. It does not show that the MPU traps an illegal access;
  that is the purpose of the trap test (3.5).
- Cost: 3 register reads plus 2 per enabled range, then a comparison per object. With the
  example (3 to 5 ranges per partition, 19 objects) this is small against the HSM round trip of
  one authenticated message, but it is not measured (chapter 10).

Reaction: a deviation is latched as `SHM_EVT_MEMPROT` with the channel and forwarded to Dem and
IdsM, and the partition reacts as described in 3.6. Every message is still verified end to end
(safety concept, chapter 5), but the private data of a partition without intact protection is no
longer trustworthy.

### 3.5 Trap test of the MPU

The read-back of 3.4 compares register contents. `ShM_Tc3xx_MpuTrapTest` shows that the MPU acts
on them: it performs an access that must be refused and passes only if it was.

```
task of the partition (user mode)             probe task (same partition, higher priority)
  ShM_Tc3xx_MpuTrapTest()
    state := REQ_WRITE
    ActivateTask(probeTask) ----------------->  ShM_Tc3xx_MpuTrapProbe()
                                                  state := ARMED
                                                  write to probeTarget
                                                        |  memory protection trap
                                                OS: ProtectionHook(E_OS_PROTECTION_MEMORY)
                                                  ShM_Tc3xx_ProtectionHook()
                                                    probe task of a partition whose state is ARMED
                                                    state := TRAPPED
                                                    return PRO_TERMINATETASKISR
    <---------------- probe task terminated by the OS
    state == TRAPPED ?   then the same with a read access (probeRead)
    state := IDLE
```

Configuration per partition (`ShM_Tc3xx_PartitionCfgType`):

| Member | Content |
|---|---|
| `trapTest` | state of the test, in the private section of the partition. No initialisation needed. `NULL`: no trap test |
| `probeTask` | a basic task of the OS-Application whose only content is `ShM_Tc3xx_MpuTrapProbe()`. Higher priority than every task that calls the test, so that it has run when `ActivateTask` returns. It is listed in `tasks` like every task of the partition |
| `probeTarget` | a word that the partition can neither write nor (with `probeRead`) read and that nothing else uses. The example uses one word in the privileged section for all partitions |
| `probeRead` | also test a read access. Set it unless the target is in a section the partition may read |

The test fails, and is reported, in every case in which the expected trap is not confirmed:

| Situation | Result |
|---|---|
| the access is carried out (MPU does not trap, protection switched off, target inside an enabled range) | the probe task continues and stores ESCAPED; the target holds the pattern `SHM_TC3XX_TRAP_ESCAPED` |
| `ActivateTask` fails, or the probe task has not run when it returns (priority too low, caller not preemptable) | the state is still the request |
| the hook is not reached, cannot name the task, or the probe task is not in the task list of the partition | the state is still ARMED; the hook treats the access as a violation (3.6) |
| the state is not stored consistently (value and complement) | no valid state |
| no target configured | nothing is accessed, the test fails |
| called in supervisor mode | fails without an access: nothing confines the caller |

For a caller that is no partition, a partition with `userMode = false` or one without `trapTest`
the service returns `SHM_E_ACCESS`: nothing was tested.

Limits:

- One address per partition and access type is tested. A fault of the MPU that concerns only
  other ranges is not found. The test shows that the protection is active for the protection set
  of the caller and that the path from trap to hook works.
- As in 3.4, a task sees its own protection set only. If ISRs of a partition run with another
  set, they are not covered.
- Cost per call: two task activations and two traps. Not measured (chapter 10).
- The hook cannot see which address was accessed. It recognises the test by the task and by the
  announcement, both of which the partition itself controls. A compromised partition can
  therefore let its own probe task perform one refused access per announcement without being
  stopped for it. The access is still refused. See the residual risk in chapter 9.

### 3.6 Reaction: safe state

Three levels, from the inside out:

| Level | What happens | Configured by |
|---|---|---|
| Partition of ShM | `ShM_MainFunction`, `ShM_Tc3xx_CheckMpu` or `ShM_Tc3xx_MpuTrapTest` finds the memory protection of the calling partition deviating: the partition enters `SHM_STATE_FAULT` before the service returns and exchanges no data until the next `ShM_Init`. Its readers get `SHM_E_TIMEOUT`. | `memProtReaction` of the partition in `ShM_Lcfg.c` (`SHM_REACTION_FAIL_SILENT` / `SHM_REACTION_REPORT`) |
| OS | A task or ISR violates the memory protection: the OS calls the ProtectionHook, `ShM_Tc3xx_ProtectionHook` returns the reaction for the partition it belongs to. | `violationReaction` per partition, `otherReaction` for everything else |
| ECU | For every event listed in `safeStateEvents` the port calls `ShM_Tc3xx_Cbk_SafeState(partition, channel, event)` when the event is detected. | `safeStateEvents`, and the callout itself |

The callout runs where the event is detected: inside a safety function of a partition in user
mode, in start-up code, in a trusted task, or in the ProtectionHook. It therefore only stores the
request in memory that context may write, and returns. It does not call ShM, Dem or IdsM and does
not block. The slow path through `ShM_Tc3xx_DispatchEvents` to Dem and IdsM stays as it is.

The example (`config/example_tc3xx/ShM_Tc3xx_Cbk.c`) keeps one request word per partition in its
private section and one in the privileged section for requests without partition.
`ShM_Integration_SafeStateRequested(partition)` is meant to be asked by each partition before it
gives its alive indication to the watchdog manager; `ShM_Integration_EcuSafeStateRequested()` by a
trusted task. What follows (SMU software alarm, safety manager, external watchdog not served) is
project specific and not part of this repository.

`ShM_Tc3xx_ProtectionHook(Fatalerror)` is called from the `ProtectionHook` of the project:

| Error | Cause, as the OS names it with `GetISRID` and `GetTaskID` | Return value | Further reaction |
|---|---|---|---|
| `E_OS_PROTECTION_MEMORY` | probe task of a partition whose trap test announced the access, not an ISR | `PRO_TERMINATETASKISR` | test marked as trapped; no event |
| `E_OS_PROTECTION_MEMORY` | any other task or ISR in the lists of a partition | `violationReaction` of that partition | `SHM_EVT_MEMPROT` in the privileged latch; callout with the partition |
| `E_OS_PROTECTION_MEMORY` | a task or ISR in no list, or not known | `otherReaction` | `SHM_EVT_MEMPROT` in the privileged latch; callout without partition |
| any other | – | `otherReaction` | none: timing, stack and other errors are handled by the project before or after this call |

Choice of `violationReaction`: `PRO_SHUTDOWN` for partitions with safety functions.
`PRO_TERMINATEAPPL` for a partition whose loss the others tolerate; they see the timeout of its
channels. `PRO_TERMINATEAPPL_RESTART` only together with a re-initialisation of ShM, because a
single partition is not restarted on its own (AoU-14). `PRO_TERMINATETASKISR` leaves a partition
running after a violation and is not suitable.

Events of untrusted callers that are no partition are neither latched nor passed to the callout:
such code cannot ask for the safe state of the ECU.


## 4 Freshness: trip counter in Fee

### 4.1 Structure

ShM builds its freshness value as AUTOSAR SecOC does in "Freshness Value Based on Multiple
Freshness Counters" (SWS SecOC R22-11, chapter 11.4):

| SecOC counter | In ShM | Width | Kept in |
|---|---|---|---|
| Trip counter (TripCnt) | epoch = trip counter of `ShM_FvM` | 24 bit | data flash (Fee), RAM copy with inverse |
| Reset counter (ResetCnt), reset flag | not used | 0 | – |
| Message counter (MsgCnt) | message number per channel | 40 bit | private RAM of writer and reader, with inverse |

`freshness = TripCnt << 40 | MsgCnt`, 64 bit, stored completely in every slot and covered by CRC
and MAC. Differences to SecOC 11.4 and the reasons:

- No reset counter and no synchronisation message. Sender and receiver are on the same MCU and are
  started by the same `ShM_Init`, which gives both the same trip counter.
- No truncation. The complete value is transmitted, so the receiver needs no acceptance window.
- At its maximum the trip counter does **not** wrap to its initial value. `ShM_FvM_Init` fails
  instead (status `SHM_FVM_EXHAUSTED`), because a wrap would make recorded messages valid again.
  2^24 starts are about 4 600 starts per day for ten years.

### 4.2 Storage

Two Fee blocks of 16 bytes: `magic | trip counter | inverted trip counter | CRC-32`.

```mermaid
sequenceDiagram
    participant S as Start-up code (CPU0, supervisor)
    participant F as ShM_FvM
    participant E as Fee / Fls_17_Dmu
    participant C as ShM core
    S->>F: ShM_FvM_Init()
    F->>E: Fee_Read(block A), Fee_Read(block B)
    Note over F: latest = highest valid record<br/>target = the other block<br/>step = 1, or 2 if only one record is valid
    F->>E: Fee_Write(target, latest + step)
    F->>E: Fee_Read(target)
    Note over F: read back equals latest + step:<br/>status READY, trip counter = latest + step
    S->>C: ShM_Init()
    C->>F: ShM_Port_GetEpoch() = trip counter, status USED
    Note over C: counter base of every channel = trip counter << 40
```

`ShM_FvM_Init` is synchronous. It drives the memory stack through
`SHM_FVM_MEMSTACK_MAINFUNCTION()` (`Fee_MainFunction`, `Fls_17_Dmu_MainFunction`) and cancels a
job that does not end within `SHM_FVM_MAX_POLL_CYCLES` cycles (IR-013). It must run before NvM
starts to use Fee, because Fee processes one job at a time.

| Situation at start-up | Result |
|---|---|
| both records valid | higher value + 1 is written over the block with the lower value |
| one block empty, inconsistent, corrupted or unreadable | the valid record + 2 is written to that block. The lost record may have been the newer one, that is the trip counter of the last start, which was used. With + 1 that value would be used a second time and the messages of the last trip could be replayed |
| power is lost while the new value is written | the other block still holds the last value; the next start continues two above it. The value of the interrupted start was never used |
| `ShM_Init` is called a second time without a new `ShM_FvM_Init` | status is `SHM_FVM_USED`: no trip counter. The message numbers restart at every initialisation, so each initialisation needs an epoch of its own |
| write reported as done, but read back differs or fails | `SHM_FVM_MEM_ERROR`, no trip counter |
| no valid record (new or erased data flash) | `SHM_FVM_NOT_PROVISIONED`, no trip counter |
| Fee rejects a request or a job fails for the only usable block | `SHM_FVM_MEM_ERROR`, no trip counter |
| trip counter at 0xFFFFFF | `SHM_FVM_EXHAUSTED`, no trip counter |

"No trip counter" means `ShM_Port_GetEpoch` returns 0, `ShM_Init` returns `SHM_E_FAULT` and every
partition is in the FAULT state: no data is exchanged (IR-012). The first records are written by
`ShM_FvM_Provision` at the end of line. It refuses to run if a valid record exists, so it cannot
lower the counter (IR-014).

Wear: one block write per start, alternating between the two blocks. The 24-bit counter lasts for
16.7 million starts; a start with a lost record uses up two values.

`ShM_Port_GetEpoch` takes the trip counter with `ShM_FvM_TakeTripCounter`, which succeeds once
per `ShM_FvM_Init`. `ShM_FvM_GetTripCounter` only reads it (diagnostics). A re-initialisation of
ShM at run time (AoU-14) therefore is the sequence `ShM_FvM_Init`, `ShM_Init`, as at start-up.

### 4.3 Integrity level of the storage

A wrong trip counter cannot lead to the acceptance of corrupted data: CRC, data id, message
counter and timeout are checked independently of it. Fee and the flash driver therefore do not
need to be ASIL D for this use. What the trip counter protects is the security property "no replay
across a restart". Its records are protected against random corruption (inverse, CRC, two blocks),
not against an attacker who can write the data flash, see chapter 9.

## 5 Message authentication with the HSM

| Port configuration (`ShM_Tc3xx_JobCfgType`) | Meaning |
|---|---|
| `keyId` | key slot number used in the ShM channel configuration |
| `partition`, `usage` | the only partition that may use this job, and for generate or for verify |
| `csmJobId` | Csm job, AES-128 CMAC, processed synchronously |

Example: channel TORQUE_REQUEST (CTRL → SAFETY) has the job
`CsmJob_ShM_TorqueRequest_Generate` for `OsApp_Ctrl` and `CsmJob_ShM_TorqueRequest_Verify` for
`OsApp_Safety`. Both refer to HSM key slots with the same key value; the slot of the reader is
"verify only".

- A partition without a job for a key gets `SHM_E_CRYPTO` and the crypto service is not called.
- The MAC is computed over header and payload in three calls (stream start, update, finish), so no
  copy of the message is needed.
- Every failure of the service, a busy job or a tag of the wrong length gives `SHM_E_CRYPTO`.
  Verification succeeds only if the call returns `E_OK` **and** the result is `CRYPTO_E_VER_OK`.
- Safety does not rely on the crypto stack: the CRC is checked by ShM before the MAC. A crypto
  stack of lower integrity can only cause a rejection.

## 6 Events, Dem and IdsM

`ShM_Port_ReportEvent` writes two words into the event latch of the calling partition and returns.
No diagnostic module is called from a safety function, and nothing blocks. Callers in supervisor
mode (start-up code, trusted OS-Applications) use a separate latch and no OS service.

`ShM_Tc3xx_DispatchEvents`, called cyclically from a QM context of each partition, passes the
latched events of the calling partition to the callout `ShM_Tc3xx_Cbk_Event`. A partition that does
not call it never reports: its events stay in the latch. The example has a background task per
partition for this (`ShM_Integration_Task_Safety_Background`, `..._Ctrl_Background`, and the
gateway function of COM). The example callout
(`config/example_tc3xx/ShM_Tc3xx_Cbk.c`) maps them as in the
[safety and security manual](05_Safety_and_Security_Manual.md), chapter 3:
`Dem_SetEventStatus(..., DEM_EVENT_STATUS_FAILED)` for the safety relevant ones and
`IdsM_SetSecurityEventWithContextData` with event, partition and channel as context data.
The latch keeps one pending entry per event type (latest channel) and a saturating counter.

## 7 PDU Router

### 7.1 Role and configuration

Towards the PduR, ShM is a lower layer Complex Driver with a communication interface API
(SWS PduR R22-11, chapter 7.7).

| PduR configuration (`PduRBswModules` for ShM) | Value |
|---|---|
| `PduRBswModuleRef` | module configuration of the Complex Driver, `apiServicePrefix` = `ShM` |
| `PduRLowerModule` | true |
| `PduRCommunicationInterface` | true |
| `PduRTxConfirmation` | true if a transmitted PDU is confirmed |
| `PduRTransportProtocol`, `PduRTriggertransmit`, `PduRCancelTransmit` | false |

| Direction | Function | Behaviour |
|---|---|---|
| PduR → ShM | `Std_ReturnType ShM_Transmit(PduIdType, const PduInfoType *)` | `ShM_Write` on the channel of the PDU. `E_NOT_OK` for an unknown id, null pointer, wrong length, full queue, crypto failure, or if the caller is not the writer of the channel (IR-015). |
| ShM → PduR | `PduR_ShMTxConfirmation(id, E_OK)` | from `ShM_PduR_MainFunctionTx` of the same partition, once per accepted PDU, if configured (IR-017). `ShM_Transmit` counts the accepted PDUs, the main function confirms the difference, so several PDUs between two main function calls get one confirmation each |
| ShM → PduR | `PduR_ShMRxIndication(id, &info)` | from `ShM_PduR_MainFunctionRx`: `ShM_Read` on every receive channel of the calling partition, at most `maxPerCycle` PDUs per channel and call. Only verified data is indicated (IR-016). |

```mermaid
sequenceDiagram
    participant D as Dcm / CanIf (core 2)
    participant P as PduR (OsApp_Com)
    participant A as ShM_PduR
    participant M as ShM core
    participant S as Safety monitor (OsApp_Safety, core 0)
    D->>P: PduR_DcmTransmit / PduR_CanIfRxIndication
    P->>A: ShM_Transmit(ComCommand)
    A->>M: ShM_Write(COM_COMMAND), MAC by HSM
    A-->>P: E_OK
    Note over A,P: next ShM_PduR_MainFunctionTx
    A->>P: PduR_ShMTxConfirmation(E_OK)
    S->>M: ShM_Read(COM_COMMAND)
    Note over S,M: CRC, MAC, freshness verified<br/>in the context of the safety partition
```

### 7.2 Integrity

The adapter runs in the context of the partition that calls it and has that integrity. ShM
protects data between `ShM_Write` and `ShM_Read`. What happens before `ShM_Transmit` and after
`PduR_ShMRxIndication` is the responsibility of the PduR and its users. Therefore:

- An ASIL D receiver calls `ShM_Read` itself (as SAFETY does above), or the data carries an
  end-to-end protection that is checked above the PduR.
- Rejected data is never indicated. The receiver detects the loss by its own deadline monitoring
  (Com) or by `ShM_GetChannelState`.
- A state channel indicates a value once, when it is new. A queue channel indicates every message
  in order.

Not supported: transport protocol API, trigger transmit, cancel transmit, meta data.

## 8 Start-up and scheduling

```
CPU0, supervisor mode, before the other cores run
  EcuM_Init
    driver initialisation ... Fls_17_Dmu_Init, Fee_Init
    ShM_Integration_InitPreOs()
      ShM_FvM_Init()            new trip counter in data flash
      ShM_Init()                validates configuration, clears areas, checks addresses and
                                protection registers, starts all partitions
    StartCore(CPU1), StartCore(CPU2)
StartOS
  NvM_ReadAll                   NvM uses Fee from here on
  first task: ShM_Tc3xx_CheckIsolation()
  first task of every partition: ShM_Tc3xx_CheckMpu(), ShM_Tc3xx_MpuTrapTest()

ProtectionHook(Fatalerror)      return ShM_Tc3xx_ProtectionHook(Fatalerror)
```

`config/example_tc3xx/ShM_Integration.c` contains this sequence. The result of `ShM_FvM_Init` is
not evaluated by the caller on purpose: `ShM_Init` is always called and fails closed if there is no
trip counter. If `ShM_Init`, the first `ShM_Tc3xx_CheckIsolation`, or the first `ShM_Tc3xx_CheckMpu`
or `ShM_Tc3xx_MpuTrapTest` of a partition does not return `SHM_E_OK`, the ECU stays in its safe
state. `ShM_Integration_InitPreOs` also withdraws the safe state requests of the example callout.

| Function | Context | Period |
|---|---|---|
| `ShM_MainFunction` | one task per partition, the same task as its `ShM_Write` / `ShM_Read` calls (AoU-04). The example calls it at the end of the 1 ms task of each partition; it does not use a second, slower task of the same partition, which the 1 ms task could preempt | `T_main`, see safety concept chapter 4 |
| `ShM_PduR_MainFunctionRx` / `Tx` | task of the partition in which the PduR runs | as the routed PDUs require |
| `ShM_Tc3xx_DispatchEvents` | QM task of **each** partition (it forwards the events of its caller only); one trusted task for the privileged latch. May preempt and be preempted by the ShM services: the latch is written with single word accesses | 10 … 100 ms |
| `ShM_Tc3xx_CheckIsolation` | any task. Checks the shared areas and the private objects of the stack (module states, endpoint contexts) for every configured task and ISR | after `StartOS`, then e.g. 100 ms … 1 s |
| `ShM_Tc3xx_CheckMpu` | a task of **each** partition with `userMode`, in user mode. The example calls it in the background task of each partition, before `ShM_Tc3xx_DispatchEvents` | after `StartOS`, then e.g. 100 ms … 1 s |
| `ShM_Tc3xx_MpuTrapTest` | a preemptable task of **each** partition with a trap test, in user mode, holding no resource. The example calls it in the background task after `ShM_Tc3xx_CheckMpu` | after `StartOS`, then within the time allowed for a latent fault of the MPU (AoU-T15) |
| `ShM_Tc3xx_MpuTrapProbe` | the probe task of each partition: a basic task, activated only by the trap test, priority above every task that calls the test | – |
| `ShM_Tc3xx_ProtectionHook` | `ProtectionHook` of the OS | on a protection error |

## 9 Assumptions of use of this port

They refine the assumptions of the [safety and security manual](05_Safety_and_Security_Manual.md).

| ID | Assumption | Refines |
|---|---|---|
| AoU-T01 | Partitions with ASIL D functions run on lockstep cores. Shared areas and private contexts are in RAM with ECC. The SMU reactions for lockstep, ECC, bus and clock alarms are configured by the integrator and lead to the safe state. | AoU-01 |
| AoU-T02 | The OS is developed to ASIL D, runs the partitions as non-trusted OS-Applications in user mode, and protects its own MPU tables and the MPU registers. The MPU ranges are configured from the linker sections of chapter 3.2. | AoU-02, AoU-03 |
| AoU-T03 | Every task and category 2 ISR that calls ShM is listed in the port configuration of its partition. Category 1 ISRs and hooks do not call ShM. | AoU-02 |
| AoU-T04 | `ShM_Init` runs once on the master core in supervisor mode before any other core is started. `ShM_Write`, `ShM_Read`, `ShM_MainFunction`, `ShM_GetState` and `ShM_Tc3xx_CheckIsolation` are called only after `StartOS`. No trusted OS-Application calls `ShM_Init` or `ShM_DeInit` while partitions run. | AoU-05 |
| AoU-T05 | The tick register belongs to a system timer that runs for the whole operating time and is not suspended by the debugger in the field. Its clock is monitored (clock monitoring of the MCU, external watchdog). | AoU-07 |
| AoU-T06 | The Csm jobs are synchronous AES-128 CMAC jobs executed by the HSM. Keys never leave the HSM. The key slot used for verification cannot generate. The comparison of the tag is done in the HSM in constant time. Access to a job from another OS-Application than the configured one is prevented by the integration of the crypto stack. | AoU-09 |
| AoU-T07 | The two Fee blocks are used by `ShM_FvM` only. `ShM_FvM_Init` has finished before NvM uses Fee. The data flash endurance covers one write per start over the lifetime. | AoU-17 |
| AoU-T08 | `ShM_FvM_Provision` can be reached only by an authorised process (end of line, authenticated diagnostic routine). Write access to the data flash through the programming and debug interfaces is locked in the field. Fee and the flash driver do not run in a partition with external interfaces, or that partition cannot write the two blocks of `ShM_FvM`. | AoU-12, AoU-17 |
| AoU-T09 | `ShM_Tc3xx_DispatchEvents` is called in every partition; Dem and IdsM can be used from that context. | AoU-11 |
| AoU-T10 | On the TC1.6.2 core an aligned 32-bit load or store is a single access, and DSYNC completes all earlier data accesses of the core before the next instruction. The integrator confirms this, and the absence of contrary errata, for the derivative and stepping in use. | AoU-10 |
| AoU-T11 | Data that needs an integrity above that of the PduR partition is not passed through the PduR adapter without end-to-end protection. | AoU-08 |
| AoU-T12 | The expected values of the protection registers in `regChecks` are derived from the user manual of the derivative and reviewed. | AoU-18 |
| AoU-T13 | `userMode` is set for every non-trusted OS-Application. Each such partition calls `ShM_Tc3xx_CheckMpu` after `StartOS` and then cyclically, from every kind of context (task, category 2 ISR) that runs with a protection set of its own. | AoU-03 |
| AoU-T14 | Every linker section of chapter 3.2 starts and ends on a multiple of 8 bytes and holds only the objects named there, so that one data protection range covers exactly one section. | AoU-03 |
| AoU-T15 | Each partition with `userMode` has a trap test (3.5) and calls `ShM_Tc3xx_MpuTrapTest` after `StartOS` and then with a period that fits the time allowed for a latent fault of the MPU. The probe task is a basic task of the same OS-Application with a priority above every caller of the test, it is activated by nothing else, and it is in the task list of the partition. The probe target is a word that no non-trusted OS-Application can write or read and that nothing else uses. | AoU-02, AoU-03 |
| AoU-T16 | The `ProtectionHook` of the project calls `ShM_Tc3xx_ProtectionHook` for every error and returns its value, or a stronger reaction. Inside the ProtectionHook the OS returns the task or ISR that caused the error from `GetTaskID` and `GetISRID`. `PRO_TERMINATETASKISR` ends the probe task and lets the task that activated it continue. | AoU-02 |
| AoU-T17 | `ShM_Tc3xx_Cbk_SafeState` only stores the request in memory the detecting context may write, returns without blocking and calls no ShM, Dem or IdsM service. The integrator defines what the ECU does with the request and within which time, and makes sure the request is evaluated by a context that keeps running when the partition concerned is stopped. `safeStateEvents` contains at least `SHM_EVT_MEMPROT` and `SHM_EVT_INTERNAL_FAULT`. | AoU-08, AoU-11 |
| AoU-T18 | `memProtReaction` is `SHM_REACTION_FAIL_SILENT` and `violationReaction` is `PRO_SHUTDOWN` (or a reaction that leads to a re-initialisation of ShM) for every partition with safety functions. `PRO_TERMINATETASKISR` is not used as `violationReaction`. | AoU-14 |

Residual security risk (threat T17 of the cybersecurity concept): an attacker who can rewrite the
data flash can set the trip counter back. To replay messages recorded in an earlier trip the same
attacker also needs write access to the shared area outside the MPU rules. AoU-T08 excludes the
first step in the field. Where that is not sufficient, keep the trip counter
in the HSM (secure storage or monotonic counter of the HSM firmware) and return it from
`ShM_Port_GetEpoch`; nothing else changes.

Residual security risk of the trap test: the ProtectionHook recognises the test by the task and
by the announcement in the private memory of the partition, both under control of that partition.
An attacker who controls a partition can announce a test and let the probe task perform an
access of the attacker's choice. The MPU refuses the access, but the partition is not stopped and
no event is raised for it. The attacker gains one refused access per announcement, and thereby
the knowledge whether an address is accessible, which the partition can also get from its MPU
registers. Where that is not acceptable, compare the address of the trapping instruction (return
address in the context the OS saved) with the address of the access in `ShM_Tc3xx_MpuTrapProbe`
inside the hook; that needs an interface of the OS in use and is not implemented here.

## 10 Verification status

Done, on a PC (details in [06_Verification_Report.md](06_Verification_Report.md)):

- Test cases TC-24 … TC-36, TC-38 … TC-40 and TC-42 … TC-45 against mocks of Os, Csm, Fee, PduR,
  Dem, IdsM and a simulation of PSW, DSYNC, the memory protection registers, other registers and
  address segments: 853 checks, all pass.
- The trap is simulated: the mock decides from the simulated MPU registers whether an access
  traps, calls the ProtectionHook and ends the probe task. No real trap was taken.
- The tests of the MPU read-back were checked with six deliberate defects in the check (mutants),
  the tests of the safe state reaction, the trap test and the hook with twelve; each one makes at
  least one test case fail, except one that changes nothing with a valid configuration (the hook
  ignoring that an ISR is the cause; the task is unknown then anyway).
- 100 % statement and branch coverage of `ShM_Port_Tc3xx.c`, `ShM_FvM.c` and `ShM_PduR.c`.
- Builds without warnings with GCC and Clang, with address and undefined behaviour sanitizers, and
  as a 32-bit program in which, as on TriCore, `uint32` and `uint32_t` are different types.
- MISRA screening with cppcheck at the documented baseline.

Open:

| Item | Why it matters |
|---|---|
| Compile with the target compiler (TASKING, HighTec or other); the intrinsics in `ShM_Tc3xx_Hw.h` and the pragmas in `ShM_MemMap.h` are written from the Infineon iLLD and compiler conventions and are untested | the port is not proven to build |
| Run the test suite on a TC3xx (or an instruction set simulator), including multi-core stress on real cores | host tests cannot show the memory ordering of the TriCore, AoU-T10 |
| Integration test with the real OS, crypto stack, HSM firmware, Fee and PduR of the project | the mocks implement the specifications as I read them; vendor implementations differ in details (e.g. `MemoryStartAddressType`, Csm parameter checks, Fee behaviour for never written blocks) |
| Trap test, ProtectionHook and safe state callout on the target with the real OS: trap class and error code for a refused data access, what `GetTaskID` / `GetISRID` return inside the hook, `PRO_TERMINATETASKISR` for the probe task, priorities | the sequence of 3.5 is tested against a mock of the OS only (AoU-T16) |
| MPU fault injection on target for the areas themselves: write from a reader partition must trap | the trap test uses one address per partition; it does not replace a test per area |
| Reaction of the ECU to a safe state request, and its timing | project specific, not part of this repository (AoU-T17) |
| WCET and stack of `ShM_Write` / `ShM_Read` including the HSM round trip; duration of `ShM_FvM_Init` (data flash write) in the start-up budget | timing requirements of the item |
| Review of register addresses, segment list and bus protection values against the user manual of the derivative | values here are from the TC39x register files |
| `ShM_Sections.lsl` is an illustration and has not been linked | memory placement is essential for the isolation argument |
| The read-back of the MPU registers (3.4) is tested against a simulation of the registers that I wrote from Infineon's register files (`IfxCpu_reg.h`, `IfxCpu_bf.h`). The MFCR access in `ShM_Tc3xx_Hw.h` passes a syntax check with the host compiler only | offsets, bit positions and the semantics of the bounds must be confirmed on the target; a wrong offset would make the check fail, not pass, except for a wrong `PSW.PRS` position |
| Protection sets used by the OS for tasks and ISRs of one partition, and whether the OS switches the set or reprograms the ranges | decides from which contexts `ShM_Tc3xx_CheckMpu` must be called (AoU-T13) |
| Signature of `Dem_SetEventStatus` in the stub header is written from memory (the Dem specification could not be downloaded); all other AUTOSAR signatures were taken from the R22-11 specifications | only the example callout uses it |
