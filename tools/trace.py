#!/usr/bin/env python3
"""Traceability check and matrix for ShM.

Reads the requirement ids from docs/01_Requirements.md and the requirement
tags of every test case (RUN("TC-xx", "<ids>", function) in tests/*.c) and

  * fails if a test names an unknown requirement,
  * fails if a requirement has neither a test nor an entry in NON_TEST,
  * fails if the "Verification" column of the specification names a test case
    that does not claim the requirement (and vice versa),
  * prints the matrix as Markdown (used in docs/06_Verification_Report.md).
"""
import glob
import re
import sys

# requirements that are verified by other methods than test
NON_TEST = {
    "FR-003": "inspection, static analysis (no allocation function used)",
    "SSR-015": "analysis and inspection; fault injection on target is open",
}


def main() -> int:
    spec = open("docs/01_Requirements.md", encoding="utf-8").read()
    rows = re.findall(r"^\| ((?:FR|SSR|CSR|IR)-\d{3}) \|(.*)\|$", spec, re.M)
    spec_tests = {rid: set(re.findall(r"TC-\d{2}", row.split("|")[-1])) for rid, row in rows}

    tests = {}
    for path in sorted(glob.glob("tests/*.c")):
        for tc, reqs, func in re.findall(r'RUN\("(TC-\d{2})",\s*"([^"]*)",\s*(\w+)\)',
                                         open(path, encoding="utf-8").read()):
            tests[tc] = (func, set(reqs.split()))

    code_tests = {rid: set() for rid in spec_tests}
    errors = []
    for tc, (func, reqs) in sorted(tests.items()):
        for rid in sorted(reqs):
            if rid not in code_tests:
                errors.append(f"{tc} names unknown requirement {rid}")
            else:
                code_tests[rid].add(tc)

    for rid in spec_tests:
        if not code_tests[rid] and rid not in NON_TEST:
            errors.append(f"{rid} is not verified")
        if code_tests[rid] != spec_tests[rid]:
            errors.append(f"{rid}: specification says {sorted(spec_tests[rid])}, "
                          f"tests say {sorted(code_tests[rid])}")

    print("| Requirement | Test cases | Other methods |")
    print("|---|---|---|")
    for rid in spec_tests:
        print(f"| {rid} | {', '.join(sorted(code_tests[rid])) or '–'} | {NON_TEST.get(rid, '')} |")
    print()
    print("| Test case | Function | Requirements |")
    print("|---|---|---|")
    for tc, (func, reqs) in sorted(tests.items()):
        print(f"| {tc} | `{func}` | {', '.join(sorted(reqs))} |")

    for error in errors:
        print("TRACE ERROR:", error, file=sys.stderr)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
