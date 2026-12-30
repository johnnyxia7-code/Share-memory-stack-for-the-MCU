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
        SAFE["ECU reaction<br/>ShM_Tc3xx_SafeState.c"]
        ROUT["Erase routine<br/>ShM_Tc3xx_Diag.c"]
    end
    subgraph BSW["AUTOSAR basic software"]
        OS["Os"]
        CSM["Csm, CryIf, Crypto driver"]
        FEE["Fee, Fls_17_Dmu"]
        DIAG["Dem, IdsM"]
        WDGM["WdgM, watchdog driver"]
        NVM["NvM"]
        DCM["Dcm"]
    end
    subgraph HW["AURIX TC3xx"]
        MPU["CPU MPU, bus protection"]
        RAM["DLMU / DSPR, ECC"]
        HSM["HSM"]
        DF["Data flash"]
        STM["STM"]
        SMU["SMU, fault signalling pin"]
        WDG["Watchdog"]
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
    PORT -. "safe state request" .-> SAFE
    SAFE --> SMU
    SAFE --> WDGM
    WDGM --> WDG
    SAFE -. "copy of the history" .-> NVM
    SAFE -. "MAC of the copy" .-> CSM
    NVM --> FEE
    DCM -. "RoutineControl" .-> ROUT
    ROUT --> SAFE
```

| Unit | File | Purpose | Integrity |
|---|---|---|---|
| TC3xx port | `port/tc3xx/ShM_Port_Tc3xx.c` | implements `include/ShM_Port.h` | ASIL D, security relevant |
| CPU abstraction | `port/tc3xx/ShM_Tc3xx_Hw.h` | PSW read, DSYNC, register pointer, SMU register access for TASKING and GNU compilers | ASIL D |
| ECU reaction | `port/tc3xx/ShM_Tc3xx_SafeState.c` | safe state request to SMU alarm, fault signalling protocol and watchdog reset (3.7); history over a reset and limit of the reset loop (3.8); copy of the history in non-volatile memory (3.9) | ASIL D |
| Erase routine | `port/tc3xx/ShM_Tc3xx_Diag.c` | routine for the diagnostic service RoutineControl that erases the history and its copy (3.10) | security relevant; runs in a trusted context |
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

Services of the ECU reaction (`port/tc3xx/ShM_Tc3xx_SafeState.h`), see 3.7 and 3.8:

| Service | Purpose |
|---|---|
| `ShM_Tc3xx_SafeState_Init()` | reads the history, withdraws every request and arms the monitor, or locks the start when the reset limit is reached (`SHM_E_FAULT`); supervisor mode, before `ShM_Init` |
| `ShM_Tc3xx_SafeState_Request()` | stores a request; called by the callout `ShM_Tc3xx_Cbk_SafeState`. In supervisor mode it raises the SMU alarm at once |
| `ShM_Tc3xx_SafeState_Alive()` | checkpoint of the calling partition for the Watchdog Manager, withheld once the partition asked for the safe state |
| `ShM_Tc3xx_SafeState_MainFunction()` | the monitor, in a trusted task: SMU alarm, fault signalling protocol, watchdog reset |
| `ShM_Tc3xx_SafeState_IsRequested()`, `_IsPending()`, `_GetStatus()` | state for diagnosis |
| `ShM_Tc3xx_SafeState_TakeHistory()` | once per start, supervisor mode: count, cause and status of the reaction the previous run ended in, and whether this start is locked |
| `ShM_Tc3xx_SafeState_ClearHistory()` | erases the history, supervisor mode; for an authorised diagnostic routine |
| `ShM_Tc3xx_Cbk_WarmStart()` | callout of the integrator: did the RAM of the history keep its content since the previous run |

The port and the ECU reaction have no variables of their own. Their configurations
`ShM_Tc3xx_Config` and `ShM_Tc3xx_SafeStateConfig` are constants in flash; the event latches, the
state of the trap test, the safe state requests, the state of the monitor and the history of the
ECU reaction are objects of the integrator named in them.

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
| ECU | For every event listed in `safeStateEvents` the port calls `ShM_Tc3xx_Cbk_SafeState(partition, channel, event)` when the event is detected. The callout hands the request to the ECU reaction of 3.7: SMU alarm, fault signalling protocol, watchdog reset. | `safeStateEvents`, the callout, `ShM_Tc3xx_SafeStateConfig` |

The callout runs where the event is detected: inside a safety function of a partition in user
mode, in start-up code, in a trusted task, or in the ProtectionHook. It therefore only stores the
request in memory that context may write, and returns. It does not call ShM, Dem or IdsM and does
not block. The slow path through `ShM_Tc3xx_DispatchEvents` to Dem and IdsM stays as it is.

The example callout (`config/example_tc3xx/ShM_Tc3xx_Cbk.c`) is one call of
`ShM_Tc3xx_SafeState_Request`, which meets these rules. What the ECU does with the request is
chapter 3.7.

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


### 3.7 ECU reaction: SMU alarm and watchdog

`port/tc3xx/ShM_Tc3xx_SafeState.c` turns a safe state request into a reaction of the ECU. It uses
two paths that do not depend on each other:

```mermaid
flowchart LR
    REQ["Safe state request<br/>ShM_Tc3xx_SafeState_Request"]
    subgraph P1["Path 1: monitor, trusted task"]
        MON["ShM_Tc3xx_SafeState_MainFunction"]
        ALM["SMU software alarm ALM10[n]<br/>+ SMU_ActivateFSP"]
        RST["WdgM_PerformReset"]
    end
    subgraph P2["Path 2: alive supervision"]
        ALV["ShM_Tc3xx_SafeState_Alive<br/>checkpoint withheld"]
        WDGM["WdgM: supervision expires,<br/>watchdog no longer served"]
    end
    SAFE["ECU safe state:<br/>fault signalling pin, reset"]
    REQ --> MON --> ALM --> SAFE
    MON -- "alarm not confirmed,<br/>or after resetDelay" --> RST --> SAFE
    REQ --> ALV --> WDGM --> SAFE
    REQ -- "supervisor mode:<br/>in the requesting call" --> ALM
