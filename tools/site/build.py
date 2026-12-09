#!/usr/bin/env python3
"""Build the Keel docs + devlog site from the repository's markdown.

Usage:  python3 tools/site/build.py [--out site]
Needs:  pip install markdown

Single source of truth: every page is generated from markdown in the repo
(README, docs/, manual/, living/, epics/, examples/). Never edit site/ by hand.
"""
import argparse, html, json, os, re, shutil, sys
from pathlib import Path

try:
    import markdown
except ImportError:
    sys.exit("error: python package 'markdown' is required (pip install markdown)")

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
SOURCES = ["README.md", "CONTRIBUTING.md", "compiler/README.md", "tools/ci/README.md", "bench/README.md", "docs", "manual", "living", "epics", "examples"]

NAV = [  # (label, href relative to site root, section key)
    ("Home", "index.html", "home"),
    ("Tour", "manual/keel-tour.7.html", "tour"),
    ("Manual", "manual/README.html", "manual"),
    ("API", "api/std/index.html", "api"),  # keel doc --std, written by tools/ci/lane.sh site
    ("Design", "docs/README.html", "design"),
    ("Plan", "epics/README.html", "epics"),
    ("Devlog", "devlog.html", "living"),
    ("Examples", "examples/README.html", "examples"),
]

# ---------------------------------------------------------------- parsing

def front_matter(text):
    meta = {}
    if text.startswith("---\n"):
        end = text.find("\n---\n", 4)
        if end != -1:
            for line in text[4:end].splitlines():
                if ":" in line:
                    k, v = line.split(":", 1)
                    meta[k.strip()] = v.strip().strip('"')
            text = text[end + 5:]
    return meta, text

def section_of(rel):
    top = rel.parts[0]
    return {"docs": "design", "manual": "manual", "living": "living", "bench": "living", "epics": "epics",
            "examples": "examples"}.get(top, "home")

def out_name(rel):
    s = str(rel)
    if s.endswith(".md"):
        return s[:-3] + ".html"
    return s + ".html"  # .kl sources

def rewrite_links(body):
    def fix(m):
        url = m.group(2)
        if re.match(r"^[a-z]+:", url) or url.startswith("#"):
            return m.group(0)
        path, _, frag = url.partition("#")
        if path.endswith(".md"):
            path = path[:-3] + ".html"
        elif path.endswith(".kl"):
            path = path + ".html"
        elif path.endswith("/") and path:
            path = path + "README.html"
        return f'{m.group(1)}="{path}{"#" + frag if frag else ""}"'
    return re.sub(r'(href)="([^"]+)"', fix, body)

def render_md(text):
    mermaids = []
    def grab(m):
        mermaids.append(m.group(1))
        return f"\n\nKEELMERMAID{len(mermaids) - 1}\n\n"
    text = re.sub(r"```mermaid\n(.*?)```", grab, text, flags=re.S)
    md = markdown.Markdown(extensions=["fenced_code", "tables", "toc", "sane_lists", "attr_list"],
                           extension_configs={"toc": {"toc_depth": "2-3", "permalink": False}})
    body = md.convert(text)
    for i, src in enumerate(mermaids):
        block = f'<div class="mermaid-wrap"><pre class="mermaid">{html.escape(src)}</pre></div>'
        body = body.replace(f"<p>KEELMERMAID{i}</p>", block)
    return rewrite_links(body), md.toc_tokens

def toc_html(tokens):
    items = []
    def walk(ts, depth=0):
        for t in ts:
            if t["level"] in (2, 3):
                items.append(f'<li class="l{t["level"]}"><a href="#{t["id"]}">{t["name"]}</a></li>')
            walk(t.get("children", []), depth + 1)
    walk(tokens)
    return "<ul>" + "".join(items) + "</ul>" if len(items) > 1 else ""

def plain(htmltext, n=6000):
    t = re.sub(r"<[^>]+>", " ", htmltext)
    return re.sub(r"\s+", " ", html.unescape(t)).strip()[:n]

# ---------------------------------------------------------------- collection

