# ShM – Shared Memory Manager for multi-core automotive MCUs

ShM is a design and reference implementation of a shared-memory communication stack between the
partitions (cores / OS-Applications) of one microcontroller. It is designed for use up to
**ASIL D (ISO 26262)** and for the cybersecurity requirements of **ISO/SAE 21434** (target CAL 4),
as a Safety Element out of Context.

> **Status: reference design, verified on a host PC only.** The repository contains the technical
> design, the code and host test evidence. The port for AURIX TC3xx is tested against mocks of the
> AUTOSAR modules; it has not been compiled for TriCore or run on a TC3xx. It is not a certified product. Target verification,
> qualified tools, independent reviews and the safety / cybersecurity process evidence are still
> required – see [docs/06_Verification_Report.md](docs/06_Verification_Report.md), chapter 6.

## What it does

| | |
|---|---|
| **State channel** | 1 writer, up to 8 readers, "last is best". Double buffer with sequence lock: the writer never waits, readers get a consistent value or a bounded retry. |
| **Queue channel** | 1 writer, 1 reader, FIFO, lock-free ring with loss detection. |
| **Spatial isolation** | Every shared area has exactly one owner. Writer read/write, readers read-only, everyone else no access – applied to and supervised on the MPU. |
| **End-to-end protection** | CRC-32/P4 (HD 6), channel data id, 64-bit sequence counter, reception timeout. Covers all communication faults of ISO 26262-6 Annex D. |
| **Authentication** | Optional AES-128 CMAC per channel, computed in the HSM, with replay protection that also holds across resets (monotonic epoch in the counter). |
| **Robust against a compromised peer** | Shared memory content is untrusted input: fetched once, bounded, copied, then verified. No lock that a peer could hold. All loops statically bounded. |
| **Fail-silent** | Data is delivered only as "verified"; otherwise an error code and an erased buffer. Internal inconsistencies latch a per-partition FAULT state. |
| **AURIX TC3xx / AUTOSAR Classic** | Port for the AUTOSAR OS (caller identity, access right checks), the HSM through Csm, and the TC3xx timer and memory map. Freshness trip counter in data flash through Fee, built like the SecOC freshness counters. Lower layer interface for the PduR. Events to Dem and IdsM. |
| **Self-supervision** | Configuration rule check at start-up, configuration signature, redundant private state, guard words, MPU read-back (on TC3xx from the registers of the core) and MPU trap test (TC3xx), logical flow signature. |
| **Safe state** | A partition whose memory protection is found deviating stops exchanging data in the same call (configured per partition); its readers see the timeout. On TC3xx a handler for the ProtectionHook answers real violations, and the ECU reaction raises an SMU software alarm, commands the fault signalling protocol and stops the watchdog through the Watchdog Manager. Count and cause of the reactions are kept over a warm reset and, through the NVRAM Manager, over a loss of the supply; after a configured number of starts in a row that ended this way the ECU stays locked in the signalled safe state instead of resetting again, until a diagnostic routine erased the history. |

## Documents

| Document | Content |
|---|---|
| [01 Requirements](docs/01_Requirements.md) | scope, assumed top-level requirements, functional, safety (SSR) and cybersecurity (CSR) requirements |
| [02 Architecture](docs/02_Architecture.md) | design decisions, units, memory layout, protocols with their correctness argument, interfaces |
| [03 Safety concept](docs/03_Safety_Concept.md) | fault model, safety mechanisms, detection times, freedom from interference, FMEA, dependent failures, ISO 26262-6 mapping |
| [04 Cybersecurity concept](docs/04_Cybersecurity_Concept.md) | assets, attacker model, threat scenarios and risk treatment, controls, key management |
| [05 Safety and security manual](docs/05_Safety_and_Security_Manual.md) | assumptions of use, integration steps, port requirements, configuration rules, MISRA deviations |
| [06 Verification report](docs/06_Verification_Report.md) | test results, fault injection, traceability matrix, coverage, static analysis, open work |
| [Test case catalog](reports/ShM_Test_Case_Catalog.xlsx), [review](reports/ShM_Test_Case_Catalog_Review.xlsx) | all 61 test cases with precondition, inputs, expected result, requirements, level; review against 28 confirmation measures |
| [07 TC3xx and AUTOSAR integration](docs/07_TC3xx_AUTOSAR_Integration.md) | port functions, memory map and MPU strategy, MPU read-back, trap test, safe state and ECU reaction (SMU, watchdog, reset limit, history in non-volatile memory with HSM MAC and redundant NvM block, erase routine), trip counter in Fee, HSM jobs, PduR, start-up, assumptions, open items on target |

