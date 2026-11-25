"""Expressions of the TI GSPA assembler (the original Midway toolchain), written for our translator.

Numbers: decimal, hex with an H suffix (0FFh), binary with a B suffix (0101b), 'c' character constants.
Operators (GSPA precedence): unary - + ~ !; * / % << >>; + -; < <= > >=; = == !=; &; ^; |.
Values are Python ints; the caller masks them to the width it stores. Built-ins are passed in by the caller.
"""
import re

TOKEN = re.compile(r"""
    (?P<ws>\s+)
  | (?P<num>[0-9][0-9A-Za-z]*)
  | (?P<chr>'(?:[^']|'')*')
  | (?P<str>"(?:[^"]|"")*")
  | (?P<fn>\$[A-Za-z_]+)
  | (?P<name>[A-Za-z_.?#$][A-Za-z0-9_.?#$]*)
  | (?P<op><<|>>|<=|>=|==|!=|[-+*/%&|^~!()<>=,\[\]])
""", re.X)


class ExprError(Exception):
    pass


class Undefined(ExprError):
    """A symbol without a value (yet)."""
    def __init__(self, name):
        super().__init__(f'undefined symbol {name}')
        self.name = name


def number(text):
    t = text
    try:
        if t[-1] in 'hH':
            return int(t[:-1], 16)
        if t[-1] in 'bB' and re.fullmatch(r'[01]+[bB]', t):
            return int(t[:-1], 2)
        if t[-1] in 'qQ' and re.fullmatch(r'[0-7]+[qQ]', t):
            return int(t[:-1], 8)
        return int(t, 10)
    except ValueError:
        raise ExprError(f'bad number {text}')


def tokenize(text):
    out, pos = [], 0
    while pos < len(text):
        m = TOKEN.match(text, pos)
        if not m:
            raise ExprError(f'bad character at {text[pos:]!r}')
        pos = m.end()
        if m.lastgroup != 'ws':
            out.append((m.lastgroup, m.group()))
    return out


BINARY = [
    # GSPA: shifts bind as multiplication (AUDIT.ASM 4<<10+4<<5+7 is 1087h in the L1.30 ROM, not C's 10000000h)
    ('|',), ('^',), ('&',), ('=', '==', '!='), ('<', '<=', '>', '>='), ('+', '-'), ('*', '/', '%', '<<', '>>'),
]


class Parser:
    """lookup(name) -> int (raises Undefined); func(name, args) -> int for $built-ins (args are raw texts)."""

    def __init__(self, text, lookup, func=None):
        self.text = text
        self.toks = tokenize(text)
        self.i = 0
        self.lookup = lookup
        self.func = func

    def peek(self):
        return self.toks[self.i] if self.i < len(self.toks) else (None, None)

    def take(self):
        t = self.peek()
        self.i += 1
        return t

    def parse(self):
        v = self.binary(0)
        if self.i != len(self.toks):
            raise ExprError(f'junk after expression: {self.text!r}')
        return v

    def binary(self, level):
        binary = BINARY
        if level == len(binary):
            return self.unary()
        v = self.binary(level + 1)
        while True:
            k, t = self.peek()
            if k != 'op' or t not in binary[level]:
                return v
            self.take()
            r = self.binary(level + 1)
            v = apply(t, v, r)

    def unary(self):
        k, t = self.peek()
        if k == 'op' and t in ('-', '+', '~', '!'):
            self.take()
            v = self.unary()
            return {'-': -v, '+': v, '~': ~v, '!': int(not v)}[t]
        return self.atom()

    def atom(self):
        k, t = self.take()
        if k == 'num':
            return number(t)
        if (k, t) == ('op', '>'):  # >1F: hex
            k2, t2 = self.take()
            try:
                return int(t2, 16)
            except (TypeError, ValueError):
                raise ExprError(f'bad hex >{t2}')
        if k == 'chr':
            s = t[1:-1].replace("''", "'")
            v = 0
            for ch in s:
                v = (v << 8) | (ord(ch) & 0xFF)
            return v
        if k == 'name':
            return self.lookup(t)
        if k == 'fn':
            if self.func is None:
                raise ExprError(f'built-in {t} not allowed here')
            # raw argument texts up to the matching ')'
            if self.take() != ('op', '('):
                raise ExprError(f'{t} without (')
            depth, start, args = 1, self.i, []
            parts = []
            while self.i < len(self.toks):
                kk, tt = self.toks[self.i]
                if tt == '(':
                    depth += 1
                elif tt == ')':
                    depth -= 1
                    if depth == 0:
                        break
                if tt == ',' and depth == 1:
                    args.append(parts)
                    parts = []
                else:
                    parts.append(tt)
                self.i += 1
            args.append(parts)
            self.i += 1
            return self.func(t.lower(), [''.join(p) for p in args])
        if (k, t) == ('op', '['):  # XY constant [y,x]
            y = self.binary(0)
            if self.take() != ('op', ','):
                raise ExprError(f'bad [y,x] in {self.text!r}')
            x = self.binary(0)
            if self.take() != ('op', ']'):
                raise ExprError(f'missing ] in {self.text!r}')
            return ((y & 0xFFFF) << 16) | (x & 0xFFFF)
        if (k, t) == ('op', '('):
            v = self.binary(0)
            if self.take() != ('op', ')'):
                raise ExprError(f'missing ) in {self.text!r}')
            return v
        if k == 'str':
            s = t[1:-1].replace('""', '"')
            v = 0
            for ch in s:
                v = (v << 8) | (ord(ch) & 0xFF)
            return v
        raise ExprError(f'unexpected {t!r} in {self.text!r}')


def apply(op, a, b):
    if op == '+':
        return a + b
    if op == '-':
        return a - b
    if op == '*':
        return a * b
    if op == '/':
        if b == 0:
            raise ExprError('division by 0')
        q = abs(a) // abs(b)
        return q if (a < 0) == (b < 0) else -q
    if op == '%':
        if b == 0:
            raise ExprError('division by 0')
        return a - apply('/', a, b) * b
    if op == '<<':
        return a << (b & 63)
    if op == '>>':
        return a >> (b & 63)
    if op == '&':
        return a & b
    if op == '|':
        return a | b
    if op == '^':
        return a ^ b
    if op in ('=', '=='):
        return int(a == b)
    if op == '!=':
        return int(a != b)
    if op == '<':
        return int(a < b)
    if op == '<=':
        return int(a <= b)
    if op == '>':
        return int(a > b)
    if op == '>=':
        return int(a >= b)
    raise ExprError(op)


def evaluate(text, lookup, func=None):
    return Parser(text, lookup, func).parse()


def names(text):
    """The symbol names an expression refers to."""
    try:
        toks = tokenize(text)
    except ExprError:
        return []
    out = []
    for i, (k, t) in enumerate(toks):
        if k != 'name':
            continue
        if i and toks[i - 1] == ('op', '>') and (i == 1 or toks[i - 2][0] == 'op' and toks[i - 2][1] != ')'):
            continue  # >F00: a hex number
        out.append(t)
    return out
