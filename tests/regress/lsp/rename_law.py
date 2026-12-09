#!/usr/bin/env python3
"""Law LSP-003 of keel-lsp(1) Rename (KEEL-102), on the examples:

    rename_law.py KEEL EXAMPLES-COPY

For each example, every definition that a name in it goes to (textDocument/definition), and that
textDocument/prepareRename accepts (not a `use`, a built-in or std's), is renamed to a fresh name. Each rename must be accepted, and the renamed example must check (keel check
--diag=json) with the same diagnostic codes, in the same order, as before. Prints one line per
example; exits 1 on the first broken case, saying which.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import client  # noqa: E402  (the scripted client's protocol helpers)

WORD = re.compile(rb"[A-Za-z_][A-Za-z0-9_]*")


def check_codes(keel, target, cwd):
    p = subprocess.run([keel, "check", "--diag=json", target], cwd=cwd, capture_output=True,
                       text=True, timeout=300)
    codes = []
    for line in p.stdout.splitlines():
        try:
            d = json.loads(line)
        except ValueError:
            continue
        if "code" in d:
            codes.append(d["code"])
    return p.returncode, codes


def apply(text, edits):
    """The text with the protocol edits applied (UTF-16 positions)."""
    lines = text.split("\n")
    offs = []
    for e in edits:
        r = e["range"]
        def off(pos):
            line = lines[pos["line"]]
            prefix = client.from_pos(text, pos, False)
            return sum(len(l.encode()) + 1 for l in lines[: pos["line"]]) + len(prefix.encode())
        offs.append((off(r["start"]), off(r["end"]), e["newText"]))
    b = text.encode()
    for lo, hi, new in sorted(offs, reverse=True):
        b = b[:lo] + new.encode() + b[hi:]
    return b.decode()


def files_of(root):
    out = []
    for d, _, fs in os.walk(root):
        out += [os.path.join(d, f) for f in fs if f.endswith(".kl")]
    return sorted(out)


def main():
    keel, examples = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    targets = []  # (the file to open, the keel check target, the directory to copy)
    for name in sorted(os.listdir(examples)):
        path = os.path.join(examples, name)
        if name.endswith(".kl"):
            targets.append((path, path, None))
        elif os.path.exists(os.path.join(path, "keel.toml")):
            targets.append((os.path.join(path, "src", "main.kl"), path, path))
        elif os.path.isdir(path):
            for sub in sorted(os.listdir(path)):
                p = os.path.join(path, sub)
                if os.path.exists(os.path.join(p, "keel.toml")):
                    targets.append((os.path.join(p, "src", "main.kl"), p, p))
    os.chdir(examples)
    c = client.Client(keel)
    c.request("initialize", {"processId": None, "capabilities": {}})
    c.notify("initialized", {})
    fresh = 0
    for opened, target, package in targets:
        texts = {f: open(f, encoding="utf-8").read() for f in
                 (files_of(os.path.join(package, "src")) if package else [opened])}
        text = texts[opened]
        u = client.uri(opened)
        c.notify("textDocument/didOpen", {"textDocument": {"uri": u, "languageId": "keel",
                                                           "version": 1, "text": text}})
        before = check_codes(keel, target, examples)
        defs = {}  # (uri, line, character) of each definition named in the open file
        for m in WORD.finditer(text.encode()):
            pos = client.to_pos(text, m.start(), False)
            r = c.request("textDocument/definition", {"textDocument": {"uri": u}, "position": pos})
            res = r.get("result")
            if res and res["uri"].startswith("file://"):
                key = (res["uri"], res["range"]["start"]["line"], res["range"]["start"]["character"])
                defs.setdefault(key, pos)
        renamed = 0
        skipped = 0
        for (duri, line, ch), _ in sorted(defs.items()):
            if duri != u and duri[len("file://"):] in texts:  # another module's: open it to ask
                c.notify("textDocument/didOpen", {"textDocument": {
                    "uri": duri, "languageId": "keel", "version": 1,
                    "text": texts[duri[len("file://"):]]}})
            prep = c.request("textDocument/prepareRename", {
                "textDocument": {"uri": duri}, "position": {"line": line, "character": ch}})
            if "error" in prep:
                skipped += 1
                if os.environ.get("KEEL_RENAME_LAW_VERBOSE"):
                    print("  skip %d:%d %s" % (line + 1, ch + 1, prep["error"]["message"]))
                if duri != u:
                    c.notify("textDocument/didClose", {"textDocument": {"uri": duri}})
                continue
            fresh += 1
            new = "zz_renamed_%d" % fresh
            r = c.request("textDocument/rename", {"textDocument": {"uri": duri},
                                                  "position": {"line": line, "character": ch},
                                                  "newName": new})
            if duri != u:
                c.notify("textDocument/didClose", {"textDocument": {"uri": duri}})
            if "error" in r:
                if "T0005" in r["error"]["message"]:
                    skipped += 1
                    if os.environ.get("KEEL_RENAME_LAW_VERBOSE"):
                        print("  skip %d:%d %s" % (line + 1, ch + 1, r["error"]["message"]))
                    continue  # keel-lsp(1): a field a struct pattern names, refused for now
                sys.exit("%s: renaming the definition at %s %d:%d refused: %s" % (
                    os.path.relpath(opened), duri, line + 1, ch + 1, r["error"]["message"]))
            tmp = tempfile.mkdtemp()
            try:
                if package:
                    dst = os.path.join(tmp, "p")
                    shutil.copytree(package, dst, ignore=shutil.ignore_patterns(".keel"))
                    tgt = dst
                    mapping = {f: os.path.join(dst, os.path.relpath(f, package)) for f in texts}
                else:
                    tgt = os.path.join(tmp, os.path.basename(opened))
                    mapping = {opened: tgt}
                for f, t in texts.items():
                    edits = r["result"]["changes"].get(client.uri(f), [])
                    with open(mapping[f], "w", encoding="utf-8") as out:
                        out.write(apply(t, edits))
                after = check_codes(keel, tgt, tmp)
            finally:
                shutil.rmtree(tmp)
            if after != before:
                sys.exit("%s: renaming the definition at %s %d:%d to %s changed `keel check` from "
                         "%s to %s" % (os.path.relpath(opened), duri, line + 1, ch + 1, new,
                                       before, after))
            renamed += 1
        c.notify("textDocument/didClose", {"textDocument": {"uri": u}})
        print("%s: %d renamed, each checks as before; %d not renameable" % (
            os.path.relpath(opened), renamed, skipped))
    c.request("shutdown", None)
    c.notify("exit", None)


if __name__ == "__main__":
    main()
