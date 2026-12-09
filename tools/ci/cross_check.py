#!/usr/bin/env python3
"""The nightly solver check (KEEL-043, keel-prove(1) STABILITY and CROSS-CHECKING).

Proves std (all of it, through a program that imports every module), the examples and the proof
corpus with `keel prove --stability N --cross cvc5 --no-cache`, and fails on:

  - any W0100 (a flaky proof: its verdict changed with the solver seed);
  - any internal compiler error (exit 3), which is how a disagreement between z3 and cvc5 ends;
  - an exit status other than the corpus expects (must_pass 0, must_fail 1).

It prints one line per input and a total of the cross-check summaries. Usage:

  tools/ci/cross_check.py --keel build/release/bin/keel [--seeds 5] [--cross cvc5] [--jobs N]
"""
import argparse
import concurrent.futures
import glob
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SUMMARY = re.compile(
    r"cross-checked (\d+) obligations? with (\S+ \S+): (\d+) agree, (\d+) undecided by \S+, "
    r"(\d+) undecided by \S+")

# The examples that do not prove, and why (tests/proofs/examples.ktest says the same).
EXPECTED_TO_FAIL = {
    "overflow_bug.kl": "the overflow keel-proving(7) shows",
}


def inputs(std_program):
    """(name, path, directory to run in, expected exit status) for every input."""
    out = [("std", std_program, ROOT, 0)]
    for f in sorted(glob.glob(os.path.join(ROOT, "examples", "*.kl"))):
        expect = 1 if os.path.basename(f) in EXPECTED_TO_FAIL else 0
        out.append((os.path.relpath(f, ROOT), f, ROOT, expect))
    for toml in sorted(glob.glob(os.path.join(ROOT, "examples", "**", "keel.toml"),
                              recursive=True)):
        d = os.path.dirname(toml)
        out.append((os.path.relpath(d, ROOT) + "/", None, d, 0))
    for kind, expect in (("must_pass", 0), ("must_fail", 1)):
        for f in sorted(glob.glob(os.path.join(ROOT, "tests", "proofs", kind, "*.kl"))):
            out.append((os.path.relpath(f, ROOT), f, ROOT, expect))
    return out


def run(keel, args, item):
    name, path, cwd, expect = item
    cmd = [keel, "prove", "--color=never", f"--stability={args.seeds}", f"--cross={args.cross}",
           "--no-cache"]
    if path:
        cmd.append(path)
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, timeout=args.timeout)
    problems = []
    flaky = p.stdout.count("warning[W0100]")
    if flaky:
        problems.append(f"{flaky} flaky (W0100)")
    if p.returncode == 3:
        problems.append("internal compiler error (a disagreement?)")
    elif p.returncode != expect:
        problems.append(f"exit {p.returncode}, expected {expect}")
    m = SUMMARY.search(p.stderr)
    if not m and p.returncode != 3:
        problems.append("no cross-check summary")
    counts = tuple(int(m.group(i)) for i in (1, 3, 4, 5)) if m else (0, 0, 0, 0)
    detail = (p.stdout + p.stderr) if problems else ""
    return name, counts, problems, detail, (m.group(2) if m else "")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--keel", default=os.path.join(ROOT, "build", "release", "bin", "keel"))
    ap.add_argument("--seeds", type=int, default=5)
    ap.add_argument("--cross", default="cvc5")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) // 2))
    ap.add_argument("--timeout", type=int, default=1800, help="seconds per input")
    args = ap.parse_args()
    keel = os.path.abspath(args.keel)

    with tempfile.TemporaryDirectory() as tmp:
        std_program = os.path.join(tmp, "all_std.kl")
        modules = sorted(os.path.splitext(os.path.basename(f))[0]
                         for f in glob.glob(os.path.join(ROOT, "std", "*.kl")))
        with open(std_program, "w", encoding="utf-8") as f:
            for m in modules:
                if m not in ("option", "result"):  # the prelude: in every program already
                    f.write(f"use std.{m}\n")
            f.write("fn main() {}\n")
        items = inputs(std_program)
        totals = [0, 0, 0, 0]
        failed = []
        solver = ""
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            for name, counts, problems, detail, who in pool.map(lambda i: run(keel, args, i),
                                                               items):
                solver = solver or who
                totals = [a + b for a, b in zip(totals, counts)]
                status = "; ".join(problems) if problems else "ok"
                print(f"{name}: {counts[0]} checked, {counts[1]} agree, {counts[2]} undecided "
                      f"by {args.cross}, {counts[3]} undecided by keel's solver: {status}")
                if problems:
                    failed.append((name, detail))
    print(f"\ncross_check: {len(items)} inputs, {totals[0]} obligations cross-checked with "
          f"{solver or args.cross} under {args.seeds + 1} seeds: {totals[1]} agree, {totals[2]} "
          f"undecided by {args.cross}, {totals[3]} undecided by keel's solver")
    for name, detail in failed:
        print(f"\n---- {name}\n{detail}", file=sys.stderr)
    if failed:
        print(f"cross_check: {len(failed)} input(s) failed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
