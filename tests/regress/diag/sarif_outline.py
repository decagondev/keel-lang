#!/usr/bin/env python3
"""A SARIF log from keel (keel-diagnostics(5) SARIF, KEEL-104) as a readable outline for goldens:

    SRCROOT <dir>/
    rules: V0003 T0001
    V0003 error src/main.kl@SRCROOT 2:5-2:10 arithmetic overflow possible
      related src/main.kl@SRCROOT 2:5-2:10 u32 addition may overflow
      properties: help, counterexample a=1 b=2

The current directory is shown as <dir>, %XX-encoded or not. With jsonschema installed, the log is first validated
against the vendored OASIS schema (tests/smoke/diag/check_sarif.py does the rest).

    <keel ... --diag=sarif> | sarif_outline.py
"""
import json
import os
import sys
import urllib.parse

here = os.path.dirname(os.path.abspath(__file__))
text = sys.stdin.read()
if not text:
    print("(no output)")
    sys.exit(0)
assert text.endswith("\n") and text.count("\n") == 1, "a SARIF log is one line and a newline"
log = json.loads(text)
try:
    import jsonschema
    schema_path = os.path.join(here, "..", "..", "smoke", "diag", "sarif-schema-2.1.0.json")
    with open(schema_path, encoding="utf-8") as f:
        jsonschema.Draft4Validator(json.load(f)).validate(log)
except ImportError:
    pass

cwd = os.getcwd()


def shown(s):
    encoded = urllib.parse.quote(cwd, safe="/-._~")
    return s.replace("file://" + encoded, "<dir>").replace("file://" + cwd, "<dir>").replace(
        cwd, "<dir>")


def place(p):
    a = p["artifactLocation"]
    r = p["region"]
    base = "@" + a["uriBaseId"] if "uriBaseId" in a else ""
    return "%s%s %d:%d-%d:%d" % (shown(a["uri"]), base, r["startLine"], r["startColumn"],
                                 r["endLine"], r["endColumn"])


run = log["runs"][0]
for name, base in sorted(run.get("originalUriBaseIds", {}).items()):
    print(name, shown(base["uri"]) if "uri" in base else "(" + base["description"]["text"] + ")")
print("rules:", " ".join(r["id"] for r in run["tool"]["driver"]["rules"]) or "-")
for r in run["results"]:
    lines = r["message"]["text"].split("\n")
    where = place(r["locations"][0]["physicalLocation"]) if "locations" in r else "(nowhere)"
    print("%s %s %s %s" % (r["ruleId"], r["level"], where, shown(lines[0])))
    for extra in lines[1:]:
        print("  | " + shown(extra))
    for rel in r.get("relatedLocations", []):
        print("  related %s %s" % (place(rel["physicalLocation"]), rel["message"]["text"]))
    props = r.get("properties", {})
    parts = (["notes %d" % len(props["notes"])] if props.get("notes") else []) + \
            (["help"] if "help" in props else []) + \
            (["counterexample " + " ".join("%s=%s" % kv for kv in props["counterexample"].items())]
             if "counterexample" in props else [])
    if parts:
        print("  properties: " + ", ".join(parts))
