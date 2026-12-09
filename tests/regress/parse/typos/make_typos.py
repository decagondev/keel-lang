#!/usr/bin/env python3
"""Writes one regress test per typo: base.kl.txt with exactly one realistic mistake. Each test
expects exactly one diagnostic (ktest EXPECT-CODE is exact) at a position computed here from the
token the message is about, never counted by hand. Run after editing the table; review the diff.

Each row: name, old text, new text, expected code, anchor. The anchor is the text in the edited
file the diagnostic points at, searched from the start of the edit; `@end-of-line:<n>` means the
end of the n-th line after the edit's line (0 = the edit's own line), for "found end of line"."""
import pathlib, re

TYPOS = [
    ("sig-missing-rparen",   "b: u64) -> u64", "b: u64 -> u64", "P0002", "->"),
    ("param-missing-colon",  "fn add(a: u64,", "fn add(a u64,", "P0002", "u64,"),
    ("param-missing-comma",  "fn add(a: u64, b", "fn add(a: u64 b", "P0002", "b: u64"),
    ("double-comma",         "(x: i32, lo", "(x: i32,, lo", "P0002", ", lo"),
    ("missing-arrow",        "hi: i32) -> i32", "hi: i32) i32", "P0002", "i32\n"),
    ("requires-typo",        "    requires a + b", "    require a + b", "P0002", "require"),
    ("ensures-typo",         "    ensures result == a + b", "    ensure result == a + b", "P0002", "ensure"),
    ("missing-body-eq",      "\n= a + b\n", "\na + b\n", "P0002", "@end-of-line:0"),
    ("contract-after-body",  "else { x }\n", "else { x }\n    requires lo <= hi\n", "P0004", "requires"),
    ("chain-typo",           "lo <= result <= hi", "lo <= result =< hi", "P0001", "< hi"),
    ("unclosed-paren",       "requires a + b <= u64.MAX", "requires (a + b <= u64.MAX", "P0002", "ensures"),
    ("else-missing-brace",   "else { x }", "else x }", "P0002", "x }"),
    ("if-missing-brace",     "if x < lo { lo }", "if x < lo lo }", "P0002", "lo }"),
    ("var-missing-eq",       "var sum = 0", "var sum 0", "P0002", "0"),
    ("let-typo",             "    let step", "    lte step", "P0002", "step"),
    ("keyword-as-name",      "let t = total", "let fn = total", "P0002", "fn ="),
    ("call-missing-rparen",  "add(n, 1)", "add(n, 1", "P0002", "sum +="),
    ("call-missing-comma",   "add(n, 1)", "add(n 1)", "P0002", "1)"),
    ("call-extra-rparen",    "add(n, 1)", "add(n, 1))", "P0002", ")\n"),
    ("mismatched-bracket",   "total(5)", "total(5]", "P0002", "]"),
    ("missing-operator",     "sum += step * 2", "sum += step 2", "P0002", "2\n"),
    ("compound-typo",        "sum += step", "sum =+ step", "P0001", "+ step"),
    ("fat-arrow-for-ge",     "if sum > 100 {", "if sum => 100 {", "P0002", "=> 100"),
    ("unterminated-string",  'io.println("big")', 'io.println("big)', "L0002", '"big)'),
    ("assert-typo",          "    assert sum", "    asert sum", "P0002", "sum >="),
    ("missing-block-close",  '        io.println("big")\n    }\n', '        io.println("big")\n', "P0002", "@end-of-line:3"),
    ("extra-block-close",    "    sum\n}\n", "    sum\n}\n}\n", "P0002", "}\n\nfn main"),
    ("missing-fn-keyword",   "fn main()", "main()", "P0002", "main()"),
    ("fn-typo",              "fn main()", "fun main()", "P0002", "fun"),
    ("use-colon",            "use std.io", "use std:io", "P0002", ":io"),
]

here = pathlib.Path(__file__).parent
base = (here / "base.kl.txt").read_text()
for old in here.glob("[0-9][0-9]-*.kl"):
    old.unlink()
for n, (name, old, new, code, anchor) in enumerate(TYPOS, 1):
    assert base.count(old) >= 1, (name, old)
    at = base.index(old)
    text = base[:at] + new + base[at + len(old):]
    if anchor.startswith("@end-of-line:"):
        line = text.count("\n", 0, at) + 1 + int(anchor.split(":")[1])
        col = len(text.split("\n")[line - 1]) + 1
    else:
        pos = text.index(anchor, max(0, at - 40))
        line = text.count("\n", 0, pos) + 1
        col = pos - (text.rfind("\n", 0, pos) + 1) + 1
    header = (f"// Typo {n}: {name}. One mistake, exactly one diagnostic (KEEL-015).\n"
              f"// RUN: %{{keel}} check --stop-after=parse --diag=json %s\n// EXPECT-EXIT: 1\n"
              f"// EXPECT-CODE: {code} @ {line + 4}:{col}\n")
    (here / f"{n:02d}-{name}.kl").write_text(header + text)
print(f"{len(TYPOS)} typo tests written")
