# ShM – Safety and Security Manual (Integration)

This manual tells the integrator what must be true around ShM so that the claims in
[03_Safety_Concept.md](03_Safety_Concept.md) and [04_Cybersecurity_Concept.md](04_Cybersecurity_Concept.md)
hold. It corresponds to the safety manual of a Safety Element out of Context
(ISO 26262-10:2018 clause 9) and to the cybersecurity assumptions and requirements on the
environment of a component out of context (ISO/SAE 21434:2021, 6.4.5).

Every assumption of use (AoU) has to be either fulfilled and evidenced in the item, or the item
level safety and security analyses have to show why it is not needed.

## 1 Assumptions of use

### 1.1 Hardware and operating system

| ID | Assumption | Needed for |
|---|---|---|
| AoU-01 | The MCU provides the hardware integrity required for ASIL D: lockstep or equivalent CPU monitoring, ECC on RAM and flash, clock and supply monitoring, and a memory protection unit per core that separates partitions. | SM-01, DFA |
| AoU-02 | The OS (or hypervisor) is developed to ASIL D, runs partitions unprivileged, provides memory, stack and timing protection, and lets only privileged code change the MPU configuration. A memory protection trap of a partition does not stop other partitions. | SM-01, chapter 5 of the safety concept |
| AoU-07 | `ShM_Port_GetTick` returns a monotonic counter of ASIL D quality whose failure (stop, wrong rate) is detected by an independent time base, for example the external watchdog. | SM-07 |
| AoU-12 | Secure boot authenticates ShM code and configuration before execution. Debug and test interfaces are locked in the field. | SC-12, attacker model |
| AoU-15 | The tasks that call ShM are supervised by a program flow and deadline monitoring (watchdog manager). Worst case execution time and stack usage of the ShM services are measured on the target and included in the schedule and stack budgets. | FMEA #16, FR-004 |

### 1.2 Memory placement

| ID | Assumption | Needed for |
|---|---|---|
| AoU-03 | Each writer area and each reader area is linked into its own MPU region, aligned and padded to the MPU granularity, with no other data in that region. Each context object (`ShM_WriterCtxType`, `ShM_ReaderCtxType`, `ShM_PartitionStateType`) is linked into the private RAM of the partition that owns it. Configuration tables and code are in ROM. Shared areas are in RAM that is not retained across resets or are cleared by `ShM_Init` before any partition runs (ShM does this). | SM-01, D1, D3 |
| AoU-18 | The configuration is produced by a generator or review process with adequate tool confidence (ISO 26262-8 clause 11). Rules that `ShM_Init` cannot check – the placement of AoU-03, the correctness of partition ids, the choice of timeouts – are checked by that process. | SM-08 |

### 1.3 Calling rules

| ID | Assumption | Needed for |
|---|---|---|
| AoU-04 | For one endpoint (one partition on one channel) `ShM_Write`, `ShM_Read`, `ShM_GetChannelState` and `ShM_MainFunction` do not preempt each other. Map them to one task or protect them with an OS resource of that partition. Different channels and different partitions need no coordination. | SM-02, SM-12 |
| AoU-05 | `ShM_Init` is called once from privileged start-up code before the partitions are started. If it does not return `SHM_E_OK` the ECU does not start the partitions that use ShM and goes to its safe state. `ShM_DeInit` is called only when all partitions have stopped using ShM. | SSR-010, SSR-014 |
| AoU-06 | Every partition calls `ShM_MainFunction` cyclically. The period `T_main` is chosen so that the detection times in chapter 4 of the safety concept fit into the fault tolerant time; recommended: `T_main` ≤ half of the shortest timeout of the partition. | SM-07, SM-09 … SM-12 |
| AoU-08 | The application evaluates the return value of every ShM service. Anything other than `SHM_E_OK` from `ShM_Read` means "no valid data": the application applies its own substitute value, degradation or safe state strategy and does not use the buffer. Data from a partition of lower ASIL or lower trust is range and plausibility checked by the receiving application before use; a verified transport does not raise its integrity. | SM-14, T04 |
| AoU-13 | On a state channel the writer does not publish so often that a reader cannot complete a copy within `maxReadRetries` attempts. As a rule: writer period > 2 × worst case copy time of the slowest reader. A violation is detected (`SHM_E_BUSY`, then timeout) but makes the channel unavailable. | availability |
| AoU-14 | A single partition is not restarted on its own while others keep using its channels. After a partition restart the ECU re-initialises ShM (`ShM_Init`) with all partitions stopped. Endpoint level re-synchronisation is not part of this version. | SM-05 |

