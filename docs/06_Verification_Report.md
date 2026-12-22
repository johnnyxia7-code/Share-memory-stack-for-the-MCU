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
| Test doubles for the TC3xx integration | `tests/autosar_stubs/`: headers and mocks of Os, Csm, Fee, PduR, Dem, IdsM written from the AUTOSAR R22-11 specifications; simulation of PSW, DSYNC, registers and address segments. No vendor code. |
| Dynamic analysis | AddressSanitizer + UndefinedBehaviorSanitizer (GCC) |
| Coverage | gcov (GCC 13), gate `tools/coverage_gate.py` |
| Static analysis | compiler warnings, clang-tidy 18 (`bugprone-*`, `cert-*`, `clang-analyzer-*`, `misc-*`), cppcheck 2.13 with MISRA addon, gate `tools/misra_gate.py` |
| Metrics | lizard |
| Traceability | `tools/trace.py` (specification ↔ test cases, both directions) |

None of these tools is qualified according to ISO 26262-8 clause 11.

## 2 Test results

| Suite | Content | Result |
|---|---|---|
| `test_shm` | TC-01 … TC-21: requirement based, interface, boundary and fault injection tests, 4700 checks | all passed (GCC release, Clang release, GCC with sanitizers) |
| `test_badcfg` | TC-22: start-up with a configuration that violates a rule, 36 checks | passed |
| `test_tc3xx` | TC-24 … TC-34: TC3xx port, freshness value manager, PduR adapter and their interaction with the stack, against mocks; 489 checks | all passed (GCC release, Clang release, GCC with sanitizers, GCC `-m32`) |
| `test_tc3xx_altcfg1`, `test_tc3xx_altcfg2` | TC-35, TC-36: the port with other port configurations (no read isolation, optional items absent, partition that cannot be verified); 20 checks | passed |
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
| payload changed and CRC repaired, counter forged, each of the 128 tag bits flipped, wrong key | TC-15 | `SHM_E_AUTH` |
| crypto service unavailable at generation and at verification | TC-16 | `SHM_E_CRYPTO`, nothing published / delivered |
| queue message corrupted, lost, duplicated, oversized length, forged | TC-18 | exactly one error per affected slot, stream continues |
| head and tail set to implausible values (untrusted peer) | TC-19 | `SHM_E_PROTOCOL` / `SHM_E_FULL`, no access outside the area, repaired by the owner |
| bit flips in every member of writer context, reader context, module state, signature reference; invalid but consistent state code; message numbers exhausted | TC-20 | latched `FAULT` for the partition, others keep running |
| guard words destroyed; each of the 13 MPU grants altered; grants cannot be applied | TC-21 | events `GUARD` / `MEMPROT`; no start |
| invalid epoch | TC-04 | no start |
| OS reports no or a foreign OS-Application; user mode; every other value of the I/O privilege field | TC-24 | invalid partition; not trusted |
| no job for key / partition / direction; each of the 3 calls of the crypto service fails; busy; wrong tag length; service returns success with result "not ok" | TC-26 | `SHM_E_CRYPTO` / `SHM_E_AUTH`, no tag accepted |
| area unaligned, in the cached segment, in the core local segment; protection register changed; each task or ISR with too many or too few rights | TC-27 | `SHM_E_FAULT`, event `MEMPROT` |
| a third partition gets read or write access to an area; a peer gets write access; the owner loses access | TC-28, TC-35 | isolation check fails and names the channel |
| data flash: one block empty, inconsistent, wrong magic, wrong inverse, wrong CRC, value out of range, read fails; both blocks unusable | TC-30, TC-31 | counter continues from the valid record; without any valid record no start |
| data flash write: rejected, fails, never ends, stores a flipped bit, is lost although reported as done; read back fails | TC-31 | memory error, no epoch, next start continues with a higher counter |
| trip counter at its maximum; RAM copy of counter or status corrupted | TC-31 | no epoch |
| recording of all shared areas played back after a restart with the real freshness value manager; restart with defective data flash | TC-34 | replay rejected; all partitions in FAULT |
| PDU with unknown id, null pointer, wrong length, full queue, crypto failure, caller is not the writer | TC-32 | `E_NOT_OK`, no confirmation |
| corrupted message on a routed channel; more messages than the limit per cycle | TC-33 | not indicated; bounded number of indications |

### 2.2 Defects found by verification

| Found by | Defect | Correction |
|---|---|---|
| TC-23 (stress) | A reader with a stale index could accept a slot that was complete but not yet published and then receive the older published value: spurious `SHM_E_SEQUENCE`. | Reader re-checks the published index and then the sequence lock after the copy (chapter 3.3 of the architecture). Deterministic regression test added to TC-12. |
| TC-18 | After a lost queue message the reader re-synchronised on the counter found and then rejected the following genuine message. | Counter expectation of a queue now advances in lock step with the consumed slot. |
| TC-34 | The example start-up code did not call `ShM_Init` when the trip counter could not be stored. After a warm restart the partitions would have kept the state and the counters of the previous run. | `ShM_Init` is always called; without an epoch it fails and puts every partition into FAULT. |
| Review during test design | The port passed a null pointer for unused arguments of the streaming MAC calls. A crypto stack with parameter checks could reject that. | Every call passes valid pointers. |
| Threat analysis (T03) | The counter restarted at every initialisation, so a recording from a previous power cycle would have been accepted as fresh. | Monotonic initialisation epoch in the upper 24 counter bits; regression test in TC-13. |

## 3 Traceability

Generated by `tools/trace.py`; the tool fails if the specification and the test tags disagree.

