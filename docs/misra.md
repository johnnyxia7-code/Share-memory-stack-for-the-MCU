# MISRA C:2012 status

This document records how the code was checked against MISRA C:2012
(including the amendments up to Amendment 3 of 2022), what was found, and
which rules are deliberately not followed.

It is not a compliance statement. The check was done with an open-source
tool that implements only part of the rules. A compliance claim needs a
qualified MISRA checker and a review of the deviations below by the project.

## Scope and method

| Item | Value |
|------|-------|
| Code in scope | `bsw/`, `platform/cortex-m/`, and the configuration, RTE, components and integration code under `examples/demo_ecu/` |
| Not assessed | `tests/`, `platform/sim/`, `platform/qemu-mps2/`, `examples/demo_ecu/sim/` (test and simulation support). This code follows the same single-exit style, but it uses `<stdio.h>` and was not checked rule by rule |
| Tool | cppcheck 2.13 with its MISRA add-on, about 134 rule checks |
| Supplements | GCC 13 with `-Wconversion -Wsign-conversion -Wcast-qual -Wswitch-default -Wmissing-prototypes`, clang-tidy 18 (`misc-no-recursion`, declaration/definition parameter names, braces, switch coverage), and scripts for Rule 5.1 and Rule 16.3 |
| Configuration analysed | the demo ECU configuration, 32-bit data model (`--platform=unix32`) |

To repeat the tool run, configure a build without the tests, so that the
compilation database holds the demo ECU only:

```bash
cmake -S . -B build-misra -G Ninja -DAUTOSAR_BUILD_TESTS=OFF
```

```bash
mkdir -p build-misra/cppcheck
```

```bash
cppcheck --project=build-misra/compile_commands.json --addon=misra --enable=style,warning,portability --std=c99 --platform=unix32 --suppress=missingIncludeSystem --suppress=unusedFunction --cppcheck-build-dir=build-misra/cppcheck --quiet
```

Without `--cppcheck-build-dir` the tool leaves `.ctu-info` files next to the
sources.

## Result

The tool reports no finding for a mandatory rule, and no finding for a
required or advisory rule in the code in scope apart from the deviations and
false positives listed below.

Findings for required rules that were fixed:

| Rule | Subject | Fix |
|------|---------|-----|
| 5.1 | External identifiers distinct in 31 characters | Two RTE functions renamed; a script confirms that no two external names share their first 31 characters |
| 8.4 | Declaration visible at the definition | Task functions are declared in the OS configuration header |
| 9.3, 9.5 | Array initialisation | Explicit array sizes where designated initialisers are used |
| 10.3, 10.4, 10.6, 10.7, 10.8 | Essential types | Operands converted before the operation instead of casting the result |
| 11.6 | Pointer / integer conversion | The NvM keeps the `const` source of a write request in its own field |
| 14.3 | Invariant condition | A run-time comparison in the Dcm that was redundant became a compile-time check |
| 14.4 | Boolean conditions | `boolean` is the C99 type `_Bool`; `TRUE` and `FALSE` are Boolean expressions |
| 16.3 | Switch clauses | Every clause ends with `break` |
| 17.2 | Recursion | The SOME/IP serializer and deserializer walk the data types with an explicit stack |
| 21.15 | `memcpy` argument types | Objects are copied through pointers to `uint8` |

Findings for advisory rules that were fixed:

| Rule | Subject | Fix |
|------|---------|-----|
| 15.5 | Single point of exit | All 561 functions that returned early now assign a result and return once (see below) |
| 11.5 | Conversion from `void*` | The E2E transformer reaches the configuration and state objects of a profile through typed pointers (`E2EXf_P01Type` ... `E2EXf_P22Type`); 54 conversions are gone |
| 8.9 | Objects used by one function | Tables and buffers are defined in the function that uses them |
| 8.11 | Size of an external array | The MemIf device table is declared with its size in the configuration header |
| 8.13 | Pointers to `const` | Four local pointers that only read are `const` |
| 13.3 | Increment with other side effects | Increments are statements of their own |
| 15.4 | One `break` per loop | Two loops leave through their condition |
| 17.8 | Modified parameters | Parameters are copied to a local variable before they are changed |
| 18.4 | Pointer arithmetic | Array indexing is used in the shared-memory channel |
| Dir 4.3 | Assembly language | The instructions of the Cortex-M port are in functions of their own |