def collect():
    pages = []
    for src in SOURCES:
        p = ROOT / src
        files = [p] if p.is_file() else sorted(list(p.rglob("*.md")) + list(p.rglob("*.kl")))
        for f in files:
            rel = f.relative_to(ROOT)
            raw = f.read_text(encoding="utf-8")
            if f.suffix == ".kl":
                meta = {"title": rel.name, "summary": "Example program", "section": "examples"}
                up = "../" * (len(rel.parts) - 2)  # examples/a/b.kl is one level down
                body_md = f"# {rel.name}\n\n```keel\n{raw}```\n\n[Back to examples]({up}README.md)\n"
            else:
                meta, body_md = front_matter(raw)
                if "title" not in meta:
                    h = re.search(r"^# (.+)$", body_md, re.M)
                    meta["title"] = h.group(1) if h else rel.stem
            pages.append({"rel": rel, "out": out_name(rel), "meta": meta, "md": body_md,
                          "section": section_of(rel)})
    return pages

# ---------------------------------------------------------------- sidebar

MAN_SECTIONS = [("7", "Language"), ("1", "Commands"), ("3", "Standard library"), ("5", "Files")]

def sidebar(page, pages, prefix):
    sec = page["section"]
    def link(p, label=None):
        cur = ' class="current"' if p["out"] == page["out"] else ""
        return f'<a{cur} href="{prefix}{p["out"]}">{html.escape(label or p["meta"]["title"])}</a>'
    groups = []
    if sec == "manual":
        man = [p for p in pages if p["section"] == "manual"]
        idx = [p for p in man if p["rel"].name == "README.md"]
        groups.append(("Manual", idx))
        order = (ROOT / "manual/README.md").read_text()
        rank = {m: i for i, m in enumerate(re.findall(r"\]\(([^)]+\.md)\)", order))}
        for s, label in MAN_SECTIONS:
            ps = [p for p in man if p["meta"].get("man") == s]
            ps.sort(key=lambda p: rank.get(p["rel"].name, 999))
            groups.append((f"({s}) {label}", ps))
    elif sec == "design":
        d = [p for p in pages if p["section"] == "design"]
        groups.append(("Design", sorted([p for p in d if len(p["rel"].parts) == 2], key=lambda p: str(p["rel"]))))
        groups.append(("Architecture", sorted([p for p in d if "architecture" in p["rel"].parts], key=lambda p: str(p["rel"]))))
        groups.append(("Decisions", sorted([p for p in d if "adr" in p["rel"].parts], key=lambda p: (p["rel"].name != "README.md", str(p["rel"])))))
    elif sec == "epics":
        e = [p for p in pages if p["section"] == "epics"]
        groups.append(("Plan", [p for p in e if len(p["rel"].parts) == 2] + [x for x in pages if str(x["rel"]) == "docs/03-prd.md"]))
        groups.append(("Epics", sorted([p for p in e if p["rel"].name == "README.md" and len(p["rel"].parts) == 3], key=lambda p: str(p["rel"]))))
        if len(page["rel"].parts) == 3:
            ep = page["rel"].parts[1]
            groups.append(("Tickets in " + ep.split("-")[0], sorted([p for p in e if len(p["rel"].parts) == 3 and p["rel"].parts[1] == ep and p["rel"].name != "README.md"], key=lambda p: p["rel"].name)))
    elif sec == "living":
        groups.append(("Living documents", [{"out": "devlog.html", "meta": {"title": "Devlog timeline"}},
                                            {"out": "bench.html", "meta": {"title": "Benchmark trend"}}] + sorted([p for p in pages if p["section"] == "living"], key=lambda p: p["meta"]["title"])))
    elif sec == "examples":
        groups.append(("Examples", sorted([p for p in pages if p["section"] == "examples"], key=lambda p: (p["rel"].name != "README.md", str(p["rel"])))))
    else:
        groups.append(("Start here", [p for p in pages if str(p["rel"]) in ("README.md", "CONTRIBUTING.md", "docs/00-problem-statement.md", "manual/keel-tour.7.md")]))
    out = []
    for title, ps in groups:
        if ps:
            out.append(f'<div class="group"><h4>{html.escape(title)}</h4>' + "".join(link(p) for p in ps) + "</div>")
    return "".join(out)

# ---------------------------------------------------------------- templates

