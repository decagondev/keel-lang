#!/usr/bin/env python3
"""NL-003: in every ```keel block of the manual, no statement ends right before a token that can
never start a statement (`= x - 1`, `==> b`, `by { ... }`). Such a line is a continuation the manual
relies on but keel-lexical(7) NEWLINES does not allow, so the rule or the example is wrong.
Usage: check_manual_newlines.py <manual-dir> <keel>"""
import pathlib, re, subprocess, sys, tempfile

BINARY = "+ / % +% -% *% == != < <= > >= && || ==> <==> | ^ << >> .. ..=".split()  # not - * & !
ASSIGN = "= += -= *= /= %= &= |= ^= <<= >>=".split()
CANNOT_START = set(BINARY + ASSIGN + ", ) ] -> => : ; ? as in by with where else".split()
    + "requires ensures decreases invariant effects".split())
manual, keel = pathlib.Path(sys.argv[1]), sys.argv[2]
problems, ends = [], 0
with tempfile.TemporaryDirectory() as tmp:
    for page in sorted(manual.glob("*.md")):
        text = page.read_text(encoding="utf-8")
        for m in re.finditer(r"^```keel\n(.*?)^```", text, re.S | re.M):
            first_line = text.count("\n", 0, m.start()) + 2
            src = pathlib.Path(tmp) / "block.kl"
            src.write_text(m.group(1), encoding="utf-8")
            out = subprocess.run([keel, "check", "--dump-tokens", str(src)], capture_output=True, text=True).stdout
            for tok in re.finditer(r"^(\d+):\d+ end (\S+)", out, re.M):
                ends += 1
                if tok.group(2) in CANNOT_START:
                    problems.append(f"{page.name}:{first_line + int(tok.group(1)) - 1}: statement ends before `{tok.group(2)}`")
print("\n".join(problems) or f"manual newlines OK: {ends} statement ends checked")
sys.exit(1 if problems else 0)
