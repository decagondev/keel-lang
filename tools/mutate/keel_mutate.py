#!/usr/bin/env python3
"""Mutation testing of verified Keel programs (KEEL-044, docs/architecture/07-verification.md
section 10).

Each mutant changes one thing in a program that proves, and must then fail `keel prove`. A mutant
that still proves means the specification does not pin the code down there, or the prover is
unsound; either way a person looks at it. The mutations:

  cmp       a comparison flipped: < and <=, > and >=, == and !=
  const     an integer literal one more, or one less (its suffix kept)
  drop-inv  a loop invariant line removed

They are made only in function bodies, loop invariants and loop measures: a `requires` or `ensures`
line is left alone, since weakening an ensures, or strengthening a requires nobody calls with, is
never caught by proving the same file. Tokens come from keel's own lexer (`keel check
--dump-tokens`), so `->`, `==>` and `..=` are never mistaken for comparisons.

A mutant that no longer type-checks is `invalid` and left out of the score. Survivors must be
listed in the triage file with a reason; the run fails when the score is below --min-score, a
survivor is not triaged, a triage entry no longer survives (stale), or keel crashes (exit 3).

Usage: keel_mutate.py --keel <keel> --triage <file> [--min-score 95] [--jobs N]
                      [--report out.json] <file.kl>...
"""
import argparse
import concurrent.futures
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile

COMPARISON = {"<": "<=", "<=": "<", ">": ">=", ">=": ">", "==": "!=", "!=": "=="}
# Lines that state a claim rather than compute: mutating one only weakens or strengthens what is
# claimed, which proving the same file cannot judge.
CLAIM_LINE = re.compile(r"^\s*(requires|ensures|assert|ghost)\b")
ITEM = re.compile(r"^\s*(pub\s+)?(spec\s+fn|fn|lemma|law|const|struct|enum|impl|test|use)\b")
EXEC_FN = re.compile(r"^\s*(pub\s+)?fn\b")


def tokens(keel, path):
    """(line, col, kind, text) for every token, from keel's lexer."""
    out = subprocess.run([keel, "check", "--dump-tokens", str(path)], capture_output=True,
                         text=True, check=False)
    toks = []
    for raw in out.stdout.splitlines():
        m = re.match(r"^(\d+):(\d+) (?:(?:nl|end) )?(.*)$", raw)
        if not m:
            continue
        line, col, rest = int(m.group(1)), int(m.group(2)), m.group(3)
        kind, _, text = rest.partition(" ")
        if kind in ("int", "ident", "str", "byte", "doc"):
            toks.append((line, col, kind, text))
        else:
            toks.append((line, col, "punct", rest))  # an operator or keyword: its own text
    return toks


def regions(lines):
    """(code, specified): the 1-based lines of exec fn bodies, and those of them in functions that
    have at least one `ensures`. A function runs from its `fn` line to the next item; its header
    line (the signature) is not code. Spec fns and lemmas are specification: never mutated."""
    code, specified = set(), set()
    starts = [i for i, l in enumerate(lines) if ITEM.match(l)] + [len(lines)]
    for a, b in zip(starts, starts[1:]):
        if not EXEC_FN.match(lines[a]):
            continue
        body = set(range(a + 2, b + 1))  # after the header line
        code |= body
        if any(re.match(r"^\s*ensures\b", l) for l in lines[a:b]):
            specified |= body
    return code, specified


def indent(line):
    return len(line) - len(line.lstrip(" "))


def claims(lines):
    """The 1-based lines of each claim: a claim line, the lines indented under it, and a closing
    bracket at its own indentation right after them. keel fmt breaks a long claim, and lays a
    `match` in one across lines (keel-fmt(1) rules 13 and 18), so a claim can span several."""
    out = set()
    i = 0
    while i < len(lines):
        if not CLAIM_LINE.match(lines[i]):
            i += 1
            continue
        own = indent(lines[i])
        out.add(i + 1)
        j = i + 1
        while j < len(lines) and lines[j].strip() and indent(lines[j]) > own:
            out.add(j + 1)
            j += 1
        if j < len(lines) and indent(lines[j]) == own and lines[j].strip()[:1] in ("}", ")", "]"):
            out.add(j + 1)
            j += 1
        i = j
    return out


def mutants(keel, path):
    """Every (id, mutated source, specified) for one file."""
    src = path.read_text()
    lines = src.split("\n")
    code, spec = regions(lines)
    claimed = claims(lines)
    found = []

    def at(line, col, old, new):
        text = lines[line - 1]
        i = col - 1  # columns are characters; the corpus is ASCII
        if text[i:i + len(old)] != old:
            return None
        changed = list(lines)
        changed[line - 1] = text[:i] + new + text[i + len(old):]
        return "\n".join(changed)

    for (line, col, kind, text) in tokens(keel, path):
        if line not in code or line in claimed:
            continue
        if kind == "punct" and text in COMPARISON:
            m = at(line, col, text, COMPARISON[text])
            if m:
                found.append((f"{path.name}:{line}:{col} cmp {text} -> {COMPARISON[text]}", m,
                              line in spec))
        elif kind == "int":
            num = re.match(r"^(\d+)(.*)$", text)
            if not num:
                continue  # hex and other forms: left alone
            value, suffix = int(num.group(1)), num.group(2)
            for delta in (1, -1):
                if value + delta < 0:
                    continue
                new = f"{value + delta}{suffix}"
                m = at(line, col, text, new)
                if m:
                    found.append((f"{path.name}:{line}:{col} const {text} -> {new}", m,
                                  line in spec))
        elif kind == "punct" and text == "invariant":
            if lines[line - 1].rstrip().endswith(("&&", "||", "==>", "(", ",")):
                continue  # continued on the next line: not one line to drop
            changed = lines[:line - 1] + lines[line:]
            found.append((f"{path.name}:{line}:{col} drop-inv", "\n".join(changed), line in spec))
    return found


