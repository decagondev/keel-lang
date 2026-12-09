#!/usr/bin/env python3
"""FUZZ-002: tools/ci/file_fuzz_crash.py files one issue per new crash input, comments on the open
issue for a known one, and files one issue for a failed job with no input. Runs the script against
a fake `gh` that records every call and knows one open issue. Usage: check_crash_filing.py <script>"""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

script = sys.argv[1]
with tempfile.TemporaryDirectory() as tmp:
    tmp = pathlib.Path(tmp)
    log = tmp / "calls.jsonl"
    known = b"fn f() = (((("
    key = hashlib.sha256(known).hexdigest()[:12]
    fake = tmp / "gh"
    fake.write_text(f"""#!/usr/bin/env python3
import json, sys
open({str(log)!r}, "a").write(json.dumps(sys.argv[1:]) + "\\n")
if sys.argv[1:3] == ["issue", "list"]:
    print(json.dumps([{{"number": 7}}] if {key!r} in " ".join(sys.argv) else []))
""")
    fake.chmod(0o755)
    art = tmp / "artifacts"
    art.mkdir()
    (art / "parse-crash-aaaa").write_bytes(b"impl P {\n\xff")
    (art / "parse-timeout-bbbb").write_bytes(known)
    (art / "lex-crash-cccc").write_bytes(b"other target: ignored")
    (art / "parse-notes.txt").write_bytes(b"not a libFuzzer artifact: ignored")

    def run(artifacts):
        log.write_text("")
        subprocess.run([sys.executable, script, "--target", "parse", "--artifacts", str(artifacts),
                        "--run-url", "https://example.test/run/1", "--gh", str(fake)], check=True,
                       capture_output=True)
        return [json.loads(l) for l in log.read_text().splitlines()]

    problems = []
    calls = run(art)
    creates = [c for c in calls if c[:2] == ["issue", "create"]]
    comments = [c for c in calls if c[:2] == ["issue", "comment"]]
    if len(creates) != 1 or "crash in parse" not in " ".join(creates[0]):
        problems.append(f"want one issue for the new crash, got {creates}")
    elif "fuzz_parse parse-crash-aaaa" not in " ".join(creates[0]) or "69 6d 70 6c" not in " ".join(creates[0]):
        problems.append("the issue lacks the reproduce command or the hex preview of a non-UTF-8 input")
    if comments != [["issue", "comment", "7", "--body", "Seen again: https://example.test/run/1"]]:
        problems.append(f"want one comment on #7 for the known timeout, got {comments}")
    if not any(c[:2] == ["label", "create"] for c in calls):
        problems.append("the label is never created")
    calls = run(tmp / "missing")
    creates = [c for c in calls if c[:2] == ["issue", "create"]]
    if len(creates) != 1 or "without a crash input" not in " ".join(creates[0]):
        problems.append(f"want one issue for a failed job with no input, got {creates}")
print("\n".join(problems) or "crash filing OK: new, known and missing inputs")
sys.exit(1 if problems else 0)