def shell(title, prefix, active, body, side="", toc="", extra_class=""):
    nav = "".join(
        f'<a class="{"active" if key == active else ""}" href="{prefix}{href}">{label}</a>' for label, href, key in NAV)
    return f"""<!doctype html>
<html lang="en" data-theme="light">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>{html.escape(title)} · Keel</title>
<link rel="stylesheet" href="{prefix}assets/style.css">
<script>try{{const t=localStorage.getItem('keel-theme');if(t)document.documentElement.dataset.theme=t;else if(matchMedia('(prefers-color-scheme: dark)').matches)document.documentElement.dataset.theme='dark'}}catch(e){{}}</script>
</head>
<body class="{extra_class}">
<header class="top">
  <button class="menu" aria-label="Menu" onclick="document.body.classList.toggle('nav-open')">☰</button>
  <a class="brand" href="{prefix}index.html"><span class="mark">⟂</span> keel</a>
  <nav class="tabs">{nav}</nav>
  <div class="search"><input id="q" type="search" placeholder="Search docs  /" autocomplete="off"><div id="results"></div></div>
  <button class="theme" aria-label="Toggle theme" onclick="keelToggleTheme()">◐</button>
</header>
<div class="layout{' wide' if not side else ''}">
  {f'<aside class="side">{side}</aside>' if side else ''}
  <main class="content">{body}</main>
  {f'<aside class="toc"><h4>On this page</h4>{toc}</aside>' if toc else ''}
</div>
<footer>Keel · generated from the repository's markdown by <code>tools/site/build.py</code> · if it compiles, the laws hold</footer>
<script>window.KEEL_PREFIX="{prefix}";</script>
<script src="{prefix}assets/search-index.js"></script>
<script src="{prefix}assets/app.js"></script>
<script type="module">
import mermaid from "https://cdn.jsdelivr.net/npm/mermaid@11/dist/mermaid.esm.min.mjs";
window.keelMermaid = mermaid; window.keelRenderMermaid && window.keelRenderMermaid();
</script>
</body></html>"""

def man_header(meta):
    t = meta["title"].upper()
    return f'<div class="manhead"><span>{html.escape(t)}</span><span>Keel Manual</span><span>{html.escape(t)}</span></div>'

def page_html(page, pages, prefix):
    body, toks = render_md(page["md"])
    meta = page["meta"]
    head = ""
    if page["section"] == "manual" and meta.get("man"):
        head = man_header(meta)
    crumbs = f'<div class="crumbs"><a href="{prefix}index.html">keel</a> / {html.escape(str(page["rel"].parent)) if str(page["rel"].parent) != "." else ""}</div>'
    body = head + crumbs + body + f'<p class="srcline">Source: <code>{page["rel"]}</code> · edit the markdown, then rebuild the site</p>'
    active = {"tour": "tour"}.get(page["section"], page["section"])
    if str(page["rel"]) == "manual/keel-tour.7.md":
        active = "tour"
    if str(page["rel"]) == "docs/03-prd.md":
        active = "epics"
    return shell(meta["title"], prefix, active, body, sidebar(page, pages, prefix), toc_html(toks)), body

# ---------------------------------------------------------------- special pages

def devlog_page(pages):
    p = next(p for p in pages if str(p["rel"]) == "living/DEVLOG.md")
    parts = re.split(r"^## ", p["md"], flags=re.M)
    intro, entries = parts[0], parts[1:]
    cards = []
    for e in entries:
        title, _, rest = e.partition("\n")
        m = re.match(r"(\d{4}-\d{2}-\d{2})\s*[:—-]?\s*(.*)", title)
        date, name = (m.group(1), m.group(2)) if m else ("", title)
        body, _ = render_md(rest)
        body = re.sub(r'href="(?![a-z]+:|#)([^"]+)"', r'href="living/\1"', body)  # entries are written relative to living/
        cards.append(f'<article class="entry"><div class="date">{date}</div><div class="card"><h2>{html.escape(name)}</h2>{body}</div></article>')
    hero = ('<div class="crumbs"><a href="index.html">keel</a> / devlog</div><h1>Devlog</h1>'
            '<p class="lede">The running story of Keel, newest first. Every PR that touches the compiler, std, manual or design adds an entry. '
            'The <b>Learned</b> line is the most valuable part.</p>'
            '<p><a href="living/DEVLOG.html">Plain view</a> · <a href="living/BUGS_AND_MITIGATIONS.html">Bugs and mitigations</a> · '
            '<a href="living/ASSURANCE_LEDGER.html">Assurance ledger</a> · <a href="living/RISKS.html">Risks</a> · '
            '<a href="bench.html">Benchmarks</a></p>')
    side = sidebar({"section": "living", "out": "devlog.html", "rel": Path("devlog")}, pages, "")
    return shell("Devlog", "", "living", hero + '<div class="timeline">' + "".join(cards) + "</div>", side), cards

