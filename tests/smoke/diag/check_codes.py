#!/usr/bin/env python3
"""DIAG-003: the code table in keel/diag.h and manual/keel-errors.7.md list the same codes, with the
same titles, and W codes default to warning while all others default to error.
Usage: keel_diag_fixture codes | check_codes.py <repo-root>"""
import re, sys

manual = open(f"{sys.argv[1]}/manual/keel-errors.7.md", encoding="utf-8").read()
documented = dict(re.findall(r"^### ([A-Z][0-9]{4}): (.+)$", manual, re.M))
table = {}
for line in sys.stdin.read().splitlines():
    code, severity, title = line.split("\t")
    table[code] = title
    want = "warning" if code.startswith("W") else "error"
    assert severity == want, f"{code}: default severity {severity}, expected {want}"
missing_in_manual = sorted(set(table) - set(documented))
missing_in_table = sorted(set(documented) - set(table))
wrong_titles = sorted(c for c in set(table) & set(documented) if table[c] != documented[c])
problems = []
if missing_in_manual: problems.append(f"in diag.h but not keel-errors(7): {missing_in_manual}")
if missing_in_table: problems.append(f"in keel-errors(7) but not diag.h: {missing_in_table}")
for c in wrong_titles: problems.append(f"{c}: diag.h says {table[c]!r}, manual says {documented[c]!r}")
print("\n".join(problems) or f"code table matches keel-errors(7): {len(table)} codes")
sys.exit(1 if problems else 0)