### 1.4 Port implementation

| ID | Assumption | Needed for |
|---|---|---|
| AoU-09 | The crypto service computes AES-128 CMAC inside an HSM. Keys cannot be read by any host core. The key usage policy allows "generate" only to the writer partition of the channel and "verify" only to its readers. Tag comparison is constant time. Each authenticated channel has its own key. The execution time of the service is bounded and known. | SC-03, SC-11 |
| AoU-10 | `ShM_Port_AtomicLoad32` / `ShM_Port_AtomicStore32` are single, non-interruptible, word aligned 32-bit accesses with a full memory barrier, so that all earlier stores of the calling core are visible to other cores before the stored value. The compiler does not reorder accesses to `volatile` objects. | SM-02 |
| AoU-11 | `ShM_Port_ReportEvent` does not block, does not call back into ShM and can be called from every partition. | FFI |
| AoU-17 | `ShM_Port_GetEpoch` returns a value in 1 … 2^24-1 that is strictly greater than at every earlier initialisation of this ECU and cannot be reset by unprivileged code or by removing power. | SC-04 |
| – | `ShM_Port_GetCallerPartition` and `ShM_Port_IsTrustedContext` take their answer from the OS or hardware state and cannot be influenced by the calling application. | SC-01, SC-09 |
| – | `ShM_Port_MemProtVerify` reads the effective MPU registers (not a software copy of the configuration). The port for AURIX TC3xx reads the MPU registers of the core for the calling partition and the bus level protection registers, and asks the OS for the rights of every task and ISR; see [07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md), chapters 3.3, 3.4 and 10. | SM-10 |

### 1.5 Security configuration

| ID | Assumption | Needed for |
|---|---|---|
| AoU-16 | The protection level of each channel is selected with the rules in chapter 4.1 of the cybersecurity concept. `SHM_SEC_CRC` is used only where both ends are on the same trust level or where the item TARA accepts the risk of T02. | T02 |

## 2 Integration steps

1. **Define partitions and channels.** For each signal group decide: state or queue, capacity,
   writer, readers, timeout, protection level.
2. **Generate the configuration** (`ShM_Lcfg.h/.c`, see `config/example/`). Use the size macros
   `SHM_STATE_AREA_WORDS`, `SHM_QUEUE_WAREA_WORDS`, `SHM_QUEUE_RAREA_WORDS` for the areas.
3. **Place the memory objects** with the memory mapping of the project (AoU-03) and add the MPU
   regions to the OS configuration.
4. **Implement the port** (`include/ShM_Port.h`) for the target. `port/posix/` is a simulation for
   the host and is not suitable for a target. For AURIX TC3xx with AUTOSAR Classic use
   `port/tc3xx/` and `bsw/` and follow
   [07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md), which adds the assumptions
   AoU-T01 … AoU-T29.
5. **Provision the keys** and the key usage policy for all `SHM_SEC_MAC` channels and, on TC3xx
   with a copy of the history in non-volatile memory, the key of that copy.
