#!/usr/bin/env python3
"""Files a GitHub issue for each input a nightly fuzz run left behind (KEEL-019).

libFuzzer writes `<target>-<kind>-<sha1>` into build/fuzz/artifacts/ (kind: crash, timeout, oom, leak,
slow-unit). One issue per distinct input, titled with its hash: if an open issue already names
the hash, the run is added to it as a comment instead, so a crash that recurs every night stays
one issue. A failed job with no input (a build break) gets an issue too.

  file_fuzz_crash.py --target parse --artifacts build/fuzz/artifacts --run-url URL [--gh gh]
"""
import argparse
import hashlib
import json
import pathlib
import subprocess
import sys

LABEL = "fuzz-crash"
KINDS = ("crash", "timeout", "oom", "leak", "slow-unit")


def preview(data: bytes) -> str:
    head = data[:512]
    try:
        text = head.decode("utf-8")
        if "```" not in text:
            return "```\n" + text + ("\n…" if len(data) > 512 else "") + "\n```"
    except UnicodeDecodeError:
        pass
    rows = (head[i:i + 16].hex(" ") for i in range(0, len(head), 16))  # not text: hex, 16 a row
    return "```\n" + "\n".join(rows) + "\n```"


def inputs(target: str, artifacts: pathlib.Path):
    for f in sorted(artifacts.glob(f"{target}-*")):
        kind = next((k for k in KINDS if f.name.startswith(f"{target}-{k}-")), None)
        if kind is not None and f.is_file():
            yield kind, f


def body(target, kind, f, data, run_url):
    return "\n".join([
        f"The nightly fuzz run of `{target}` stopped on a **{kind}** ({run_url}).",
        "",
        f"Input: `{f.name}`, {len(data)} bytes, sha256 `{hashlib.sha256(data).hexdigest()}`. "
        f"It is in the run's `crash-{target}` artifact.",
        "",
        preview(data),
        "",
        "**Reproduce:**",
        "```",
        "tools/ci/lane.sh build fuzz",
        f"build/fuzz/tests/fuzz/fuzz_{target} {f.name}",
        "```",
        "",
        "Triage as in living/BUGS_AND_MITIGATIONS.md, \"Fuzz crash triage\". Once fixed, commit the "
        f"input to `tests/fuzz/{target}/regressions/` so every build replays it.",
    ])


def gh(cmd, args):
    out = subprocess.run([cmd, *args], capture_output=True, text=True, check=True)
    return out.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--target", required=True)
    ap.add_argument("--artifacts", type=pathlib.Path, required=True)
    ap.add_argument("--run-url", required=True)
    ap.add_argument("--gh", default="gh", help="the gh executable (a fake one in tests)")
    a = ap.parse_args()
    gh(a.gh, ["label", "create", LABEL, "--force", "--color", "B60205",
              "--description", "An input that crashed, hung or exhausted a fuzz target"])
    found = list(inputs(a.target, a.artifacts)) if a.artifacts.is_dir() else []
    if not found:
        gh(a.gh, ["issue", "create", "--label", LABEL,
                  "--title", f"fuzz: nightly `{a.target}` job failed without a crash input",
                  "--body", f"The job failed before or outside fuzzing (build, deps?): {a.run_url}"])
        print(f"{a.target}: failed without an input; filed")
        return
    for kind, f in found:
        data = f.read_bytes()
        key = hashlib.sha256(data).hexdigest()[:12]
        title = f"fuzz: {kind} in {a.target} ({key})"
        existing = json.loads(gh(a.gh, ["issue", "list", "--state", "open", "--label", LABEL,
                                        "--search", f"{key} in:title", "--json", "number"]) or "[]")
        if existing:
            number = str(existing[0]["number"])
            gh(a.gh, ["issue", "comment", number, "--body", f"Seen again: {a.run_url}"])
            print(f"{f.name}: already #{number}; commented")
        else:
            gh(a.gh, ["issue", "create", "--label", LABEL, "--title", title,
                      "--body", body(a.target, kind, f, data, a.run_url)])
            print(f"{f.name}: filed \"{title}\"")


if __name__ == "__main__":
    sys.exit(main())