```

**Where a request is stored.** In user mode in the private RAM of the requesting partition, which
is all that partition can write. In supervisor mode (ProtectionHook, start-up code, trusted task)
for the partition concerned or, without partition, in the RAM of the monitor. A request is a word
that does not hold the idle pattern: zeroed, never initialised and damaged words count as requests.
The first cause (event, partition, channel) is kept with it.

**Path 1, monitor.** `ShM_Tc3xx_SafeState_MainFunction` runs in a task of a trusted
OS-Application. In the cycle in which it sees a request it

1. latches the reaction in its own state, which only trusted code can write;
2. reads the state of the SMU (`SMU_DBG.SSM`) and, in the RUN or FAULT state, writes the command
   `SMU_Alarm(n)` to `SMU_CMD`; the SMU then sets the software alarm `ALM10[n]` and performs the
   reaction the integrator configured for that alarm;
3. checks that the SMU accepted the command (`SMU_STS`: same command and argument, `RES` = 0) and
   that the alarm is visible in the alarm status `SMU_AG10`;
4. if `activateFsp` is set, also writes `SMU_ActivateFSP` and checks its result, so that the fault
   signalling pin is driven whatever reaction is configured for the alarm;
5. calls `WdgM_PerformReset` if any of these checks fails, if the SMU is in another state, or
   when `resetDelay` cycles have passed since the reaction began.

Steps 2 to 5 are repeated in every cycle until the reset. With
`resetDelay = SHM_TC3XX_SAFESTATE_NO_RESET` a confirmed alarm is not followed by a reset; an
unconfirmed one always is. A monitor whose state is damaged starts the reaction and requests the
reset in the same cycle. A request made in supervisor mode performs steps 2 to 4 in the requesting
call already, for example inside the ProtectionHook, and leaves step 5 to the monitor: the
Watchdog Manager is not called from a hook.

**Path 2, alive supervision.** Each partition calls `ShM_Tc3xx_SafeState_Alive` in its cyclic
task. The function reports the checkpoint of the partition to the Watchdog Manager unless the
partition has a request stored. The monitor reports a checkpoint of its own in every cycle
without request and none from the first cycle of the reaction. The Watchdog Manager is configured
with an alive supervision for each of these checkpoints. A partition that asked for the safe
state therefore stops the watchdog also if the monitor does not run, and a monitor that does not
run, or runs without supervisor mode, stops it as well.

**Configuration** (`ShM_Tc3xx_SafeStateConfig`, example in `ShM_Tc3xx_Lcfg.c`):

| Item | Meaning | Example |
|---|---|---|
| `partitions[].request` | request object in the private section of the partition | one per partition |
| `partitions[].ecuReaction` | `true`: a request of this partition starts the ECU reaction and stops its checkpoint. `false`: stored for diagnosis only | `true` for all three: a deviating memory protection of the QM partition endangers the others too |
| `partitions[].supervised`, `entity`, `checkpoint` | checkpoint that `ShM_Tc3xx_SafeState_Alive` reports | one supervised entity per partition |
| `monitor` | state of the monitor, in the privileged section | – |
| `history`, `resetLimit`, `healCycles` | history over a reset and limit of the reset loop, see 3.8 | 3 starts, 6000 cycles |
| `monitorEntity`, `monitorCheckpoint` | checkpoint of the monitor | own supervised entity |
| `smuAlarm` | number n of the software alarm `ALM10[n]`, 0 … 15, reserved for ShM | 3 |
| `activateFsp` | also command the fault signalling protocol directly | `true` |
| `resetDelay` | monitor cycles from the start of the reaction to the reset request | 5 (50 ms with the 10 ms task) |

`ShM_Tc3xx_SafeState_Init` returns `SHM_E_CONFIG` and arms nothing if `smuAlarm` is above 15. A
monitor that was never armed counts as a request.

**Reaction times.**

| Request made in | SMU alarm and fault signalling | Watchdog stops being served |
|---|---|---|
| supervisor mode (ProtectionHook, start-up, trusted task) | in the requesting call | as below |
| user mode (a partition) | next cycle of the monitor: at most one period of its task | path 1: `resetDelay` monitor cycles later, or in the same cycle if the SMU does not confirm. Path 2: when the alive supervision of the partition expires (supervision reference cycle and tolerances of the Watchdog Manager) |

The time from the SMU alarm to the safe state of the actuators, and from the last watchdog
service to the reset, are properties of the SMU configuration, the external safety path and the
watchdog, and are not part of ShM.

**What the integration provides.**

- SMU: initialised and in the RUN state before `ShM_Integration_InitPreOs`. A software alarm
  reserved for ShM, with its reaction configured (fault signalling protocol, and where required
  NMI or reset) and locked. The master of the core that runs the monitor is allowed to write
  `SMU_CMD`.
- Watchdog Manager: one supervised entity with an alive supervision per partition and one for
  the monitor, with the supervision reference cycle matched to the calling tasks and without
  tolerance for failed reference cycles where the reaction time requires it; a mode in which an
  expired supervision stops the watchdog trigger. `WdgM_PerformReset` is callable from the task
  of the monitor.
- The tasks: `ShM_Tc3xx_SafeState_Alive` in the cyclic task of each partition,
  `ShM_Tc3xx_SafeState_MainFunction` in a trusted task whose period fits the reaction time.

The reaction ends with a reset only. After the reset `ShM_Tc3xx_SafeState_Init` arms the monitor
again; if the cause persists, it is detected again and the ECU resets again, until the limit of
3.8 is reached.

### 3.8 History over a reset and limit of the reset loop

A reset does not remove a cause that lies in the ECU. The ECU reaction therefore remembers over
the reset that it reacted, and why, and stops trying after a configured number of starts.

```mermaid
stateDiagram-v2
    [*] --> Init: reset
    Init --> Armed: count below resetLimit
    Init --> Locked: count has reached resetLimit
    Armed --> Reacting: request (count + 1, stored before the alarm)
    Armed --> Armed: healCycles without request (count = 0)
    Reacting --> Init: watchdog reset (warm)
    Locked --> Init: reset or power cycle (count kept, see 3.9)
    Locked --> [*]: erase routine (3.10), then reset
```

**History.** `ShM_Tc3xx_SafeStateHistoryType` holds the number of starts in a row that ended in
the reaction, the cause of the last one (event, partition, channel as in the request, or
`SHM_TC3XX_SAFESTATE_CAUSE_MONITOR` / `_CAUSE_HISTORY`) and the status bits of that reaction. It
is stored twice, each copy with an identification and a CRC-32, the copies written one after the
other, so that a reset in the middle of an update leaves one of them complete. The object lies in
a section that only trusted code can write and that the start-up code does not initialise
(`shm_privileged_noinit` in the example). It is RAM: a cold power-on loses it. What outlasts the
supply is the copy of 3.9.

**When it is written.**

| Moment | Content |
|---|---|
| `ShM_Tc3xx_SafeState_Init` | the count and cause found, status 0: this run has not reacted |
| first cycle of the monitor that reacts, and a request made in supervisor mode | count + 1, the cause, status `REACTING`; **before** the alarm command is written to the SMU, because the reaction configured for the alarm may reset the ECU at once |
| every further cycle of the reaction | the same count, the status reached (`ALARM`, `ALARM_FAILED`, `RESET`) |
| `healCycles` cycles of the monitor without request | count 0 |

A run is counted once. The count saturates.

**The watchdog path.** If the monitor never runs, the reset comes from the alive supervision
alone and nothing was written. The request of the partition is then still in its request object,
provided that object lies in a section the start-up code does not initialise
(`shm_private_<partition>_noinit`). `ShM_Tc3xx_SafeState_Init` finds it, counts the run and takes
its cause; the status handed out is 0, which tells that the monitor did not react. Only the exact
pattern of a request is counted here: cleared or damaged words are not.

**At the start.** `ShM_Tc3xx_SafeState_Init` asks the callout `ShM_Tc3xx_Cbk_WarmStart` whether
the RAM kept its content. If not, the history in RAM and the stored requests are discarded
without being looked at, and the count, the cause and the status of the copy in non-volatile
memory (3.9) are taken; without such a copy the count is 0. If it did:

| Found | Result |
|---|---|
| a valid copy (the first one if both are valid) | its count and cause |
| no valid copy | the count in RAM is lost: one reaction is assumed and added to the count of the copy in non-volatile memory (0 without one), cause `SHM_TC3XX_SAFESTATE_CAUSE_HISTORY` |
| a request of a partition with `ecuReaction`, after a run the monitor did not count | count + 1, cause of that request |

Then, if `resetLimit` is not `SHM_TC3XX_SAFESTATE_NO_LIMIT` and the count has reached it, the
start is **locked**.

**Locked start.**

- `ShM_Tc3xx_SafeState_Init` raises the software alarm and, if configured, commands the fault
  signalling protocol before it returns, that is before the OS is started, and returns
  `SHM_E_FAULT`.
- `ShM_Integration_InitPreOs` then calls `ShM_DeInit` in place of `ShM_Init`: every partition is
  stopped, no data is exchanged, no trip counter is written to the data flash.
- The monitor repeats the alarm in every cycle, requests no reset and reports its checkpoint;
  `ShM_Tc3xx_SafeState_Alive` reports the checkpoint of every partition. The watchdog is served,
  so the state is stable and the ECU can be diagnosed.
- Requests are neither stored nor counted; a request made in supervisor mode still raises the
  alarm. The count does not change.
- If the SMU does not take the alarm, the status shows `ALARM_FAILED`; no reset is requested.
- A monitor that loses its state in a locked start requests a reset; the start after it is
  locked again.

The lock ends with a start that finds a count below the limit: after the history was erased
(`ShM_Tc3xx_SafeState_ClearHistory`, by the routine of 3.10) and the ECU was reset. Erasing does
not unlock the running start. Without a copy in non-volatile memory (`nvBlock` =
`SHM_TC3XX_SAFESTATE_NO_NV`) a cold power-on ends the lock as well; with one it does not.

**Read-out.** `ShM_Tc3xx_SafeState_TakeHistory` hands out once per start what was found, if the
previous run ended in the reaction or the start is locked. The example calls it in the first
cycle of the 10 ms task of the basic software, reports the Dem event
`ShM_SafeStateReset` and, for a locked start, `ShM_ResetLimit`, and keeps the values for the
event related data (`ShM_Integration_GetHistory`).

**Configuration.**

| Item | Meaning | Example |
|---|---|---|
| `history` | the history object, in a privileged section that is not initialised | `ShM_Tc3xx_SafeStateHistory` |
| `resetLimit` | starts in a row that may end in the reaction; the start after them is locked. `SHM_TC3XX_SAFESTATE_NO_LIMIT`: counted, never locked | 3 |
| `healCycles` | cycles of the monitor without request after which the count is cleared. `SHM_TC3XX_SAFESTATE_NO_HEALING`: never | 6000 (60 s with the 10 ms task) |

`healCycles` has to be longer than the time a persisting cause needs to be detected again;
otherwise every run heals before it reacts and the limit is never reached.

**What the integration provides.**

- The two kinds of sections that are not initialised by the start-up code, in the linker file and
  in the start-up code (the example uses `#pragma noclear` in `ShM_MemMap.h`, untested), inside
  the MPU ranges of their owners.