6. **Call `ShM_Init`** from privileged start-up code; schedule `ShM_MainFunction` in every partition.
7. **Map the events** to Dem and IdsM (chapter 3).
8. **Define the safe state reaction** (chapter 3.1): `memProtReaction` of every partition, and
   what the ECU does when a partition becomes silent. On TC3xx configure the ECU reaction
   ([07](07_TC3xx_AUTOSAR_Integration.md), chapter 3.7): the software alarm of the SMU and its
   reaction, the supervised entities of the Watchdog Manager, the task of the monitor; the reset
   limit, the redundant NvM block and the two Csm jobs for the copy of the history, the decision
   what a start without an authentic copy does (`nvFailClosed`, chapter 3.9), how often the read
   of the copy is repeated at the start and how long is waited before each repetition
   (`nvReadRetries`, `nvRetryWaitMs`, against the start-up time; the callout
   `ShM_Tc3xx_Cbk_NvRetryWait` and its timer), and the diagnostic routine that erases the history
   (chapter 3.10).
9. **Verify on the target:** port tests, MPU trap tests for every area and partition, timing and
   stack measurements, the complete test suite of `tests/` compiled for the target, and the
   concurrency stress test on real cores.

## 3 Event mapping

| ShM event | Dem (safety) | IdsM (security) |
|---|---|---|
| `SHM_EVT_ACCESS_VIOLATION` | – | yes |
| `SHM_EVT_INTEGRITY` | yes | yes (threshold) |
| `SHM_EVT_AUTH_FAIL` | yes | yes |
| `SHM_EVT_REPLAY` | yes | yes |
| `SHM_EVT_SEQUENCE` | yes | yes (threshold) |
| `SHM_EVT_TIMEOUT` | yes | optional |
| `SHM_EVT_PROTOCOL` | yes | yes |
| `SHM_EVT_GUARD` | yes | yes |
| `SHM_EVT_CTRL_SCRUB` | yes | yes |
| `SHM_EVT_MEMPROT` | yes | yes |
| `SHM_EVT_CRYPTO` | yes | optional |
| `SHM_EVT_INTERNAL_FAULT` | yes | yes |

ShM reports every occurrence; de-bouncing and healing are done in Dem / IdsM. `SHM_EVT_TIMEOUT` is
reported once per transition into the timeout state.

### 3.1 Safe state reaction

An event is information. Two reactions are part of ShM itself:

| Situation | Reaction of ShM | To be defined by the integrator |
|---|---|---|
| Internal inconsistency of a partition (`SHM_EVT_INTERNAL_FAULT`) | The partition is in `SHM_STATE_FAULT`: it publishes and delivers nothing until `ShM_Init` is called again. | Reaction of the ECU to a silent partition. |
| The effective memory protection of a partition deviates (`SHM_EVT_MEMPROT` from `ShM_MainFunction`; on TC3xx also from the register check and the trap test) | As configured per partition with `memProtReaction`: `SHM_REACTION_FAIL_SILENT` puts the partition into `SHM_STATE_FAULT` in the same call, `SHM_REACTION_REPORT` only reports. | The choice per partition, and the time the vehicle may continue with a reported deviation. |
| A supervision of the project finds that a partition must stop exchanging data (for example a failed self test) | `ShM_EnterSafeState()`, called by that partition, puts it into `SHM_STATE_FAULT`. | When to call it. |

Rules:

- Use `SHM_REACTION_FAIL_SILENT` for every partition with safety functions. `SHM_REACTION_REPORT`
  is for partitions whose data no safety function relies on.
- The peers of a silent partition are not informed by ShM. Their readers get `SHM_E_TIMEOUT`
  after the configured timeout and apply their substitute values (AoU-08).
- The stack cannot bring the vehicle function to its safe state. The port for TC3xx offers a
  callout for that, called at the moment a configured event is detected
  ([07](07_TC3xx_AUTOSAR_Integration.md), chapter 3.6), and an ECU reaction behind it: software
  alarm of the SMU, fault signalling protocol, and a watchdog reset through the Watchdog Manager
  (chapter 3.7). What the SMU alarm switches off, and how fast, is configured by the integrator.
  With another port the integrator provides the equivalent in `ShM_Port_ReportEvent`, within the
  limits of AoU-11.
- `SHM_STATE_FAULT` ends only with `ShM_Init`, which restarts all partitions (AoU-14).

