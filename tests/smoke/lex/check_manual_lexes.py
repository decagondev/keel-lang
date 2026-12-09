#!/usr/bin/env python3
"""Every ```keel block in the manual lexes without an L diagnostic, unless it is tagged
<!-- test: fail:L000N ... -->, in which case it must produce exactly that L code (KEEL-010).
Usage: check_manual_lexes.py <manual-dir> <keel>"""
import json, pathlib, re, subprocess, sys, tempfile

manual, keel = pathlib.Path(sys.argv[1]), sys.argv[2]
TAG = re.compile(r"^<!--\s*test:\s*fail:(L[0-9]{4})\b")
problems, blocks = [], 0
with tempfile.TemporaryDirectory() as tmp:
    for page in sorted(manual.glob("*.md")):
        lines = page.read_text(encoding="utf-8").splitlines()
        for i, line in enumerate(lines):
            if line.strip() != "```keel":
                continue
            end = next(j for j in range(i + 1, len(lines)) if lines[j].strip() == "```")
            src = pathlib.Path(tmp) / f"{page.stem}-{i + 1}.kl"
            src.write_text("\n".join(lines[i + 1:end]) + "\n", encoding="utf-8")
            out = subprocess.run([keel, "check", "--stop-after=lex", "--diag=json", str(src)], capture_output=True, text=True).stdout
            got = sorted({rec["code"] for rec in map(json.loads, out.splitlines()) if "code" in rec})
            tag = TAG.match(lines[i - 1]) if i > 0 else None
            want = [tag.group(1)] if tag else []
            blocks += 1
            if got != want:
                problems.append(f"{page.name}:{i + 1}: lexer reported {got or 'nothing'}, expected {want or 'nothing'}")
print("\n".join(problems) or f"manual lexes: {blocks} keel blocks")
sys.exit(1 if problems else 0)
