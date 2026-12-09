#!/usr/bin/env python3
"""Independent self-test for ktest (KEEL-005): runs ktest on fixtures and judges its verdicts.
Deliberately NOT written as ktest tests: a broken ktest must not be able to approve itself.
Usage: check_ktest.py <ktest-binary> <fixtures-dir>"""
import os, re, shutil, subprocess, sys, tempfile

ktest, fixtures = sys.argv[1], os.path.abspath(sys.argv[2])
failures = []


def run(args, cwd=None):
    p = subprocess.run([ktest, *args], capture_output=True, text=True, cwd=cwd, timeout=60)
    return p.returncode, p.stdout + p.stderr


def check(name, args, want_exit, must_contain=(), must_not_contain=()):
    code, out = run(args)
    problems = []
    if code != want_exit:
        problems.append(f"exit {code}, wanted {want_exit}")
    problems += [f"missing {s!r}" for s in must_contain if s not in out]
    problems += [f"unexpected {s!r}" for s in must_not_contain if s in out]
    if problems:
        failures.append(f"{name}: {'; '.join(problems)}\n--- ktest output ---\n{out}")


def fx(name):
    return os.path.join(fixtures, name)


# -- verdicts: one fixture each
check("pass_out", [fx("pass_out.ktest")], 0, ["PASS"], ["FAIL"])
check("fail_out", [fx("fail_out.ktest")], 1, ["FAIL", "--- expected", "+++ actual", "-b", "+c"])
check("pass_exit", [fx("pass_exit.ktest")], 0, ["PASS"])
check("fail_exit", [fx("fail_exit.ktest")], 1, ["FAIL", "exit 0, expected 4", "boom"])  # stderr shown
check("fail_earlier_run", [fx("fail_earlier_run.ktest")], 1, ["RUN 1 of 2", "exited 1"])
check("pass_out_file", [fx("pass_out_file.ktest")], 0, ["PASS"])
check("fail_out_file", [fx("fail_out_file.ktest")], 1, ["FAIL", "golden.txt", "-gold", "+lead"])
check("pass_code", [fx("pass_code.ktest")], 0, ["PASS"])
check("fail_code_missing", [fx("fail_code_missing.ktest")], 1, ["missing diagnostic T0001"])
check("fail_code_unexpected", [fx("fail_code_unexpected.ktest")], 1, ["unexpected diagnostic W0001"])
check("fail_code_position", [fx("fail_code_position.ktest")], 1, ["missing diagnostic V0003 @ 9:9", "V0003 @ 4:5"])
check("xfail", [fx("xfail.ktest")], 0, ["XFAIL", "KEEL-999"], ["XPASS"])
check("xpass", [fx("xpass.ktest")], 1, ["XPASS"])
check("bad_no_run", [fx("bad_no_run.ktest")], 2, ["no RUN"])
check("bad_unknown_directive", [fx("bad_unknown_directive.ktest")], 2, ["unknown directive", "EXPECT-OUTPUT"])
check("bad_undefined_subst", [fx("bad_undefined_subst.ktest")], 2, ["undefined substitution", "nope"])
check("bad_xfail_no_ticket", [fx("bad_xfail_no_ticket.ktest")], 2, ["XFAIL", "KEEL-"])
check("pass_substitutions", ["-D", "greeting=hi", fx("pass_substitutions.ktest")], 0, ["PASS"])
check("fail_timeout", ["--timeout", "1", fx("fail_timeout.ktest")], 1, ["timed out"])
check("fail_signal", [fx("fail_signal.ktest")], 1, ["signal 9"])
check("fail_not_found hint", [fx("fail_not_found.ktest")], 1, ["exit 127", "-D paths must be absolute"])
check("pass_keel_comments", [fx("pass_keel_comments.kl")], 0, ["PASS"])
check("usage", [], 2, ["usage"])
check("empty -D value", ["-D", "python=", fx("pass_out.ktest")], 2, ["-D python= has an empty value"])
check("quiet hides passes", ["-q", fx("pass_out.ktest"), fx("fail_exit.ktest")], 1, ["FAIL"], ["PASS "])
check("summary counts", [fx("pass_out.ktest"), fx("fail_out.ktest"), fx("xfail.ktest")], 1,
      ["1 passed, 1 failed, 1 expected failure"])

# -- directory search: recursive, skips fixtures/ and Inputs/, ignores non-test files
with tempfile.TemporaryDirectory() as d:
    os.makedirs(os.path.join(d, "a", "b"))
    os.makedirs(os.path.join(d, "fixtures"))
    os.makedirs(os.path.join(d, "Inputs"))
    shutil.copy(fx("pass_out.ktest"), os.path.join(d, "a", "b", "deep.ktest"))
    shutil.copy(fx("pass_keel_comments.kl"), os.path.join(d, "top.kl"))
    shutil.copy(fx("fail_out.ktest"), os.path.join(d, "fixtures", "skipped.ktest"))
    shutil.copy(fx("bad_no_run.ktest"), os.path.join(d, "Inputs", "skipped.ktest"))
    shutil.copy(fx("golden.txt"), os.path.join(d, "not_a_test.txt"))
    check("directory search", [d], 0, ["deep.ktest", "top.kl", "2 passed"], ["skipped.ktest", "not_a_test"])

# -- parallel runs print the same thing, in path order
pass_all = [fx(n) for n in sorted(os.listdir(fixtures)) if n.startswith("pass_")]
# A rotated order: neither "no sorting" nor "reversing" can turn it into path order by accident (K9).
rotated = pass_all[2:] + pass_all[:2]
outs = {run(["-D", "greeting=hi", "-j", j, *rotated])[1] for j in ("1", "8", "8")}
if len(outs) != 1:
    failures.append("-j: output differs between runs:\n" + "\n=====\n".join(outs))
order = re.findall(r"^PASS\s+(\S+)", next(iter(outs)), re.M)
if order != sorted(order):
    failures.append(f"-j: results not in path order: {order}")

# -- --update rewrites inline EXPECT-OUT and golden files, and nothing else
with tempfile.TemporaryDirectory() as d:
    inline = os.path.join(d, "inline.ktest")
    shutil.copy(fx("fail_out.ktest"), inline)
    shutil.copy(fx("fail_out_file.ktest"), os.path.join(d, "file.ktest"))
    shutil.copy(fx("golden.txt"), os.path.join(d, "golden.txt"))
    code, out = run(["--update", d])
    text = open(inline).read()
    if code != 0 or "# EXPECT-OUT: c\n" not in text or "# RUN: printf 'a\\nc\\n'\n" not in text:
        failures.append(f"--update inline: exit {code}\n{text}\n{out}")
    if open(os.path.join(d, "golden.txt")).read() != "lead\n":
        failures.append("--update golden file not rewritten")
    code, out = run([d])
    if code != 0:
        failures.append(f"after --update the tests must pass:\n{out}")

print("\n\n".join(failures) or "ktest self-test OK")
sys.exit(1 if failures else 0)
