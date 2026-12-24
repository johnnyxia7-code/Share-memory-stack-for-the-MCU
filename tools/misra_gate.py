#!/usr/bin/env python3
"""MISRA C:2012 screening of the ShM product code with cppcheck.

cppcheck is NOT a qualified MISRA checker; this gate is a development aid that
keeps the code base at the documented deviation baseline. The qualified tool
of the project replaces it (docs/05_Safety_and_Security_Manual.md, chapter 6).

The gate fails on any finding whose rule is not in BASELINE or whose count
exceeds the baseline.
"""
import collections
import subprocess
import sys

# rule -> (max findings, justification)
BASELINE = {
    "misra-c2012-11.4": (14, "DEV-01 pointer to uintptr_t in ShM_CfgChk.c (12) and "
                             "ShM_Port_Tc3xx.c (2)"),
    "misra-c2012-11.8": (21, "DEV-03 false positive: no cast, non-const member "
                             "of a const structure"),
    "misra-c2012-2.5": (20, "DEV-04 macros of the public interface, of the memory "
                            "mapping and of the target-only register access, "
                            "unused inside the analysed files"),
    "misra-c2012-20.1": (22, "DEV-05 AUTOSAR memory mapping: #include of "
                             "ShM_MemMap.h between declarations"),
    "misra-c2012-20.5": (11, "DEV-05 AUTOSAR memory mapping: #undef of the "
                             "section keyword in ShM_MemMap.h"),
    "misra-c2012-8.7": (1, "DEV-06 ShM_Tc3xx_TakeEvent is a service for the "
                           "integrator"),
}

# product code: the stack, the TC3xx / AUTOSAR port and adapters and the
# example configuration (analysed against the stub headers of the tests)
SOURCES = ["src", "port/tc3xx", "bsw", "config/example_tc3xx"]
INCLUDES = ["include", "src", "port/tc3xx", "bsw", "config/example",
            "config/example_tc3xx", "tests/autosar_stubs"]


def main() -> int:
    command = ["cppcheck", "--enable=all", "--inconclusive", "--std=c11", "--addon=misra",
               "-DSHM_TC3XX_HOST_TEST", "--suppress=missingIncludeSystem",
               "--suppress=unusedFunction", "--quiet",
               "--template={file}:{line}: {id}: {message}"]
    for include in INCLUDES:
        command += ["-I", include]
    result = subprocess.run(command + SOURCES, capture_output=True, text=True, check=False)
    # the stub headers of the tests are not product code
    findings = [row for row in result.stderr.splitlines()
                if row.strip() and "checkersReport" not in row and ": " in row
                and not row.startswith("tests/")]
    counts = collections.Counter(row.split(": ")[1] for row in findings)

    failed = False
    for rule, count in sorted(counts.items()):
        limit, why = BASELINE.get(rule, (0, "no deviation recorded"))
        status = "ok " if count <= limit else "FAIL"
        failed = failed or count > limit
        print(f"{status} {rule:20s} {count:3d} (baseline {limit:2d})  {why}")
    if failed:
        print("\n".join(findings))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