- `ShM_Tc3xx_Cbk_WarmStart`. The example uses `Mcu_GetResetReason` and takes a watchdog reset and
  a software reset as warm. A vendor MCU driver reports more reasons (SMU reset, reset pins,
  supply monitors): each of them has to be put on one side. Clear the reset status only after
  `ShM_Integration_InitPreOs`.
- What the ECU does in a locked start beyond ShM: the applications do not run their functions
  when `ShM_Integration_InitPreOs` did not return `SHM_E_OK`; the communication needed for
  diagnostics may run.
- The configuration of the diagnostic routine of 3.10 in the Dcm, protected by the security
  access of the ECU. With a copy in non-volatile memory it is the only way out of a lock.
- Safe outputs between a reset and the alarm of the locked start: the fault signalling pin is
  released by a reset, so the external safety path, or the default state of the output stages,
  has to keep the actuators safe until `ShM_Integration_InitPreOs` has run.

### 3.9 Copy of the history in non-volatile memory

The history of 3.8 is RAM. A cause that comes back after every power cycle would be limited
within each power cycle only. If a block of the NVRAM Manager is configured (`nvBlock`), the ECU
reaction keeps a copy of the history there, and the count and a lock outlast the supply. The
copy is a redundant NvM block against faults of the memory, and carries a MAC of the HSM
against a record that this ECU did not write.

```mermaid
sequenceDiagram
    participant I as ShM_Tc3xx_SafeState_Init
    participant M as Monitor (trusted task)
    participant H as Csm / HSM
    participant N as NvM (redundant block)
    participant S as SMU
    I->>N: NvM_ReadBlock, bounded polling
    N-->>I: record + MAC (or none)
    I->>H: Csm_MacVerify
    H-->>I: authentic, or not
    Note over I: cold start: authentic copy is the history<br/>warm start: RAM is the history
    Note over I: no authentic copy where it is needed,<br/>and nvFailClosed: locked start
    Note over I: count has reached resetLimit: locked start
    M->>M: request seen: count + 1 into RAM
    M->>S: alarm command
    M->>H: Csm_MacGenerate (last step of the cycle)
    M->>N: NvM_WriteBlock
    Note over M: reset after resetDelay cycles,<br/>whether the write has ended or not
```

**What is stored.** One `ShM_Tc3xx_SafeStateNvRecordType` of 36 bytes: the record of 3.8
(identification, count, cause, status, CRC-32; 20 bytes) and an AES-128 CMAC of 16 bytes over
the 16 bytes the CRC covers. The block is written through `NvM_WriteBlock` with the image in
`ShM_Tc3xx_SafeStateNvType` as temporary RAM block; the image lies in the privileged section.
The two checks answer different questions:

| Check | Finds | Told as |
|---|---|---|
| CRC of the NVRAM Manager per NV block | a damaged NV block; the NVRAM Manager then uses the other one | nothing, while one NV block is in order |
| identification and CRC-32 of the record | a record that is damaged although the NVRAM Manager delivered it | `NV_NO_DATA` |
| MAC of the HSM | a complete record that was not written by this ECU | `NV_NO_DATA` and `NV_NOT_AUTHENTIC` |

The CRC is checked before the MAC, so that a fault of the memory is not reported as a
manipulation.

**The MAC.** `Csm_MacGenerate` and `Csm_MacVerify` are called in single-call mode with the two
jobs `nvMacGenerateJob` and `nvMacVerifyJob`; both jobs must be synchronous. All 128 bits are
stored and verified. The key is one of the HSM that is used for nothing else; ShM never sees it
(CSR-009).

- Nothing is stored without MAC: if the HSM does not deliver a MAC of 16 bytes, the write is
  not requested and counts as a failed attempt.
- A record whose MAC the HSM rejects is not used: not its count, not its lock.
- A record whose MAC cannot be verified (Csm error, key not available) is not used either. It is
  not called forged.
- The MAC is generated by the monitor after the reaction of that cycle, as the write is. The
  count in RAM, the alarm and the reset do not wait for the HSM.

**The redundant block.** The NvM block has the management type `NVM_BLOCK_REDUNDANT`: two NV
blocks with the same content, each with a CRC of the NVRAM Manager. The unit uses the block
through `NvM_ReadBlock`, `NvM_WriteBlock` and `NvM_GetErrorStatus` only and does not select an
NV block. What it relies on is the behaviour the NVRAM Manager specification defines:

| Situation | NVRAM Manager [SWS_NvM] | Result for the history |
|---|---|---|
| one NV block damaged | reads the other one (00199), result `NVM_REQ_OK` (00279), tries to restore the first (00531) | complete |
| supply lost while the first NV block of a write is written | the write starts with the NV block that was not read (00761); the other one still holds the previous record | the count before that reaction: one reaction lost |
| supply lost while the second NV block is written | the first one holds the new record | complete |
| both NV blocks damaged | the read fails | no authentic copy (below) |

A lost redundancy is a matter of the NVRAM Manager (`NVM_E_LOSS_OF_REDUNDANCY`). This unit
restores it only as a side effect of its next write of the history.

The redundancy is against faults, not against manipulation: an NV block that was replaced
together with the CRC of the NVRAM Manager is what the NVRAM Manager delivers, also if the
other NV block is authentic. The MAC keeps such a record from being used; the start then has no
authentic copy.

**Who writes, and when.** Only `ShM_Tc3xx_SafeState_MainFunction`, in supervisor mode, as the
last step of its cycle. It compares the history in RAM with what the memory is known to hold
(count, cause, and whether the reaction began) and, if they differ, has the record signed and
requests the write. The single status bits of a reaction are not followed, so that one reaction
costs one write. Consequences:

- The count in RAM, the alarm and the reset never wait for the HSM or the non-volatile memory.
  `Request`, the ProtectionHook and `Alive` call neither the Csm nor the NVRAM Manager.
- A reaction is in RAM before the alarm (3.8) and in the block one write time later. If the
  reset or the reaction of the SMU alarm overtakes the write, the RAM still holds it after the
  warm reset, and the next start stores it.
- What is lost if the supply goes in that window is that one reaction; the count stored before
  stays.
- The start after a reaction (which clears the mark that the reaction began), healing and an
  erase are written in the same way.

**At the start.** `ShM_Tc3xx_SafeState_Init` reads the block in every start, before it decides on
the lock, with `NvM_ReadBlock` and at most `nvReadPolls` calls of the callout
`ShM_Tc3xx_Cbk_NvMainFunction`, which runs the main functions of the memory stack. Then it has
the MAC verified.

**Repetition of the read.** A fault of the memory stack or of the HSM that may be gone at the
next request does not decide the start at once: the read, and with it the verification, is
repeated up to `nvReadRetries` times, each time after a wait of `nvRetryWaitMs` milliseconds.

