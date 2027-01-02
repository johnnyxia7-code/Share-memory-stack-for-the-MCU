# Share-memory-stack-for-the-MCU

An AUTOSAR Classic Platform software stack for microcontrollers, written from
scratch in portable C99. Its focus is the **transformer chain** (SOME/IP
transformer, COM based transformer, E2E transformer) and everything a
transformer needs around it to be useful on an ECU: the **communication
stack**, the **diagnostic stack**, the **memory stack**, the system services,
an **RTE**, and a lock-free **shared-memory channel** that connects the stack
to a second core or processor.

The module APIs follow the AUTOSAR R22-11 specifications. The stack has no
dynamic memory allocation and no dependency beyond a C99 compiler and
`<string.h>`. Everything runs on a PC (simulated CAN, flash and MCU) and as
firmware on an emulated Cortex-M4.

> This is an independent implementation for development, learning and
> prototyping. It is not a certified or qualified product, it has not been
> run through the AUTOSAR acceptance tests, and it contains no AUTOSAR
> specification text. Commercial exploitation of the AUTOSAR standards
> requires an AUTOSAR partnership.

## Architecture

```
 +------------------------------------------------------------------------+
 |  Application software components (examples/demo_ecu/swc)               |
 +------------------------------------------------------------------------+
 |  RTE   sender/receiver, client/server, runnables, transformer chains   |
 +---------------------+-----------------+----------------+---------------+
 |  Transformers       |  Diagnostics    |  Memory        |  System       |
 |  SomeIpXf  ComXf    |  Dcm            |  NvM           |  EcuM  BswM   |
 |  E2EXf (E2E, Crc)   |  Dem   FiM      |  MemIf         |  ComM  SchM   |
 +---------------------+  Det            |  Fee           |  Os           |
 |  Com       LdCom    |                 |                |               |
 +---------------------+-----------------+                |  Nm   CanNm   |
 |  PduR  (routing, gateway, transport protocol routing)  |  CanSM        |
 +--------------+-------------+-----------+               |               |
 |  CanTp       |   CanIf     |  CddShm   |               |               |
 +--------------+-------------+-----------+----------------+--------------+
 |  Can driver                | ShmChannel|  Fls driver   |  Mcu          |
 +----------------------------+-----------+---------------+---------------+
 |  Hardware ports: Can_Hw, Fls_Hw, Mcu_Hw, Os_Port (platform/)           |
 +------------------------------------------------------------------------+
```

A transformer chain is executed by the RTE. Sending a value serialises it and
protects it; reading it checks and deserialises it:

```
 Rte_Write ─► SomeIpXf / ComXf ─► E2EXf ─► Com / LdCom ─► PduR ─► CanIf / CddShm
 Rte_Read  ◄─ SomeIpXf / ComXf ◄─ E2EXf ◄─ Com / LdCom ◄─ PduR ◄─ CanIf / CddShm
```

More detail: [docs/architecture.md](docs/architecture.md).

## Modules

