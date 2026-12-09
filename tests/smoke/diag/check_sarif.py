#!/usr/bin/env python3
"""Validate a SARIF log against the OASIS SARIF 2.1.0 schema (sarif-schema-2.1.0.json, vendored
from oasis-tcs/sarif-spec), and against keel-diagnostics(5) SARIF (KEEL-104): one document and a
newline, one run, rules once each and in order of first use, every result's ruleIndex naming its
rule, artifact URIs that are URI references, and SRCROOT ending in `/`.

  <command producing a SARIF log> | check_sarif.py <repo-root> [--anchors]

--anchors: also check that every rule's helpUri is keel-errors(7) on the docs site, at an anchor
the site's Markdown (Python-Markdown's toc) gives that code's heading.
Exit 77 (skipped) if jsonschema (or, with --anchors, markdown) is missing; failure under KEEL_CI=1."""
import json
import os
import re
import sys


def skip(what):
    print(what + " not installed: pip install " + what)
    sys.exit(1 if os.environ.get("KEEL_CI") else 77)


try:
    import jsonschema
except ImportError:
    skip("jsonschema")

root = sys.argv[1]
anchors = "--anchors" in sys.argv[2:]
here = os.path.dirname(os.path.abspath(__file__))
with open(os.path.join(here, "sarif-schema-2.1.0.json"), encoding="utf-8") as f:
    schema = json.load(f)

raw = sys.stdin.buffer.read()
text = raw.decode("utf-8")  # raises on invalid UTF-8
assert text.endswith("\n") and text.count("\n") == 1, "a SARIF log is one line and a newline"
log = json.loads(text)
errors = sorted(jsonschema.Draft4Validator(schema, format_checker=jsonschema.FormatChecker())
                .iter_errors(log), key=lambda e: list(e.path))
assert not errors, "not valid SARIF 2.1.0: %s at %s" % (errors[0].message, list(errors[0].path))

assert len(log["runs"]) == 1, "one run"
run = log["runs"][0]
driver = run["tool"]["driver"]
assert driver["name"] == "keel"
rules = driver.get("rules", [])
ids = [r["id"] for r in rules]
assert len(ids) == len(set(ids)), "each rule once"
first_use = []
for r in run["results"]:
    assert ids[r["ruleIndex"]] == r["ruleId"], "ruleIndex names the result's rule"
    if r["ruleId"] not in first_use:
        first_use.append(r["ruleId"])
assert first_use == ids, "rules in the order of their first result"
assert run["columnKind"] == "unicodeCodePoints"
bases = run.get("originalUriBaseIds", {})
if "SRCROOT" in bases:
    assert bases["SRCROOT"]["uri"].startswith("file:///") and bases["SRCROOT"]["uri"].endswith("/")

URI_REF = re.compile(r"^[A-Za-z0-9\-._~/%:]*$")
for r in run["results"]:
    places = [l["physicalLocation"] for l in r.get("locations", [])]
    places += [l["physicalLocation"] for l in r.get("relatedLocations", [])]
    for p in places:
        a = p["artifactLocation"]
        assert URI_REF.match(a["uri"]), "not a URI reference: %r" % a["uri"]
        assert a.get("uriBaseId") in (None, "SRCROOT", "KEELSTD"), a
        assert a.get("uriBaseId") is not None or a["uri"].startswith("file:///"), a
        assert a.get("uriBaseId") is None or a["uriBaseId"] in bases, a

if anchors:
    try:
        import markdown
        from markdown.extensions.toc import slugify
    except ImportError:
        skip("markdown")
    with open(os.path.join(root, "manual", "keel-errors.7.md"), encoding="utf-8") as f:
        md = f.read()
    html = markdown.markdown(md, extensions=["toc", "fenced_code", "tables", "attr_list"])
    ids_in_page = set(re.findall(r'<h[1-6] id="([^"]+)"', html))
    for r in rules:
        url = r["helpUri"]
        page, _, anchor = url.partition("#")
        assert page.endswith("/manual/keel-errors.7.html"), url
        assert anchor in ids_in_page, "%s: no heading #%s in keel-errors(7)" % (r["id"], anchor)
    del slugify

print("SARIF OK: %d results, %d rules%s" % (len(run["results"]), len(rules),
                                              ", every helpUri anchored" if anchors else ""))