| Requirement | Test cases | Other methods |
|---|---|---|
| FR-001 | TC-06, TC-23 |  |
| FR-002 | TC-17, TC-23 |  |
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
| SSR-009 | TC-08, TC-10, TC-11, TC-19 |  |
| SSR-010 | TC-05, TC-22 |  |
| SSR-011 | TC-05, TC-20 |  |
| SSR-012 | TC-02, TC-20 |  |
| SSR-013 | TC-11, TC-19, TC-21 |  |
| SSR-014 | TC-04, TC-20, TC-22 |  |
| SSR-015 | – | analysis and inspection; fault injection on target is open |
| SSR-016 | TC-07, TC-14 |  |
| SSR-017 | TC-04, TC-06 |  |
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
| TC-20 | `test_private_context_faults` | SSR-011, SSR-012, SSR-014 |
| TC-21 | `test_guards_and_memprot` | CSR-002, SSR-001, SSR-013 |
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
| TC-35 | `test_alternative_configuration` | IR-005, IR-008, IR-009 |
| TC-36 | `test_unverifiable_partition` | IR-007, IR-008 |

## 4 Structural coverage (ISO 26262-6 Table 9)

Measured with the requirement based tests only, not with the stress test. Stack (`src/`), tests
`test_shm` and `test_badcfg`:

| Metric | Result | Target ASIL D |
|---|---|---|
| Statement coverage | 631 / 633 = 99.68 % | 100 % or rationale |
| Branch coverage | 480 / 482 = 99.59 % | 100 % or rationale |
| MC/DC | **not measured** (no suitable tool in this environment) | 100 % or rationale |
| Function coverage | 59 / 59 | 100 % |

Rationale for the code that is not covered (2 statements, 2 branches):

| Location | Code | Rationale |
|---|---|---|
| `ShM_Proto_Verify` | `if ((ret == SHM_E_OK) && (flow != SHM_FLOW_EXPECTED)) ret = SHM_E_FAULT;` | Logical program-flow check (SM-06). It can only fire if a verification step was skipped by a hardware fault or a glitch. Not reachable by a functional test. To be verified on the target by fault injection with a debugger (skip of a step), see chapter 6. |
| `ShM_Prv_Accept` | `else if (ret == SHM_E_FAULT) ShM_Prv_EnterFault(...)` | Reaction to the case above. |

Port and adapters, tests `test_tc3xx`, `test_tc3xx_altcfg1`, `test_tc3xx_altcfg2`:

| Unit | Statement coverage | Branch coverage |
|---|---|---|
| `port/tc3xx/ShM_Port_Tc3xx.c` | 186 / 186 = 100 % | 160 / 160 = 100 % |
| `bsw/ShM_FvM.c`, `bsw/ShM_PduR.c` | 158 / 158 = 100 % | 102 / 102 = 100 % |

This is coverage of the host variant. The two compiler specific macros in `ShM_Tc3xx_Hw.h` (read of
the processor status word, DSYNC) are replaced by the simulation and are not covered.

The conditions in the stack are short (at most 7 operands, in the configuration checks). MC/DC has to
be measured with the qualified tool chain of the project.

## 5 Static analysis and metrics

| Check | Result |
|---|---|
| GCC and Clang warning set of chapter 6 of the manual, as errors | 0 warnings |
| clang-tidy (stack, port, adapters, example configuration) | 0 findings |
| AddressSanitizer, UndefinedBehaviorSanitizer on all test suites | 0 findings |
| cppcheck MISRA addon (screening, not qualified) on stack, port, adapters and example configuration | 79 messages, all with a recorded deviation: 10 × Rule 11.4 (DEV-01), 16 × Rule 11.8 (DEV-03, false positive), 19 × Rule 2.5 (DEV-04), 22 × Rule 20.1 and 11 × Rule 20.5 (DEV-05), 1 × Rule 8.7 (DEV-06) |
| Functions / non-comment lines | stack 59 / about 1200; port and adapters 44 / about 660 |
| Cyclomatic complexity | stack: average 4.7, maximum 15 (`ShM_Chan_FetchState`); port and adapters: average 3.9, maximum 7 |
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
| 7 – unit verification | Inspection, walk-through | open |
| | Static code analysis | done with non-qualified tools |
| | Requirements-based test, interface test | done on host |
| | Fault injection test | done on host for data faults; open for control flow faults and on target |
| | Resource usage evaluation (WCET, stack, memory) | open: target |
| | Back-to-back comparison | not applicable (no model) |
| 8 – test case derivation | Analysis of requirements, equivalence classes, boundary values, error guessing | done |
| 9 – structural coverage | Statement, branch | done with rationale; MC/DC open |
| 10 – integration verification | Tests in the target environment, with the real OS, MPU and HSM | open. The port for AURIX TC3xx and AUTOSAR is tested on a PC against mocks only (TC-24 … TC-36); it was not compiled for TriCore. Open items: [07_TC3xx_AUTOSAR_Integration.md](07_TC3xx_AUTOSAR_Integration.md), chapter 10 |

### 6.2 ISO/SAE 21434

| Activity | Status |
|---|---|
| Component level threat analysis, cybersecurity requirements, controls | done (04) – assumptions to be confirmed in the item TARA |
| Verification that the requirements are implemented | done on host (TC-07, TC-12, TC-13, TC-15, TC-16, TC-18, TC-19; for the TC3xx integration TC-24, TC-26, TC-28, TC-30, TC-31, TC-34) |
| Functional testing of security controls on the target (MPU traps, HSM key policy) | open |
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
