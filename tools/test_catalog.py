#!/usr/bin/env python3
"""Test case catalog of ShM.

The design information of every test case (objective, preconditions, inputs,
expected results, level, methods, priority) is kept in tests/test_catalog.json.
Identifier, test function, test program and the verified requirements are
taken from the code (RUN("TC-xx", "<ids>", function) in tests/*.c), so the
catalog cannot name another requirement than the test itself.

  python3 tools/test_catalog.py                 check only (used in CI)
  python3 tools/test_catalog.py --xlsx <file>   check and write the workbook

The check fails if a test case in the code has no catalog entry or the other
way round, if an entry is incomplete, or if a requirement of the
specification has neither a test case nor another verification method.
"""
import glob
import importlib.util
import json
import os
import re
import sys

CATALOG = "tests/test_catalog.json"
FIELDS = ("title", "status", "level", "object", "methods", "precondition", "inputs", "expected",
          "priority", "rationale")
LEVELS = ("SW unit", "SW component", "SW integration")
PRIORITIES = ("Must-run", "Should-run", "Nice-to-have")
METHODS = ("requirements-based", "interface", "fault injection", "boundary values",
           "equivalence classes", "error guessing")
# test source -> test programs (CMakeLists.txt)
PROGRAMS = {
    "test_shm.c": "test_shm",
    "test_badcfg.c": "test_badcfg",
    "test_limits.c": "test_limits",
    "test_stress.c": "test_stress",
    "test_tc3xx.c": "test_tc3xx",
    "test_tc3xx_altcfg.c": "test_tc3xx_altcfg1 (TC-35), test_tc3xx_altcfg2 (TC-36)",
}


