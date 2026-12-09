#!/usr/bin/env python3
"""Validate JSON-lines diagnostics output against manual/keel-diagnostics.schema.json, and the line
structure keel-diagnostics(5) requires (one header first, one summary last, diagnostics between).
Usage: <command producing output...> | check_schema.py <repo-root>
Exit 77 (skipped) if jsonschema is missing locally; failure under KEEL_CI=1."""
import json, os, sys

try:
    import jsonschema
except ImportError:
    print("jsonschema not installed: pip install jsonschema")
    sys.exit(1 if os.environ.get("KEEL_CI") else 77)

schema = json.load(open(os.path.join(sys.argv[1], "manual/keel-diagnostics.schema.json"), encoding="utf-8"))
validator = jsonschema.Draft202012Validator(schema)
raw = sys.stdin.buffer.read()
text = raw.decode("utf-8")  # raises on invalid UTF-8: the contract says output is always valid UTF-8
lines = text.split("\n")
assert lines[-1] == "", "output must end with a newline"
lines = lines[:-1]
objs = [json.loads(l) for l in lines]
for i, (line, obj) in enumerate(zip(lines, objs)):
    errors = list(validator.iter_errors(obj))
    assert not errors, f"line {i + 1} invalid: {errors[0].message}\n{line}"
assert "schema" in objs[0], "first line must be the header"
assert "summary" in objs[-1], "last line must be the summary"
assert all("code" in o for o in objs[1:-1]), "only diagnostics between header and summary"
print(f"schema OK: {len(objs) - 2} diagnostics")