| Area | Module | Implemented |
|------|--------|-------------|
| Transformer | `SomeIpXf` | Table-driven SOME/IP serializer (basic types, structs, fixed and variable arrays, strings, length fields, alignment, both byte orders), 8-byte header, sender/receiver and client/server with session handling and autonomous error responses |
| | `ComXf` | Signal-group (array representation) transformer on top of Com |
| | `E2EXf` | E2E transformer, in-place and out-of-place, with the E2E state machine |
| | `E2E`, `Crc` | E2E profiles 1, 2, 4, 5, 6, 7, 11, 22 and state machine; CRC8, CRC8H2F, CRC16, CRC16ARC, CRC32, CRC32P4, CRC64 |
| Communication | `Com` | Signals and signal groups (shadow buffer or array access), transmission modes with filters, minimum delay, update bits, deadline monitoring, I-PDU groups, signal gateway |
| | `LdCom` | Large-data COM, interface and transport protocol API |
| | `PduR` | Table-driven routing between any modules, multicast, FIFO gateway, transport protocol routing |
| | `CanIf`, `Can` | CAN interface and hardware-independent driver (classic CAN and CAN FD) |
| | `CanTp` | ISO 15765-2 segmentation for classic CAN and CAN FD |
| | `ComM`, `CanSM`, `Nm`, `CanNm` | Communication manager, CAN state manager with bus-off recovery, network management |
| | `CddShm`, `ShmChannel` | Lock-free single-producer/single-consumer ring channel in shared memory, attached to PduR as a complex driver |
| Diagnostics | `Dcm` | UDS services 0x10, 0x11, 0x14, 0x19, 0x22, 0x27, 0x28, 0x2E, 0x31, 0x3E, 0x85 with session, security and timing handling |
| | `Dem`, `FiM` | Event debouncing, UDS status byte, event memory with freeze frames and extended data, aging, indicators; function inhibition |
| | `Det` | Development, runtime and transient error tracing |
| Memory | `NvM` | Native, redundant and dataset blocks, CRC, ROM defaults, write protection, ReadAll / WriteAll, immediate priority |
| | `MemIf`, `Fee`, `Fls` | Memory abstraction, log-structured flash EEPROM emulation that survives power loss, flash driver |
| System | `Os` | OSEK-style cooperative kernel: run-to-completion tasks, alarms, events, resources |
| | `EcuM`, `BswM`, `SchM`, `Mcu` | Start-up and shutdown sequencing, mode arbitration rules, exclusive areas, MCU driver |
| RTE | `Rte` | Hand-written RTE in generator style for the demo ECU |

29 modules, about 29,500 lines of static code under `bsw/`.

## Quick start

Requirements: CMake 3.16 or newer, Ninja or Make, GCC or Clang.

```bash
cmake -S . -B build -G Ninja
```

```bash
cmake --build build
```

```bash
ctest --test-dir build
```

```bash
./build/examples/demo_ecu/demo_ecu
```

The last command runs the demo ECU against a simulated CAN bus, a UDS tester
and an application core on the shared-memory channel. It prints each step and
returns 0 when all of them behaved as expected:

```
3. Transformer chains: TorqueRequest (Com -> E2EXf -> ComXf) in, VehicleStatus (SomeIpXf -> E2EXf -> LdCom) out
    VehicleStatus: t=1000 ms, speed 50.10 km/h, torque 120 Nm (limit 300), E2E state 0x00, enabled 1, 4 samples
    [ ok ] requested torque is applied
...
5. Diagnostics over ISO-TP (CanTp, Dcm) with security access and a non-volatile write
    ReadDataByIdentifier 0xF190 (VIN, segmented response)
      request : 22 F1 90
      response: 62 F1 90 44 45 4D 4F 45 43 55 30 30 30 30 30 30 30 30 30 31
```

Useful build options:

| Option | Effect |
|--------|--------|
| `-DAUTOSAR_SANITIZE=ON` | Build the host tests with AddressSanitizer and UBSan |
| `-DAUTOSAR_UNIT_TEST_DIRS="Com;PduR"` | Build only the unit tests of the named modules |
| `-DAUTOSAR_WERROR=OFF` | Do not treat warnings as errors |

### Running on an emulated Cortex-M4

With `arm-none-eabi-gcc` and `qemu-system-arm` installed, the same demo runs
as firmware. The OS tick then comes from the SysTick interrupt through the
Cortex-M kernel port.

```bash
cmake -S . -B build-arm -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-arm-none-eabi.cmake -DCMAKE_BUILD_TYPE=Release -DAUTOSAR_BOARD=qemu-mps2
```

```bash
cmake --build build-arm
```

```bash
qemu-system-arm -M mps2-an386 -nographic -semihosting -icount shift=5 -kernel build-arm/examples/demo_ecu/demo_ecu.elf
```

Without `-DAUTOSAR_BOARD` the cross build produces the static library
`libdemo_ecu_bsw.a` for your own board project.

## The demo ECU

`examples/demo_ecu` configures every module and adds three software
components:

