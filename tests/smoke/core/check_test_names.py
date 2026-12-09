#!/usr/bin/env python3
"""Test names may not contain `;`. CMake splits lists on it, so doctest discovery registers a cut-off
name and a bogus second test, and the ledger cannot refer to either (found three times: KEEL-003,
KEEL-012, KEEL-014). Usage: check_test_names.py <repo-root>"""
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
bad = []
for path in sorted((root / "tests").rglob("*.cpp")):
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        for name in re.findall(r'\b(?:TEST_CASE|SUBCASE|LAW)\(\s*"((?:[^"\\]|\\.)*)"(?:\s*,\s*"((?:[^"\\]|\\.)*)")?', line):
            for part in name:
                if ";" in part:
                    bad.append(f"{path.relative_to(root)}:{n}: test name contains `;`: {part!r}")
print("\n".join(bad) or "test names OK")
sys.exit(1 if bad else 0)