# ---------------------------------------------------------------- benchmarks (KEEL-061)

BENCH_COLORS = ["var(--sea)", "var(--brass)", "var(--ok)", "var(--bad)", "var(--k-kw)", "var(--ink-2)",
                "var(--sea-2)", "var(--brass-2)"]
BENCH_MEASURES = [("instructions", "Instructions executed", "exact, by cachegrind"),
                  ("time", "CPU time", "the fastest of each run's timings")]


def bench_chart(runs, title, note):
    """An SVG line chart of every ratio (Keel / C) across `runs`, with the 1.00 and 1.05 lines."""
    series = {}
    for i, run in enumerate(runs):
        for name, r in sorted(run["results"].items()):
            for label, v in r["vs"].items():
                key = name if label == "c" else f"{name} vs {label}"
                series.setdefault(key, []).append((i, v["ratio"]))
    w, h, left, right, top, bottom = 720, 300, 48, 170, 16, 40
    values = [v for pts in series.values() for _, v in pts] + [1.05, 0.95]
    lo, hi = min(values) - 0.02, max(values) + 0.02
    n = max(len(runs) - 1, 1)
    x = lambda i: left + (w - left - right) * (i / n if len(runs) > 1 else 0.5)
    y = lambda v: top + (h - top - bottom) * (hi - v) / (hi - lo)
    out = [f'<svg viewBox="0 0 {w} {h}" role="img" aria-label="{html.escape(title)}: Keel / C ratio per run" '
           f'style="width:100%;max-width:{w}px;font:12px var(--ui)">']
    tick = 0.05 if hi - lo <= 0.4 else 0.1  # at most about 8 gridlines
    t = round(lo / tick) * tick
    while t <= hi:
        out.append(f'<line x1="{left}" x2="{w - right}" y1="{y(t):.1f}" y2="{y(t):.1f}" stroke="var(--rule)"/>'
                   f'<text x="{left - 6}" y="{y(t) + 4:.1f}" text-anchor="end" fill="var(--ink-3)">{t:.2f}</text>')
        t += tick
    out.append(f'<line x1="{left}" x2="{w - right}" y1="{y(1.05):.1f}" y2="{y(1.05):.1f}" stroke="var(--bad)" '
               f'stroke-dasharray="5 4"/><text x="{w - right - 4}" y="{y(1.05) - 5:.1f}" text-anchor="end" '
               f'fill="var(--bad)">limit 1.05</text>')
    for i, run in enumerate(runs):
        if len(runs) <= 8 or i in (0, len(runs) - 1):
            out.append(f'<text x="{x(i):.1f}" y="{h - bottom + 18}" text-anchor="middle" fill="var(--ink-3)">'
                       f'{html.escape(run["date"])}</text>')
    for k, (key, pts) in enumerate(sorted(series.items())):
        color = BENCH_COLORS[k % len(BENCH_COLORS)]
        if len(pts) > 1:
            d = " ".join(f'{"M" if j == 0 else "L"}{x(i):.1f},{y(v):.1f}' for j, (i, v) in enumerate(pts))
            out.append(f'<path d="{d}" fill="none" stroke="{color}" stroke-width="2"/>')
        for i, v in pts:
            out.append(f'<circle cx="{x(i):.1f}" cy="{y(v):.1f}" r="3.5" fill="{color}">'
                       f'<title>{html.escape(key)}: {v:.3f} ({html.escape(runs[i]["date"])})</title></circle>')
        ly = top + 16 * k + 8
        out.append(f'<rect x="{w - right + 14}" y="{ly - 8}" width="10" height="10" fill="{color}"/>'
                   f'<text x="{w - right + 30}" y="{ly + 1}" fill="var(--ink-2)">{html.escape(key)}</text>')
    out.append("</svg>")
    return (f'<h2>{html.escape(title)}</h2><p class="lede">Keel / C, per recorded run ({html.escape(note)}). '
            f'Below 1, Keel is faster.</p>' + "".join(out))


