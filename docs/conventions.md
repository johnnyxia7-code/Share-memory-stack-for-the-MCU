# Coding and integration conventions

These rules apply to every module under `bsw/`. They keep the modules
independently testable and make the stack portable to a new MCU without
touching static code.

## Layout

| Path | Content |
|------|---------|
| `bsw/include/` | Platform, standard and communication stack types |
| `bsw/<Module>/` | Static code of one BSW module (`<Module>.c`, `<Module>.h`, optional `<Module>_Types.h`, `<Module>_Cbk.h`, `<Module>_<User>.h`) |
| `bsw/SchM/SchM_<Module>.h` | Exclusive-area macros of the module |
| `examples/<ecu>/config/` | ECU configuration: `<Module>_Cfg.h`, `<Module>_PBcfg.c` / `<Module>_Lcfg.c` |
| `tests/unit/<Module>/` | Host unit tests with their own small configuration |

No `*_Cfg.h` file lives under `bsw/`. A module is always compiled together
with the configuration directory of the ECU (or of the test) that uses it.

## Configuration

* `<Module>.h` contains API and types and does **not** include `<Module>_Cfg.h`.
  Other modules can therefore include it without knowing the ECU configuration.
* `<Module>_Cfg.h` holds pre-compile switches (`<MODULE>_DEV_ERROR_DETECT`,
  sizing limits such as `<MODULE>_MAX_...`), symbolic handle names
  (`<Module>Conf_<Container>_<Name>`) and the `extern` declaration of the
  configuration root. It is included by `<Module>.c`, by the configuration
  source and by users that need symbolic names.
* Everything else is link-time / post-build data: a `const <Module>_ConfigType`
  structure passed to `<Module>_Init()`. Run-time state is sized by the
  `<MODULE>_MAX_...` limits; `Init` rejects configurations that exceed them.
* Times in configuration structures are expressed in **main-function ticks**
  of the owning module. Configuration files convert from milliseconds with the
  module's `<MODULE>_MS_TO_TICKS()` helper or a literal.
* Calls to a fixed neighbour use its standardised API directly
  (`CanTp` -> `CanIf_Transmit`, `CanTp` -> `PduR_CanTpRxIndication`).
  Calls to a variable upper layer or to application code go through function
  pointers in the configuration (CanIf upper-layer dispatch, Dcm DID callouts,
  Dem callbacks). Optional pointers may be `NULL_PTR`.

## Error handling

* Development errors are reported through `Det_ReportError()` when
  `<MODULE>_DEV_ERROR_DETECT == STD_ON`; the function then returns without
  side effects (`E_NOT_OK` where a return value exists).
* Runtime errors use `Det_ReportRuntimeError()` unconditionally.
* Every module uses the service IDs and error codes of its AUTOSAR SWS.

## Concurrency

* Shared data is protected with
  `SchM_Enter_<Module>_<MODULE>_EXCLUSIVE_AREA_0()` /
  `SchM_Exit_<Module>_<MODULE>_EXCLUSIVE_AREA_0()` from `SchM_<Module>.h`.
  The macros map to the nestable `SchM_EnterCritical()` / `SchM_ExitCritical()`.
* No upper- or lower-layer function is called from inside an exclusive area.
* Main functions are non-reentrant and are called from one task only.

## Language

* ISO C99, no dynamic memory, no recursion, no compiler extensions except the
  shared-memory channel which uses the GCC/Clang atomic builtins.
* Fixed-width AUTOSAR types (`uint8` ... `uint64`, `boolean`) in all interfaces.
* Only `<string.h>` (`memcpy`, `memset`, `memcmp`) from the C library.
* The code builds without warnings under
  `-Wall -Wextra -Wpedantic -Wshadow -Wundef -Wstrict-prototypes -Werror`.

## Tests

Each `tests/unit/<Module>/CMakeLists.txt` registers its executables with

```cmake
autosar_add_unit_test(NAME test_cantp
                      SOURCES test_cantp.c CanTp_PBcfg.c
                      MODULES Det CanTp)
```

Neighbour modules that are not listed under `MODULES` are replaced by stub
functions written in the test source. The test directory is first on the
include path and supplies the `<Module>_Cfg.h` files.

## Types

* `boolean` is the C99 type `_Bool` (an 8 bit unsigned type only for C90
  compilers). Only `TRUE` and `FALSE` may be stored in it; data that arrives
  as a byte is converted with a comparison, never copied into a `boolean`.
* Static code analysis and the accepted deviations from MISRA C:2012 are
  recorded in [misra.md](misra.md).

## Control flow

* A function has one `return` statement, at its end. Its result is collected
  in the local variable `retVal`; `retDone` marks that the result is final
  where the decision falls inside a loop or a `switch`.
* An `if` / `else if` chain ends with an `else`, and every `switch` clause
  ends with `break`.
* A local variable is declared in the innermost block that uses it.