## Repository layout

```
include/          public API, types, configuration model, port interface
src/              the stack (target independent, C11, MISRA C:2012 oriented)
port/posix/       host simulation port (threads as partitions, software AES-CMAC) - not for targets
port/tc3xx/       port for AURIX TC3xx, AUTOSAR Classic OS and Csm (HSM); ECU reaction (SMU, WdgM, reset limit,
                  history in a redundant NvM block with HSM MAC); diagnostic routine that erases the history
bsw/              ShM_FvM (trip counter in Fee), ShM_PduR (PDU Router adapter)
config/example/   example configuration: 3 partitions, 4 channels
config/example_tc3xx/  the same channels for TC3xx: memory sections, OS and Csm tables, PduR routing,
                  Dem / IdsM callout, start-up sequence, linker fragment. Fails closed: a start
                  without an authentic history record is locked, so a new ECU needs the erase
                  routine once at the end of line (docs/07, chapter 3.9)
tests/            requirement based tests, fault injection, concurrency stress test
tests/autosar_stubs/   AUTOSAR headers and mocks for the host tests of the TC3xx integration
tools/            coverage gate, MISRA screening gate, traceability check, test case catalog
reports/          test case catalog and its review (xlsx)
docs/             design documentation
```

## Build and test (host)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build
```

```bash
ctest --test-dir build --output-on-failure
```

Options: `-DSHM_SANITIZE=ON` (ASan + UBSan), `-DSHM_COVERAGE=ON` (gcov, then
`python3 tools/coverage_gate.py build/CMakeFiles/shm.dir/src`).

Current results: 61 test cases, about 13 800 checks (the TC3xx test cases run with both settings
of the fail-closed option of the example), 99.7 % statement and 99.6 % branch coverage of
the stack (the rest is one defensive check with a written rationale), 100 % statement and branch
coverage of the TC3xx port and the adapters in their host variant, no compiler, sanitizer or
clang-tidy finding. A 32-bit build (`-DCMAKE_C_FLAGS=-m32`, needs `gcc-multilib`) passes the same
tests.

## Using it

```c
#include "ShM.h"
#include "ShM_Lcfg.h"

/* privileged start-up code, before the partitions run */
if (ShM_Init() != SHM_E_OK) { /* do not start, go to safe state */ }

/* writer partition */
(void)ShM_Write(SHM_CH_VEHICLE_STATE, (const uint8_t *)&state, sizeof(state));

/* reader partition */
uint8_t  buffer[SHM_LEN_VEHICLE_STATE];
uint32_t length;

switch (ShM_Read(SHM_CH_VEHICLE_STATE, buffer, sizeof(buffer), &length))
{
    case SHM_E_OK:          /* new, verified value in buffer[0..length) */ break;
    case SHM_E_NO_NEW_DATA: /* keep the previous value                 */ break;
    default:                /* no valid data: substitute / degrade     */ break;
}

/* every partition, cyclically */
ShM_MainFunction();
```

To bring it to a target, implement `include/ShM_Port.h` for your MCU, OS and HSM and follow
[docs/05_Safety_and_Security_Manual.md](docs/05_Safety_and_Security_Manual.md). For AURIX TC3xx with
AUTOSAR Classic the port exists: see
[docs/07_TC3xx_AUTOSAR_Integration.md](docs/07_TC3xx_AUTOSAR_Integration.md).

## Assumptions made for this design

The stack itself is independent of the platform and assumes: a multi-core MCU with lockstep cores, ECC memory, an MPU per core and an HSM (for example
AURIX TC3xx/TC4x, S32K3/S32Z, RH850/U2x, Stellar); an ASIL D OS with memory protection in the style
of AUTOSAR Classic; data exchange inside one MCU only. All of this is isolated behind the port
layer and listed as assumptions of use. The first concrete platform is AURIX TC3xx with an AUTOSAR
Classic OS and the HSM.
