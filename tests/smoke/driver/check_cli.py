"""Smoke test of the `keel` binary against keel(1) (KEEL-050). Checks what a script or CI relies on:
  - `keel --version` is `keel <x.y.z> (z3 <x.y.z>)`, with `, cvc5 <x.y.z>` when built with it
    (KEEL-043), and the Z3 version is the one the Z3 smoke binary sees (so it comes from the
    loaded library);
  - `keel --help` lists exactly keel(1)'s command table, in order, and marks each command that is
    not built with the wave on its page's **Available** line;
  - every command that is not built exits 2 naming that page and wave;
  - an unknown command exits 2 with a did-you-mean on stderr, and nothing on stdout;
  - `keel` alone prints the usage on stderr and exits 2.
This also closes KEEL-002's "CI runs `keel --version`": the smoke lane runs in CI.
Usage: check_cli.py <keel> <keel_z3_version> <manual-dir>"""
import pathlib, re, subprocess, sys

keel, z3_probe, manual = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
failures = []


def run(*args):
    return subprocess.run([keel, *args], capture_output=True, text=True)


def expect(cond, what):
    if not cond:
        failures.append(what)


# --version
r = run("--version")
m = re.fullmatch(r"keel (\d+\.\d+\.\d+) \(z3 (\d+\.\d+\.\d+)(, cvc5 \d+\.\d+\.\d+)?\)\n", r.stdout)
expect(r.returncode == 0 and m, f"--version printed {r.stdout!r} (exit {r.returncode})")
z3 = subprocess.run([z3_probe], capture_output=True, text=True).stdout.strip()
expect(m and f"z3 {m.group(2)}" == z3, f"--version says z3 {m and m.group(2)}, the library is {z3!r}")

# The command table of keel(1), and each command's wave from its own page.
page = (manual / "keel.1.md").read_text()
table = re.findall(r"^\| `([a-z]+)` \| ([^|]+?) \|$", page.split("## DESCRIPTION")[1].split("##")[0], re.M)
expect(len(table) >= 10, f"could not read keel(1)'s command table ({len(table)} rows)")


def wave(cmd):
    p = manual / f"keel-{cmd}.1.md"
    if not p.exists():
        p = manual / "keel-agents.7.md"  # `keel guide` prints keel-agents(7)
    m = re.search(r"\*\*Available:\*\* (W\d)", p.read_text())
    return m.group(1) if m else None


r = run("--help")
expect(r.returncode == 0, f"--help exited {r.returncode}")
listed = re.findall(r"^  ([a-z]+) +(.*?)(?:  \((W\d)\))?$", r.stdout.split("commands:\n")[1].split("\n\n")[0], re.M)
expect([c for c, _, _ in listed] == [c for c, _ in table],
       f"--help lists {[c for c, _, _ in listed]}, keel(1) has {[c for c, _ in table]}")
for (cmd, summary), (_, shown, marked) in zip(table, listed):
    expect(shown == summary, f"`{cmd}`: --help says {shown!r}, keel(1) says {summary!r}")
    if marked:  # not built: the wave must be its page's
        expect(marked == wave(cmd), f"`{cmd}` is marked {marked}, its page says {wave(cmd)}")
        r = run(cmd)
        expect(r.returncode == 2 and r.stdout == "" and
               f"keel {cmd}: not implemented yet (keel-{cmd}(1), wave {marked})" in r.stderr,
               f"`keel {cmd}`: exit {r.returncode}, stderr {r.stderr!r}")

# Unknown commands
r = run("chek", "x.kl")
expect(r.returncode == 2 and r.stdout == "" and
       r.stderr == "keel: unknown command `chek`; did you mean `check`?\n",
       f"`keel chek`: exit {r.returncode}, stderr {r.stderr!r}, stdout {r.stdout!r}")
r = run("--diag=json", "frobnicate")
expect(r.returncode == 2 and r.stdout == "", f"`keel --diag=json frobnicate` wrote {r.stdout!r} to stdout")

# No command
r = run()
expect(r.returncode == 2 and r.stdout == "" and r.stderr.startswith("usage: keel"),
       f"`keel`: exit {r.returncode}, stderr starts {r.stderr[:20]!r}")

for f in failures:
    print("FAIL:", f)
sys.exit(1 if failures else 0)
