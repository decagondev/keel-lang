#!/usr/bin/env python3
"""HIR-001 over the repository's own Keel: every input that checks without errors (examples,
manual-derived fuzz seeds, regress inputs) lowers to HIR that the validator accepts (KEEL-023
acceptance: the validator runs on every regress test in debug CI). checkdump lowers and validates
every accepted program and exits 3 on a validation problem. Usage: check_hir.py <root> <checkdump>"""
import pathlib, subprocess, sys

root, checkdump = pathlib.Path(sys.argv[1]), sys.argv[2]
inputs = sorted({*root.glob("examples/*.kl"), *root.glob("tests/regress/**/*.kl"),
                 *root.glob("tests/fuzz/parse/corpus/*.kl")})
accepted, problems = 0, []
for f in inputs:
    run = subprocess.run([checkdump, str(f)], capture_output=True, text=True)
    if run.returncode == 3:
        problems.append(f"{f.relative_to(root)}: " + run.stdout.strip().splitlines()[-1])
    elif run.returncode == 0:
        accepted += 1
if accepted < 20:  # a check that sees no accepted programs checks nothing
    problems.append(f"only {accepted} accepted inputs: the check is blind")
print("\n".join(problems) or f"HIR valid for all {accepted} accepted inputs (of {len(inputs)})")
sys.exit(1 if problems else 0)
