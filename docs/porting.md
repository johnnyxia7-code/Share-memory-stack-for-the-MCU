# Porting and integration

## Bringing the stack to an MCU

The static code under `bsw/` does not touch hardware. A target needs four
small ports and a start-up file.

| Port | Interface | What to implement |
|------|-----------|-------------------|
| OS | `bsw/Os/Os_Port.h` | Interrupt lock, scheduler loop, shutdown. `platform/cortex-m/Os_Port_CortexM.c` is ready for any Cortex-M with GCC; configure SysTick for the 1 ms tick in your start-up code. |
| CAN | `bsw/Can/Can_Hw.h` | Controller initialisation, mode changes, transmit, and either polling functions or calls to `Can_Isr_Rx`, `Can_Isr_Tx` and `Can_Isr_BusOff` from your interrupt handlers. |
| Flash | `bsw/Fls/Fls_Hw.h` | Erase a sector, program bytes, read bytes. |
| MCU | `bsw/Mcu/Mcu_Hw.h` | Clock set-up, PLL status, reset reason, software reset. |

The files in `platform/sim` implement the same interfaces for the host and
are a good template. `platform/qemu-mps2` shows the remaining pieces of a
bare-metal target: vector table, reset handler and linker script.

Steps:

1. Cross-compile the stack with your toolchain. For GCC use
   `cmake/toolchain-arm-none-eabi.cmake`, or add the sources under `bsw/` and
   your configuration directory to your own build system.
2. Implement the ports above for your MCU.
3. Call `EcuM_Init()` from `main()` after the C runtime is set up. It does not
   return on a target.
4. Route the timer interrupt to `SysTick_Handler` (or call `Os_Tick()` from
   your own tick interrupt) and the CAN interrupts to the `Can_Isr_` functions.
5. Place the shared-memory region where both cores can access it and give its
   address to the `CddShm` configuration.

The exclusive areas of all modules map to `SchM_EnterCritical` and
`SchM_ExitCritical`, which lock interrupts through the OS port. If an
interrupt lock is too coarse for your system, change the macros of a single
module in `bsw/SchM/SchM_<Module>.h`.

## Creating your own ECU configuration

Copy `examples/demo_ecu` and adapt it. Each module has a `<Module>_Cfg.h`
with compile-time switches and symbolic names, and a `<Module>_PBcfg.c` or
`<Module>_Lcfg.c` with the constant configuration structure that is passed to
`<Module>_Init()`.

| To change | Edit |
|-----------|------|
| Signals, I-PDUs, transmission modes, timeouts | `Com_PBcfg.c`, `Com_Cfg.h` |
| Which PDU goes where, gateways | `PduR_PBcfg.c` |
| CAN identifiers, hardware objects, baud rate | `CanIf_PBcfg.c`, `Can_PBcfg.c` |
| Diagnostic addressing and timing | `CanTp_PBcfg.c`, `Dcm_PBcfg.c` |
| UDS services, data identifiers, routines, security | `Dcm_PBcfg.c` and the callouts in your diagnostic component |
| Events, trouble codes, debouncing, freeze frames | `Dem_PBcfg.c` |
| Non-volatile blocks | `NvM_PBcfg.c`, `Fee_PBcfg.c`, `Fls_PBcfg.c` |
| Data types and transformer chains | `Xfrm_Lcfg.c` (type descriptors, E2E profiles and data IDs) |
| Shared-memory PDUs | `CddShm_PBcfg.c` |
| Tasks, alarms, main function periods | `integration/DemoEcu_Integration.c` |
| Start-up, shutdown and mode rules | BswM rules in `integration/DemoEcu_Integration.c` |
| Ports and runnables of the components | `rte/` |

All times in the configurations are given in calls of the module's main
function, so they depend on the period at which `SchM` calls it.

### Adding a transformed data element

1. Describe the data type with a `SomeIpXf_TypeDescType` table (or define the
   signal group in Com for the COM based transformer).
2. Add a transformer instance for each direction in `Xfrm_Lcfg.c` and, if the
   data is protected, an E2E transformer instance with profile, data ID and
   state machine parameters.
3. Add the PDU to LdCom or Com, to the PduR routing table and to the bus
   interface (`CanIf` or `CddShm`).
4. Add the `Rte_Write` / `Rte_Read` functions to the RTE: call the
   transformers in order when sending and in reverse order when reading, and
   map their results to the RTE return codes as the existing functions do.

## Tests for a new module or configuration

`tests/framework/utest.h` is a header-only test framework without
dependencies. A unit test brings its own configuration directory, and the
build function links only the modules it names:

```cmake
autosar_add_unit_test(NAME test_mymodule
                      SOURCES test_mymodule.c MyModule_PBcfg.c
                      MODULES MyModule Det)
```

The simulation harness in `examples/demo_ecu/sim` (`DemoSim.h`) drives a
complete ECU: it advances time, plays the other CAN nodes, a UDS tester and
the application core, and can simulate power cycles on the same flash
content. `tests/integration/test_demo_ecu.c` shows how to use it.