## 4 Configuration rules checked by `ShM_Init`

- 2 … 16 partitions, each with its own state object; 1 … 64 channels.
- `dataId` non-zero and unique. `kind` and `sec` are valid codes. `maxLen` 1 … 4000.
- Writer and readers are valid partition ids; a reader is not the writer; no partition reads a
  channel twice; 1 … 8 readers on a state channel, exactly 1 on a queue.
- State channel: `depth` = 2, `maxReadRetries` 1 … 16, no reader area.
- Queue channel: `depth` 1 … 1024 and a power of two, reader area present.
- Every area: non-NULL, word aligned, exactly the size required by the channel, address range does
  not wrap.
- No two areas overlap. No two endpoints share a context object.
- No module state object and no endpoint context overlaps a shared area.
- `memProtReaction` of every partition is `SHM_REACTION_REPORT` or `SHM_REACTION_FAIL_SILENT`.

If a rule is violated `ShM_Init` returns `SHM_E_CONFIG`, touches no shared memory and leaves all
partitions in `SHM_STATE_UNINIT`.

## 5 Limitations of this version

- Host verified only. The port for AURIX TC3xx is written and tested against mocks on a PC; it was
  not compiled for TriCore and not run on a target. No target measurements (chapter 6 of the
  verification report).
- No restart of a single partition (AoU-14).
- The ECU reaction for TC3xx ends with a reset. Count and cause of the reactions are kept in RAM
  that survives a warm reset and, if a block of the NVRAM Manager is configured, in a copy in
  non-volatile memory. Without that block they are lost with the supply, a cold power-on ends a
  locked state, and a cause that returns after every power cycle is limited within each power
  cycle only. With it a locked ECU stays locked until the diagnostic routine erased the history
  and the ECU was reset: a workshop visit.
- The copy is signed and written after the alarm, by the monitor. A reaction that is followed by
  a loss of the supply before the first of the two NV blocks is written is not counted; the
  count before it stays, as far as the NVRAM Manager handles its redundant block as specified
  (AoU-T25).
- The copy carries a MAC of the HSM. A record that this ECU did not write is not used and is
  reported. The MAC does not show that a record is the newest one: an older record of the same
  ECU that is written back is accepted (threat T24).
- What a start does that needs the copy and finds no authentic one is a configuration
  (`nvFailClosed`). On, as in the example: that start is locked, with a cause of its own. A new
  ECU, an ECU whose data flash was erased, replaced or reprogrammed, and an ECU after a software
  update from a version without MAC therefore need the erase routine and a reset once, as a
  step at the end of line or in the workshop. A fault of the data flash, a read or a MAC
  verification that fails in every attempt of a cold start, or an attacker who destroys the
  block, locks the ECU until that routine has run. Off: such a start has no history, so the same
  fault or attacker releases a lock instead.
- The read of the copy and the verification of its MAC are repeated within the start after a
  fault that may pass (`nvReadRetries`, two repetitions in the example, at most 7): a read
  request that is not accepted, a read job that fails, an error of the Csm. Nothing is repeated
  after a damaged record or the answer "not authentic".
- A read job that has not ended within `nvReadPolls` steps is not requested again: the NVRAM
  Manager cannot end a job in progress. The next attempt waits for the same job, so it has
  (1 + `nvReadRetries`) × `nvReadPolls` steps and the waits in all. A memory stack that hangs
  for longer still costs the copy of that start. The callout of the wait should run the memory
  stack and must request nothing for the block.
- Before each repetition the start-up waits (`nvRetryWaitMs`, 10 ms in the example, at most
  1000 ms). The wait is a callout of the integration; the one of the example polls a GPT timer
  and gives up after a limited number of passes if the timer does not count. A memory stack or
  an HSM that needs longer than `nvReadRetries` × `nvRetryWaitMs` after the first request is not
  covered. A start with a fault takes that much longer; a start without a fault is not delayed.
