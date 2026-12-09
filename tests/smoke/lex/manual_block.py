#!/usr/bin/env python3
"""Print the first ```keel block under a `## <SECTION>` heading of a manual page, so a golden test
can check the manual's own example (and fail when someone edits it without updating the golden).
Usage: manual_block.py <page.md> <SECTION>"""
import re, sys

text = open(sys.argv[1], encoding="utf-8").read()
section = re.search(rf"^## {re.escape(sys.argv[2])}\n(.*?)(?=^## |\Z)", text, re.S | re.M)
block = section and re.search(r"^```keel\n(.*?)^```", section.group(1), re.S | re.M)
if not block:
    sys.exit(f"manual_block.py: no ```keel block under '## {sys.argv[2]}' in {sys.argv[1]}")
sys.stdout.write(block.group(1))
