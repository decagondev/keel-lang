#!/usr/bin/env python3
"""Keel against C (KEEL-061, docs/architecture/09-codegen.md BENCHMARKS).

Each bench/<name>/ holds <name>.kl and one or more C programs that do the same work: <name>.c is
the same algorithm written by hand in C, and any other .c is a further reference (sort's qsort.c,
C's own library). Every program prints one checksum, and all of a benchmark's must print the same.

For each benchmark this builds the Keel program with `keel build --release` (C at -O2) and each C
program with `$CC -std=c11 -O2`, runs them interleaved, and reports the fastest of their CPU times and the
ratio Keel / C. On x86-64 both sides are built with the JCC-erratum padding when the assembler has it
(--no-jcc-pad to build without): see BUG-0072. A ratio above --max-ratio fails (exit 1): keel-generated code must stay within 5%
of hand-written C (`tools/ci/lane.sh bench`, the local gate). Nightly CI uses 1.15, as a report,
since shared runners are noisy.

  bench/run.py [--keel K] [--runs N] [--max-ratio R] [--cpu C] [--only NAME ...]
               [--json FILE] [--record] [--check] [--no-jcc-pad]

--check builds every program and compares checksums, timing nothing (the ctest `bench/checksums`).
--validate checks bench/history.json and stops (the ctest `bench/history`).
--record appends this run to bench/history.json, the trend the site charts (bench/README.md).
"""
import argparse
import datetime
import glob
import json
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BENCH = os.path.join(ROOT, "bench")
HISTORY = os.path.join(BENCH, "history.json")


def benchmarks(only, root=BENCH):
    """(name, keel source, [(label, C source)]) for each benchmark, the like-for-like C first."""
    out = []
    for d in sorted(glob.glob(os.path.join(root, "*", ""))):
        name = os.path.basename(os.path.dirname(d))
        kl = os.path.join(d, name + ".kl")
        if not os.path.isfile(kl) or (only and name not in only):
            continue
        cs = sorted(glob.glob(os.path.join(d, "*.c")), key=lambda f: (os.path.basename(f) != name + ".c", f))
        refs = [("c" if os.path.basename(f) == name + ".c" else os.path.splitext(os.path.basename(f))[0], f)
                for f in cs]
        if not refs or refs[0][0] != "c":
            sys.exit(f"bench: {name} has no {name}.c, the same algorithm in C")
        out.append((name, kl, refs))
    return out


# Intel's JCC-erratum microcode (Skylake to Cascade Lake) slows a jump that crosses or ends on a
# 32-byte boundary, so the same algorithm can run 9% apart by where gcc happened to put one jump
# (BUG-0072). Padded on both sides, the time gate compares code, not layout luck.
JCC_PAD = "-Wa,-mbranches-within-32B-boundaries"


def jcc_padded(cc, out):
    """cc with the JCC padding, on x86-64 when its assembler accepts the flag; else cc."""
    if platform.machine() not in ("x86_64", "AMD64"):
        return cc
    src = os.path.join(out, "jcc.c")
    with open(src, "w", encoding="utf-8") as f:
        f.write("int main(void) { return 0; }\n")
    p = subprocess.run(shlex.split(cc) + [JCC_PAD, src, "-o", os.path.join(out, "jcc")],
                       capture_output=True, text=True)
    return f"{cc} {JCC_PAD}" if p.returncode == 0 else cc


def build(keel, cc, name, kl, refs, out):
    """The programs' paths: keel's first, then each C reference's. keel compiles its C with $CC."""
    exe = os.path.join(out, name + "-keel")
    p = subprocess.run([keel, "build", "--release", "-q", "-o", exe, kl], cwd=out, capture_output=True,
                       text=True, env=dict(os.environ, CC=cc))
    if p.returncode != 0:
        sys.exit(f"bench: keel build {os.path.relpath(kl, ROOT)} failed (exit {p.returncode}):\n{p.stdout}{p.stderr}")
    progs = [("keel", [exe])]
    for label, src in refs:
        c_exe = os.path.join(out, f"{name}-{label}")
        cmd = shlex.split(cc) + ["-std=c11", "-O2", src, "-o", c_exe]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode != 0:
            sys.exit(f"bench: {' '.join(cmd)} failed:\n{p.stderr}")
        progs.append((label, [c_exe]))
    return progs


def output(cmd):
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        sys.exit(f"bench: {cmd[0]} exited {p.returncode}:\n{p.stderr}")
    return p.stdout


