# ShM – Shared Memory Manager for multi-core automotive MCUs

ShM is a design and reference implementation of a shared-memory communication stack between the
partitions (cores / OS-Applications) of one microcontroller. It is designed for use up to
**ASIL D (ISO 26262)** and for the cybersecurity requirements of **ISO/SAE 21434** (target CAL 4),
as a Safety Element out of Context.

> **Status: reference design, verified on a host PC only.** The repository contains the technical
> design, the code and host test evidence. It is not a certified product. Target verification,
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
| **Self-supervision** | Configuration rule check at start-up, configuration signature, redundant private state, guard words, MPU read-back, logical flow signature. |

## Documents

| Document | Content |
|---|---|
| [01 Requirements](docs/01_Requirements.md) | scope, assumed top-level requirements, functional, safety (SSR) and cybersecurity (CSR) requirements |
| [02 Architecture](docs/02_Architecture.md) | design decisions, units, memory layout, protocols with their correctness argument, interfaces |
| [03 Safety concept](docs/03_Safety_Concept.md) | fault model, safety mechanisms, detection times, freedom from interference, FMEA, dependent failures, ISO 26262-6 mapping |
| [04 Cybersecurity concept](docs/04_Cybersecurity_Concept.md) | assets, attacker model, threat scenarios and risk treatment, controls, key management |
| [05 Safety and security manual](docs/05_Safety_and_Security_Manual.md) | assumptions of use, integration steps, port requirements, configuration rules, MISRA deviations |
| [06 Verification report](docs/06_Verification_Report.md) | test results, fault injection, traceability matrix, coverage, static analysis, open work |

## Repository layout

```
include/          public API, types, configuration model, port interface
src/              the stack (target independent, C11, MISRA C:2012 oriented)
port/posix/       host simulation port (threads as partitions, software AES-CMAC) - not for targets
config/example/   example configuration: 3 partitions, 4 channels
tests/            requirement based tests, fault injection, concurrency stress test
tools/            coverage gate, MISRA screening gate, traceability check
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

Current results: 23 test cases, about 4750 checks, 99.7 % statement and 99.6 % branch coverage of
the stack (the rest is one defensive check with a written rationale), no compiler, sanitizer or
clang-tidy finding.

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
[docs/05_Safety_and_Security_Manual.md](docs/05_Safety_and_Security_Manual.md).

## Assumptions made for this design

The request did not name a microcontroller, an operating system or an item. The design therefore
assumes: a multi-core MCU with lockstep cores, ECC memory, an MPU per core and an HSM (for example
AURIX TC3xx/TC4x, S32K3/S32Z, RH850/U2x, Stellar); an ASIL D OS with memory protection in the style
of AUTOSAR Classic; data exchange inside one MCU only. All of this is isolated behind the port
layer and listed as assumptions of use.
