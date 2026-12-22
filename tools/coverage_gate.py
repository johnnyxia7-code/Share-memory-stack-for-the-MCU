#!/usr/bin/env python3
"""Structural coverage gate for the ShM stack (ISO 26262-6 Table 9).

Runs gcov on one object directory (the stack, the TC3xx port or the adapters;
see .github/workflows/ci.yml) and fails unless every
line and every branch is covered, except the documented defensive code listed
in ALLOWED (docs/06_Verification_Report.md, chapter 4).

Usage: coverage_gate.py <object-dir-with-gcda-files>
"""
import glob
import os
import re
import subprocess
import sys

# (file, source text) of code that can only be reached by a fault inside the
# verification function itself (logical program-flow check, SM-06).
ALLOWED = {
    ("ShM_Proto.c", "ret = SHM_E_FAULT;"),
    ("ShM_Proto.c", "if ((ret == SHM_E_OK) && (flow != SHM_FLOW_EXPECTED))"),
    ("ShM.c", "ShM_Prv_EnterFault(partition, channel);"),
    ("ShM.c", "else if (ret == SHM_E_FAULT)"),
}


def main() -> int:
    objdir = os.path.abspath(sys.argv[1])
    gcda = glob.glob(os.path.join(objdir, "*.gcda"))
    if not gcda:
        print("no .gcda files in", objdir)
        return 2
    subprocess.run(["gcov", "-b", "-c"] + gcda, cwd=objdir, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    lines = missed_lines = branches = missed_branches = 0
    violations = []
    for path in sorted(glob.glob(os.path.join(objdir, "ShM*.gcov"))):
        name = os.path.basename(path)[:-len(".gcov")]
        source = ""
        with open(path, encoding="utf-8") as report:
            for row in report:
                match = re.match(r"\s*([^:]+):\s*(\d+):(.*)", row)
                if match and not row.startswith(("branch", "call", "function")):
                    count, _, source = match.groups()
                    source = source.strip()
                    count = count.strip()
                    if count == "-":
                        continue
                    lines += 1
                    if count in ("#####", "====="):
                        missed_lines += 1
                        if (name, source) not in ALLOWED:
                            violations.append(f"{name}: line not executed: {source}")
                elif row.startswith("branch"):
                    branches += 1
                    if "never executed" in row or re.search(r"taken 0\b", row):
                        missed_branches += 1
                        if (name, source) not in ALLOWED:
                            violations.append(f"{name}: branch not taken: {source}")

    print(f"statement coverage: {lines - missed_lines}/{lines} "
          f"({100.0 * (lines - missed_lines) / lines:.2f} %)")
    print(f"branch coverage   : {branches - missed_branches}/{branches} "
          f"({100.0 * (branches - missed_branches) / branches:.2f} %)")
    for violation in violations:
        print("NOT COVERED:", violation)
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
