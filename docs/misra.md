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
| Out of scope | `tests/`, `platform/sim/`, `platform/qemu-mps2/`, `examples/demo_ecu/sim/` (test and simulation support) |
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

The tool reports no finding for a mandatory rule.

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

## Deviations

These rules are not followed. Each entry names the reason and what limits
the risk.

| No. | Rule | Category | Where | Reason | Risk control |
|-----|------|----------|-------|--------|--------------|
| D1 | 15.5 single point of exit | Advisory | All modules, about 1,250 places | Parameter and state checks return early, as the AUTOSAR specifications describe the error handling | Functions are short; every early return is a rejected request without side effects |
| D2 | 11.5 conversion from `void*` | Advisory | `E2EXf.c`, `Com.c`, `ComXf.c`, `SomeIpXf.c`, `ShmChannel.c`, `NvM.c`, about 80 places | Configuration structures and the NvM interface carry pointers to data of a type that is selected by a field of the same structure | The type selector and the pointer are set together in the configuration |
| D3 | 20.7 macro parameters in parentheses | Required | `Compiler.h` (8 macros), `SomeIpXf.h` (1 macro) | The parameters are type names or structure member names, which cannot be put in parentheses | The macros are only used in declarations, `sizeof` and `offsetof` |
| D4 | 20.10 `#` and `##` operators | Advisory | `Os.h`, 4 macros | The macros build the names of task and alarm callback functions from the names the OSEK API uses | One fixed pattern, no nesting |
| D5 | 1.2 language extensions, Dir 4.3 assembly | Advisory / Required | `ShmChannel.c` (atomic built-ins), `Compiler.h` (attributes), `Os_Port_CortexM.c` (inline assembly) | Memory ordering between two cores and the interrupt lock cannot be expressed in standard C99 | Each use is behind a macro or in a port file; `ShmChannel.c` has a fallback for other compilers |
| D6 | 8.9, 8.11, 13.3, 15.4, 17.8, 18.4 | Advisory | About 40 places in total | Constant tables at file scope, post-increment in an index expression, loops with two exits, modified parameters, pointer addition in the ring buffer | Accepted as they are |

## Tool results that are not violations

| Rule | Count | Assessment |
|------|-------|------------|
| 11.8 cast removes `const` | 33 | False positives: the tool flags access to a non-`const` pointer member of a `const` structure. GCC `-Wcast-qual` reports none |
| 20.9 undefined identifier in `#if` | 1 | `UINTPTR_MAX` comes from `<stdint.h>`, which the tool does not read |
| 14.3 invariant condition | 3 places | State variables that are read again after a function call or inside a critical section, in `CanSM.c`, `ComM.c` and `CanTp.c` |

## Not covered

* The MISRA directives, apart from the items named above.
* Rules that need whole-program or data-flow analysis beyond what the tool
  does, for example unreachable code, dead code and undefined behaviour.
* The rules added by Amendment 3. They mainly concern C11 and C18 language features;
  the code is built as C99 with `-Wpedantic`, and the tool has no checks for
  them.
* Other configurations than the demo ECU. Code that is excluded by
  configuration switches was not analysed.