def run_one(keel, name, source):
    """killed, survived, invalid or crash, for one mutant."""
    with tempfile.TemporaryDirectory(prefix="keel-mutant-") as d:
        p = pathlib.Path(d) / name
        p.write_text(source)
        try:
            r = subprocess.run([keel, "prove", "-j1", "--diag=json", "--timeout=2000", name],
                               cwd=d, capture_output=True, text=True, timeout=120, check=False)
        except subprocess.TimeoutExpired:
            return "killed", "timed out"  # it does not prove
    if r.returncode == 0:
        return "survived", ""
    if r.returncode == 3:
        return "crash", r.stderr.strip()[:500]
    codes = re.findall(r'"code":"([A-Z]\d{4})"', r.stdout)
    if codes and all(c.startswith("V") for c in codes):
        return "killed", " ".join(sorted(set(codes)))
    return "invalid", " ".join(sorted(set(codes))) or r.stderr.strip()[:200]


def load_triage(path):
    entries = {}
    if path and os.path.exists(path):
        for raw in open(path, encoding="utf-8"):
            raw = raw.rstrip("\n")
            if not raw.strip() or raw.lstrip().startswith("#"):
                continue
            ident, sep, reason = raw.partition(" | ")
            if not sep or not re.match(r"^(equivalent|weak): \S", reason.strip()):
                sys.exit(f"keel_mutate: a triage line is `<id> | equivalent: <why>` or "
                         f"`<id> | weak: <why>`: {raw}")
            entries[ident.strip()] = reason.strip()
    return entries


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--keel", required=True)
    ap.add_argument("--triage", required=True)
    ap.add_argument("--min-score", type=float, default=95.0)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 1)
    ap.add_argument("--report")
    ap.add_argument("files", nargs="+")
    args = ap.parse_args()
    args.keel = os.path.abspath(args.keel)  # mutants run in their own temporary directories

    work = []
    spec_ids = set()  # mutants inside functions with an ensures: the scored ones
    for f in args.files:
        p = pathlib.Path(f)
        for ident, source, specified in mutants(args.keel, p):
            work.append((ident, p.name, source))
            if specified:
                spec_ids.add(ident)
    results = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        futures = {pool.submit(run_one, args.keel, name, src): ident
                   for (ident, name, src) in work}
        for fut in concurrent.futures.as_completed(futures):
            results[futures[fut]] = fut.result()

    triage = load_triage(args.triage)
    count = {"killed": 0, "survived": 0, "invalid": 0, "crash": 0}
    loose = {"killed": 0, "survived": 0}  # in functions with no ensures: reported, not scored
    for ident, (verdict, _) in results.items():
        if ident in spec_ids or verdict in ("invalid", "crash"):
            count[verdict] += 1
        else:
            loose[verdict] += 1
    survivors = sorted(i for i, (v, _) in results.items() if v == "survived" and i in spec_ids)
    untriaged = [s for s in survivors if s not in triage]
    stale = sorted(t for t in triage if t not in survivors)
    crashes = sorted(i for i, (v, _) in results.items() if v == "crash")
    # A mutant triaged as equivalent behaves as the original: it is not a mutant at all, and
    # leaves the score. One triaged as weak (the spec does not pin the code there) counts against.
    equivalent = [s for s in survivors if triage.get(s, "").startswith("equivalent:")]
    scored = count["killed"] + count["survived"] - len(equivalent)
    score = 100.0 * count["killed"] / scored if scored else 100.0

    print(f"mutants: {len(results)} ({count['invalid']} invalid, {len(equivalent)} equivalent: "
          "not scored)")
    print(f"in specified functions (an ensures): killed {count['killed']} of {scored}: "
          f"{score:.1f}% (at least {args.min_score:g}% needed)")
    print(f"in functions with no ensures (only safety can catch them, not scored): killed "
          f"{loose['killed']} of {loose['killed'] + loose['survived']}")
    print(f"survivors in specified functions: {len(survivors)}, triaged "
          f"{len(survivors) - len(untriaged)}")
    for s in untriaged:
        print(f"  NOT TRIAGED: {s}")
    for s in stale:
        print(f"  STALE TRIAGE (no longer survives): {s}")
    for c in crashes:
        print(f"  CRASH: {c}: {results[c][1]}")
    if args.report:
        with open(args.report, "w", encoding="utf-8") as out:
            json.dump({"score": score, "counts": count,
                       "mutants": {i: {"verdict": v, "detail": d}
                                   for i, (v, d) in sorted(results.items())},
                       "survivors": {s: triage.get(s, "") for s in survivors}}, out, indent=1)
    ok = score >= args.min_score and not untriaged and not stale and not crashes
    print("mutation testing: " + ("OK" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