| What the attempt ended with | Repeated |
|---|---|
| `NvM_ReadBlock` not accepted | yes |
| read job ended with `NVM_REQ_NOT_OK`, `_INTEGRITY_FAILED`, `_BLOCK_SKIPPED` or another failure | yes |
| `Csm_MacVerify` returned an error (HSM busy, not ready, job error) | yes: the block is read again and handed to the HSM again |
| read job ended with `NVM_REQ_NV_INVALIDATED`: the block holds no data | no: the NVRAM Manager gave a definite answer |
| record read, identification or CRC wrong | no: it stays what it is |
| record read, the HSM answered "not authentic", or reported success without a result | no: the answer of the HSM is final. A repetition would give an attacker who disturbs the verification several tries for one forged record |
| read job still pending after `nvReadPolls` | the job gets another attempt, but no second request: see below |
| `NvM_GetErrorStatus` fails or tells a pending job before the first request | no: nothing is requested at all |

The attempts are shared by all causes of one start. The first attempt that delivers an
authentic record ends the read, and the start uses that record exactly as without a fault: its
count, its cause, its lock. If no attempt does, the start has no authentic copy and what follows
below applies, as it did before with the first failure. The worst case of the start-up is
(`nvReadRetries` + 1) × (`nvReadPolls` runs of the callout + one verify job of the HSM) +
`nvReadRetries` × `nvRetryWaitMs`.

**A read job that does not end.** A read job that is still pending after `nvReadPolls` steps
of the memory stack cannot be started again: `NvM_CancelJobs` removes a job from the queue and
does not end one that is in progress [SWS_NvM_00537], a second request for the block is not
allowed while the first is pending, and the image belongs to the NVRAM Manager as long as the
job may run. The repetition therefore does not request again. It gives the same job more time:
the wait before the next attempt runs the memory stack (the callout of the example does), and
the next attempt waits another `nvReadPolls` steps for it. The image is cleared once, before
the request, and neither written nor read by the unit until the job has ended.

When the job ends, its result is the result of that attempt: a record is verified and used, a
failure is read again with a new request if an attempt is left, an empty block and a record
that is not authentic are final. If it has not ended in the last attempt, the start has no
authentic copy, as before, and the monitor leaves the block alone until the job has ended. With
the example the read job has 3 × 20 000 steps and the two waits instead of 20 000 steps. A job
that ends late sets the status `NV_RETRIED` like any other repetition. The worst case of the
start-up above is unchanged: it already counted `nvReadPolls` for every attempt.

**Wait before a repetition.** A memory stack or an HSM that is not ready at the first request
needs time, not a second request at once. Before each repetition the unit calls the callout
`ShM_Tc3xx_Cbk_NvRetryWait(nvRetryWaitMs)`: not before the first attempt, not after the last
one, and not at all if `nvRetryWaitMs` is 0. The unit has no time base of its own before the OS
runs, so the wait itself is the callout of the integration. The callout may run the memory
stack, and should: a read job that has not ended is still pending while it runs and gets on
only then. It must request nothing for the block.
`nvRetryWaitMs` is limited to `SHM_TC3XX_SAFESTATE_MAX_NV_RETRY_WAIT` (1000 ms); a larger value
is a configuration error like too many repetitions.

The example (`ShM_Tc3xx_Cbk.c`) waits with a one-shot channel of the GPT driver that it polls,
because neither an interrupt nor the OS runs yet: `Gpt_StartTimer` with the time in ticks,
`Gpt_GetTimeElapsed` until the time is over, `Gpt_StopTimer`. Between two readings of the timer
it runs `ShM_Tc3xx_Cbk_NvMainFunction`, so that an NVRAM Manager that was busy gets its steps.
The loop also ends after `SHM_CBK_WAIT_POLLS_PER_MS` passes per millisecond, so that a timer
that does not count cannot hold the start-up; the start then goes on with the next attempt as
if the time were over. The example waits 10 ms before each of its two repetitions: an HSM or a
memory stack that is ready within 20 ms after the first request does not cost the copy.

A start that needed a repetition tells it with the status bit `NV_RETRIED`, whatever the result:
a memory stack or an HSM that needs a second request at the start is a finding, also when the
start went well. `nvReadRetries` is limited to `SHM_TC3XX_SAFESTATE_MAX_NV_RETRIES` (7); a
larger value is a configuration error (`SHM_E_CONFIG`, nothing is read and nothing armed).

| Start | RAM history | History used |
|---|---|---|
| cold (`ShM_Tc3xx_Cbk_WarmStart` returns `false`) | not looked at | the authentic copy: its count, cause and status |
| warm | valid | the RAM, as in 3.8; the copy is brought up to date by the monitor |
| warm | both copies damaged | count of the authentic copy + 1, cause `SHM_TC3XX_SAFESTATE_CAUSE_HISTORY` |

**No authentic copy where one is needed.** The first and the last row need the copy. If none
was read, or the one read is damaged or not authentic, `nvFailClosed` decides:

| `nvFailClosed` | That start | Who can end a lock without the erase routine |
|---|---|---|
| `false` | has no history from the memory: count 0 (cold), 1 (RAM damaged). Told by `NV_NO_DATA` | whoever can destroy or replace the block and cut the supply |
| `true` | is locked as in 3.8: the count is set to `resetLimit`, the cause is `SHM_TC3XX_SAFESTATE_CAUSE_NV`. The monitor stores that record signed, so the following starts are locked by an authentic record | nobody without the key of the HSM |

With `nvFailClosed` a new ECU, and an ECU that lost both NV blocks, starts locked until the
erase routine of 3.10 has run and the ECU was reset: that is one step at the end of line. A
start that uses the RAM is not locked by this rule. Without `resetLimit` the option has no
effect.

The example sets `nvFailClosed = true` (`SHM_TC3XX_NV_FAIL_CLOSED` in `ShM_Tc3xx_Lcfg.c`):
nobody without the key of the HSM ends a lock by destroying or replacing the block. The price
is availability, and it is paid in four cases that have nothing to do with an attack:

| Case | Effect with `nvFailClosed` | What ends it |
|---|---|---|
| new ECU; data flash erased, replaced or reprogrammed | first cold start locked, cause `SHM_TC3XX_SAFESTATE_CAUSE_NV` | erase routine and reset, as a step at the end of line and of the repair |
| both NV blocks lost by a fault | next cold start locked | erase routine and reset in the workshop |
| read job of the NVRAM Manager fails or is not accepted in every attempt of one cold start (1 + `nvReadRetries`, 3 in the example), or does not end within all attempts and waits of that start (3 × `nvReadPolls` steps and 20 ms in the example) | that start locked, and the record of the lock is stored: the following starts are locked as well | erase routine and reset in the workshop |
| HSM returns an error for the verification in every attempt of one cold start (not ready, job error) | as the row above | erase routine and reset in the workshop |

The repetition keeps a fault that is gone at the next request from becoming a lock that lasts:
with the two repetitions of the example a read job, a read request or a verify job may fail
twice in one start. With the wait before each repetition a memory stack or an HSM that needs
time after the reset is covered as far as the waits reach: `nvReadRetries` × `nvRetryWaitMs`,
20 ms in the example. It does not help against a fault that lasts longer than that; both
should be ready before `ShM_Integration_InitPreOs` (AoU-T25, AoU-T28), and the wait is the
margin, not the plan. A read job that does not end within all attempts is not covered either. A project for which the remaining cases are too hard sets the
option to `false`. With `false` the ECU stays available
after a fault of the data flash, the MAC still keeps a forged record from locking the ECU and
tells a manipulation from a fault, and whoever can destroy the block ends a lock. Which of the
two a project needs follows from its safety concept (is a lock safety relevant, is the loss of
the function acceptable?) and its threat analysis. The macro can be set by the build; the tests
run the example with both values.

**Faults of the memory and of the HSM.**

| Fault | Behaviour |
|---|---|
| read not accepted or failed (`NVM_REQ_NOT_OK`, `_INTEGRITY_FAILED`, `_BLOCK_SKIPPED`) | repeated, status `NV_RETRIED`. In every attempt: no authentic copy, status `NV_NO_DATA` until the next start |
| block reported as empty (`NVM_REQ_NV_INVALIDATED`), or record without identification or CRC | not repeated. No authentic copy, status `NV_NO_DATA` until the next start. A block that was never written looks the same |
| record complete, MAC wrong | not repeated. No authentic copy. Status `NV_NO_DATA` and `NV_NOT_AUTHENTIC` until the next start; the monitor replaces the record |
| MAC cannot be verified (`Csm_MacVerify` returns an error) | read and verification repeated, status `NV_RETRIED`. In every attempt: no authentic copy, status `NV_NO_DATA`; the monitor replaces the record |
| read does not end within `nvReadPolls` | not requested again; the next attempt waits for the same job (IR-044). If it does not end in any attempt: no authentic copy; the monitor leaves the image alone until the job has ended, then stores the history again |
| a job of the block is pending when `Init` is called, or `NvM_GetErrorStatus` fails | nothing is read or written and the image is not touched while that lasts |
| MAC not generated, write not accepted or failed | repeated in the next cycles, three attempts per content; then status `NV_FAILED`. A new content, and a new start, have their own attempts |
| write does not end within `nvWriteCycles` cycles | status `NV_FAILED` while it lasts; nothing else is requested |
| history in RAM unreadable at run time | status `NV_PENDING` and `NV_FAILED`; nothing is written |