| Data | Path |
|------|------|
| `WheelSpeeds` (CAN 0x101, 10 ms) | SwcSensor → RTE → ComXf → E2EXf (profile 5) → Com → PduR → CanIf → Can |
| `TorqueRequest` (CAN 0x200) | Can → CanIf → PduR → Com → E2EXf (profile 5) → ComXf → RTE → SwcController, with timeout supervision |
| `VehicleStatus` (shared memory, 100 ms) | SwcController → RTE → SomeIpXf → E2EXf (profile 4) → LdCom → PduR → CddShm |
| `DriverCommand` (shared memory) | CddShm → PduR → LdCom → E2EXf (profile 4) → SomeIpXf → RTE → SwcController |
| `CalibrationService.SetTorqueLimit` | Client/server over SOME/IP on the shared-memory channel, value stored in an NvM block |
| `BodyStatus` (CAN 0x201) | Received by Com and routed by the PduR gateway to the shared-memory channel |
| UDS (CAN 0x7E0 / 0x7DF / 0x7E8) | CanTp → PduR → Dcm → SwcDiag, Dem and NvM |
| Network management (CAN 0x521) | ComM → Nm → CanNm, CanSM for the controller modes |

Failed E2E checks and timeouts of the torque request become Dem events, a
diagnostic trouble code is stored, and the FiM inhibits the torque function
until the signal has recovered.

## Repository layout

| Path | Content |
|------|---------|
| `bsw/` | Static code of the modules, one directory each; `bsw/include` holds the standard types |
| `platform/sim` | Simulated CAN controller, flash device, MCU and OS port for the host |
| `platform/cortex-m` | Kernel port for ARM Cortex-M |
| `platform/qemu-mps2` | Start-up code and linker script for QEMU's Cortex-M4 board model |
| `examples/demo_ecu` | Configuration of all modules, RTE, software components, simulation harness |
| `tests/unit` | Unit tests per module, each with its own small configuration |
| `tests/integration` | Tests of the complete demo ECU |
| `docs/` | [Architecture](docs/architecture.md), [porting and integration](docs/porting.md), [conventions](docs/conventions.md), [MISRA status](docs/misra.md) |

## Verification status

| Check | Result |
|-------|--------|
| Host tests, GCC 13, `-Wall -Wextra -Wpedantic -Wshadow -Werror` | 38 test programs, 453 test cases, about 35,900 checks, all pass |
| The same tests with AddressSanitizer and UBSan | all pass |
| The same tests with Clang 18, release build | all pass |
| Cross build for Cortex-M4 with `arm-none-eabi-gcc` 13, `-Werror` | builds without warnings |
| Demo as firmware on QEMU `mps2-an386` (Cortex-M4, SysTick driven) | all 18 steps pass, output identical to the host run |
| MISRA C:2012 check with cppcheck 2.13 (covers part of the rules) | no open finding for mandatory or required rules apart from the documented deviations, see [docs/misra.md](docs/misra.md) |

Not verified: operation on real hardware, real CAN controllers and flash
devices, timing under interrupt load, and conformance against the AUTOSAR
acceptance tests.

## Limitations

* The OS is cooperative: tasks run to completion and are not preempted by
  other tasks. Only interrupts preempt. There are no schedule tables, no
  memory or timing protection, and no multi-core OS.
* The RTE is written by hand for the demo ECU. There is no generator and no
  ARXML import; a new ECU needs its own `Rte.c` and configuration files.
* Only CAN and the shared-memory channel are available as buses. There is no
  Ethernet stack (SoAd, TcpIp, Sd, DoIP), no LIN and no FlexRay. SOME/IP
  messages are carried over the shared-memory channel or CAN TP.
* Not included: SecOC and the crypto stack, IpduM, Xcp, Dlt, WdgM, J1939,
  partial networking, CAN transceiver driver, Ea/Eep.
* Module-specific omissions are listed at the top of each module header, for
  example: SomeIpXf has no unions or TLV-encoded members, Com has no dynamic
  length signals, the EcuM has no sleep targets, the Dcm implements the eleven
  services listed above and processes one request at a time.
* The security access of the demo (`examples/demo_ecu/swc/SwcDiag.c`) is a
  placeholder: the key is the seed XOR a constant, and the seed comes from a
  simple generator stirred with sensor readings and timing. A real ECU needs a
  true random number source behind `IoHwAb_GetEntropy` and a cryptographic key
  algorithm.
* The hardware ports in this repository are simulations. A real MCU needs its
  own `Can_Hw`, `Fls_Hw` and `Mcu_Hw` implementations, see
  [docs/porting.md](docs/porting.md).
