#!/usr/bin/env python3
"""Fail on internal links or #anchors that do not resolve in a built site (law SITE-001).
Usage: check_links.py <site-dir>    Exit 0 if every internal link resolves, 1 otherwise."""
import html, pathlib, re, sys
from urllib.parse import unquote

site = pathlib.Path(sys.argv[1]).resolve()
ids = {}


def anchors(page):
    if page not in ids:
        ids[page] = set(re.findall(r'\bid="([^"]+)"', page.read_text(encoding="utf-8")))
    return ids[page]


broken = []
pages = sorted(site.rglob("*.html"))
for page in pages:
    for href in re.findall(r'\bhref="([^"]+)"', page.read_text(encoding="utf-8")):
        href = html.unescape(href)
        if re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", href):  # http:, mailto:, ... are external
            continue
        path, _, frag = href.partition("#")
        target = (page.parent / unquote(path)).resolve() if path else page
        rel = page.relative_to(site)
        if not target.exists():
            broken.append(f"{rel}: {href} (no such file)")
        elif frag and target.suffix == ".html" and unquote(frag) not in anchors(target):
            broken.append(f"{rel}: {href} (no anchor #{frag})")
print("\n".join(sorted(set(broken))) or f"links OK: {len(pages)} pages")
sys.exit(1 if broken else 0)