`ShM_Tc3xx_SafeState_GetNvStatus` (supervisor mode) returns these bits; `NV_PENDING` means that
the memory does not yet hold the history. The example reports `NV_FAILED` as Dem event
`ShM_HistoryStorage`, `NV_RETRIED` as Dem event `ShM_HistoryRead` and `NV_NOT_AUTHENTIC` as
security event `ShM_HistoryForged`, once per start, from the 10 ms task of the basic software.

**Limits.**

- The MAC does not prove that a record is the newest one. Whoever can write the data flash can
  put back an older record of the same ECU, for example one with count 0 that was read out
  before, and so end a lock, with or without `nvFailClosed`. Closing that needs a monotonic
  counter or the storage of the record inside the HSM; neither is implemented. The design
  assumes locked debug and programming access (AoU-T08).
- Without `nvFailClosed`, destroying or replacing the block ends a lock at the next cold start.
  It is reported (`NV_NO_DATA`, `NV_NOT_AUTHENTIC`), not prevented.
- With `nvFailClosed`, as in the example, whoever can destroy the block can lock the ECU until a
  workshop erase.
- An HSM that cannot verify, or a NVRAM Manager that cannot read, in every attempt of one cold
  start has the same effect as a lost block at that start: with `nvFailClosed` a lock that lasts
  until the erase routine has run. The waits cover `nvReadRetries` × `nvRetryWaitMs` and no
  more.
- A read job that does not end cannot be ended and started again; it only gets more time, up
  to (1 + `nvReadRetries`) × `nvReadPolls` steps and the waits. A memory stack that hangs still
  costs the copy of that start, and the start-up waits the full time for it.
- The repetition adds to the start-up time of a start with a fault: the failing jobs again, and
  `nvRetryWaitMs` before each repetition (20 ms in all in the example, 7 s with both items at
  their limits). A start without a fault is not delayed.
- The wait is as good as the callout of the integration: a callout that returns at once gives
  no wait, one that does not return holds the start-up until the watchdog acts. The limit of
  the loop in the example has to be set on the target (AoU-T29).
- Code that runs in supervisor mode on the host cores can use the generate job and is not held
  back by the MAC. The MAC is a protection against access to the data flash from outside the
  trusted code.

**Configuration.**

| Item | Meaning | Example |
|---|---|---|
| `nvBlock` | block of the NVRAM Manager. `SHM_TC3XX_SAFESTATE_NO_NV`: the history stays in RAM only, as in 3.8 | `NvMConf_NvMBlockDescriptor_ShM_SafeStateHistory` |
| `nv` | work data and image, in the privileged section (initialised or not) | `ShM_Tc3xx_SafeStateNv` |
| `nvReadPolls` | runs of the memory stack the start-up waits for the read, per attempt | 20000 |
| `nvReadRetries` | repetitions of the read and the verification at the start after a fault that may pass; 0 … 7 | 2 (`SHM_TC3XX_NV_READ_RETRIES`) |
| `nvRetryWaitMs` | wait before each repetition, handed to `ShM_Tc3xx_Cbk_NvRetryWait`; 0 … 1000 ms, 0: no wait and no call | 10 (`SHM_TC3XX_NV_RETRY_WAIT_MS`) |
| `nvWriteCycles` | cycles of the monitor after which a pending write is reported | 50 (500 ms) |
| `nvMacGenerateJob`, `nvMacVerifyJob` | synchronous Csm jobs, AES-128 CMAC, same key | `CsmConf_CsmJob_ShM_History_Generate`, `_Verify` |
| `nvFailClosed` | a start that needs the copy and finds no authentic one is locked | `true` (`SHM_TC3XX_NV_FAIL_CLOSED`, can be set by the build) |

**What the integration provides.**

- An NvM block of 36 bytes, management type `NVM_BLOCK_REDUNDANT`, with a CRC of the NVRAM
  Manager, without permanent RAM block, used by this unit only, with immediate priority and not
  written by `NvM_WriteAll`. Without the CRC the NVRAM Manager cannot tell which NV block is
  damaged, and the redundancy has no effect.
- The Dem event of the NVRAM Manager for a lost redundancy, and its repair as the NVRAM Manager
  offers it.
- A key in the HSM for the history only: individual per ECU, not exportable, usable by the two
  jobs only. The generate job must not be usable by a non-trusted OS-Application. With one key
  for a series of ECUs a record read from one ECU is authentic in every other one.
- Csm, CryIf, the crypto driver and the HSM ready before `ShM_Integration_InitPreOs`, with
  synchronous jobs that return in bounded time without the OS. The verify job runs once per
  start; its duration adds to the start-up time.
- `NvM_Init`, `Fee_Init` and the flash driver before `ShM_Integration_InitPreOs`, a single block
  read that is allowed before `NvM_ReadAll`, and no other job of the memory stack pending at that
  point. `ShM_FvM_Init` uses Fee directly after it; the NVRAM Manager is idle then, unless the
  read ran into `nvReadPolls`.
- `ShM_Tc3xx_Cbk_NvMainFunction`: the main functions of NvM, Fee and the flash driver, as far as
  they are not run by interrupts before the OS is started.
- `ShM_Tc3xx_Cbk_NvRetryWait`, if `nvRetryWaitMs` is not 0: a wait of the given time that works
  before the OS runs and returns also if its time base does not count. For the callout of the
  example: `Gpt_Init` before `ShM_Integration_InitPreOs`, a one-shot GPT channel without
  notification that nothing else uses, its tick rate in `SHM_CBK_WAIT_TICKS_PER_MS`, and
  `SHM_CBK_WAIT_POLLS_PER_MS` above the number of passes the loop reaches in one millisecond on
  the target (AoU-T29).
- `resetDelay` longer than one MAC generation and one write of the block, where the count shall
  be in the memory before the reset. It is not a safety argument: the RAM carries the count over
  the warm reset.
- The reaction to `NV_FAILED`, `NV_RETRIED` and `NV_NOT_AUTHENTIC` (two Dem events and a
  security event in the example). `ShM_HistoryRead` is set and never reset by the example: it
  tells that the memory stack or the HSM needed a second request at a start, also when the start
  went well.
- `nvReadRetries` and `nvRetryWaitMs` chosen against the start-up budget and against the time the
  real memory stack and HSM need after a reset: each attempt can take `nvReadPolls` runs of the
  callout and one verify job, each repetition the wait in addition.
- With `nvFailClosed`, as in the example: the erase routine of 3.10 and a reset at the end of
  line, and after an exchange or reprogramming of the data flash content. Until then the ECU
  starts locked. The routine works in the locked start (TC-55, TC-61).
- After a software update from a version without MAC: the stored record of 20 bytes is not
  authentic. Run the erase routine once after the update; otherwise the first cold start is
  locked (or, without `nvFailClosed`, has no history).

### 3.10 Diagnostic routine to erase the history

`ShM_Tc3xx_Diag_EraseHistory_Start` is the start operation of a routine for the diagnostic
service RoutineControl (0x31), with the signature the Dcm uses for a routine without parameters
and without response data. It is the way out of a locked start: the tester erases the history
and resets the ECU.

