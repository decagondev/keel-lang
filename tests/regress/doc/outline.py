#!/usr/bin/env python3
"""A keel doc page as a readable outline, for goldens (KEEL-101): the page's main content, one
element a line. Inline markup is shown as Markdown again (`code`, *em*, **strong**, [t](u)), so a
golden shows both what the page says and how it marked it up.

usage: outline.py page.html
"""
import html.parser
import sys


class Outline(html.parser.HTMLParser):
    def __init__(self):
        super().__init__()
        self.in_main = False
        self.stack = []
        self.text = ""
        self.lines = []
        self.href = []

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        if tag == "main":
            self.in_main = True
        if not self.in_main:
            return
        if tag in ("h1", "h3", "p", "li", "pre", "td", "th"):
            self.text = ""
        if tag == "section":
            self.lines.append(f"[entry #{a.get('id')}]")
        is_mark = tag == "span" and "mark" in (a.get("class") or "").split()
        if is_mark:
            self.text += "{"
        if tag == "span" and a.get("class") == "src":
            self.text += "@"
        if tag == "code" and self.stack and self.stack[-1][0] not in ("pre", "h3"):
            self.text += "`"
        if tag == "em":
            self.text += "*"
        if tag == "strong":
            self.text += "**"
        if tag == "a":
            self.text += "["
            self.href.append(a.get("href", ""))
        self.stack.append((tag, is_mark))

    def handle_endtag(self, tag):
        if tag == "main":
            self.in_main = False
        if not self.in_main:
            return
        _, was_mark = self.stack.pop() if self.stack else (tag, False)
        if was_mark:
            self.text += "} "
        if tag == "code" and self.stack and self.stack[-1][0] not in ("pre", "h3"):
            self.text += "`"
        if tag == "em":
            self.text += "*"
        if tag == "strong":
            self.text += "**"
        if tag == "a":
            self.text += "](" + self.href.pop() + ")"
        prefix = {"h1": "# ", "h3": "### ", "p": "", "li": "- ", "pre": "", "td": "| ", "th": "| "}
        if tag in prefix:
            for line in (self.text.strip("\n").split("\n") if tag == "pre" else [self.text.strip()]):
                self.lines.append(("    " if tag == "pre" else prefix[tag]) + line)
            self.text = ""

    def handle_data(self, data):
        if self.in_main:
            self.text += data


o = Outline()
o.feed(open(sys.argv[1], encoding="utf-8").read())
print("\n".join(o.lines))
