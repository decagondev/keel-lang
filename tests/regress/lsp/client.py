#!/usr/bin/env python3
"""A scripted LSP client for keel-lsp(1)'s regression tests (KEEL-102).

    client.py KEEL SCRIPT

runs `KEEL lsp` in the current directory and plays SCRIPT, one command per line, printing what
the server answers in a stable form: paths under the current directory as `<dir>/...`, and
solver times as `N`. Positions are given by a needle: `main.kl "max(3"` is where that text first
starts in the file (`"max(3"+4`: four bytes on). Printed positions are `line:character`, from 1.

    init [utf-8]               initialize (offering utf-8 positions), then initialized
    open PATH                  didOpen with the file's text from disk
    write PATH TEXT            change the file on disk (\\n in TEXT is a newline)
    set PATH TEXT              didChange: the document's whole text (\\n is a newline)
    replace PATH OLD NEW       didChange: the first OLD replaced by NEW
    close PATH                 didClose
    diags                      wait for the server to be idle, then print each file's diagnostics
    proof PATH                 wait for the keel/proofStatus of the document's current version
    hover PATH NEEDLE          print the hover
    definition PATH NEEDLE     print where it goes
    lens PATH                  print the code lenses
    format PATH                print the formatted text, or the error
    prepare PATH NEEDLE        prepareRename
    rename PATH NEEDLE NAME    print the edits, or the error
    edit PATH NEEDLE N TEXT    didChange with a range: the N characters at NEEDLE replaced by TEXT
    raw JSON                   send a message as it is; print the response if it has an id
    garbage TEXT               send TEXT as a message that is no JSON; print the response
    proved PATH                print whether keel/proofStatus came for rising versions only, and
                               the last version it came for
    timed PATH [OLD NEW]       replace (or add a newline), then print whether the proof came
                               within 1 s (KEEL_LSP_PROOF_SECONDS overrides)
    sleep SECONDS              wait, keeping what the server sends meanwhile
    shutdown                   shutdown, then exit; print the exit code
    exit                       exit without shutdown; print the exit code
"""
import json
import os
import queue
import re
import shlex
import subprocess
import sys
import threading
import time

TIMEOUT = 120  # seconds to wait for any one answer: proving under sanitizers is slow