| Call (`OpStatus`) | Behaviour | Return, response code |
|---|---|---|
| any, not in a trusted context | nothing | `E_NOT_OK`, conditionsNotCorrect (0x22) |
| `DCM_INITIAL`, ECU reaction running in an unlocked start | nothing: the ECU is about to reset, and the reaction would be counted again | `E_NOT_OK`, 0x22 |
| `DCM_INITIAL`, otherwise (also in a locked start) | `ShM_Tc3xx_SafeState_ClearHistory`, then the callout `ShM_Tc3xx_Cbk_HistoryErased`; then as `DCM_PENDING` | |
| `DCM_PENDING`, `DCM_FORCE_RCRRP_OK` | nothing is erased again; the state of the copy is looked at | copy up to date: `E_OK`; not yet: `DCM_E_PENDING`; `NV_FAILED`: `E_NOT_OK`, generalProgrammingFailure (0x72) |
| `DCM_CANCEL` | nothing; the monitor finishes the write | `E_OK` |
| other values | nothing | `E_NOT_OK`, generalReject (0x10) |

The copy is erased by the monitor, not by the routine: the routine waits for it. Erased means
that the monitor has stored a signed record with count 0; if the HSM does not sign it, the
routine answers generalProgrammingFailure as for a failed write, and the memory keeps the record
of before. Without a configured block the first call returns `E_OK`. A positive response therefore means that the
history is gone from RAM and from the memory; the lock of the running start remains until the
reset. `ShM_Tc3xx_Cbk_HistoryErased` is called for every accepted erase; the example raises the
security event `ShM_HistoryErased` of the IdsM.

**What the integration provides.**

- The routine in the Dcm configuration, with the session and the security level, or the
  authentication, the ECU requires for it. The routine itself checks none of these: it cannot
  know them.
- A Dcm that calls the operation in a trusted context, or a trusted function around it.
- The limit of the Dcm for pending calls: if the monitor does not run, the routine answers
  pending for as long as the Dcm asks.
- The reset by the tester after the positive response (ECUReset, or the supply).
- With `nvFailClosed` (3.9), as in the example: the routine and a reset at the end of line,
  because a new ECU has no authentic copy and starts locked. The Dcm, its session and its
  security access must therefore be usable in a locked start of a new ECU.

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

The copy of the history of the ECU reaction (3.9) uses two further jobs, which are not part of
`ShM_Tc3xx_JobCfgType`: `nvMacGenerateJob`, called by the monitor in its trusted task, and
`nvMacVerifyJob`, called by the start-up code. Both are single-call jobs with a key that no
channel uses. There too the CRC of the record is checked before the MAC.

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
    driver initialisation ... Fls_17_Dmu_Init, Fee_Init, NvM_Init
    driver initialisation ... Crypto driver, CryIf_Init, Csm_Init, HSM ready
    driver initialisation ... Smu (RUN state, alarm reactions), Wdg, WdgM_Init
    driver initialisation ... Gpt_Init (channel of the wait before a repeated read)
    ShM_Integration_InitPreOs()
      ShM_Tc3xx_SafeState_Init() reads the copy of the history from the NVRAM Manager
                                 (single block read, bounded), has its MAC verified by
                                 the HSM (one synchronous job), repeats both up to
                                 nvReadRetries times after a fault that may pass,
                                 each time after ShM_Tc3xx_Cbk_NvRetryWait(),
                                 reads the history in RAM, withdraws requests, arms
                                 the monitor;
                                 reset limit reached, or no authentic copy where one is
                                 needed and nvFailClosed: SMU alarm, SHM_E_FAULT, and then
                                 ShM_DeInit() in place of the two steps below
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
state. `ShM_Integration_InitPreOs` first arms the ECU reaction, so that a failure of the later
steps is already answered by it, and returns an error also if that arming fails. `SHM_E_FAULT`
without a call of `ShM_Init` is the locked start of 3.8: the OS is started all the same, so that
the watchdog is served and the cause can be read.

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
| `ShM_Tc3xx_SafeState_Alive` | the cyclic task of **each** supervised partition; the example calls it after `ShM_MainFunction` | the period the alive supervision of the partition is configured for |
| `ShM_Tc3xx_SafeState_MainFunction` | one task of a trusted OS-Application (supervisor mode). The example calls it in the 10 ms task of the basic software. It also keeps the copy of the history up to date (3.9): one request to the NVRAM Manager at most per cycle, never waiting for it | at most the reaction time allowed for a request made in user mode |
| `ShM_Tc3xx_SafeState_GetNvStatus` | a trusted task; the example calls it after the monitor and reports `NV_FAILED` to Dem | as the monitor |
| `ShM_Tc3xx_Diag_EraseHistory_Start` | the Dcm, in a trusted context (3.10) | on request of the tester |
| `ShM_Tc3xx_SafeState_TakeHistory` | a trusted task, after `StartOS`. The example calls it at the start of the 10 ms task of the basic software | once per start |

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
| AoU-T17 | `ShM_Tc3xx_Cbk_SafeState` hands the request to `ShM_Tc3xx_SafeState_Request` (or stores it in memory the detecting context may write), returns without blocking and calls no ShM, Dem or IdsM service. `safeStateEvents` contains at least `SHM_EVT_MEMPROT` and `SHM_EVT_INTERNAL_FAULT`. | AoU-14 |
| AoU-T18 | `memProtReaction` is `SHM_REACTION_FAIL_SILENT` and `violationReaction` is `PRO_SHUTDOWN` (or a reaction that leads to a re-initialisation of ShM) for every partition with safety functions. `PRO_TERMINATETASKISR` is not used as `violationReaction`. | AoU-14 |
| AoU-T19 | The SMU is initialised and in the RUN state before `ShM_Tc3xx_SafeState_Init`. The software alarm `smuAlarm` is used by ShM only; its reaction leads to the safe state of the ECU (fault signalling protocol to the external safety path, where required NMI or reset) and its configuration is locked. The time from the alarm to the safe state of the actuators fits the fault tolerant time interval. | AoU-14 |
| AoU-T20 | `ShM_Tc3xx_SafeState_MainFunction` runs in a task of a trusted OS-Application in supervisor mode, on a core whose master may write `SMU_CMD`, with a period that fits the reaction time. The task is not stopped by the reaction of the OS to a violation of another partition, or that reaction is `PRO_SHUTDOWN`. | AoU-14 |
| AoU-T21 | The Watchdog Manager supervises one checkpoint per partition with `supervised` and one of the monitor with an alive supervision; an expired supervision stops the trigger of a watchdog whose reset the software cannot prevent. `ShM_Tc3xx_SafeState_Alive` is called by each of these partitions in the task that supervision is configured for. | AoU-14 |
| AoU-T22 | The request objects are in the private sections of their partitions, the state of the monitor is in the privileged section, and `ecuReaction` is set for every partition with safety functions and for every partition whose memory protection the others depend on. | AoU-03, AoU-14 |
| AoU-T23 | The actuators stay in their safe state from a reset until `ShM_Integration_InitPreOs` has returned, also in a start that turns out to be locked. In a locked start the applications do not run their safety functions, and the watchdog is served. `healCycles` is longer than the time a persisting cause needs to be detected again. | AoU-14 |
| AoU-T24 | The history lies in a section that no non-trusted OS-Application can write, the request objects in the private sections of their partitions, and the start-up code initialises neither after a warm reset. `ShM_Tc3xx_Cbk_WarmStart` returns `true` exactly for the resets after which that RAM is retained, for every reset reason of the MCU driver in use; the reset status is cleared only after `ShM_Integration_InitPreOs`. `ShM_Tc3xx_SafeState_ClearHistory` is reachable for authorised callers only. | AoU-03, AoU-14 |
| AoU-T25 | If `nvBlock` is configured: the NvM block has 36 bytes, the management type `NVM_BLOCK_REDUNDANT` with a CRC of the NVRAM Manager, no permanent RAM block and immediate priority, and is used by `ShM_Tc3xx_SafeState.c` only. The NVRAM Manager handles the redundant block as its specification says: it reads the second NV block if the first is not in order, and writes the two one after the other, the one that was not read first. The Dem event of the NVRAM Manager for a lost redundancy is configured and handled. NvM, Fee and the flash driver are initialised before `ShM_Integration_InitPreOs`, allow a single block read at that point and have no other job pending then. `ShM_Tc3xx_Cbk_NvMainFunction` runs what the read needs. The repetition of the read (`nvReadRetries`) with its wait (`nvRetryWaitMs`) is a margin for this, not a replacement: it covers a job or a request that fails and a memory stack that is ready within the configured waits. The work data `nv` lies in a section that no non-trusted OS-Application can write. | AoU-03, AoU-17 |
| AoU-T26 | The data flash endurance covers the writes of the block, each to both NV blocks: two per reaction (the reaction and the start after it), one per healing and one per erase. Write access to the data flash through the programming and debug interfaces is locked in the field (AoU-T08); the NVRAM Manager, Fee and the flash driver do not run in a partition that the reset limit shall hold back. | AoU-12, AoU-17 |
| AoU-T27 | `ShM_Tc3xx_Diag_EraseHistory_Start` is called by the Dcm in a trusted context, only in a session and with a security level or authentication that the ECU reserves for the workshop; the Dcm limits the number of pending responses. After a positive response the tester resets the ECU. The cause of the lock is repaired before the history is erased. | AoU-12, AoU-14 |
| AoU-T28 | If `nvBlock` is configured: `nvMacGenerateJob` and `nvMacVerifyJob` are synchronous AES-128 CMAC jobs executed by the HSM, with a key that is used for nothing else, is individual per ECU and never leaves the HSM. No non-trusted OS-Application can use the generate job. Csm, CryIf, the crypto driver and the HSM are ready before `ShM_Integration_InitPreOs` and answer in bounded time without the OS; the repetition of the verification waits `nvRetryWaitMs` each time and no longer for an HSM that is still starting. The HSM computes and compares the MAC correctly. With `nvFailClosed` the erase routine is run and the ECU reset at the end of line, after an exchange of the data flash content and after an update from a version that stored the record without MAC. | AoU-12, AoU-17 |
| AoU-T29 | If `nvRetryWaitMs` is not 0: `ShM_Tc3xx_Cbk_NvRetryWait` waits the time it is given, works before the OS runs and without interrupts, and returns in bounded time also if its time base does not count. It requests nothing for the block of the history, whose read job may be pending while it runs, and should run the memory stack so that this job gets on. For the callout of the example: the GPT driver is initialised before `ShM_Integration_InitPreOs`, the channel `ShM_StartupWait` is a one-shot channel without notification that nothing else uses, `SHM_CBK_WAIT_TICKS_PER_MS` is its tick rate, and `SHM_CBK_WAIT_POLLS_PER_MS` is larger than the number of passes of the wait loop the target reaches in one millisecond. The watchdog covers a callout that does not return. | AoU-17 |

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

