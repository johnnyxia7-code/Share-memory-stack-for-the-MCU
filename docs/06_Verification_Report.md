# ShM – Verification Report

Status of the verification of the Shared Memory Manager against ISO 26262-6:2018 clauses 9 and 10
and ISO/SAE 21434:2021 clause 10.4.2. All results in this report were produced on a development
host. **No result on target hardware exists yet**; chapter 6 lists what is still required before
the stack can be used in a series ECU.

## 1 Environment

| Item | Value |
|---|---|
| Host | Linux x86-64 |
| Compilers | GCC 13.3.0, Clang 18.1.3, `-std=c11`, warnings as errors |
| Build | CMake 3.28, targets `shm` (stack), `shm_port_posix` (simulation port), `shm_cfg_example` |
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

### 2.2 Defects found by verification

| Found by | Defect | Correction |
|---|---|---|
| TC-23 (stress) | A reader with a stale index could accept a slot that was complete but not yet published and then receive the older published value: spurious `SHM_E_SEQUENCE`. | Reader re-checks the published index and then the sequence lock after the copy (chapter 3.3 of the architecture). Deterministic regression test added to TC-12. |
| TC-18 | After a lost queue message the reader re-synchronised on the counter found and then rejected the following genuine message. | Counter expectation of a queue now advances in lock step with the consumed slot. |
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

## 4 Structural coverage (ISO 26262-6 Table 9)

Measured with the requirement based tests only (`test_shm`, `test_badcfg`), not with the stress test.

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

The conditions in the stack are short (at most 7 operands, in the configuration checks). MC/DC has to
be measured with the qualified tool chain of the project.

## 5 Static analysis and metrics

| Check | Result |
|---|---|
| GCC and Clang warning set of chapter 6 of the manual, as errors | 0 warnings |
| clang-tidy | 0 findings |
| AddressSanitizer, UndefinedBehaviorSanitizer on all test suites | 0 findings |
| cppcheck MISRA addon (screening, not qualified) | 24 messages: 8 × Rule 11.4 (DEV-01), 11 × Rule 11.8 (DEV-03, false positive), 5 × Rule 2.5 (DEV-04) |
| Functions / non-comment lines | 59 / about 1200 |
| Cyclomatic complexity | average 4.7, maximum 15 (`ShM_Chan_FetchState`) |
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
| 10 – integration verification | Tests in the target environment, with the real OS, MPU and HSM | open |

### 6.2 ISO/SAE 21434

| Activity | Status |
|---|---|
| Component level threat analysis, cybersecurity requirements, controls | done (04) – assumptions to be confirmed in the item TARA |
| Verification that the requirements are implemented | done on host (TC-07, TC-12, TC-13, TC-15, TC-16, TC-18, TC-19) |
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