def timed(cmd):
    """The program's CPU time (user + system), steadier than wall time on a shared machine."""
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL)
    _, status, usage = os.wait4(proc.pid, 0)
    proc.returncode = os.waitstatus_to_exitcode(status)
    if proc.returncode != 0:
        sys.exit(f"bench: {cmd[-1]} exited {proc.returncode}")
    return usage.ru_utime + usage.ru_stime


def validate(path, root=BENCH):
    """Problems with the history file: a list of runs, each naming its date, keel and measure (time
    or instructions), with every benchmark's Keel cost and, for each C program, its cost and the
    ratio Keel / C."""
    try:
        with open(path, encoding="utf-8") as f:
            history = json.load(f)
    except (OSError, ValueError) as e:
        return [f"{path}: {e}"]
    if not isinstance(history, list) or not history:
        return [f"{path}: not a list of runs"]
    problems = []
    names = {name for name, _, _ in benchmarks([], root)}
    for n, run in enumerate(history):
        where = f"run {n} ({run.get('date', '?') if isinstance(run, dict) else '?'})"
        if not isinstance(run, dict) or not all(k in run for k in ("date", "keel", "cc", "results")):
            problems.append(f"{where}: needs date, keel, cc and results")
            continue
        if not isinstance(run["date"], str) or not re.fullmatch(r"\d{4}-\d{2}-\d{2}", run["date"]):
            problems.append(f"{where}: date is not YYYY-MM-DD")
        if n > 0 and isinstance(history[n - 1], dict) and str(history[n - 1].get("date", "")) > run["date"]:
            problems.append(f"{where}: earlier than the run before it")
        measure = run.get("measure", "time")
        key, c_key = ("keel_ir", "c_ir") if measure == "instructions" else ("keel_s", "c_s")
        if measure not in ("time", "instructions"):
            problems.append(f"{where}: measure is time or instructions, not {measure!r}")
        for name, r in run["results"].items():
            if name not in names:
                problems.append(f"{where}: no benchmark bench/{name}")
            if not isinstance(r, dict) or not isinstance(r.get(key), (int, float)) or r[key] <= 0 \
                    or not isinstance(r.get("vs"), dict) or not r["vs"]:
                problems.append(f"{where}: {name}: needs {key} and vs")
                continue
            for label, v in r["vs"].items():
                ok = isinstance(v, dict) and all(isinstance(v.get(k), (int, float)) and v[k] > 0
                                                 for k in (c_key, "ratio"))
                if not ok or abs(v["ratio"] - r[key] / v[c_key]) > 0.005 * v["ratio"]:
                    problems.append(f"{where}: {name} vs {label}: ratio is not {key} / {c_key}")
    return problems


