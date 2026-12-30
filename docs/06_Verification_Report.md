# ShM – Verification Report

Status of the verification of the Shared Memory Manager against ISO 26262-6:2018 clauses 9 and 10
and ISO/SAE 21434:2021 clause 10.4.2. All results in this report were produced on a development
host. **No result on target hardware exists yet**; chapter 6 lists what is still required before
the stack can be used in a series ECU.

## 1 Environment

| Item | Value |
|---|---|
| Host | Linux x86-64 |
| Compilers | GCC 13.3.0, Clang 18.1.3, `-std=c11`, warnings as errors; GCC additionally with `-m32` (32-bit data model, `uint32` of the AUTOSAR stub headers is `unsigned long` as on TriCore) |
| Build | CMake 3.28, targets `shm` (stack), `shm_port_posix` (simulation port), `shm_cfg_example`, `shm_autosar` (TC3xx port, ShM_FvM, ShM_PduR), `shm_cfg_tc3xx`, `autosar_stubs` |
| Test doubles for the TC3xx integration | `tests/autosar_stubs/`: headers and mocks of Os, Csm, Fee, NvM (one redundant block), PduR, Dem, IdsM written from the AUTOSAR R22-11 specifications; simulation of PSW, DSYNC, registers and address segments. No vendor code. |
| Dynamic analysis | AddressSanitizer + UndefinedBehaviorSanitizer (GCC) |
| Coverage | gcov (GCC 13), gate `tools/coverage_gate.py` |
| Static analysis | compiler warnings, clang-tidy 18 (`bugprone-*`, `cert-*`, `clang-analyzer-*`, `misc-*`, without `misc-include-cleaner` and `bugprone-easily-swappable-parameters`), cppcheck 2.13 with MISRA addon, gate `tools/misra_gate.py` |
| Metrics | lizard |
| Traceability | `tools/trace.py` (specification ↔ test cases, both directions) |

None of these tools is qualified according to ISO 26262-8 clause 11.

## 2 Test results

| Suite | Content | Result |
|---|---|---|
| `test_shm` | TC-01 … TC-21, TC-41: requirement based, interface, boundary and fault injection tests, 5113 checks | all passed (GCC release, Clang release, GCC with sanitizers) |
| `test_badcfg` | TC-22: start-up with a configuration that violates a rule, 36 checks | passed |
| `test_limits` | TC-37: the stack at the upper limits of its configuration (16 partitions, 64 channels, 8 readers, 4000 byte payload, queue of 1024 slots, authenticated), 4426 checks | passed (GCC release, Clang release, GCC with sanitizers, GCC `-m32`) |
| `test_tc3xx` | TC-24 … TC-34, TC-38 … TC-40, TC-42 … TC-57, TC-61, TC-62, TC-64, TC-67: TC3xx port including the read-back of the memory protection registers, the safe state reaction, the MPU trap test, the ProtectionHook handler, the ECU reaction (SMU alarm, watchdog) with its history over a reset, the limit of the reset loop, the copy of the history in non-volatile memory with its MAC and its redundant block, and the diagnostic routine that erases it, freshness value manager, PduR adapter and their interaction with the stack, against mocks; the first start of an ECU with the erase routine as the step at the end of line; the repetition of the read of the copy at the start, the wait before it and a read job that ends late; the example configuration as delivered (a start without an authentic copy of the history is locked, the read is repeated twice, each time after 10 ms); 2523 checks | all passed (GCC release, Clang release, GCC with sanitizers, GCC `-m32`) |
| `test_tc3xx_failopen` | the same test cases with the example built with `SHM_TC3XX_NV_FAIL_CLOSED=(false)`: a start without an authentic copy of the history has no history. The expected results that depend on the option are selected in the test from the configuration; 2501 checks | passed (GCC release, Clang release, GCC with sanitizers, GCC `-m32`) |
| `test_tc3xx_altcfg1` … `test_tc3xx_altcfg8` | TC-35, TC-36, TC-58 … TC-60, TC-63, TC-65, TC-66: the port with other port configurations (no read isolation, optional items absent, trusted partition, partition that cannot be verified, trap test without read access, without target and with a probe task the port does not know, no safe state event, ECU reaction with partitions that are stored only or not supervised, without direct fault signalling command, without reset, without reset limit and healing, without NvM block and with one that has no time for its jobs, with an alarm number that does not exist, and with the rule that a start without an authentic copy of the history is locked: with a reset limit, without one, and without NvM block; the read of the copy without repetition, with the largest number of repetitions and with one more than allowed; the wait before a repetition unused, at its maximum, above it, and switched off; a read job that ends late without a wait); 382 checks | passed (GCC release, Clang release, GCC with sanitizers, GCC `-m32`) |
| `test_stress` | TC-23: 7 threads acting as partitions; 400 000 state writes read by two readers, 200 000 queue messages, 20 000 authenticated queue messages; every payload is self-checking | passed in all runs (more than 40 runs), no event raised |

