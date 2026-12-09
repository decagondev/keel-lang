#!/usr/bin/env python3
"""The syntax freeze (keel-syntax(7) STABILITY, KEEL-110): the frozen corpus parses as it did.

tests/smoke/syntax-freeze/Inputs/ holds copies of std, the examples, the run tests, the proof
corpus's must_pass files and the benchmarks as they were when the syntax froze (2026-11-27). They
are never edited. ast.sha256 pins, for each, a hash of `keel check --dump-ast` (its output and
exit status). A change to the lexer or parser that changes any of them is a breaking syntax
change: a ticket of its own, approved by the project lead, which runs this with --write.

  syntax_freeze.py --keel <keel>            check (exit 1 on a difference)
  syntax_freeze.py --keel <keel> --write    rewrite ast.sha256 after an approved break
  syntax_freeze.py --snapshot               copy the corpus into Inputs/ (done once, at the freeze)
"""
import argparse
import hashlib
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = ROOT / "tests/smoke/syntax-freeze"
CORPUS = HERE / "Inputs"
PINS = HERE / "ast.sha256"
SOURCES = ["std/*.kl", "examples/*.kl", "tests/run/*.kl", "tests/proofs/must_pass/*.kl",
           "bench/*/*.kl"]


def digest(keel: str, f: pathlib.Path) -> str:
    r = subprocess.run([str(pathlib.Path(keel).resolve()), "check", "--color=never", "--dump-ast",
                        f.name], cwd=CORPUS, capture_output=True)
    h = hashlib.sha256()
    h.update(f"exit {r.returncode}\n".encode())
    h.update(r.stdout)
    h.update(r.stderr)
    return h.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--keel")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--snapshot", action="store_true")
    a = ap.parse_args()
    if a.snapshot:
        for pattern in SOURCES:
            for f in sorted(ROOT.glob(pattern)):
                shutil.copyfile(f, CORPUS / str(f.relative_to(ROOT)).replace("/", "__"))
        return 0
    files = sorted(CORPUS.glob("*.kl"))
    now = {f.name: digest(a.keel, f) for f in files}
    if a.write:
        PINS.write_text("".join(f"{h}  {n}\n" for n, h in now.items()))
        print(f"pinned {len(now)} files")
        return 0
    pinned = {}
    for line in PINS.read_text().splitlines():
        h, n = line.split("  ", 1)
        pinned[n] = h
    bad = sorted(n for n in pinned if now.get(n) != pinned[n])
    extra = sorted(n for n in now if n not in pinned)
    for n in bad:
        print(f"syntax changed: Inputs/{n} parses differently (keel check --dump-ast)")
    for n in extra:
        print(f"not pinned: Inputs/{n} (the frozen corpus is never added to)")
    if bad or extra:
        print("a breaking syntax change needs its own approved ticket: keel-syntax(7) STABILITY")
        return 1
    print(f"syntax frozen: {len(pinned)} files parse as they did on 2026-11-27")
    return 0


if __name__ == "__main__":
    sys.exit(main())
