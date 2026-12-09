#!/usr/bin/env python3
"""LIVING-001: changes come with a DEVLOG entry (docs/05-living-documents.md "What CI enforces").

  check_living_docs.py --base <git-ref> [--head <git-ref>]

Code changes (compiler/ std/ rt/ tools/ cmake/) without a DEVLOG entry fail; doc-only changes
(manual/ docs/) only warn. An entry needs a dated heading and a **Learned:** line. Prints GitHub
annotations when GITHUB_ACTIONS is set. Exit 1 on error."""
import argparse, os, re, subprocess, sys

CODE = ("compiler/", "std/", "rt/", "tools/", "cmake/")
DOCS = ("manual/", "docs/")
DEVLOG = "living/DEVLOG.md"


class GitError(Exception):
    pass


def git(*args):
    r = subprocess.run(["git", *args], capture_output=True, text=True)
    if r.returncode != 0:
        raise GitError(f"git {' '.join(args)} failed: {r.stderr.strip() or r.returncode}")
    return r.stdout


def plural(n, word):
    return f"{n} {word}{'' if n == 1 else 's'}"


def report(level, message):
    prefix = f"::{level}::" if os.environ.get("GITHUB_ACTIONS") else f"{level}: "
    print(prefix + message)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--base", required=True)
    p.add_argument("--head", default="HEAD")
    a = p.parse_args()
    changed = [f for f in git("diff", "--name-only", f"{a.base}...{a.head}").splitlines() if f]
    code = [f for f in changed if f.startswith(CODE)]
    docs = [f for f in changed if f.startswith(DOCS)]
    if not code and not docs:
        print(f"living docs: nothing requires a DEVLOG entry ({plural(len(changed), 'file')} changed)")
        return 0
    added = [l[1:] for l in git("diff", f"{a.base}...{a.head}", "--", DEVLOG).splitlines()
             if l.startswith("+") and not l.startswith("+++")]
    missing = []
    if not any(re.match(r"^## \d{4}-\d{2}-\d{2}: \S", l) for l in added):
        missing.append("a dated heading ('## YYYY-MM-DD: what')")
    if not any(l.startswith("**Learned:**") for l in added):
        missing.append("a '**Learned:**' line")
    if not missing:
        print(f"living docs OK: DEVLOG entry present ({len(code)} code, {len(docs)} doc file(s) changed)")
        return 0
    what = f"{len(code)} code file(s), e.g. {code[0]}" if code else f"{len(docs)} doc file(s), e.g. {docs[0]}"
    message = f"{DEVLOG} needs a new entry with {' and '.join(missing)}: this change touches {what}"
    report("error" if code else "warning", message)
    return 1 if code else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except GitError as e:  # e.g. an unknown base ref, or not a git checkout
        report("error", str(e))
        sys.exit(2)