def non_test_methods():
    """Requirements verified by other methods: one list, kept in trace.py."""
    sys.dont_write_bytecode = True
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "trace.py")
    spec = importlib.util.spec_from_file_location("shm_trace", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.NON_TEST


def load():
    """Returns (item, test cases merged with the code, requirements, errors)."""
    errors = []
    data = json.load(open(CATALOG, encoding="utf-8"))
    entries = {}
    for entry in data["test_cases"]:
        if entry["id"] in entries:
            errors.append(f"{entry['id']} is in the catalog twice")
        entries[entry["id"]] = entry

    code = {}
    for path in sorted(glob.glob("tests/*.c")):
        text = open(path, encoding="utf-8").read()
        for tc, reqs, func in re.findall(r'RUN\("(TC-\d{2})",\s*"([^"]*)",\s*(\w+)\)', text):
            if tc in code:
                errors.append(f"{tc} is registered twice in the tests")
            code[tc] = {"function": func, "file": path, "requirements": sorted(reqs.split()),
                        "program": PROGRAMS.get(os.path.basename(path), "?")}

    for tc in sorted(set(code) - set(entries)):
        errors.append(f"{tc} ({code[tc]['function']}) has no entry in {CATALOG}")
    for tc in sorted(set(entries) - set(code)):
        errors.append(f"{tc} is in {CATALOG} but not in the tests")

    cases = []
    for number, tc in enumerate(sorted(set(code) & set(entries)), 1):
        entry = dict(entries[tc])
        for name in FIELDS:
            if not entry.get(name):
                errors.append(f"{tc}: '{name}' is missing or empty")
        if entry.get("level") not in LEVELS:
            errors.append(f"{tc}: level must be one of {LEVELS}")
        if entry.get("priority") not in PRIORITIES:
            errors.append(f"{tc}: priority must be one of {PRIORITIES}")
        for method in entry.get("methods", []):
            if method not in METHODS:
                errors.append(f"{tc}: unknown method '{method}'")
        if not code[tc]["requirements"]:
            errors.append(f"{tc} verifies no requirement")
        entry.update(code[tc])
        entry["sequence"] = number
        cases.append(entry)

    spec = open("docs/01_Requirements.md", encoding="utf-8").read()
    requirements = {}
    for rid, row in re.findall(r"^\| ((?:FR|SSR|CSR|IR)-\d{3}) \|(.*)\|$", spec, re.M):
        requirements[rid] = row.split("|")[0].strip()
    other = non_test_methods()
    covered = {rid for case in cases for rid in case["requirements"]}
    for rid in sorted(covered - set(requirements)):
        errors.append(f"requirement {rid} named by a test is not in the specification")
    for rid in requirements:
        if rid not in covered and rid not in other:
            errors.append(f"requirement {rid} has no test case and no other method")

    return data["item"], cases, requirements, other, errors


def write_xlsx(path, item, cases, requirements, other):
    from openpyxl import Workbook
    from openpyxl.styles import Alignment, Font, PatternFill
    from openpyxl.utils import get_column_letter

    navy = PatternFill("solid", fgColor="1F3864")
    wrap = Alignment(wrap_text=True, vertical="top")
    wb = Workbook()
    wb.remove(wb.active)

    def sheet(name, headers, rows, widths):
        ws = wb.create_sheet(name)
        for col, (header, width) in enumerate(zip(headers, widths), 1):
            cell = ws.cell(row=1, column=col, value=header)
            cell.font = Font(bold=True, color="FFFFFF")
            cell.fill = navy
            cell.alignment = wrap
            ws.column_dimensions[get_column_letter(col)].width = width
        for row_idx, row in enumerate(rows, 2):
            for col, value in enumerate(row, 1):
                ws.cell(row=row_idx, column=col, value=value).alignment = wrap
        ws.freeze_panes = "B2"
        if rows:
            ws.auto_filter.ref = ws.dimensions
        return ws

    automated = sum(1 for case in cases if case.get("automation", "Automated") == "Automated")
    levels = {level: sum(1 for case in cases if case["level"] == level) for level in LEVELS}

    ws = wb.create_sheet("Title")
    ws.merge_cells("A2:C2")
    ws["A2"] = "Test Case Catalog"
    ws["A2"].font = Font(size=16, bold=True, color="FFFFFF")
    ws["A2"].fill = navy
    ws["A2"].alignment = Alignment(horizontal="center")
    info = [
        ("Project", item["project"]), ("Item", item["name"]), ("Doc ID", item["doc_id"]),
        ("Revision", item["revision"]), ("Integrity level", item["asil"]),
        ("Test cases", len(cases)),
        ("Per level", ", ".join(f"{count} x {level}" for level, count in levels.items())),
        ("Automated", f"{automated} of {len(cases)} (target: 100 %)"),
        ("Requirements", f"{len(requirements)}, of which {len(other)} verified by other methods"),
        ("Test environment", item["environment"]), ("Test tool", item["tool"]),
        ("Pass / fail rule", item["pass_rule"]),
        ("Not covered here", item["not_covered"]),
        ("Source", f"{CATALOG} and the RUN() entries of tests/*.c, written by "
                   "tools/test_catalog.py"),
    ]
    for row, (key, value) in enumerate(info, 5):
        ws.cell(row=row, column=1, value=key).font = Font(bold=True)
        ws.cell(row=row, column=2, value=value).alignment = wrap
    ws.column_dimensions["A"].width = 20
    ws.column_dimensions["B"].width = 110

    sheet("Document Control", ["Revision", "Date", "Change", "Status"],
          [(rev["revision"], rev["date"], rev["change"], rev["status"])
           for rev in item["history"]], [10, 12, 100, 28])

    sheet("Test Case Inventory",
          ["ID", "Title", "Status", "Object under test", "Test function", "Source file",
           "Test program"],
          [(c["id"], c["title"], c["status"], c["object"], c["function"], c["file"], c["program"])
           for c in cases], [8, 60, 10, 50, 34, 28, 34])
    sheet("Preconditions", ["ID", "Title", "Precondition (state and environment set-up)"],
          [(c["id"], c["title"], c["precondition"]) for c in cases], [8, 50, 110])
    sheet("Inputs", ["ID", "Title", "Inputs, stimuli and injected faults", "Derivation methods"],
          [(c["id"], c["title"], c["inputs"], ", ".join(c["methods"])) for c in cases],
          [8, 50, 100, 34])
    sheet("Expected Outputs", ["ID", "Title", "Expected result"],
          [(c["id"], c["title"], c["expected"]) for c in cases], [8, 50, 110])
    sheet("Pass-Fail Criteria", ["ID", "Pass criterion", "Fail criterion", "Tolerance"],
          [(c["id"],
            f"Every check of {c['function']} passes: the program prints '{c['id']}  PASS' and "
            "ends with exit code 0. Checks: " + c["expected"],
            "Any failed check (line 'FAIL' with file and line), a sanitizer report or a crash.",
            "none, exact values") for c in cases], [8, 110, 50, 18])

    forward = [(c["id"], c["title"], ", ".join(c["requirements"])) for c in cases]
    ws = sheet("Requirement Traceability", ["Test case", "Title", "Requirements verified"],
               forward, [14, 60, 60])
    start = len(forward) + 4
    for col, header in enumerate(["Requirement", "Requirement text", "Test cases",
                                  "Other verification method"], 1):
        cell = ws.cell(row=start, column=col, value=header)
        cell.font = Font(bold=True, color="FFFFFF")
        cell.fill = navy
    ws.column_dimensions["D"].width = 50
    for offset, (rid, text) in enumerate(requirements.items(), 1):
        tests = [c["id"] for c in cases if rid in c["requirements"]]
        row = (rid, text, ", ".join(tests) or "-", other.get(rid, ""))
        for col, value in enumerate(row, 1):
            ws.cell(row=start + offset, column=col, value=value).alignment = wrap

    sheet("Test Level Allocation",
          ["ID", "Title", "Test level", "Object under test", "Environment"],
          [(c["id"], c["title"], c["level"], c["object"], item["environment"]) for c in cases],
          [8, 50, 16, 60, 60])
    sheet("Automation Status", ["ID", "Title", "Status", "Tool", "Automated since", "Runs in CI"],
          [(c["id"], c["title"], c.get("automation", "Automated"), item["tool"],
            item["automation_date"], "yes, every push") for c in cases], [8, 50, 12, 70, 16, 16])
    sheet("Execution Priority", ["Sequence", "ID", "Title", "Priority", "Rationale"],
          [(c["sequence"], c["id"], c["title"], c["priority"], c["rationale"]) for c in cases],
          [10, 8, 50, 12, 90])
    sheet("References", ["Document", "Content"], [tuple(ref) for ref in item["references"]],
          [44, 90])

    wb.save(path)


def main() -> int:
    item, cases, requirements, other, errors = load()
    if errors:
        for error in errors:
            print("ERROR:", error, file=sys.stderr)
        return 1
    print(f"{len(cases)} test cases, {len(requirements)} requirements "
          f"({len(other)} verified by other methods): catalog and tests agree")
    if len(sys.argv) == 3 and sys.argv[1] == "--xlsx":
        write_xlsx(sys.argv[2], item, cases, requirements, other)
        print("written:", sys.argv[2])
    elif len(sys.argv) != 1:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