- An HSM that cannot verify the MAC in any attempt of a start has the effect of a lost copy at
  that start.
- The erase routine relies on the access control of the Dcm. It does not check session, security
  level or authentication itself.
- Writing the cause to the event memory is done by the example at the start that follows.
- In a locked start the ECU reaction signals the fault and requests no reset, also if the SMU does
  not take the alarm.
- No encryption of payloads.
- Readers of a state channel poll; there is no notification.
- Fixed number of slots per state channel (2). Very fast writers with slow readers need a queue or
  a lower write rate (AoU-13).
- The partition count, channel count and reader count limits are compile time constants in
  `ShM_CfgTypes.h`.

## 6 Coding standard and deviations

Language subset: C11 without extensions in the stack (`src/`, `include/`), in the port and in the
adapters (`port/tc3xx/`, `bsw/`) except DEV-07, MISRA C:2012. The build
treats `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wcast-qual -Wcast-align
-Wstrict-prototypes -Wmissing-prototypes -Wundef -Wswitch-default -Wformat=2 -Wnull-dereference`
as errors with GCC and Clang.

| ID | Rule | Where | Justification |
|---|---|---|---|
| DEV-01 | 11.4 (advisory): conversion between pointer and integer | `ShM_CfgChk.c`, 12 places (address ranges of the areas and of the private objects, signature); `ShM_Port_Tc3xx.c`, 2 places (alignment and address segment of an area, address argument of the OS service); on the target also `SHM_TC3XX_ADDRESS` (address of an object for the comparison with the MPU ranges) and the register accesses `SHM_TC3XX_SFR`, `SHM_TC3XX_SMU_READ` and `SHM_TC3XX_SMU_WRITE` (fixed address of a register to a pointer), which the screening on the host does not see | Address ranges of areas must be compared for overlap and included in the configuration signature; that integer is never converted back to a pointer. Memory mapped registers have fixed addresses. |
| DEV-02 | 1.3: a data race is undefined behaviour in C11 | `ShM_Proto_LoadHeader`, `ShM_Proto_LoadPayload`, `ShM_Proto_StoreSlot` | A reader may copy a slot through `volatile` lvalues while the writer core modifies it. This is inherent to a sequence lock. The copy is discarded unless index and lock are unchanged afterwards and is additionally CRC checked; no decision is taken on the data before that. Requires AoU-10. |
| DEV-03 | 11.8 as reported by cppcheck, 30 places | `ShM.c`, `ShM_Chan.c`, `ShM_Port_Tc3xx.c`, `ShM_PduR.c` | Tool false positive: no cast is present. A non-const pointer member of a `const` configuration structure is passed on. To be confirmed with the qualified checker of the project. |
| DEV-04 | 2.5 (advisory): unused macro, 24 places | `ShM.h` version macros, `SHM_EVT_COUNT`, symbolic names of PDUs, memory mapping keywords, `SHM_TC3XX_MFCR` | Part of the public interface for users of the stack, consumed by `ShM_MemMap.h`, or used only in the register access that is compiled for the target. |
| DEV-05 | 20.1 (advisory), 20.5 (advisory): `#include` after code, `#undef` | every use of `ShM_MemMap.h` in `bsw/` and `config/example_tc3xx/` | AUTOSAR memory mapping mechanism. The header contains only section pragmas. |
| DEV-06 | 8.7 (advisory): external linkage, used in one translation unit | `ShM_Tc3xx_TakeEvent` | Service for the integrator. |
| DEV-07 | 1.2 (advisory): language extensions; Dir 4.3: assembly language | `ShM_Tc3xx_Hw.h`: read of the processor status word (MFCR), DSYNC | Not expressible in C. Encapsulated in two macros, one variant per compiler. Not seen by cppcheck, which analyses the host variant. |

cppcheck 2.13 with its MISRA addon is used as a screening tool only. It is not a qualified checker
and does not implement all rules. Compliance has to be shown with the qualified static analysis
tool of the project (ISO 26262-8 clause 11).
