#!/usr/bin/env python3
"""The repo is fmt-clean (KEEL-100): the Keel code meant to be read, std/, examples/, tests/run/,
tests/proofs/must_pass/, keelc/src/ (KEEL-111) and every tested manual example (keel-fmt(1)), is as keel fmt lays it out.
The regress and must_fail corpora are left as written: many are malformed on purpose, and their
pinned positions would move.

usage: check_repo_fmt.py <keel> <repo root>
"""
import pathlib
import re
import subprocess
import sys
import tempfile

keel, root = sys.argv[1], pathlib.Path(sys.argv[2])
dirs = [root / d for d in ("std", "examples", "tests/run", "tests/proofs/must_pass", "keelc/src")]
status = 0
r = subprocess.run([keel, "fmt", "--check", *map(str, dirs)], capture_output=True, text=True)
if r.returncode != 0:
    print("not fmt-clean (run `keel fmt` on them):\n" + r.stdout + r.stderr)
    status = 1

# Each tested example in the manual (`<!-- test: check|run ... -->`; `fail` ones have errors).
example = re.compile(r"<!-- test: (check|run)[^\n]*-->\n```keel\n(.*?)```", re.S)
with tempfile.TemporaryDirectory() as tmp:
    files = []
    for page in sorted((root / "manual").glob("*.md")):
        for n, m in enumerate(example.finditer(page.read_text()), 1):
            f = pathlib.Path(tmp) / f"{page.stem}-{n}.kl"
            f.write_text(m.group(2))
            files.append(f)
    r = subprocess.run([keel, "fmt", "--check", *map(str, files)], capture_output=True,
                       text=True)
    if r.returncode != 0:
        print("manual examples not fmt-clean (page-number of the example on that page):\n" +
              r.stdout + r.stderr)
        status = 1
    else:
        print(f"fmt-clean: {', '.join(d.name for d in dirs)} and {len(files)} manual examples")
sys.exit(status)