class Client:
    def __init__(self, keel):
        self.p = subprocess.Popen([keel, "lsp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.q = queue.Queue()
        self.next_id = 1
        self.docs = {}  # path -> [text, version]
        self.diags = {}  # uri -> diagnostics
        self.proofs = {}  # uri -> {version: params}
        self.proof_order = {}  # uri -> the versions of each keel/proofStatus, as they came
        self.utf8 = False
        threading.Thread(target=self.reader, daemon=True).start()

    def reader(self):
        out = self.p.stdout
        while True:
            length = None
            while True:
                line = out.readline()
                if not line:
                    self.q.put(None)
                    return
                line = line.rstrip(b"\r\n")
                if not line:
                    break
                k, _, v = line.partition(b":")
                if k.strip().lower() == b"content-length":
                    length = int(v)
            self.q.put(json.loads(out.read(length)))

    def send(self, msg):
        body = json.dumps(msg).encode()
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.p.stdin.flush()

    def take(self, until):
        """Reads messages, keeping notifications, until until(message) holds; returns it."""
        deadline = time.time() + TIMEOUT
        while True:
            left = deadline - time.time()
            if left <= 0:
                sys.exit("client.py: no answer in time")
            try:
                m = self.q.get(timeout=left)
            except queue.Empty:
                sys.exit("client.py: no answer in time")
            if m is None:
                sys.exit("client.py: the server ended")
            if m.get("method") == "textDocument/publishDiagnostics":
                self.diags[m["params"]["uri"]] = m["params"]["diagnostics"]
            elif m.get("method") == "keel/proofStatus":
                self.proofs.setdefault(m["params"]["uri"], {})[m["params"]["version"]] = m["params"]
                self.proof_order.setdefault(m["params"]["uri"], []).append(m["params"]["version"])
            elif m.get("method") == "workspace/codeLens/refresh":
                self.send({"jsonrpc": "2.0", "id": m["id"], "result": None})
            if until(m):
                return m

    def request(self, method, params):
        i = self.next_id
        self.next_id += 1
        self.send({"jsonrpc": "2.0", "id": i, "method": method, "params": params})
        return self.take(lambda m: m.get("id") == i and "method" not in m)

    def notify(self, method, params):
        self.send({"jsonrpc": "2.0", "method": method, "params": params})

    def sync(self):
        """A request the server answers after everything sent before it: a barrier."""
        self.request("$/keel-sync", {})


def uri(path):
    return "file://" + os.path.abspath(path)


def unescape(s):
    return s.replace("\\n", "\n")


def shown(text):
    """Absolute paths and URIs under the current directory as <dir>; times as N."""
    cwd = os.getcwd()
    text = text.replace("file://" + cwd, "<dir>").replace(cwd, "<dir>")
    text = re.sub(r"proven in \d+ ms", "proven in N ms", text)
    return text


def utf16_len(s):
    return len(s.encode("utf-16-le")) // 2


def to_pos(text, offset, utf8):
    """A byte offset into the UTF-8 `text` as a protocol position."""
    b = text.encode()[:offset]
    lines = b.split(b"\n")
    last = lines[-1].decode(errors="ignore")
    return {"line": len(lines) - 1, "character": len(lines[-1]) if utf8 else utf16_len(last)}


def from_pos(text, pos, utf8):
    line = text.split("\n")[pos["line"]] if pos["line"] < text.count("\n") + 1 else ""
    if utf8:
        return line.encode()[: pos["character"]].decode(errors="ignore")
    units = 0
    out = ""
    for ch in line:
        if units >= pos["character"]:
            break
        units += utf16_len(ch)
        out += ch
    return out


def col(text, pos, utf8):
    """`line:character`, both from 1, the character counted in code points."""
    return "%d:%d" % (pos["line"] + 1, len(from_pos(text, pos, utf8)) + 1)


def where(text, rng, utf8):
    return col(text, rng["start"], utf8) + "-" + col(text, rng["end"], utf8)


class Script:
    def __init__(self, keel):
        self.c = Client(keel)

    def text(self, path):
        if path in self.c.docs:
            return self.c.docs[path][0]
        with open(path, encoding="utf-8") as f:
            return f.read()

    def text_of_uri(self, u):
        for path in self.c.docs:
            if uri(path) == u:
                return self.c.docs[path][0]
        p = u[len("file://"):]
        if os.path.exists(p):
            with open(p, encoding="utf-8") as f:
                return f.read()
        return ""

    def at(self, path, needle):
        m = re.fullmatch(r'(.*?)(?:\+(\d+))?', needle)
        n, k = unescape(m.group(1)), int(m.group(2) or 0)
        t = self.text(path)
        i = t.encode().find(n.encode())
        if i < 0:
            sys.exit("client.py: no %r in %s" % (n, path))
        return {"textDocument": {"uri": uri(path)}, "position": to_pos(t, i + k, self.c.utf8)}

    def change(self, path, text):
        d = self.c.docs[path]
        d[0] = text
        d[1] += 1
        self.c.notify("textDocument/didChange", {
            "textDocument": {"uri": uri(path), "version": d[1]},
            "contentChanges": [{"text": text}]})

    def wait_proof(self, path):
        u = uri(path)
        v = self.c.docs[path][1]
        if v not in self.c.proofs.get(u, {}):
            self.c.take(lambda m: v in self.c.proofs.get(u, {}))
        return self.c.proofs[u][v]

    def error(self, r):
        print("  error %d: %s" % (r["error"]["code"], shown(r["error"]["message"])))

    def run(self, line):
        cmd = line.split(None, 1)[0]
        if cmd in ("raw", "garbage"):
            args = [line.split(None, 1)[1]]  # the rest of the line, as it is
        else:
            args = shlex.split(line)[1:]
        print("> " + shown(line))
        c = self.c
        if cmd == "init":
            c.utf8 = args == ["utf-8"]
            caps = {"workspace": {"codeLens": {"refreshSupport": True}}}
            if c.utf8:
                caps["general"] = {"positionEncodings": ["utf-8", "utf-16"]}
            r = c.request("initialize", {"processId": None, "rootUri": uri("."),
                                         "capabilities": caps})
            res = r["result"]
            print("  " + res["capabilities"]["positionEncoding"] + " " +
                  " ".join(sorted(k for k in res["capabilities"] if k.endswith("Provider"))))
            c.notify("initialized", {})
        elif cmd == "open":
            t = self.text(args[0])
            c.docs[args[0]] = [t, 1]
            c.notify("textDocument/didOpen", {"textDocument": {
                "uri": uri(args[0]), "languageId": "keel", "version": 1, "text": t}})
        elif cmd == "write":
            os.makedirs(os.path.dirname(args[0]) or ".", exist_ok=True)
            with open(args[0], "w", encoding="utf-8") as f:
                f.write(unescape(args[1]))
        elif cmd == "set":
            self.change(args[0], unescape(args[1]))
        elif cmd == "replace":
            t = self.text(args[0])
            old, new = unescape(args[1]), unescape(args[2])
            if old not in t:
                sys.exit("client.py: no %r in %s" % (old, args[0]))
            self.change(args[0], t.replace(old, new, 1))
        elif cmd == "close":
            del c.docs[args[0]]
            c.notify("textDocument/didClose", {"textDocument": {"uri": uri(args[0])}})
        elif cmd == "diags":
            c.sync()
            for u in sorted(c.diags):
                t = self.text_of_uri(u)
                print("  " + shown(u) + ": " + str(len(c.diags[u])))
                for d in c.diags[u]:
                    msg = shown(d["message"]).replace("\n", "\n      ")
                    print("    %s %s %d %s" % (where(t, d["range"], c.utf8), d["code"],
                                               d["severity"], msg))
                    for rel in d.get("relatedInformation", []):
                        rt = self.text_of_uri(rel["location"]["uri"])
                        print("      related %s %s: %s" % (
                            shown(rel["location"]["uri"]),
                            where(rt, rel["location"]["range"], c.utf8), rel["message"]))
        elif cmd == "proof":
            st = self.wait_proof(args[0])
            for f in st["functions"]:
                print("  %s line %d: %s%s" % (f["name"], f["line"] + 1, f["status"],
                                             " " + " ".join(f["codes"]) if f["codes"] else ""))
        elif cmd == "timed":
            t = self.text(args[0])
            start = time.time()
            if len(args) == 1:
                self.change(args[0], t + "\n")  # an edit that changes no proof
            else:
                self.change(args[0], t.replace(unescape(args[1]), unescape(args[2]), 1))
            st = self.wait_proof(args[0])
            took = time.time() - start
            limit = float(os.environ.get("KEEL_LSP_PROOF_SECONDS", "1"))
            print("  in time: %s (%s)" % ("yes" if took <= limit else "NO, %.2fs" % took,
                                           ", ".join(f["status"] for f in st["functions"])))
        elif cmd == "hover":
            r = c.request("textDocument/hover", self.at(args[0], args[1]))
            if "error" in r:
                self.error(r)
            elif r["result"] is None:
                print("  nothing")
            else:
                print("  " + where(self.text(args[0]), r["result"]["range"], c.utf8))
                for ln in r["result"]["contents"]["value"].split("\n"):
                    print("  | " + ln)
        elif cmd == "definition":
            r = c.request("textDocument/definition", self.at(args[0], args[1]))
            res = r.get("result")
            if res is None:
                print("  nothing")
            else:
                t = self.text_of_uri(res["uri"])
                print("  " + shown(res["uri"]) + " " + where(t, res["range"], c.utf8))
        elif cmd == "lens":
            r = c.request("textDocument/codeLens", {"textDocument": {"uri": uri(args[0])}})
            for lens in r["result"]:
                print("  line %d: %s" % (lens["range"]["start"]["line"] + 1,
                                         shown(lens["command"]["title"])))
        elif cmd == "format":
            r = c.request("textDocument/formatting", {"textDocument": {"uri": uri(args[0])},
                                                      "options": {"tabSize": 4,
                                                                  "insertSpaces": True}})
            if "error" in r:
                self.error(r)
            elif not r["result"]:
                print("  no change")
            else:
                for e in r["result"]:
                    print("  " + where(self.text(args[0]), e["range"], c.utf8) + ":")
                    for ln in e["newText"].rstrip("\n").split("\n"):
                        print("  | " + ln)
        elif cmd == "prepare":
            r = c.request("textDocument/prepareRename", self.at(args[0], args[1]))
            if "error" in r:
                self.error(r)
            else:
                print("  %s %s" % (where(self.text(args[0]), r["result"]["range"], c.utf8),
                                   r["result"]["placeholder"]))
        elif cmd == "rename":
            p = self.at(args[0], args[1])
            p["newName"] = args[2]
            r = c.request("textDocument/rename", p)
            if "error" in r:
                self.error(r)
            elif not r["result"]["changes"]:
                print("  no edits")
            else:
                for u, edits in sorted(r["result"]["changes"].items()):
                    t = self.text_of_uri(u)
                    print("  " + shown(u) + ": " + ", ".join(
                        where(t, e["range"], c.utf8) + " " + e["newText"] for e in edits))
        elif cmd == "edit":
            p = self.at(args[0], args[1])
            t = self.text(args[0])
            start = t.encode().find(unescape(re.fullmatch(r'(.*?)(?:\+\d+)?', args[1]).group(1)).encode())
            chars = t.encode()[start:].decode()[: int(args[2])]
            end = to_pos(t, start + len(chars.encode()), c.utf8)
            new = t.encode()[:start].decode() + unescape(args[3]) + t.encode()[start + len(chars.encode()):].decode()
            d = c.docs[args[0]]
            d[0] = new
            d[1] += 1
            c.notify("textDocument/didChange", {
                "textDocument": {"uri": uri(args[0]), "version": d[1]},
                "contentChanges": [{"range": {"start": p["position"], "end": end},
                                    "text": unescape(args[3])}]})
        elif cmd == "garbage":
            body = args[0].encode()
            c.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
            c.p.stdin.flush()
            r = c.take(lambda m: "error" in m and "method" not in m)
            print("  error %d" % r["error"]["code"])
        elif cmd == "proved":
            self.wait_proof(args[0])
            u = uri(args[0])
            order = c.proof_order.get(u, [])
            print("  rising: %s; last: %d" % ("yes" if order == sorted(set(order)) else "NO " + str(order),
                                             order[-1]))
        elif cmd == "raw":
            msg = json.loads(args[0])
            c.send(msg)
            if "id" in msg:
                r = c.take(lambda m: m.get("id") == msg["id"] and "method" not in m)
                print("  " + shown(json.dumps({k: r[k] for k in ("result", "error") if k in r},
                                              sort_keys=True)))
        elif cmd == "sleep":
            end = time.time() + float(args[0])
            while time.time() < end:
                try:
                    m = c.q.get(timeout=max(0.01, end - time.time()))
                except queue.Empty:
                    break
                c.q.put(m)
                c.take(lambda _m: True)  # file it as take() does
        elif cmd == "shutdown":
            r = c.request("shutdown", None)
            print("  " + json.dumps(r.get("result")))
            c.notify("exit", None)
            print("  exit %d" % c.p.wait(timeout=TIMEOUT))
        elif cmd == "exit":
            c.notify("exit", None)
            print("  exit %d" % c.p.wait(timeout=TIMEOUT))
        else:
            sys.exit("client.py: unknown command " + cmd)


def main():
    keel, script = sys.argv[1], sys.argv[2]
    s = Script(keel)
    with open(script, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.strip() and not line.lstrip().startswith("#"):
                s.run(line)
    if s.c.p.poll() is None:
        s.c.p.stdin.close()
        print("end of input: exit %d" % s.c.p.wait(timeout=TIMEOUT))


if __name__ == "__main__":
    main()
