#!/usr/bin/env python3
"""PARSE-005: every ```keel block in the manual tagged for a wave whose syntax is implemented
(<!-- test: ... W<n> --> with n <= MAX_WAVE) parses with no P diagnostic. Those blocks become `keel prove`/`keel run` tests when W1 ships, so a block
that is not a valid program is a broken promise. Usage: check_manual_parses.py <manual> <keel>

MAX_WAVE is the newest wave whose syntax the parser accepts (W3 since KEEL-018). When a wave's syntax
is split over tickets, NOT_YET names the keywords still missing: a block using one is skipped, by name,
and counted in the output, so the gap is visible. It is empty when a wave is complete."""
import json, pathlib, re, subprocess, sys, tempfile

MAX_WAVE = 3
NOT_YET: set[str] = set()  # W3 complete (KEEL-018)

manual, keel = pathlib.Path(sys.argv[1]), sys.argv[2]
problems, blocks, waiting = [], 0, []


def p_codes(path):
    out = subprocess.run([keel, "check", "--stop-after=parse", "--diag=json", str(path)], capture_output=True, text=True).stdout
    return [rec for rec in map(json.loads, out.splitlines()) if rec.get("code", "").startswith("P")]


with tempfile.TemporaryDirectory() as tmp:
    canary = pathlib.Path(tmp) / "canary.kl"  # a check that cannot see failures passes everything
    canary.write_text("fn (\n", encoding="utf-8")
    if not p_codes(canary):
        sys.exit("check_manual_parses.py: a known syntax error produced no P diagnostic; the check is blind")
    for page in sorted(manual.glob("*.md")):
        lines = page.read_text(encoding="utf-8").splitlines()
        for i, line in enumerate(lines):
            tag = re.match(r"^<!--\s*test:\s*\S+\s+W(\d+)\s*-->", line)
            if not tag or int(tag.group(1)) > MAX_WAVE:
                continue
            end = next(j for j in range(i + 2, len(lines)) if lines[j].strip() == "```")
            body = "\n".join(lines[i + 2:end]) + "\n"
            if used := NOT_YET & set(re.findall(r"[a-z_]+", body)):
                waiting.append(f"{page.name}:{i + 1} ({', '.join(sorted(used))})")
                continue
            src = pathlib.Path(tmp) / "block.kl"
            src.write_text(body, encoding="utf-8")
            blocks += 1
            for rec in p_codes(src):
                problems.append(f"{page.name}:{i + 3 + rec['line'] - 1}: {rec['code']} {rec['message']}")
print("\n".join(problems) or f"manual examples up to W{MAX_WAVE} parse: {blocks} blocks")
if waiting:
    print(f"waiting for KEEL-018: {len(waiting)} blocks: " + "; ".join(waiting))
sys.exit(1 if problems else 0)