### How the single exit is written

A function that can end in several ways has a local variable `retVal` for its
result and one `return retVal;` at its end. Checks at the start of a function
form an `if` / `else if` chain whose last `else` holds the normal path.

Where the original code returned from inside a loop or a `switch`, the flag
`retDone` is set together with `retVal`. The loop condition tests the flag
first, so the original condition is not evaluated again, and the code behind
the loop or `switch` is enclosed in `if (retDone == FALSE)`.

The conversion was done with a script and checked with the complete test
suite under AddressSanitizer and UBSan, with Clang, and on the emulated
Cortex-M4.

Local variables are declared in the innermost block that uses them. This is
not a MISRA rule; it follows the scope hints of cppcheck, of which none is
left for the stack, the demo, the simulation code and the tests.

## Deviations

These rules are not followed. Each entry names the reason and what limits
the risk.

| No. | Rule | Category | Where | Reason | Risk control |
|-----|------|----------|-------|--------|--------------|
| D1 | 11.5 conversion from `void*` | Advisory | `Com.c` (20), `ShmChannel.c` (3), `ComXf.c` (2), `SomeIpXf.c` (2), `NvM.c` (1), 28 places | The AUTOSAR interfaces of Com and NvM pass data as `void*`, the transformers receive their data element through a generic pointer, and the shared-memory region is raw memory | Each conversion is at the place where the type of the data is known from the configuration or from the layout of the region |
| D2 | 20.7 macro parameters in parentheses | Required | `Compiler.h` (8 macros), `SomeIpXf.h` (1 macro) | The parameters are type names or structure member names, which cannot be put in parentheses | The macros are only used in declarations, `sizeof` and `offsetof` |
| D3 | 20.10 `#` and `##` operators | Advisory | `Os.h`, 4 macros | The macros build the names of task and alarm callback functions from the names the OSEK API uses; a task name is also the macro of its identifier, so it cannot be used as the function name directly | One fixed pattern, no nesting |
| D4 | 1.2 language extensions | Advisory | `ShmChannel.c` (atomic built-ins), `Compiler.h` (attributes), `Os_Port_CortexM.c` (inline assembly) | Memory ordering between two cores and the interrupt lock cannot be expressed in standard C99 | Each use is behind a macro or in a function of its own in a port file; `ShmChannel.c` has a fallback for other compilers |

## Tool results that are not violations

| Rule | Count | Assessment |
|------|-------|------------|
| 11.8 cast removes `const` | 57 | False positives: the tool flags access to a non-`const` pointer member of a `const` structure, mostly in `E2EXf.c` and `Com.c`. GCC `-Wcast-qual` reports none |
| 20.9 undefined identifier in `#if` | 1 | `UINTPTR_MAX` comes from `<stdint.h>`, which the tool does not read |
| 14.3 invariant condition | 3 places | State variables that are read again after a function call or inside a critical section, in `CanSM.c`, `ComM.c` and `CanTp.c` |
| 8.9 object used by one function | 6 | Transformer configurations in `Xfrm_Lcfg.c` that are also referenced from the configuration tables of their module |

## Not covered

* The MISRA directives, apart from the items named above.
* Rules that need whole-program or data-flow analysis beyond what the tool
  does, for example unreachable code, dead code and undefined behaviour.
* The rules added by Amendment 3. They mainly concern C11 and C18 language features;
  the code is built as C99 with `-Wpedantic`, and the tool has no checks for
  them.
* Other configurations than the demo ECU. Code that is excluded by
  configuration switches was not analysed.
