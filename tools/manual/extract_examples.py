#!/usr/bin/env python3
"""Turn tagged ```keel blocks in the manual into ktest files (Testing Strategy §7, KEEL-007).

  extract_examples.py --manual <dir> --check                       validate tags only
  extract_examples.py --manual <dir> --out <dir> --max-wave <n>    write tests for waves <= n

A block is tagged by an HTML comment on the line directly above its fence:
    <!-- test: check W1 -->      <!-- test: run W2 -->      <!-- test: fail:V0003 W1 -->
Codes in fail: tags must exist in <manual>/keel-errors.7.md. Exit 1 on any malformed tag.

A fragment that names definitions from elsewhere gets them from a hidden context block, an HTML
comment (invisible on the site and on GitHub) whose code is put before every tagged example after
it on the same page:
    <!-- test-context
    enum Event { Push, Pull }
    -->"""
import argparse, pathlib, re, sys

TAG = re.compile(r"^<!--\s*test:\s*(.*?)\s*-->\s*$")
CONTEXT = re.compile(r"^<!--\s*test-context\s*$")
KIND = re.compile(r"^(check|run|fail:([LPNTOVCDFW][0-9]{4}))\s+W([0-9]+)$")
DIRECTIVES = {
    "check": ["// RUN: %{keel} prove %s --diag=json", "// EXPECT-EXIT: 0"],
    "run": ["// RUN: %{keel} run %s", "// EXPECT-EXIT: 0"],
    "fail": ["// RUN: %{keel} prove %s --diag=json", "// EXPECT-CODE: {code}", "// EXPECT-EXIT: 1"],
}


def known_codes(manual):
    errors = manual / "keel-errors.7.md"
    return set(re.findall(r"^### ([A-Z][0-9]{4}):", errors.read_text(encoding="utf-8"), re.M)) if errors.exists() else set()


def scan(manual):
    """Yields (examples, problems); an example is (page, index, kind, code, wave, source)."""
    codes, examples, problems = known_codes(manual), [], []
    for page in sorted(manual.glob("*.md")):
        lines = page.read_text(encoding="utf-8").splitlines()
        index = 0
        context = []  # the hidden context blocks seen so far on this page
        for i, line in enumerate(lines):
            if CONTEXT.match(line):
                end = next((j for j in range(i + 1, len(lines)) if lines[j].strip() == "-->"), None)
                if end is None:
                    problems.append(f"{page.name}:{i + 1}: unterminated test-context block")
                    continue
                context += lines[i + 1:end]
                continue
            m = TAG.match(line)
            if not m:
                continue
            where = f"{page.name}:{i + 1}"
            k = KIND.match(m.group(1))
            if not k:
                problems.append(f"{where}: bad tag '{m.group(1)}' (want check|run|fail:CODE and a wave, e.g. 'check W1')")
                continue
            if i + 1 >= len(lines) or lines[i + 1].strip() != "```keel":
                problems.append(f"{where}: tag must be directly above a ```keel fence")
                continue
            if k.group(2) and k.group(2) not in codes:
                problems.append(f"{where}: {k.group(2)} is not a code in keel-errors(7)")
                continue
            end = next((j for j in range(i + 2, len(lines)) if lines[j].strip() == "```"), None)
            if end is None:
                problems.append(f"{where}: unterminated ```keel block")
                continue
            index += 1
            kind = "fail" if k.group(2) else k.group(1)
            examples.append((page.stem, index, kind, k.group(2), int(k.group(3)), context + lines[i + 2:end]))
    return examples, problems


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--manual", required=True, type=pathlib.Path)
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--out", type=pathlib.Path)
    p.add_argument("--max-wave", type=int, default=0)
    args = p.parse_args()
    examples, problems = scan(args.manual)
    if problems:
        print("\n".join(problems))
        return 1
    if args.check:
        waves = sorted({e[4] for e in examples})
        per = ", ".join(f"W{w}: {sum(1 for e in examples if e[4] == w)}" for w in waves)
        print(f"manual examples OK: {len(examples)} tagged ({per})")
        return 0
    args.out.mkdir(parents=True, exist_ok=True)
    for stale in args.out.glob("*.kl"):  # examples deleted from the manual must disappear
        stale.unlink()
    written = 0
    for page, index, kind, code, wave, source in examples:
        if wave > args.max_wave:
            continue
        header = [f"// Generated from manual/{page}.md (example {index}, wave W{wave}) by "
                  "tools/manual/extract_examples.py. Do not edit."]
        header += [d.replace("{code}", code or "") for d in DIRECTIVES[kind]]
        (args.out / f"{page}-{index}.kl").write_text("\n".join(header + source) + "\n", encoding="utf-8")
        written += 1
    print(f"wrote {written} of {len(examples)} manual examples (waves <= W{args.max_wave})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
