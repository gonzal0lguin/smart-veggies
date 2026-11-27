"""Minimal S-expression reader/writer for KiCad files."""
import re

_tok = re.compile(r'\s*(?:(\()|(\))|("(?:[^"\\]|\\.)*")|([^\s()"]+))')


class Sym(str):
    """Bare (unquoted) atom."""


def parse(text):
    stack, cur = [], []
    for m in _tok.finditer(text):
        o, c, s, a = m.groups()
        if o:
            stack.append(cur)
            cur = []
        elif c:
            done = cur
            cur = stack.pop()
            cur.append(done)
        elif s is not None:
            cur.append(s[1:-1].replace('\\"', '"').replace("\\n", "\n").replace("\\\\", "\\"))
        elif a is not None:
            cur.append(Sym(a))
    return cur[0]


def q(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n") + '"'


def dump(x, ind=0):
    if isinstance(x, list):
        simple = all(not isinstance(e, list) for e in x)
        if simple:
            return "(" + " ".join(dump(e) for e in x) + ")"
        head = []
        rest = []
        for e in x:
            (rest if (rest or isinstance(e, list)) else head).append(e)
        pad = "\t" * (ind + 1)
        return "(" + " ".join(dump(e) for e in head) + "".join("\n" + pad + dump(e, ind + 1) for e in rest) + "\n" + "\t" * ind + ")"
    if isinstance(x, Sym):
        return str(x)
    if isinstance(x, str):
        return q(x)
    if isinstance(x, float):
        return ("%.4f" % x).rstrip("0").rstrip(".")
    return str(x)


def find(x, key):
    return [e for e in x if isinstance(e, list) and e and e[0] == key]


def first(x, key):
    r = find(x, key)
    return r[0] if r else None