def instructions(cmd):
    """The instructions the program executes, by cachegrind: exact, and the same on every run."""
    p = subprocess.run(["valgrind", "--tool=cachegrind", "--cache-sim=no", "--cachegrind-out-file=/dev/null"]
                       + cmd, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    m = re.search(r"I\s+refs:\s+([\d,]+)", p.stderr)
    if p.returncode != 0 or not m:
        sys.exit(f"bench: valgrind {cmd[-1]} failed:\n{p.stderr[-2000:]}")
    return int(m.group(1).replace(",", ""))


def cc_version(cc):
    p = subprocess.run(shlex.split(cc) + ["--version"], capture_output=True, text=True)
    return p.stdout.splitlines()[0] if p.returncode == 0 and p.stdout else cc


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--keel", default=os.path.join(ROOT, "build", "release", "bin", "keel"))
    ap.add_argument("--runs", type=int, default=11, help="timed runs of each program (the fastest counts)")
    ap.add_argument("--max-ratio", type=float, default=1.05)
    ap.add_argument("--cpu", type=int, help="pin every run to this CPU (taskset)")
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--measure", choices=("time", "instructions"), default="time",
                    help="CPU time (the gate), or instructions executed (exact, by cachegrind)")
    ap.add_argument("--json", help="also write the results here")
    ap.add_argument("--record", action="store_true", help="append the results to bench/history.json")
    ap.add_argument("--check", action="store_true", help="checksums only: build, run once, compare")
    ap.add_argument("--validate", action="store_true", help="check the history file, and stop")
    ap.add_argument("--dir", default=BENCH, help="the benchmarks' directory (tests use their own)")
    ap.add_argument("--no-jcc-pad", action="store_true",
                    help=f"build without {JCC_PAD}, which both sides get on x86-64 (BUG-0072)")
    ap.add_argument("--history", default=HISTORY, help="the history file")
    args = ap.parse_args()
    sys.stdout.reconfigure(line_buffering=True)  # stdout and stderr in the order they are written
    args.dir = os.path.abspath(args.dir)  # keel builds in a temporary directory
    if args.validate:
        problems = validate(args.history, args.dir)
        for p in problems:
            print(f"bench: {p}", file=sys.stderr)
        if not problems:
            print(f"bench: {os.path.basename(args.history)} is well formed")
        return 1 if problems else 0
    keel = os.path.abspath(args.keel)
    cc = os.environ.get("CC", "cc")
    if args.cpu is not None and args.cpu not in os.sched_getaffinity(0):
        sys.exit(f"bench: --cpu {args.cpu}: this process may run on CPUs {sorted(os.sched_getaffinity(0))}")
    pin = ["taskset", "-c", str(args.cpu)] if args.cpu is not None and shutil.which("taskset") else []

    results = {}
    failed = []
    with tempfile.TemporaryDirectory() as out:
        if not args.no_jcc_pad and args.measure == "time":
            padded = jcc_padded(cc, out)
            if padded != cc:
                print(f"bench: both sides built with {JCC_PAD} (the JCC erratum, BUG-0072)")
            cc = padded
        for name, kl, refs in benchmarks(args.only, args.dir):
            progs = build(keel, cc, name, kl, refs, out)
            sums = {label: output(cmd).strip() for label, cmd in progs}
            if len(set(sums.values())) != 1:
                failed.append(name)
                print(f"{name}: checksums differ: {sums}")
                continue
            if args.check:
                print(f"{name}: {len(progs)} programs, checksum {sums['keel']}")
                continue
            if args.measure == "instructions":  # exact: one run each
                cost = {label: float(instructions(cmd)) for label, cmd in progs}
                unit, key = "instructions", "keel_ir"
            else:
                times = {label: [] for label, _ in progs}
                for label, cmd in progs:  # a warm-up run each
                    timed(pin + cmd)
                for _ in range(args.runs):  # interleaved, so drift hits every program alike
                    for label, cmd in progs:
                        times[label].append(timed(pin + cmd))
                # The fastest run: noise (other processes, frequency changes) only ever adds time.
                cost = {label: min(ts) for label, ts in times.items()}
                unit, key = "s", "keel_s"
            if min(cost.values()) <= 0:
                sys.exit(f"bench: {name}: a program too short to measure: give it more work")
            show = (lambda v: f"{v / 1e6:.0f}M") if unit == "instructions" else (lambda v: f"{v:.3f} s")
            keep = (lambda v: int(v)) if unit == "instructions" else (lambda v: round(v, 6))
            entry = {key: keep(cost["keel"]), "vs": {}}
            line = [f"{name}: keel {show(cost['keel'])}"]
            for label, _ in progs[1:]:
                ratio = cost["keel"] / cost[label]
                entry["vs"][label] = {key.replace("keel", "c"): keep(cost[label]), "ratio": round(ratio, 4)}
                verdict = "" if ratio <= args.max_ratio else f"  ABOVE {args.max_ratio}"
                line.append(f"{label} {show(cost[label])} (ratio {ratio:.3f}){verdict}")
                if ratio > args.max_ratio:
                    failed.append(f"{name} vs {label}")
            results[name] = entry
            print(", ".join(line), flush=True)

    if not args.check:
        version = output([keel, "--version"]).strip()
        run = {"date": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"),
               "keel": version, "cc": cc_version(cc), "machine": f"{platform.system()} {platform.machine()}",
               "measure": args.measure, "runs": args.runs if args.measure == "time" else 1,
               "results": results}
        if JCC_PAD in cc:
            run["cflags"] = JCC_PAD
        if args.json:
            with open(args.json, "w", encoding="utf-8") as f:
                json.dump(run, f, indent=1)
                f.write("\n")
        if args.record and failed:
            print("bench: not recorded: a run that fails the gate is not a point of the trend")
        elif args.record:
            history = []
            if os.path.exists(args.history):
                with open(args.history, encoding="utf-8") as f:
                    history = json.load(f)
            history.append(run)
            with open(args.history, "w", encoding="utf-8") as f:
                json.dump(history, f, indent=1)
                f.write("\n")
            print(f"bench: recorded in {os.path.basename(args.history)} ({len(history)} runs)")
    if failed:
        print(f"bench: failed: {', '.join(failed)}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