def bench_table(run):
    unit = "keel_ir" if run.get("measure") == "instructions" else "keel_s"
    fmt = (lambda v: f"{v / 1e6:,.0f}M") if unit == "keel_ir" else (lambda v: f"{v:.3f} s")
    rows = []
    for name, r in sorted(run["results"].items()):
        for label, v in r["vs"].items():
            c = v["c_ir"] if unit == "keel_ir" else v["c_s"]
            against = "the same algorithm in C" if label == "c" else f"C's {label}"
            rows.append(f"<tr><td><code>{html.escape(name)}</code></td><td>{html.escape(against)}</td>"
                        f"<td>{fmt(r[unit])}</td><td>{fmt(c)}</td><td><b>{v['ratio']:.3f}</b></td></tr>")
    return ("<table><thead><tr><th>Benchmark</th><th>Against</th><th>Keel</th><th>C</th><th>Ratio</th></tr>"
            "</thead><tbody>" + "".join(rows) + "</tbody></table>")


def bench_page(pages):
    history = json.loads((ROOT / "bench" / "history.json").read_text(encoding="utf-8"))
    body = ['<div class="crumbs"><a href="index.html">keel</a> / benchmarks</div><h1>Benchmarks</h1>'
            '<p class="lede">Keel against the same algorithms written by hand in C (KEEL-061): every '
            'benchmark must stay within 5%. How they are built and measured: '
            '<a href="bench/README.html">bench/README</a>.</p>']
    for measure, title, note in BENCH_MEASURES:
        runs = [r for r in history if r.get("measure", "time") == measure]
        if not runs:
            continue
        last = runs[-1]
        body.append(bench_chart(runs, title, note))
        body.append(f'<p>Latest, {html.escape(last["date"])}: {html.escape(last["keel"])}, '
                    f'{html.escape(last["cc"])}, {html.escape(last.get("machine", ""))}.</p>' + bench_table(last))
    body.append(selfhost_section())
    side = sidebar({"section": "living", "out": "bench.html", "rel": Path("bench")}, pages, "")
    return shell("Benchmarks", "", "living", "".join(body), side)


def selfhost_section():
    """The self-hosted front end against the C++ one (KEEL-111, KEEL-112): bench/selfhost.json."""
    path = ROOT / "bench" / "selfhost.json"
    if not path.exists():
        return ""
    runs = json.loads(path.read_text(encoding="utf-8"))
    rows = "".join(
        f"<tr><td>{html.escape(r['date'])}</td><td>{html.escape(r.get('stage', 'lex'))}</td>"
        f"<td>{r['files']} files &times; {r.get('repeat', 1)}</td>"
        f"<td>{r['tokens']:,}</td><td>{r['cpp_s']:.4f} s</td><td>{r['keel_s']:.4f} s</td>"
        f"<td><b>{r['ratio']:.3f}</b></td><td>{r['max_ratio']:g}&times;</td></tr>" for r in reversed(runs))
    return ('<h2 id="selfhost">The self-hosted front end</h2><p>keelc/\'s lexer and parser, written '
            'in Keel and proven, against the C++ ones they replace, on every <code>.kl</code> in the '
            'repository and every fuzz seed (KEEL-111, KEEL-112): <code>lex</code> is the lexer alone, '
            '<code>parse</code> lexes and parses. Each prints what the C++ one does '
            '(<code>ctest -L selfhost</code>); the bench lane fails above the gate.</p>'
            '<table><thead><tr><th>Date</th><th>Stage</th><th>Corpus</th><th>Tokens or nodes</th>'
            '<th>C++</th><th>Keel</th>'
            f'<th>Ratio</th><th>Gate</th></tr></thead><tbody>{rows}</tbody></table>')