Residual security risk of the ECU reaction: a partition can ask for the safe state of the ECU,
that is the purpose of the mechanism. An attacker who controls a partition with `ecuReaction` can
therefore force the alarm and the reset (loss of availability, in the safe direction), as the
attacker could by stopping the alive indication of the partition. The attacker can also withdraw
a request of that same partition before the monitor has seen it, within one period of the
monitor; requests made by trusted code (ProtectionHook) and the latched reaction are out of
reach. Set `ecuReaction` to `false` for a partition that shall not be able to stop the ECU, and
then rely on the ProtectionHook and on the checks of the other partitions for it. With the limit
of 3.8 such an attacker reaches a locked ECU after `resetLimit` starts; without the limit the ECU
would reset for as long as the attack lasts. With the copy of 3.9 the lock lasts until the
history is erased by the routine of 3.10, that is until a workshop visit; without it, until the
next cold power-on. Weigh that loss of availability against the cause that returns after every
power cycle when choosing `nvBlock`. The attacker cannot write the history and cannot unlock the
ECU.

Residual security risk of the copy and of the erase routine (threats T22 … T24):

- A record that this ECU did not sign is not used. A forged record therefore cannot lock the
  ECU, and it is reported as a security event.
- With `nvFailClosed`, as in the example, a start that needs the copy and finds no authentic
  one is locked: whoever can destroy or rewrite the block in the data flash can lock the ECU
  until a workshop erase, but not unlock it. Without the option such a copy counts as no
  history, and the same attacker releases a lock at the next cold start (AoU-T08, AoU-T26).
- With either setting, an older authentic record of the same ECU that is written back is
  accepted: the MAC does not show which record is the newest. With one key for several ECUs the
  same holds for a record of another ECU (AoU-T28).
- Code that runs in supervisor mode on the host cores can have any record signed.
- The routine erases on request of whoever passes the access checks of the Dcm; a tester with
  that access can release a lock without repairing the cause. Every accepted erase is reported
  as a security event, and the next reactions are counted again from zero.

## 10 Verification status

Done, on a PC (details in [06_Verification_Report.md](06_Verification_Report.md)):

- Test cases TC-24 … TC-36, TC-38 … TC-40 and TC-42 … TC-67 against mocks of Os, Csm, Fee, NvM, Gpt,
  PduR, Dem, IdsM, WdgM, Mcu and a simulation of PSW, DSYNC, the memory protection registers, the
  command interface of the SMU, other registers and address segments: 5406 checks, all pass. The
  test cases of the example run twice, with the example as delivered (`nvFailClosed`, 2523
  checks) and built without the option (2501 checks).
- The SMU and the Watchdog Manager are simulated: the model of the SMU takes the two commands,
  sets the alarm bit and the status as the register description says, and can refuse them; the
  model of the Watchdog Manager counts checkpoints and reset requests. No real alarm was raised
  and no watchdog reset was taken.
- A reset is simulated: the test resets the models of SMU, Watchdog Manager, Dem and IdsM, clears
  the state of the monitor as the start-up code would, sets the reset reason of the Mcu mock and
  runs the start-up of the example again. Whether real RAM keeps the history over a real reset
  was not tested.
- The non-volatile memory is a model of one redundant NvM block that I wrote from the R22-11
  specification of the NVRAM Manager: two NV blocks, one job at a time, a write takes the data
  for the NV block that was not read at half of the job time and for the other one at the end,
  a read delivers the first NV block that is in order and can restore the first from the second,
  a reset drops a pending job and, on request of the test, leaves the NV block it was writing
  damaged. On request of the test a read job, a read request or a call of the Csm fails a given
  number of times and then works, or the Csm and the read requests of the NVRAM Manager fail
  until a given time was waited, a job takes a given number of steps or makes no progress for
  a given number of runs, and the model marks the buffer of a read request when it accepts it;
  whether and when a real memory stack or HSM recovers, and how long a real read job takes
  before the OS runs, was not tested.
- The timer is a model of one one-shot GPT channel written from the R22-11 specification of
  the GPT driver: time passes by a fixed step with every call of `Gpt_GetTimeElapsed` while
  the channel runs, the channel stays at its target time, and the model can be told not to
  count. No real time was measured: the tests show that the wait is requested where and as
  long as configured, not how long the loop of the example takes on a target. The CRC of the NVRAM Manager is modelled as a flag per NV block, not computed. What
  the tests show is therefore the behaviour of this unit if the NVRAM Manager behaves as
  specified; the redundancy itself is not verified here.
- The HSM is the Csm mock with a software AES-CMAC and one key for the two jobs of the history.
  The expected MAC in the tests is computed by the test itself, not by the mock. No real HSM,
  key policy or job configuration was used. It counts
  every request made while a job is pending and every change of the data of a pending job; there
  was none. A loss of the supply is a simulated reset after the RAM history was overwritten. The
  Dcm is not modelled: the test calls the routine as the Dcm would.
- The trap is simulated: the mock decides from the simulated MPU registers whether an access
  traps, calls the ProtectionHook and ends the probe task. No real trap was taken.
