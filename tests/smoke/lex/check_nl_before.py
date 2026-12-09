#!/usr/bin/env python3
"""NL-002: only keel_lex reads Token::nl_before. Every other library asks statement_breaks() or
continues_line(), so the parser, fmt and the LSP cannot disagree about where a statement ends.
Usage: check_nl_before.py <repo-root>"""
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
offenders = []
for path in sorted((root / "compiler").rglob("*")):
    if path.suffix not in (".h", ".cpp") or path.relative_to(root / "compiler").parts[0] == "lex":
        continue
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if re.search(r"\bnl_before\b", line):
            offenders.append(f"{path.relative_to(root)}:{n}: reads nl_before; use keel::lex::statement_breaks")
print("\n".join(offenders) or "nl_before is read only by keel_lex")
sys.exit(1 if offenders else 0)
