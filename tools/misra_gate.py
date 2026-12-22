#!/usr/bin/env python3
"""MISRA C:2012 screening of the ShM stack with cppcheck.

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
    "misra-c2012-11.4": (8, "DEV-01 pointer to uintptr_t in ShM_CfgChk.c"),
    "misra-c2012-11.8": (11, "DEV-03 false positive: no cast, non-const member "
                             "of a const structure"),
    "misra-c2012-2.5": (5, "DEV-04 public API macros unused inside the stack"),
}


def main() -> int:
    result = subprocess.run(
        ["cppcheck", "--enable=all", "--inconclusive", "--std=c11", "--addon=misra",
         "-I", "include", "-I", "src", "--suppress=missingIncludeSystem",
         "--suppress=unusedFunction", "--quiet",
         "--template={file}:{line}: {id}: {message}", "src/"],
        capture_output=True, text=True, check=False)
    findings = [row for row in result.stderr.splitlines()
                if row.strip() and "checkersReport" not in row and ": " in row]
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
