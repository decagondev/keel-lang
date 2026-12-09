#!/usr/bin/env python3
"""The VS Code sample extension (tools/editors/vscode, KEEL-102) matches keel-lsp(1): it declares
the `keel` language for `.kl` files with keel-lexical(7)'s comments, runs `<keel.path> lsp` over
stdio, and its JavaScript parses (when node is installed).

Usage: check_vscode.py <repo-root>"""
import json
import os
import re
import shutil
import subprocess
import sys

root = sys.argv[1]
ext = os.path.join(root, "tools", "editors", "vscode")
problems = []


def need(ok, what):
    if not ok:
        problems.append(what)


def load(name):
    with open(os.path.join(ext, name), encoding="utf-8") as f:
        return json.load(f)


pkg = load("package.json")
need(os.path.exists(os.path.join(ext, pkg.get("main", "?"))), "package.json `main` names no file")
langs = pkg.get("contributes", {}).get("languages", [])
keel = [l for l in langs if l.get("id") == "keel"]
need(len(keel) == 1, "package.json declares no `keel` language")
if keel:
    need(keel[0].get("extensions") == [".kl"], "the `keel` language is not for `.kl` files")
    need(os.path.exists(os.path.join(ext, keel[0].get("configuration", "?"))),
         "the language's configuration file is missing")
need("onLanguage:keel" in pkg.get("activationEvents", []), "not activated by the keel language")
setting = pkg.get("contributes", {}).get("configuration", {}).get("properties", {}).get("keel.path")
need(setting is not None and setting.get("default") == "keel", "no `keel.path` setting, default keel")
need("vscode-languageclient" in pkg.get("dependencies", {}), "no vscode-languageclient dependency")

conf = load("language-configuration.json")
need(conf.get("comments", {}).get("lineComment") == "//", "line comments are not `//`")
need("blockComment" not in conf.get("comments", {}), "keel-lexical(7): there are no block comments")

with open(os.path.join(ext, "extension.js"), encoding="utf-8") as f:
    js = f.read()
need(re.search(r'args:\s*\[\s*"lsp"\s*\]', js) is not None, "extension.js does not run `keel lsp`")
need('getConfiguration("keel").get("path", "keel")' in js, "extension.js ignores keel.path")
need('language: "keel"' in js, "extension.js does not select keel documents")

with open(os.path.join(root, "manual", "keel-lsp.1.md"), encoding="utf-8") as f:
    need("tools/editors/vscode" in f.read(), "keel-lsp(1) does not point to tools/editors/vscode")

node = shutil.which("node")
if node:
    p = subprocess.run([node, "--check", os.path.join(ext, "extension.js")], capture_output=True,
                       text=True)
    need(p.returncode == 0, "extension.js does not parse: " + p.stderr.strip())

if problems:
    print("tools/editors/vscode:\n  " + "\n  ".join(problems))
    sys.exit(1)
print("tools/editors/vscode matches keel-lsp(1)" + ("" if node else " (no node: JavaScript unchecked)"))
