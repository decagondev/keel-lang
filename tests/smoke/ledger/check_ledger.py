#!/usr/bin/env python3
"""Check living/ASSURANCE_LEDGER.md against the code (laws LEDGER-001..006, Testing Strategy §2.1).

  check_ledger.py --ledger <md> --laws-dir <dir> (--build-dir <dir> [--ctest <ctest>] | --ctest-names <file>)

--build-dir asks `ctest -N` for the real test names; --ctest-names reads one name per line (fixtures).
Prints one line per problem, prefixed by the law it breaks. Exit 0 if consistent, 1 otherwise."""
import argparse, collections, fnmatch, pathlib, re, subprocess, sys

LEVELS = ["Stated", "Tested", "Property", "Bounded", "Proven"]
ID_RE = re.compile(r"^[A-Z]+-[0-9]{3}$")


def cells(line):
    """Split a markdown table row on unescaped pipes."""
    parts = re.split(r"(?<!\\)\|", line.strip())
    return [p.strip() for p in parts[1:-1]]


def ledger_rows(path):
    rows = []
    for n, line in enumerate(pathlib.Path(path).read_text(encoding="utf-8").splitlines(), 1):
        if not line.startswith("|"):
            continue
        c = cells(line)
        if len(c) != 6 or c[0] == "ID" or set(c[0]) <= set("-: "):
            continue  # not a ledger row (header, separator, or another table)
        rows.append({"line": n, "id": c[0], "law": c[1], "level": c[3], "enforced": c[4]})
    return rows


def law_ids(laws_dir):
    found = collections.defaultdict(list)
    for f in sorted(pathlib.Path(laws_dir).rglob("*.cpp")):
        for m in re.finditer(r'\bLAW\(\s*"([^"]+)"', f.read_text(encoding="utf-8")):
            found[m.group(1)].append(f.name)
    return found


def ctest_names(args):
    if args.ctest_names:
        return [l for l in pathlib.Path(args.ctest_names).read_text(encoding="utf-8").splitlines() if l]
    out = subprocess.run([args.ctest, "-N", "--test-dir", args.build_dir], capture_output=True, text=True, check=True).stdout
    return re.findall(r"^\s*Test\s+#\d+: (.*)$", out, re.M)


def names_match(ref, names):
    """`ref` names a test exactly, by glob, or as a doctest/RapidCheck case with or without its
    `<lib>/` prefix, where a case may be named by its full title or by the part before ':' (a law ID)."""
    if "*" in ref:
        return any(fnmatch.fnmatchcase(n, ref) for n in names)
    for n in names:
        tail = n.split("/", 1)[1] if "/" in n else n
        if ref in (n, tail) or n.startswith(ref + ":") or tail.startswith(ref + ":"):
            return True
    return False


def check(rows, laws, names):
    problems = []
    counts = collections.Counter(r["id"] for r in rows)
    for r in rows:
        where = f"{r['id']} (line {r['line']})"
        if counts[r["id"]] > 1:
            problems.append(f"LEDGER-001: {r['id']} appears {counts[r['id']]} times")
            counts[r["id"]] = 1  # report once
        if not ID_RE.match(r["id"]):
            problems.append(f"LEDGER-001: {where}: id must look like AREA-NNN")
        if r["level"] not in LEVELS:
            problems.append(f"LEDGER-002: {where}: unknown level {r['level']!r}")
            continue
        if r["level"] == "Property" and r["id"] not in laws:
            problems.append(f"LEDGER-004: {where}: level Property, but no LAW(\"{r['id']}\", ...) in the laws dir")
        unenforced = r["enforced"] in ("—", "-", "")
        if (r["level"] == "Stated") != unenforced:
            problems.append(f"LEDGER-006: {where}: level {r['level']} but Enforced by is {r['enforced']!r}")
        # A test under a cvc5/ directory is registered only in a keel built with cvc5 (KEEL-043):
        # in a build with none of them, its name is not checked.
        no_cvc5 = not any("/cvc5/" in n for n in names)
        for ref in re.findall(r"`([^`]+)`", r["enforced"]):
            if no_cvc5 and "/cvc5/" in ref:
                continue
            if not names_match(ref, names):
                problems.append(f"LEDGER-005: {where}: no ctest test named `{ref}`")
    by_id = {}
    for r in rows:
        by_id.setdefault(r["id"], r)  # duplicates are LEDGER-001's job; judge the first row
    for law_id, files in sorted(laws.items()):
        row = by_id.get(law_id)
        if row is None:
            problems.append(f"LEDGER-003: LAW(\"{law_id}\") in {', '.join(files)} has no ledger row")
        elif row["level"] in LEVELS and LEVELS.index(row["level"]) < LEVELS.index("Property"):
            problems.append(f"LEDGER-003: LAW(\"{law_id}\") exists but the ledger says {row['level']}; raise it to Property")
    return problems


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--ledger", required=True)
    p.add_argument("--laws-dir", required=True)
    source = p.add_mutually_exclusive_group(required=True)
    source.add_argument("--build-dir")
    source.add_argument("--ctest-names")
    p.add_argument("--ctest", default="ctest", help="ctest binary used with --build-dir")
    args = p.parse_args()
    rows, laws = ledger_rows(args.ledger), law_ids(args.laws_dir)
    problems = check(rows, laws, ctest_names(args))
    if problems:
        print("\n".join(problems))
        return 1
    levels = collections.Counter(r["level"] for r in rows)
    print(f"ledger OK: {len(rows)} laws (" + ", ".join(f"{levels[l]} {l}" for l in LEVELS if levels[l]) + ")")
    return 0


if __name__ == "__main__":
    sys.exit(main())