def index_page(pages, latest):
    tour = """```keel
fn find(a: &[u32], key: u32) -> Option<usize>
    requires sorted(a)
    ensures match result {
        Some(i) => a[i] == key
        None    => forall i in 0..a.len: a[i] != key
    }
```"""
    code, _ = render_md(tour)
    waves = re.findall(r"^\| (W\d) \| ([^|]+) \| ([^|]+) \| ([^|]+) \|$", (ROOT / "docs/03-prd.md").read_text(), re.M)
    wave_html = "".join(f'<a class="wave" href="docs/03-prd.html#wave-exit-gates-and-slices"><b>{w}</b><span>{html.escape(n.strip())}</span><small>{html.escape(l.strip())}</small></a>' for w, n, l, _ in waves)
    cards = [
        ("Take the tour", "manual/keel-tour.7.html", "Twenty minutes from hello world to laws, ownership and hardware."),
        ("Read the manual", "manual/README.html", "Man-page reference for the language, the commands and the standard library. The manual is the spec."),
        ("Understand the design", "docs/README.html", "Problem statement, principles, architecture diagrams for every subsystem, and the decision records."),
        ("See the plan", "epics/README.html", "11 epics and 96 tickets with subtasks, built in nine waves. Proofs land in Wave 1."),
        ("Browse examples", "examples/README.html", "Binary search, a ring buffer, a frame allocator, a UART driver and a bootable kernel."),
        ("Follow the devlog", "devlog.html", "Decisions, lessons and progress, newest first."),
    ]
    card_html = "".join(f'<a class="tile" href="{h}"><h3>{t}</h3><p>{d}</p></a>' for t, h, d in cards)
    body = f"""
<section class="hero">
  <div class="pitch">
    <p class="kicker">A proof-carrying systems language</p>
    <h1>If it compiles,<br>the laws hold.</h1>
    <p class="lede">Keel is a systems language where the rules a program must obey sit next to the code and are <b>proven by the compiler</b>, for every input. The proofs are erased afterwards, leaving fast, plain C with no run-time checks.</p>
    <div class="cta"><a class="btn primary" href="manual/keel-tour.7.html">Start the tour →</a><a class="btn" href="docs/00-problem-statement.html">Why Keel?</a></div>
  </div>
  <div class="sample">{code}<div class="verdict"><span class="ok">✓</span> proven for every input · 0 run-time checks emitted</div></div>
</section>
<section class="facts">
  <div><b>No undefined behaviour</b><span>Overflow, bounds, division and casts are proven safe, not checked at run time.</span></div>
  <div><b>Laws in the language</b><span><code>law no_lock_while_open(e: Event): step(Open, e) != Locked</code></span></div>
  <div><b>No lifetimes</b><span>Ownership with second-class references. <code>&amp;mut</code> is the frame.</span></div>
  <div><b>Built for agents</b><span>JSON diagnostics with counterexamples, and sub-second cached proofs.</span></div>
</section>
<h2 class="band">Where to go</h2>
<section class="tiles">{card_html}</section>
<h2 class="band">Roadmap</h2>
<section class="waves">{wave_html}</section>
<h2 class="band">Latest from the devlog</h2>
<section class="latest">{latest}<p><a href="devlog.html">All entries →</a></p></section>
"""
    return shell("Keel", "", "home", body, extra_class="home")

# ---------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(ROOT / "site"))
    out = Path(ap.parse_args().out)
    if out.exists():
        shutil.rmtree(out)
    (out / "assets").mkdir(parents=True)
    for a in ("style.css", "app.js"):
        shutil.copy(HERE / a, out / "assets" / a)
    (out / "manual").mkdir()
    for asset in (ROOT / "manual").glob("*.json"):  # machine-readable specs, e.g. the diagnostics schema
        shutil.copy(asset, out / "manual" / asset.name)

    pages = collect()
    index = []
    for p in pages:
        depth = len(Path(p["out"]).parts) - 1
        prefix = "../" * depth
        doc, body = page_html(p, pages, prefix)
        dest = out / p["out"]
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(doc, encoding="utf-8")
        index.append({"t": p["meta"]["title"], "u": p["out"], "s": p["meta"].get("summary", ""),
                      "k": p["section"], "x": plain(body)})
    dl, cards = devlog_page(pages)
    (out / "devlog.html").write_text(dl, encoding="utf-8")
    (out / "bench.html").write_text(bench_page(pages), encoding="utf-8")
    (out / "index.html").write_text(index_page(pages, cards[0] if cards else ""), encoding="utf-8")
    index.append({"t": "Devlog timeline", "u": "devlog.html", "s": "Newest-first development story", "k": "living", "x": ""})
    index.append({"t": "Benchmark trend", "u": "bench.html", "s": "Keel against C, over time", "k": "living", "x": ""})
    (out / "assets" / "search-index.js").write_text("window.KEEL_INDEX=" + json.dumps(index, separators=(",", ":")) + ";", encoding="utf-8")
    print(f"built {len(pages) + 3} pages into {out}")

if __name__ == "__main__":
    main()