- The tests of the MPU read-back were checked with six deliberate defects in the check (mutants),
  the tests of the safe state reaction, the trap test and the hook with twelve; each one makes at
  least one test case fail, except one that changes nothing with a valid configuration (the hook
  ignoring that an ISR is the cause; the task is unknown then anyway). The tests of the ECU
  reaction were checked with 38 mutants, all detected, one of them by the sanitizer build only
  (a read beyond the partition table). The history and the reset limit were checked with 91
  mutants: 2 did not compile, 2 change nothing (a branch that a flag already excludes, a value
  that is always overwritten before use), 83 were detected at once and 4 after the tests were
  strengthened. The copy in non-volatile memory and the erase routine were checked with 100
  mutants: 96 were detected at once and 2 after the tests were strengthened; 2 change nothing on
  their own (the image is cleared before the read, and the result of the read request is
  evaluated: each of the two covers the other). The MAC, the fail-closed option and the report of
  a forged record were checked with 61 mutants: 53 were detected at once, 6 did not compile and
  were detected after they were rewritten, and 2 were detected after tests were added (a Csm that
  reports success without a result; the option without NvM block). After the example was
  switched to `nvFailClosed` and its tests were reworked, the 61 mutants were repeated: all were
  detected, 58 by the tests of the example as delivered, one (the option ignored: always
  locked) only by the build without the option, two by the other configurations. The repetition
  of the read was checked with 40 mutants (bound of the loop, each cause that is and is not
  repeated, the status, the configuration check, the Dem report): 39 were detected at once, 4 of
  them only by the other configurations, and one after a test was added (the image not cleared
  before an attempt: a read that reports success without data would hand out what an earlier
  read left there). Because the read was restructured for the repetition, 8 of the 61 mutants no
  longer fitted the code; they were rewritten as 11: 10 detected, one changes nothing (the
  result of the read preset to "authentic" where no block is configured and the result is not
  used). The other 53 were repeated and detected. The wait before a repetition was
  checked with 29 mutants in the unit, in the callout of the example and in the example
  configuration (where and how often the callout is called, the time handed over, the
  configuration check, target time, start and stop of the timer, end and limit of the loop, the
  run of the memory stack): 28 were detected at once, 5 of them only by the other
  configurations, and the last one after it was rewritten because it did not compile. Two of
  them (the loop of the wait without its limit, and with a limit that is not counted) are
  detected by the test with the timer that does not count, which then does not end. The
  handling of a read job that has not ended was checked with 32 mutants (steps per attempt,
  the job taken over or forgotten between the attempts, a second request, the image cleared
  again, the state for the monitor, what ends and what repeats, the wait while the job is
  pending): 30 were detected at once and one after a check was added (a record that came late
  was written back to the memory without need). The last one sets a state that the same
  attempt sets again in every path and changes no behaviour.
- 100 % statement and branch coverage of `ShM_Port_Tc3xx.c`, `ShM_Tc3xx_SafeState.c`,
  `ShM_Tc3xx_Diag.c`, `ShM_FvM.c` and `ShM_PduR.c`.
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
| ECU reaction on the target: the SMU registers and commands (`SMU_CMD`, `SMU_STS`, `SMU_DBG`, `SMU_AG10`; command numbers 6 and 1) are written from Infineon's TC39x register files and low-level driver, not from a run on hardware. To confirm: that `SMU_CMD` can be written from the task of the monitor and from the ProtectionHook without ENDINIT handling, the meaning of `SMU_STS.RES`, the alarm group of the software alarms on the derivative | a wrong address or command would leave the alarm unconfirmed, which ends in the watchdog reset, not in a missed reaction; a wrong reading of `RES` or of the alarm bit could hide a refused command |
| Configuration of the SMU alarm reaction, the fault signalling pin, the external safety path and the watchdog; their timing against the fault tolerant time interval | project specific, not part of this repository (AoU-T19 … AoU-T21) |
| Integration with the real Watchdog Manager: alive supervision of the four checkpoints, behaviour of `WdgM_PerformReset`, vendor specific mode handling | tested against a counting model only |
| History and reset limit on the target: that the sections with `#pragma noclear` are really left alone by the start-up code after each kind of warm reset, that they are inside the right MPU ranges, and what the RAM holds after a cold power-on and after a short supply interruption | tested with a simulated reset on a PC only; a section that is initialised after all switches the limit off without any indication (AoU-T24) |
| `ShM_Tc3xx_Cbk_WarmStart` for the MCU driver in use: the example knows the four reset reasons of the AUTOSAR specification only | a wrong answer discards the history at every start, or takes undefined RAM for a history |
| State of the outputs between a reset and the alarm of a locked start | project specific (AoU-T23) |
| Copy of the history with the real NVRAM Manager, Fee and flash driver: a single block read before `NvM_ReadAll` and before the OS runs, the main functions the read needs (`ShM_Tc3xx_Cbk_NvMainFunction`), its duration in the start-up budget, immediate priority of the block, the result codes for a block that was never written, and coexistence with `ShM_FvM_Init`, which uses Fee directly afterwards | tested against a model only; vendor implementations differ in what is allowed before `NvM_ReadAll`. A read that does not work costs availability of the limit, not the reaction: the count is then 0 at every cold start and the status tells it (AoU-T25) |
| Redundant block with the real NVRAM Manager and Fee: that the block CRC is configured, which NV block is written first, what a read delivers after the supply was lost during each of the two writes, and whether and when the redundancy is restored | decides whether an interrupted write loses one reaction or the whole count (AoU-T25); tested against a model only, to be tested with supply interruption on the target |
| MAC of the copy with the real Csm, crypto driver and HSM: the two jobs synchronous and usable before the OS runs, their duration in the start-up budget and in the task of the monitor, the key policy (generate job not usable by non-trusted OS-Applications, key individual per ECU), result and length conventions of `Csm_MacGenerate` / `Csm_MacVerify` in single-call mode | tested against a software CMAC in the mock; a verify job that does not work costs the count at every cold start (or locks every cold start, with `nvFailClosed`), a generate job that does not work is reported as `NV_FAILED` (AoU-T28) |
| The decision on `nvFailClosed`: the example sets it. Open with it: the erase routine as a step at the end of line and after a repair or update of the data flash, with a Dcm that is usable in a locked start; and the number of repetitions of the read and the wait before each (`nvReadRetries`, `nvRetryWaitMs`; 2 and 10 ms in the example) against the start-up time and against how long the real memory stack and HSM can fail after a reset. Tested against models only | project specific |
| A read job that ends late, with the real NVRAM Manager, Fee and flash driver before the OS runs: steps per attempt (`nvReadPolls`) against the real duration of a read with and without a damaged first NV block, and whether the job gets on in the wait | tested against a model only. A job in progress cannot be ended: a memory stack that hangs for longer than all attempts still costs the copy of that start, and with `nvFailClosed` locks it |
| Wait before a repeated read on the target: `Gpt_Init` and a polled one-shot channel before the OS runs, the tick rate of the channel, the limit of the loop of the example (`SHM_CBK_WAIT_POLLS_PER_MS`) against the passes per millisecond the target reaches, the measured duration | tested against a model of the GPT driver only; a limit that is too small shortens the wait without a report (AoU-T29) |
| Protection against an older authentic record that is written back (T24) | not implemented; needs a monotonic counter or secure storage of the HSM |
| Erase routine with the real Dcm: signature of the start operation as generated for the routine, context in which the Dcm calls it, session and security level, limit of pending responses, behaviour on `DCM_CANCEL` | the routine was called directly by the test; the Dcm types in the stub header are written from the R22-11 specification of the Dcm (AoU-T27) |
| Write time of the block against `resetDelay`, and the number of writes against the endurance of the data flash | timing and wear are not measured |
| WCET and stack of `ShM_Write` / `ShM_Read` including the HSM round trip; duration of `ShM_FvM_Init` (data flash write) in the start-up budget | timing requirements of the item |
| Review of register addresses, segment list and bus protection values against the user manual of the derivative | values here are from the TC39x register files |
| `ShM_Sections.lsl` is an illustration and has not been linked | memory placement is essential for the isolation argument |
| The read-back of the MPU registers (3.4) is tested against a simulation of the registers that I wrote from Infineon's register files (`IfxCpu_reg.h`, `IfxCpu_bf.h`). The MFCR access in `ShM_Tc3xx_Hw.h` passes a syntax check with the host compiler only | offsets, bit positions and the semantics of the bounds must be confirmed on the target; a wrong offset would make the check fail, not pass, except for a wrong `PSW.PRS` position |
| Protection sets used by the OS for tasks and ISRs of one partition, and whether the OS switches the set or reprograms the ranges | decides from which contexts `ShM_Tc3xx_CheckMpu` must be called (AoU-T13) |
| Signature of `Dem_SetEventStatus` in the stub header is written from memory (the Dem specification could not be downloaded); all other AUTOSAR signatures were taken from the R22-11 specifications | only the example callout uses it |