How to reproduce:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build
```

```bash
ctest --test-dir build --output-on-failure
```

### 2.1 Fault injection content

| Injected fault | Test | Expected and observed |
|---|---|---|
| every single bit of a slot flipped (640 faults) | TC-09 | 481 detected; 159 in fields that are not part of the message (31 version bits of the sequence lock, unused MAC field of a CRC channel) deliver the unchanged original data; no altered data delivered |
| wrong data id, wrong layout version, reserved word, length 0 / too large / 2^32-1, each with a matching CRC | TC-10 | `SHM_E_INTEGRITY`, no buffer overrun |
| published index out of range, flipped to the other slot | TC-11 | `SHM_E_PROTOCOL` / `SHM_E_SEQUENCE`, repaired by the owner |
| writer stops inside a write (lock stays odd) | TC-11 | `SHM_E_BUSY` after the configured retries, buffer untouched |
| writer publishes once / twice / always while the reader copies (deterministic interleaving through a port hook) | TC-12 | newest value after retry; `SHM_E_BUSY` and erased buffer when persistent |
| recorded area played back in the same epoch and after a reset; counter of a future epoch | TC-13 | `SHM_E_SEQUENCE`, event `REPLAY` |
| counter gap inside and beyond the tolerance | TC-13 | accepted / rejected once and re-synchronised |
| no message for timeout + 1 tick, across the wrap of the tick counter | TC-14 | `SHM_E_TIMEOUT` once per transition |
| tick counter goes round once (2^32 - 50 ticks) during a timeout; rejected message during a timeout | TC-14 | timeout stays until the next accepted message |
| ring position of a queue passes 2^32 | TC-17 | order and content kept, nothing overwritten |
| payload changed and CRC repaired, counter forged, each of the 128 tag bits flipped, wrong key | TC-15 | `SHM_E_AUTH` |
| crypto service unavailable at generation and at verification | TC-16 | `SHM_E_CRYPTO`, nothing published / delivered |
| queue message corrupted, lost, duplicated, oversized length, forged | TC-18 | exactly one error per affected slot, stream continues |
| head and tail set to implausible values (untrusted peer) | TC-19 | `SHM_E_PROTOCOL` / `SHM_E_FULL`, no access outside the area, repaired by the owner |
| bit flips in every member of writer context, reader context, module state, signature reference; invalid but consistent state code; message numbers exhausted | TC-20 | latched `FAULT` for the partition, others keep running |
| queue service terminated between the update of message number and ring position (writer and reader); difference of more than one step | TC-20 | one step: completed at the next service, no message lost or repeated, event `CTRL_SCRUB`; more: latched `FAULT` |
| endpoint context or module state placed inside a shared area, at its first and last byte, directly beside it; queue depth that is no power of two | TC-05 | `SHM_E_CONFIG`; adjacent placement accepted |
| every guard word of every area destroyed; each of the 13 MPU grants altered; grants cannot be applied | TC-21 | events `GUARD` / `MEMPROT`; no start |
| invalid epoch | TC-04 | no start |
| OS reports no or a foreign OS-Application; user mode; every other value of the I/O privilege field | TC-24 | invalid partition; not trusted |
| no job for key / partition / direction; each of the 3 calls of the crypto service fails; busy; wrong tag length; service returns success with result "not ok" | TC-26 | `SHM_E_CRYPTO` / `SHM_E_AUTH`, no tag accepted |
| area unaligned, in the cached segment, in the core local segment; protection register changed; each task or ISR with too many or too few rights | TC-27 | `SHM_E_FAULT`, event `MEMPROT` |
| a third partition gets read or write access to an area; a peer gets write access; the owner loses access | TC-28, TC-35 | isolation check fails and names the channel |
| another partition gets write access to a reader context, a writer context or a module state; the owner cannot write its context | TC-28 | isolation check fails; read access alone is no finding |
| data flash: one block empty, inconsistent, wrong magic, wrong inverse, wrong CRC, value out of range, read fails; both blocks unusable | TC-30, TC-31 | counter continues two above the valid record, so a lost newer record is never reused; without any valid record no start |
| data flash write: rejected, fails, never ends, stores a flipped bit, is lost although reported as done; read back fails | TC-31 | memory error, no epoch, next start continues with a higher counter |
| trip counter at its maximum; RAM copy of counter or status corrupted | TC-31 | no epoch |
| recording of all shared areas played back after a restart with the real freshness value manager; restart with defective data flash | TC-34 | replay rejected; all partitions in FAULT |
| PDU with unknown id, null pointer, wrong length, full queue, crypto failure, caller is not the writer | TC-32 | `E_NOT_OK`, no confirmation |
| 8 PDUs accepted and one refused between two main function calls | TC-32 | 8 confirmations |
| second `ShM_Init` without a new trip counter | TC-30, TC-34 | no epoch, every partition in FAULT |
| corrupted message on a routed channel; more messages than the limit per cycle | TC-33 | not indicated; bounded number of indications |
| memory protection registers of the core, one deviation at a time: protection switched off, protection set that does not exist, partition in supervisor mode, foreign area or private object writable (whole or 8 bytes), unrelated area readable, own area or private object not completely writable, peer area not readable, range bound moved by 8 bytes | TC-39 | `SHM_E_FAULT`, event `MEMPROT` naming the channel |
| write enable bit of one partition flipped while the tables of the OS stay correct | TC-40 | not seen by the check of the OS tables; found by `ShM_MainFunction` of the affected partition and forwarded to Dem once; other partitions report nothing |
| one MPU grant of a partition changed, for a partition configured to become silent and for one configured to report; `ShM_EnterSafeState` by a partition, by a caller that is no partition, before the start | TC-21, TC-41 | silent partition: FAULT in the same main function call, nothing published or delivered, its reader gets the timeout one tick after the configured time, only `ShM_Init` ends it; reporting partition: event only; the other partitions are not affected |
| register check of a partition fails (write enable bit set) | TC-42 | partition in FAULT before the service returns if configured so, safe state requested for that partition at once and without a Dem call; the repaired register does not end the state |
| MPU that does not trap although its registers are correct; probe target writable; probe target readable; protection switched off | TC-44 | the register check passes for the first, the trap test fails for all four; the target holds the escape pattern; partition reacts as configured; safe state requested |
| the trap test itself cannot run: `ActivateTask` fails, the probe task does not preempt, a wrong task body, result stored without its complement, the hook cannot name the task, probe task not in the task list, no target | TC-35, TC-36, TC-44 | test fails in every case; never a pass without a confirmed trap |
| memory protection error that is not the trap test: other task, ISR that interrupted the probe task, probe task of another partition, probe task without or with a damaged announcement, second trap in one test, unknown task or ISR | TC-45 | reported, answered with the reaction of the partition concerned, safe state requested for it; only the announced access of the probe task ends with `PRO_TERMINATETASKISR` and without event |
| event of an untrusted caller that is no partition; event number that does not exist | TC-42 | not latched, no safe state request |
| safe state request of a partition with the monitor running: reaction over 7 cycles; the partition overwrites its request; initialisation attempted in user mode | TC-46 | SMU alarm and fault signalling in the first cycle of the monitor, reset request after the configured 5 cycles and in every cycle after it; the reaction cannot be withdrawn before the next start-up |
| SMU in the START state or in an undefined state; alarm command refused; alarm accepted but not visible in the alarm status; fault signalling command refused | TC-47 | watchdog reset requested in the same cycle; no command is written in a state that does not take it |
| state of the monitor damaged (one bit in the state, one bit in its complement, a consistent value that is no state); cycle counter at its maximum; monitor called without supervisor mode | TC-47 | damaged state: reaction and reset request in the same cycle; counter does not wrap; in user mode nothing is written or called and the missing checkpoint stops the watchdog in the model |
| monitor never runs after the request of a partition; request word with a pattern that is neither idle nor requested; request word zero | TC-48 | the partition withholds its checkpoint and the alive supervision of the model expires without any SMU command; both words count as requests |
| memory protection error of a task raised through the ProtectionHook; event of the start-up code; the same with the SMU not yet running | TC-49 | SMU alarm before the hook or the reporting call returns, without a call of Dem or of the Watchdog Manager; with the SMU in the START state nothing is commanded and the first cycle of the monitor requests the reset |
| software alarm number that the SMU does not have (configuration) | TC-36 | the reaction is not armed, the start-up returns `SHM_E_CONFIG`, the monitor sends no command and requests the reset in its first cycle |
| cause of the safe state persists over three resets (request of a partition, request of another partition, violation reported by the OS) | TC-50 | fourth start locked: SMU alarm inside the start-up, ShM not initialised, watchdog served, no reset request; locked again after a loss of the supply; ends after the history was erased |
| in a locked start: requests in user and supervisor mode, alarm refused by the SMU, initialisation and erasing attempted in user mode, state of the monitor damaged | TC-50 | no change of count or checkpoints; status `ALARM_FAILED` without reset; `SHM_E_ACCESS`; reset request and locked again at the next start |
| one bit changed in any word of either copy of the history; reset in the middle of an update (first copy new, or first copy incomplete) | TC-52 | the other copy is used; both are written again |
| both copies of the history damaged, of another identification, or cleared, after a warm reset | TC-52, TC-54 | one reaction assumed, on top of the count in the non-volatile memory, and reported with its own cause; a RAM that is destroyed at every reset reaches the limit all the same |
| valid or undefined history in RAM after a power-on reset or with an undefined reset reason | TC-52 | discarded; without a record in the non-volatile memory no lock |
| the monitor never runs: three runs ended by the alive supervision alone | TC-52 | each counted at the start that follows, third start after them locked |
| request words that are cleared or have one bit changed, found at a start; requests of partitions that are stored only | TC-52, TC-35 | not counted |
| state of the monitor damaged with count, flags and status overwritten; monitor never armed and history overwritten | TC-52, TC-36 | count taken from the history, or from zero; counted once |
| count of the history at its maximum, in the monitor and at a start | TC-35 | does not wrap |
| supply lost after one, two and three reactions; after a locked start; after healing | TC-53, TC-50 | count, cause and lock taken from the non-volatile memory; healed count 0 |
| reset that overtakes the write of the copy | TC-53 | the RAM carries the count over the warm reset; written in the next start |
| reaction raised in supervisor mode (ProtectionHook) | TC-53 | no call of the NVRAM Manager inside the hook; the monitor stores it |
| copy cannot be read: read request rejected, job ends with each failure result (with and without the stored content handed out), job stalled, block never written, one bit changed in any word of the record, other identification | TC-54 | no history from the memory: count 0, told in the status, block written again; the start-up waits for the configured number of runs only |
| NVRAM Manager does not tell the result of a job | TC-54 | nothing read, nothing written, image untouched; reported when it lasts longer than the time for a write |
| write of the copy rejected or failing, twice and three times; stalled | TC-54 | three attempts per content, then reported once; alarm and reset not delayed; the next start, and another content, try again; nothing requested while a job is pending |
| supply lost in the middle of a write, before an NV block was written and with the NV block in work left damaged | TC-54, TC-57 | the older count from the other NV block; the new count if the first NV block of the write was complete; never a wrong count and never no record |
| one of the two NV blocks damaged, either one; both; a NVRAM Manager that does not restore the damaged one | TC-57 | history and lock from the other NV block; both lost: no history, told as a fault of the memory; the next write restores both |
| stored record complete, but its MAC is missing, of another key, changed in one bit, or taken from another authentic record; in both NV blocks or in the first one only | TC-56, TC-57 | not used: no count and no lock from it; told apart from a damaged record, one security event per start, replaced by a signed record |
| Csm fails at the verification in every attempt of the start, or returns success without a result | TC-56, TC-62 | the copy is not used; a failure is not called a manipulation |
| read job failing (`NVM_REQ_NOT_OK`, `_INTEGRITY_FAILED`, `_BLOCK_SKIPPED`), read request rejected, or Csm returning an error, once or twice at a start; a failing job together with a failing Csm call | TC-62 | read and verification repeated; the authentic record is used, also a lock record; told as status `NV_RETRIED` and Dem event `ShM_HistoryRead` once per start |
| the same faults in all 3 attempts of the start; 8 failing Csm calls | TC-54, TC-56, TC-57, TC-62 | exactly 3 read requests and 3 verify jobs, then a start without authentic copy as before |
| faults that must not be repeated: block reported empty, record with wrong CRC, record with wrong MAC (also after a failed attempt), Csm success without result, NVRAM Manager without answer | TC-54, TC-56, TC-62 | one read request (none without answer), at most one verify job for the record; start without authentic copy |
| read job that needs 1 step more than one attempt waits, up to the last step of the last attempt (ends in the first wait, the second attempt, the second wait, the third attempt); with a lock record; without a wait configured | TC-67, TC-66 | one read request; the record is used as without a fault, also a lock; the memory stack is run exactly the steps of the attempts and waits; nothing is written afterwards |
| read job that does not end in any attempt (1 step more, or stalled); NVRAM Manager marks the buffer; stops telling its state | TC-67, TC-54, TC-62, TC-64 | one read request, start without authentic copy after 3 × 20 000 steps and 2 waits; the buffer is not touched and not handed to the HSM; the monitor requests nothing until the job has ended |
| read job that ends late with a failure, an empty block, a wrong MAC, or whose record the HSM cannot verify at once | TC-67 | failure and HSM error: read again if an attempt is left; empty block and wrong MAC: final |
| read job that reports success and delivers no data, with an authentic record left in the image from before; the same in a repetition | TC-62 | the image is cleared before every attempt: start without authentic copy |
| read of the copy without repetition (one failure decides), with 7 repetitions (7 failing jobs, then the record), with 8 configured | TC-58, TC-59, TC-63 | one request; 8 requests and the record used; `SHM_E_CONFIG` before anything is read or armed |
| HSM (Csm) not ready, or NVRAM Manager accepting no read request, until 1 tick, 5 ms, 10 ms, 10 ms + 1 tick, 20 ms, 20 ms + 1 tick, 50 ms after the reset, with the example (2 repetitions, 10 ms wait) | TC-64 | ready within the waits: the record is used, also a lock record; later: start without authentic copy after exactly 20 ms of waiting |
| the same components not ready for 1 tick, with repetitions and no wait | TC-66 | start without authentic copy: all attempts at once; the timer is not used |
| timer of the wait: step that does not divide the time, step beyond it, timer that does not count | TC-64 | exactly the configured time; one reading; wait ended by the limit of its loop, timer stopped, start goes on |
| wait configured without repetition, at its maximum (1000 ms, 7 times), above it (1001 ms) | TC-58, TC-59, TC-65 | never used; 7 waits of that length; `SHM_E_CONFIG` before anything is read or waited for |
| Csm fails at the generation, or delivers a MAC of 8 bytes | TC-56 | nothing is written without MAC; alarm not delayed; three attempts, then reported; the erase routine answers generalProgrammingFailure and the previous record stays |
| fail-closed configuration (the example, and a configuration of its own): block unwritten, erased, both NV blocks damaged, record with wrong MAC in both or in the first NV block, read failing, not accepted or stalled, no answer from the NVRAM Manager, Csm failing or without result, damaged record; RAM and copy lost together | TC-52 … TC-54, TC-56 … TC-58, TC-61 | that start is locked with a cause of its own, no reset requested, the lock stored as a signed record; only the erase routine and a reset end it |
| fail-closed configuration: copy lost while the RAM has the history; no reset limit; no NvM block | TC-54, TC-58, TC-59, TC-60 | not locked |
| new ECU with the example configuration; data flash erased; data flash content signed with another key; erase routine started while the record of the lock is being written | TC-61 | locked until the erase routine has run and the ECU was reset, then every start runs; the routine waits for the pending job |
| history in RAM overwritten at run time; work data of the copy changed (state, stored record, attempts, start flag) | TC-54 | nothing written from an invalid history, reported; changed work data leads to one further write or to the report |
| erase routine: in user mode, without response pointer, with an unknown operation status, while the reaction runs | TC-55 | negative response, nothing erased, no security event |
| erase routine with a memory that fails three times, and with one that stalls; cancelled by the Dcm | TC-55 | generalProgrammingFailure, lock still there after a loss of the supply; repeated routine succeeds; a cancelled routine leaves the history erased |

### 2.2 Defects found by verification

| Found by | Defect | Correction |
|---|---|---|
| TC-23 (stress) | A reader with a stale index could accept a slot that was complete but not yet published and then receive the older published value: spurious `SHM_E_SEQUENCE`. | Reader re-checks the published index and then the sequence lock after the copy (chapter 3.3 of the architecture). Deterministic regression test added to TC-12. |
| TC-18 | After a lost queue message the reader re-synchronised on the counter found and then rejected the following genuine message. | Counter expectation of a queue now advances in lock step with the consumed slot. |
| TC-34 | The example start-up code did not call `ShM_Init` when the trip counter could not be stored. After a warm restart the partitions would have kept the state and the counters of the previous run. | `ShM_Init` is always called; without an epoch it fails and puts every partition into FAULT. |
| Review during test design | The port passed a null pointer for unused arguments of the streaming MAC calls. A crypto stack with parameter checks could reject that. | Every call passes valid pointers. |
| Threat analysis (T03) | The counter restarted at every initialisation, so a recording from a previous power cycle would have been accepted as fresh. | Monotonic initialisation epoch in the upper 24 counter bits; regression test in TC-13. |
| Code review R1 | If the newer of the two trip counter records was lost or corrupted, the next start wrote the older value + 1, which is the trip counter of the last start. Its messages could be replayed. | With one valid record the counter continues two above it (IR-011); TC-30, TC-31. |
| Code review R2 | `ShM_Port_GetEpoch` returned the same trip counter for every `ShM_Init` of a power cycle, although the message numbers restart at each initialisation. | The trip counter is handed out once per `ShM_FvM_Init` (IR-010); TC-30, TC-34. |
| Code review R3 | A detected timeout ended by itself when the tick counter had gone round since the last reception (after 2^32 ticks, 32.6 days at 655 µs), without any new message. | The timeout is held until the next accepted message (SSR-005); TC-14. |
| Code review R4 | With a queue depth that is no power of two, the slot order jumped when the 32-bit ring position wrapped: unread slots were overwritten and all following messages rejected. | The configuration check accepts only powers of two (FR-002, SSR-010); TC-05, wrap test in TC-17. |
| Code review R5 | Message number and ring position of a queue endpoint are stored one after the other. A service terminated in between (timing protection) left them apart; every later message was rejected or a message was lost, without a fault indication. | The pair is checked in every service; one step is completed and reported, anything else is a FAULT (SSR-018); TC-20. |
| Code review R6 | The example called `ShM_Tc3xx_DispatchEvents` only in the COM partition. Events of SAFETY and CTRL never reached Dem and IdsM. | Background task with the dispatch call for every partition; TC-34. |
| Code review R7 | The example called `ShM_MainFunction` of SAFETY from a 10 ms task, while `ShM_Read` runs in the 1 ms task of the same partition (violates AoU-04 and AoU-06 for a 5 ms timeout). | `ShM_MainFunction` runs at the end of the 1 ms task; TC-34. |
| Code review R8 | Several PDUs accepted between two calls of `ShM_PduR_MainFunctionTx` got one confirmation. | Accepted and confirmed PDUs are counted (IR-017); TC-32. |
| Code review R9 | The configuration check did not notice an endpoint context or module state placed inside a shared area, where the peer partition can write it. | New rule in `ShM_CfgChk_Validate` (SSR-010); TC-05. |
| Code review R10 | `ShM_Tc3xx_CheckIsolation` covered the shared areas only. Write access of another partition to the private contexts (replay counters, ring positions) was not found. | The check includes module states and endpoint contexts (IR-008); TC-28, TC-35. |
| Mutation check of the ECU reaction | The build option for the sanitizers was set after the library targets and therefore reached the test programs only: the stack, the port, the adapters and the mocks ran without AddressSanitizer and UndefinedBehaviorSanitizer, although the report listed the sanitizer runs for all suites. A read beyond a configuration table in the port went unnoticed in that build. | The option is set before the first target in `CMakeLists.txt`. All suites were run again with every unit instrumented: no finding. |
| Review of the test case catalog (F-02) | The simulation port could not start a configuration at the upper limits: its grant table had 64 entries, a full size configuration needs up to 576. The stack was never executed at its limits. | Grant table enlarged; new TC-37 runs the stack with 16 partitions, 64 channels, 8 readers, 4000 byte payloads and a queue of 1024 slots. The stack passed without a change. |
| Review of the test case catalog (F-08) | Three test cases checked less than their title says: TC-07 seven selected forbidden calls, TC-21 three guard words, TC-34 two of three partitions. | TC-07 runs the complete access matrix, TC-21 every guard word of every area, TC-34 all partitions. No defect of the stack found. |

### 2.3 Test case catalog and its review

`reports/ShM_Test_Case_Catalog.xlsx` describes every test case: object under test, precondition,
inputs and injected faults, expected result, pass and fail criterion, requirements, test level,
automation and priority. It is written by `tools/test_catalog.py` from `tests/test_catalog.json`
and from the `RUN()` entries of the test code; the tool runs in CI and fails if a test case has no
entry, an entry is incomplete or a requirement has no verification.

`reports/ShM_Test_Case_Catalog_Review.xlsx` is the review of the catalog against the 28
confirmation measures of the test case catalog checklist (ISO 26262, IEEE 1012): 24 fully, 3
largely and 1 partially compliant, none not compliant. It is not an independent review. It covers
revision 1.0 of the catalog (TC-01 … TC-37); TC-38 … TC-40 of revision 1.1, TC-41 … TC-45 of
revision 1.2, TC-46 … TC-49 of revision 1.3, TC-50 … TC-52 of revision 1.4, TC-53 … TC-55 of revision 1.5, TC-56 … TC-60 of
revision 1.6, TC-61 of revision 1.7, TC-62, TC-63 of revision 1.8 TC-64 … TC-66 of revision 1.9 and TC-67 of revision 1.10 were added afterwards and are not reviewed. Revision 1.10 changed TC-54, TC-62, TC-64 and TC-66 for a read job that does not end. Revision 1.9 changed TC-58 and TC-59 for the wait. Revision 1.8 also changed TC-54 and TC-56 … TC-59: the faults of the read last through all attempts of the start, and the
repetition is switched off in TC-58 and at its maximum in TC-59. Revision 1.7 also changed the
precondition of TC-24 … TC-57 (an ECU with a stored history record) and gives two expected results where the
fail-closed option decides.

| Finding | Status |
|---|---|
| F-01 No test case runs in the target environment (TC3xx, real OS, HSM, Fee, PduR) | open, chapter 6 |
| F-02 The stack was never executed at the upper limits of its configuration | closed: TC-37 |
| F-03 31 of the first 36 catalog entries described inputs or results the test does not contain | closed: every entry compared with the test code and corrected |
| F-04 No test case for resource usage (WCET, stack), no fuzz or penetration test | open, chapter 6 |
| F-05 Data types of the inputs are not repeated in the catalog | accepted: defined by the API |
| F-06 Catalog and review are a first issue without independent review | open (process) |
| F-07 SSR-015 is verified by analysis only | open, chapter 4 |
| F-08 TC-07, TC-21 and TC-34 checked less than their title says | closed: test cases extended |

## 3 Traceability

Generated by `tools/trace.py`; the tool fails if the specification and the test tags disagree.

| Requirement | Test cases | Other methods |
|---|---|---|
| FR-001 | TC-06, TC-23, TC-37 |  |
| FR-002 | TC-17, TC-23, TC-37 |  |
| FR-003 | – | inspection, static analysis (no allocation function used) |
| FR-004 | TC-12, TC-23 |  |
| FR-005 | TC-06, TC-17 |  |
| SSR-001 | TC-04, TC-07, TC-21 |  |
| SSR-002 | TC-01, TC-09, TC-18 |  |
| SSR-003 | TC-10 |  |
| SSR-004 | TC-13, TC-18 |  |
| SSR-005 | TC-14 |  |
| SSR-006 | TC-12, TC-23 |  |
| SSR-007 | TC-06, TC-09, TC-16 |  |
| SSR-008 | TC-11, TC-12, TC-23 |  |
| SSR-009 | TC-08, TC-10, TC-11, TC-19, TC-37 |  |
| SSR-010 | TC-05, TC-22, TC-37 |  |
| SSR-011 | TC-05, TC-20 |  |
| SSR-012 | TC-02, TC-20 |  |
| SSR-013 | TC-11, TC-19, TC-21, TC-40, TC-41 |  |
| SSR-014 | TC-04, TC-20, TC-22 |  |
| SSR-015 | – | analysis and inspection; fault injection on target is open |
| SSR-016 | TC-07, TC-14 |  |
| SSR-017 | TC-04, TC-06 |  |
| SSR-018 | TC-20 |  |
| SSR-019 | TC-21, TC-41, TC-42 |  |
| CSR-001 | TC-07 |  |
| CSR-002 | TC-21 |  |
| CSR-003 | TC-03, TC-15, TC-16, TC-18 |  |
| CSR-004 | TC-04, TC-13, TC-15 |  |
| CSR-005 | TC-08, TC-10, TC-19 |  |
| CSR-006 | TC-12 |  |
| CSR-007 | TC-12, TC-19 |  |
| CSR-008 | TC-04, TC-09 |  |
| CSR-009 | TC-15 |  |
| CSR-010 | TC-04 |  |
| CSR-011 | TC-02 |  |
| CSR-012 | TC-07, TC-15, TC-19 |  |
| CSR-013 | TC-05 |  |
| IR-001 | TC-24 |  |
| IR-002 | TC-24 |  |
| IR-003 | TC-25 |  |
| IR-004 | TC-25 |  |
| IR-005 | TC-26, TC-35 |  |
| IR-006 | TC-27 |  |
| IR-007 | TC-27, TC-36 |  |
| IR-008 | TC-28, TC-35, TC-36 |  |
| IR-009 | TC-29, TC-35 |  |
| IR-010 | TC-30, TC-34 |  |
| IR-011 | TC-30 |  |
| IR-012 | TC-31, TC-34 |  |
| IR-013 | TC-31 |  |
| IR-014 | TC-31 |  |
| IR-015 | TC-32 |  |
| IR-016 | TC-33 |  |
| IR-017 | TC-32 |  |
| IR-018 | TC-34 |  |
| IR-019 | TC-38, TC-39 |  |
| IR-020 | TC-40 |  |
| IR-021 | TC-35, TC-39 |  |
| IR-022 | TC-35, TC-42, TC-44 |  |
| IR-023 | TC-35, TC-42 |  |
| IR-024 | TC-35, TC-36, TC-43, TC-44 |  |
| IR-025 | TC-35, TC-45 |  |
| IR-026 | TC-35, TC-46, TC-49 |  |
| IR-027 | TC-35, TC-46, TC-47 |  |
| IR-028 | TC-35, TC-48 |  |
| IR-029 | TC-35, TC-36, TC-49 |  |
| IR-030 | TC-35, TC-50, TC-51, TC-52 |  |
| IR-031 | TC-35, TC-50, TC-52 |  |
| IR-032 | TC-35, TC-50, TC-52 |  |
| IR-033 | TC-35, TC-51 |  |
| IR-034 | TC-35, TC-36, TC-52 |  |
| IR-035 | TC-35, TC-36, TC-53, TC-54 |  |
| IR-036 | TC-35, TC-50, TC-52, TC-53, TC-54 |  |
| IR-037 | TC-54 |  |
| IR-038 | TC-35, TC-55, TC-61 |  |
| IR-039 | TC-56 |  |
| IR-040 | TC-58, TC-59, TC-60, TC-61 |  |
| IR-041 | TC-57 |  |
| IR-042 | TC-58, TC-59, TC-62, TC-63, TC-66 |  |
| IR-043 | TC-58, TC-59, TC-64, TC-65, TC-66 |  |
| IR-044 | TC-66, TC-67 |  |

| Test case | Function | Requirements |
|---|---|---|
| TC-01 | `test_crc` | SSR-002 |
| TC-02 | `test_code_distance` | CSR-011, SSR-012 |
| TC-03 | `test_cmac_rfc4493` | CSR-003 |
| TC-04 | `test_lifecycle` | CSR-004, CSR-008, CSR-010, SSR-001, SSR-014, SSR-017 |
| TC-05 | `test_config_validation` | CSR-013, SSR-010, SSR-011 |
| TC-06 | `test_state_roundtrip` | FR-001, FR-005, SSR-007, SSR-017 |
| TC-07 | `test_access_control` | CSR-001, CSR-012, SSR-001, SSR-016 |
| TC-08 | `test_parameters` | CSR-005, SSR-009 |
| TC-09 | `test_single_bit_faults` | CSR-008, SSR-002, SSR-007 |
| TC-10 | `test_masquerade_and_length` | CSR-005, SSR-003, SSR-009 |
| TC-11 | `test_state_index_and_lock` | SSR-008, SSR-009, SSR-013 |
| TC-12 | `test_state_interleaving` | CSR-006, CSR-007, FR-004, SSR-006, SSR-008 |
| TC-13 | `test_replay_and_sequence` | CSR-004, SSR-004 |
| TC-14 | `test_timeout` | SSR-005, SSR-016 |
| TC-15 | `test_authentication` | CSR-003, CSR-004, CSR-009, CSR-012 |
| TC-16 | `test_crypto_failure` | CSR-003, SSR-007 |
| TC-17 | `test_queue_fifo` | FR-002, FR-005 |
| TC-18 | `test_queue_corruption` | CSR-003, SSR-002, SSR-004 |
| TC-19 | `test_queue_index_attacks` | CSR-005, CSR-007, CSR-012, SSR-009, SSR-013 |
| TC-20 | `test_private_context_faults` | SSR-011, SSR-012, SSR-014, SSR-018 |
| TC-21 | `test_guards_and_memprot` | CSR-002, SSR-001, SSR-013, SSR-019 |
| TC-22 | `test_invalid_configuration` | SSR-010, SSR-014 |
| TC-23 | `test_concurrency` | FR-001, FR-002, FR-004, SSR-006, SSR-008 |
| TC-24 | `test_port_identity` | IR-001, IR-002 |
| TC-25 | `test_port_tick_atomic` | IR-003, IR-004 |
| TC-26 | `test_port_mac` | IR-005 |
| TC-27 | `test_port_memprot` | IR-006, IR-007 |
| TC-28 | `test_port_isolation` | IR-008 |
| TC-29 | `test_port_events` | IR-009 |
| TC-30 | `test_fvm_trip` | IR-010, IR-011 |
| TC-31 | `test_fvm_failures` | IR-012, IR-013, IR-014 |
| TC-32 | `test_pdur_tx` | IR-015, IR-017 |
| TC-33 | `test_pdur_rx` | IR-016 |
| TC-34 | `test_system_restart_replay` | IR-010, IR-012, IR-018 |
| TC-35 | `test_alternative_configuration` | IR-005, IR-008, IR-009, IR-021, IR-022, IR-023, IR-024, IR-025, IR-026, IR-027, IR-028, IR-029, IR-030, IR-031, IR-032, IR-033, IR-034, IR-035, IR-036, IR-038 |
| TC-36 | `test_unverifiable_partition` | IR-007, IR-008, IR-024, IR-029, IR-034, IR-035 |
| TC-37 | `test_configuration_limits` | FR-001, FR-002, SSR-009, SSR-010 |
| TC-38 | `test_mpu_registers` | IR-019 |
| TC-39 | `test_mpu_register_faults` | IR-019, IR-021 |
| TC-40 | `test_mpu_registers_cyclic` | IR-020, SSR-013 |
| TC-41 | `test_safe_state` | SSR-013, SSR-019 |
| TC-42 | `test_safe_state_reaction` | IR-022, IR-023, SSR-019 |
| TC-43 | `test_mpu_trap_test` | IR-024 |
| TC-44 | `test_mpu_trap_faults` | IR-022, IR-024 |
| TC-45 | `test_protection_hook` | IR-025 |
| TC-46 | `test_ecu_reaction` | IR-026, IR-027 |
| TC-47 | `test_ecu_reaction_faults` | IR-027 |
| TC-48 | `test_watchdog_path` | IR-028 |
| TC-49 | `test_ecu_reaction_supervisor` | IR-026, IR-029 |
| TC-50 | `test_reset_limit` | IR-030, IR-031, IR-032, IR-036 |
| TC-51 | `test_reset_history` | IR-030, IR-033 |
| TC-52 | `test_reset_history_faults` | IR-030, IR-031, IR-032, IR-034, IR-036 |
| TC-53 | `test_history_nv` | IR-035, IR-036 |
| TC-54 | `test_history_nv_faults` | IR-035, IR-036, IR-037 |
| TC-55 | `test_diag_erase` | IR-038 |
| TC-56 | `test_history_mac` | IR-039 |
| TC-57 | `test_history_redundant` | IR-041 |
| TC-58 | `test_fail_closed` | IR-040, IR-042, IR-043 |
| TC-59 | `test_fail_closed_no_limit` | IR-040, IR-042, IR-043 |
| TC-60 | `test_fail_closed_no_block` | IR-040 |
| TC-61 | `test_end_of_line` | IR-038, IR-040 |
| TC-62 | `test_history_read_retry` | IR-042 |
| TC-63 | `test_read_retries_out_of_range` | IR-042 |
| TC-64 | `test_history_read_wait` | IR-043 |
| TC-65 | `test_retry_wait_out_of_range` | IR-043 |
| TC-66 | `test_read_retry_without_wait` | IR-042, IR-043, IR-044 |
| TC-67 | `test_history_read_slow` | IR-044 |

## 4 Structural coverage (ISO 26262-6 Table 9)

Measured with the requirement based tests only, not with the stress test. Stack (`src/`), tests
`test_shm` and `test_badcfg` (`test_limits` is not part of the measurement):

| Metric | Result | Target ASIL D |
|---|---|---|
| Statement coverage | 694 / 696 = 99.71 % | 100 % or rationale |
| Branch coverage | 544 / 546 = 99.63 % | 100 % or rationale |
| MC/DC | **not measured** (no suitable tool in this environment) | 100 % or rationale |
| Function coverage | 64 / 64 | 100 % |

Rationale for the code that is not covered (2 statements, 2 branches):

| Location | Code | Rationale |
|---|---|---|
| `ShM_Proto_Verify` | `if ((ret == SHM_E_OK) && (flow != SHM_FLOW_EXPECTED)) ret = SHM_E_FAULT;` | Logical program-flow check (SM-06). It can only fire if a verification step was skipped by a hardware fault or a glitch. Not reachable by a functional test. To be verified on the target by fault injection with a debugger (skip of a step), see chapter 6. |
| `ShM_Prv_Accept` | `else if (ret == SHM_E_FAULT) ShM_Prv_EnterFault(...)` | Reaction to the case above. |

Port and adapters, tests `test_tc3xx`, `test_tc3xx_failopen` and `test_tc3xx_altcfg1` … `test_tc3xx_altcfg8`:

| Unit | Statement coverage | Branch coverage |
|---|---|---|
| `port/tc3xx/ShM_Port_Tc3xx.c` | 403 / 403 = 100 % | 354 / 354 = 100 % |
| `port/tc3xx/ShM_Tc3xx_SafeState.c` | 429 / 429 = 100 % | 286 / 286 = 100 % |
| `port/tc3xx/ShM_Tc3xx_Diag.c` | 27 / 27 = 100 % | 18 / 18 = 100 % |
| `bsw/ShM_FvM.c`, `bsw/ShM_PduR.c` | 179 / 179 = 100 % | 110 / 110 = 100 % |

This is coverage of the host variant. The compiler specific macros in `ShM_Tc3xx_Hw.h` (read of
the core registers, DSYNC, the two accesses of the trap test, read and write of the SMU registers)
are replaced by the simulation and are not covered.

The conditions in the stack are short (at most 7 operands, in the configuration checks). MC/DC has to
be measured with the qualified tool chain of the project.

## 5 Static analysis and metrics

| Check | Result |
|---|---|
| GCC and Clang warning set of chapter 6 of the manual, as errors | 0 warnings |
| clang-tidy (stack, port, adapters, example configuration) | 0 findings |
| AddressSanitizer, UndefinedBehaviorSanitizer on all test suites, with the stack, the port, the adapters and the mocks instrumented | 0 findings. Results of this row before 2026-12-25 covered the code of the test programs only (chapter 2.2) |
| cppcheck MISRA addon (screening, not qualified) on stack, port, adapters and example configuration | 115 messages, all with a recorded deviation: 14 × Rule 11.4 (DEV-01), 30 × Rule 11.8 (DEV-03, false positive), 24 × Rule 2.5 (DEV-04), 31 × Rule 20.1 and 15 × Rule 20.5 (DEV-05), 1 × Rule 8.7 (DEV-06). The 17 messages added with the history of the ECU reaction all come from the memory mapping of its sections that are not initialised; the copy in non-volatile memory, the erase routine and the MAC of the copy added none. Two findings in the first version of the MAC code (Rule 9.3, an array initialiser with one value; Rule 10.6, a composite expression assigned to a wider type) were corrected in the code |
| Functions / non-comment lines | stack 64 / about 1330; port, ECU reaction, erase routine and adapters 100 / about 1940 |
| Cyclomatic complexity | stack: average 4.8, maximum 15 (`ShM_Chan_FetchState`); port, ECU reaction, erase routine and adapters: average 4.6, maximum 13 (`ShM_Tc3xx_MpuAccessOk`, `ShM_Tc3xx_SafeState_NvSync`). Not counted: `ShM_Tc3xx_ReadCsfr` in `ShM_Tc3xx_Hw.h`, compiled for the target only, a switch with one case for each of the 50 core registers the port reads |
| Recursion, dynamic memory, function pointers, `goto`, global variables in the stack | none |

## 6 Status against the standards and open work

### 6.1 ISO 26262-6 methods (ASIL D)

| Table | Method | Status |
|---|---|---|
| 4 – verification of the architectural design | Inspection of the design | open: no independent review yet |
| | Simulation of dynamic behaviour, prototype | done on host (TC-12, TC-23) |
| | Formal verification of the lock-free protocols | open: argument in prose only (architecture 3.3, 3.4); model checking recommended |
| | Control flow and data flow analysis | partly: compiler and clang analyzer |
| | Scheduling analysis | open: item level |
| 7 – unit verification | Inspection, walk-through | partly: one tool assisted review of all code by the author's side, 10 findings corrected (chapter 2.2). Open: independent inspection |
| | Static code analysis | done with non-qualified tools |
| | Requirements-based test, interface test | done on host |
| | Fault injection test | done on host for data faults; open for control flow faults and on target |
| | Resource usage evaluation (WCET, stack, memory) | open: target |
| | Back-to-back comparison | not applicable (no model) |
| 8 – test case derivation | Analysis of requirements, equivalence classes, boundary values, error guessing | done |
| 9 – structural coverage | Statement, branch | done with rationale; MC/DC open |
| 10 – integration verification | Tests in the target environment, with the real OS, MPU and HSM | open. The port for AURIX TC3xx and AUTOSAR is tested on a PC against mocks only (TC-24 … TC-36, TC-38 … TC-40, TC-42 … TC-67); it was not compiled for TriCore. The MPU trap test ran against a simulated trap only, the ECU reaction against a model of the SMU command interface and of the Watchdog Manager only, its history over a simulated reset only, and the copy in non-volatile memory and the erase routine against a model of a redundant block of the NVRAM Manager, a software CMAC in place of the HSM, and with direct calls in place of the Dcm: whether the RAM sections keep their content over a real reset, how the real memory stack behaves at the start and when a write is interrupted, and whether the two Csm jobs of the HSM work before the OS runs, is not tested. Open items: [07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md), chapter 10 |

### 6.2 ISO/SAE 21434

| Activity | Status |
|---|---|
| Component level threat analysis, cybersecurity requirements, controls | done (04) – assumptions to be confirmed in the item TARA |
| Verification that the requirements are implemented | done on host (TC-07, TC-12, TC-13, TC-15, TC-16, TC-18, TC-19; for the TC3xx integration TC-24, TC-26, TC-28, TC-30, TC-31, TC-34, and TC-55, TC-56, TC-58, TC-61, TC-62, TC-64, TC-67 for the history of the ECU reaction) |
| Functional testing of security controls on the target (MPU traps, HSM key policy) | open. The trap test of the port (TC-43 … TC-45) is the means for the MPU part; it ran on a PC against a simulated trap only |
| Vulnerability scanning, fuzzing of shared memory content, penetration test | open – the single-bit and index tests are a small, structured subset |
| Fault injection (glitch) evaluation of the verification path | open |
| Weakness analysis of the code | partly: design rules in chapter 6 of the concept, static analysis; independent review open |

### 6.3 Process

This repository contains the technical work products of the design. It does not contain, and cannot
replace, the process evidence that both standards require: safety plan and cybersecurity plan,
configuration and change management records, independent confirmation reviews (I3 for ASIL D),
functional safety assessment, tool classification and qualification, and the release for
production. Until those exist and the open technical items above are closed, ShM is a reference
design and must not be described as ASIL D or CAL 4 compliant.
