"""Our assembler for the original Midway source (TI GSPA dialect + Midway's preasm), written for the translator.

    python tools/xlat/xasm.py [--orig DIR] [--gen DIR] [--out DIR] [--module NAME]

Reads the link list (WRESTLE.CMD), assembles every module, links them at the original addresses and writes
OUT/rom.bin (0xFF000000-0xFFFFFFFF, like the reference), OUT/symbols.txt ("ADDR NAME", bit addresses),
OUT/program.txt (every instruction and data item: address, size, module, text) for the code generator.

Stages:
  read    files are looked up case-insensitively in GEN (generated tables) then ORIG;
  preasm  "#name" locals: a "#*" header line in the module's own source opens a new scope;
  expand  includes, .if/.else/.endif, .macro (":p:" forced and plain-name substitution, "name?" unique labels,
          extra arguments go to the last parameter), .loop, .asg/.eval/.var, $symlen/$symcmp/$isreg/$isname;
  layout  statements per section; passes until label offsets settle (jumps start short and only grow);
  link    sections in link order (.text then .data in ROM at 0xFF800000; unzip, FIXED, OFIXED, .bss in RAM at
          0x01000000; VECTORS at 0xFFFFFC00), then the final encoding with every value known.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xexpr  # noqa: E402
import xisa  # noqa: E402

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))


class AsmError(Exception):
    pass


# ---------------------------------------------------------------- files

class Files:
    def __init__(self, dirs):
        self.index = {}
        self.edits = []  # (file name lower, mode, regex, text)
        self.add_dirs(dirs)
        self.cache = {}
        self.origin = {}  # edited file (lower) -> per line: its number in the file as it is, 0 if an edit added it

    def add_dirs(self, dirs):
        for d in reversed(dirs):  # earlier dirs win
            for f in os.listdir(d):
                p = os.path.join(d, f)
                if os.path.isfile(p):
                    self.index[f.lower()] = p

    def lines(self, name):
        key = name.strip().strip('"').lower()
        if key not in self.index:
            raise AsmError(f'file not found: {name}')
        if key not in self.cache:
            with open(self.index[key], 'rb') as f:
                text = f.read().decode('latin-1')
            text = text.split('\x1a')[0]  # DOS end of file
            lines = text.replace('\r\n', '\n').replace('\r', '\n').split('\n')
            origin = None
            for fname, mode, rx, rep in self.edits:
                if fname == key:
                    if origin is None:
                        origin = list(range(1, len(lines) + 1))
                    lines, origin = apply_edit(lines, mode, rx, rep, origin)
            if origin is not None:
                self.origin[key] = origin
            self.cache[key] = lines
        return self.cache[key]


def apply_edit(lines, mode, rx, rep, origin):
    """A source edit: "sub" replaces the match on each matching line, "after"/"before" add lines next to it (the
    replacement text takes \\1 groups and \\n / \\t escapes). origin: the lines' numbers in the file as it is (0: an
    edit added it), returned with the lines; a "sub" keeps the number on the line that is still the old one."""
    out, out_origin = [], []
    pat = re.compile(rx)
    for line, o in zip(lines, origin):
        m = pat.search(line)
        if not m:
            out.append(line)
            out_origin.append(o)
            continue
        if mode == 'sub':
            new = pat.sub(rep, line).split('\n')
            keep = next((k for k, t in enumerate(new) if t.strip() == line.strip()), None)
            if keep is None:  # "#label<tab>the line"
                keep = next((k for k, t in enumerate(new) if t.strip().endswith(line.strip())), None)
            out.extend(new)
            out_origin.extend(o if k == keep else 0 for k in range(len(new)))
        elif mode == 'after':
            new = m.expand(rep).split('\n')
            out.append(line)
            out.extend(new)
            out_origin.extend([o] + [0] * len(new))
        elif mode == 'before':
            new = m.expand(rep).split('\n')
            out.extend(new)
            out.append(line)
            out_origin.extend([0] * len(new) + [o])
        else:
            raise AsmError(f'unknown edit mode {mode}')
    return out, out_origin


def read_extras(path, files, modules):
    """A list of source edits and extra modules (the format of the engine's extras.txt: include FILE, srcdir DIR,
    module NAME, edit FILE MODE REGEX TEXT, tab-separated). Our own edits: tools/xlat/fixes.txt."""
    base = os.path.dirname(path)
    for raw in open(path, encoding='utf-8'):
        line = raw.rstrip('\n')
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        word = line.split(None, 1)[0]
        if word == 'include':
            read_extras(line.split(None, 1)[1].strip(), files, modules)
        elif word == 'srcdir':
            files.add_dirs([os.path.join(base, line.split(None, 1)[1].strip())])
        elif word == 'module':
            modules.append(line.split(None, 1)[1].strip())
        elif word == 'edit':
            parts = line.split('\t')
            files.edits.append((parts[1].lower(), parts[2], parts[3], parts[4] if len(parts) > 4 else ''))
        else:
            raise AsmError(f'{path}: unknown line {line!r}')


# ---------------------------------------------------------------- preasm

LOCAL = re.compile(r'(?<![\w#$?])#(\w+)')


class Preasm:
    """Midway's preasm: "#name" is local to the scope opened by the last "#*" header line."""

    def __init__(self):
        self.scope = 0

    def module(self, lines):
        out = []
        for line in lines:
            if line.startswith('#*'):
                self.scope += 1
                out.append('*' + line[1:])
                continue
            out.append(self.rename(line))
        return out

    def rename(self, line):
        # not inside quotes or comments
        res, i, q = [], 0, None
        code, comment = split_comment(line)
        parts = re.split(r'("(?:[^"]|"")*"|\'(?:[^\']|\'\')*\')', code)
        for k, part in enumerate(parts):
            if k % 2:
                res.append(part)
            else:
                res.append(LOCAL.sub(lambda m: f'__blk{self.scope}#{m.group(1)}', part))
        return ''.join(res) + comment


def split_comment(line):
    """(code, comment) with the comment starting at the first ';' outside quotes; '*' in column 1 is a comment."""
    if line[:1] in ('*', ';'):
        return '', line
    q = None
    for i, ch in enumerate(line):
        if q:
            if ch == q:
                q = None
        elif ch in '"\'':
            # an apostrophe right after a name char is not a quote opener in comments-free code? keep simple
            q = ch
        elif ch == ';':
            return line[:i], line[i:]
    return line, ''


# ---------------------------------------------------------------- statements

class Stmt:
    __slots__ = ('kind', 'sect', 'arg', 'loc', 'idx', 'size', 'off', 'long', 'words', 'label')

    def __init__(self, kind, sect, arg, loc, idx):
        self.kind, self.sect, self.arg, self.loc, self.idx = kind, sect, arg, loc, idx
        self.size, self.off, self.long, self.words, self.label = 0, (None if kind == 'label' else 0), False, None, None


IDENT = re.compile(r'[A-Za-z_$][\w$]*\??(?:\d+)?')
SUBST_NAME = re.compile(r'(?<![\w$#?.@])([A-Za-z_][\w$]*)(?![\w$?#])')
FORCED = re.compile(r':([A-Za-z_$][\w$?]*)(?:\.[A-Za-z])?(?:\(([^():]*)\))?:')
DIRECTIVE_IGNORE = {'.title', '.file', '.option', '.width', '.mnolist', '.mlist', '.list', '.nolist', '.page',
                    '.length', '.sslist', '.ssnolist', '.newblock', '.drlist', '.drnolist', '.version', '.tab',
                    '.fclist', '.fcnolist'}


class Module:
    def __init__(self, name, asm):
        self.name = name
        self.asm = asm
        self.stmts = []
        self.sect = '.text'
        self.consts = {}      # name -> [(stmt index, int or str expr)]
        self.const_loc = {}   # name -> where it is first defined ("FILE:line", ">macro" for a macro's expansion)
        self.labels = {}      # name -> Stmt (kind 'label')
        self.bss = []         # (name, size bits)
        self.defs = set()     # exported names
        self.subst = {}       # global substitution symbols
        self.frames = []      # macro frames: dict
        self.errors = []
        self.sizes = {}       # section -> size in bits
        self.bases = {}       # section -> address (link)
        self.bss_off = {}
        self.extra = False
        self.uid = 0          # per module: scopes, macro expansions and "$" markers take numbers (__blkN#name, $ -> __hereN)
        self.scope = ''

    # ---------- substitution symbols
    def sub_lookup(self, name):
        for fr in reversed(self.frames):
            if name in fr:
                return fr[name]
        return self.subst.get(name)

    def sub_set(self, name, value):
        for fr in reversed(self.frames):
            if name in fr:
                fr[name] = value
                return
        self.subst[name] = value

    def forced(self, text):
        def rep(m):
            v = self.sub_lookup(m.group(1))
            if v is None:
                return m.group(0)
            if m.group(2) is not None:
                args = [self.eval_now(a) for a in m.group(2).split(',')]
                start = args[0]
                ln = args[1] if len(args) > 1 else 1
                return v[start - 1:start - 1 + ln]
            return v
        for _ in range(8):
            t = FORCED.sub(rep, text)
            if t == text:
                break
            text = t
        return text

    def plain(self, text):
        """Plain-name substitution outside quotes and outside $function(...) arguments."""
        if not self.subst and not any(self.frames):
            return text
        out = []
        parts = re.split(r'("(?:[^"]|"")*"|\'(?:[^\']|\'\')*\'|\$[A-Za-z]+\s*\([^()]*\))', text)
        for k, part in enumerate(parts):
            if k % 2:
                out.append(part)
                continue
            for _ in range(8):
                t = SUBST_NAME.sub(lambda m: self.sub_lookup(m.group(1)) if self.sub_lookup(m.group(1)) is not None
                                   else m.group(0), part)
                if t == part:
                    break
                part = t
            out.append(part)
        return ''.join(out)

    # ---------- evaluation
    def builtin(self, name, args):
        def text_of(a):
            a = a.strip()
            if a.startswith('"') and a.endswith('"'):
                return a[1:-1]
            v = self.sub_lookup(a)
            return v if v is not None else a
        if name == '$symlen':
            return len(text_of(args[0]))
        if name == '$symcmp':
            a, b = text_of(args[0]), text_of(args[1])
            return (a > b) - (a < b)
        if name == '$isreg':
            return int(xisa.is_reg(text_of(args[0])))
        if name == '$isname':
            return int(bool(re.fullmatch(r'[A-Za-z_$][\w$?.#]*', text_of(args[0]))) and
                       not xisa.is_reg(text_of(args[0])))
        if name == '$isdefed':
            return int(text_of(args[0]) in self.consts or text_of(args[0]) in self.labels)
        raise AsmError(f'unknown built-in {name}')

    def const_value(self, name, at):
        defs = self.consts[name]
        chosen = defs[0]
        for d in defs:
            if d[0] <= at:
                chosen = d
        v = chosen[1]
        if isinstance(v, int):
            return v
        return self.eval_expr(v, at, chosen[0])

    def eval_now(self, text):
        """At expansion time: constants only (labels are not placed yet)."""
        at = len(self.stmts)

        def lookup(n):
            if n in self.consts:
                return self.const_value(n, at)
            raise xexpr.Undefined(n)
        return xexpr.evaluate(self.plain(text), lookup, self.builtin)

    def eval_expr(self, text, at, pc=None, depth=0):
        if depth > 50:
            raise AsmError(f'recursive definition in {text}')

        def lookup(n):
            if n == '$':
                if pc is None:
                    raise xexpr.Undefined('$')
                return pc
            if n in self.consts:
                return self.const_value(n, at)
            if n in self.labels:
                return self.label_value(n)
            v = self.asm.global_value(n, self)
            if v is None:
                raise xexpr.Undefined(n)
            return v
        return xexpr.evaluate(text, lookup, self.builtin)

    def relocatable(self, text, at, depth=0, pc=None):
        """Whether an expression depends on an address (a label, $, or a constant defined from one); GSPA keeps
        such values to the linker, so they take the 32-bit forms. A difference of this
        module's labels placed before the instruction (MASTER_SOUND_TABLE-DEFAULT_SOUND_TABLE) is a number."""
        if depth > 20:
            return False
        if depth == 0 and pc is not None and self.label_difference(text, at, pc):
            return False
        for n in xexpr.names(text):
            if n == '$' or n in self.labels:
                return True
            if n in self.consts:
                if self.consts[n][0][0] > at:  # defined further down: unknown when GSPA sized this
                    return True
                v = self.consts[n][-1][1]
                if isinstance(v, str) and self.relocatable(v, at, depth + 1):
                    return True
            else:  # defined in another module: GSPA assembled each module alone, so the linker fills it in
                return True
        return False

    def label_difference(self, text, at, pc):
        """The value does not move with the module (labels that cancel), and every label in it is this module's and
        placed before statement `at` (known to a two-pass assembler when it sizes the instruction)."""
        seen, todo = set(), list(xexpr.names(text))
        while todo:
            n = todo.pop()
            if n in seen:
                continue
            seen.add(n)
            if n == '$':
                continue
            if n in self.labels:
                if self.labels[n].idx > at:
                    return False
            elif n in self.consts:
                if self.consts[n][0][0] > at:
                    return False
                v = self.consts[n][-1][1]
                if isinstance(v, str):
                    todo.extend(xexpr.names(v))
            elif self.sub_lookup(n) is None:
                return False  # another module's
        if not any(n == '$' or n in self.labels for n in seen):
            return False  # no address in it at all: the other rules decide
        try:
            v0 = self.eval_expr(text, at, pc)
            self.move_test = 0x100000
            v1 = self.eval_expr(text, at, pc + 0x100000)
        except (xexpr.Undefined, xexpr.ExprError):
            return False
        finally:
            self.move_test = 0
        return v0 == v1

    def label_value(self, name):
        st = self.labels[name]
        base = self.bases.get(st.sect)
        if base is None:
            base = self.asm.fake_base(st.sect)
        if st.off is None:  # not placed yet (a forward label in the first pass)
            raise xexpr.Undefined(name)
        base += getattr(self, 'move_test', 0)  # label_difference: the module moved
        if st.label != getattr(self, 'pass_no', None):  # placed in the last pass: moved as much as we have so far
            return base + st.off + self.shift.get(st.sect, 0)
        return base + st.off

    # ---------- expansion
    def emit(self, kind, arg, loc):
        st = Stmt(kind, self.sect, arg, loc, len(self.stmts))
        self.stmts.append(st)
        return st

    def define_label(self, name, loc):
        if name in self.labels or name in self.consts:
            self.errors.append(f'{loc}: {name} defined twice')
            return
        st = self.emit('label', name, loc)
        self.labels[name] = st

    def run(self, lines, loc_name, top=False):
        """Process lines (a file or a macro body) at the current state. top: the module's own file, where preasm's
        "#*" header lines open the scopes of "#name" locals."""
        i = 0
        n = len(lines)
        cond = []  # stack of [active, taken, parent_active]
        while i < n:
            raw = lines[i]
            loc = f'{loc_name}:{i + 1}'
            i += 1
            active = all(c[0] for c in cond)
            if top and raw.startswith('#*'):  # preasm works on the text: inside a false .if too
                self.uid += 1
                self.scope = f'__blk{self.uid}'
                continue
            if '#' in raw:
                raw = self.rename_locals(raw)
            code, _ = split_comment(raw)
            if not code.strip():
                continue
            # directive name for conditional handling (before substitution)
            m = re.match(r'^(\S*)\s*(\S*)', code)
            first = re.match(r'^\s*(\.?\w+)', code)
            label_field = code[0] not in ' \t'
            head = code.split()
            mnem = (head[1] if label_field and len(head) > 1 else head[0]) if head else ''
            ml = mnem.lower()
            if ml in ('.if', '.elseif', '.else', '.endif'):
                if ml == '.if':
                    if active:
                        v = self.cond_value(code, loc)
                        cond.append([v, v, True])
                    else:
                        cond.append([False, True, False])
                elif ml == '.elseif':
                    c = cond[-1]
                    if c[2] and not c[1]:
                        v = self.cond_value(code, loc)
                        c[0], c[1] = v, v or c[1]
                    else:
                        c[0] = False
                elif ml == '.else':
                    c = cond[-1]
                    c[0] = c[2] and not c[1]
                    c[1] = True
                else:
                    cond.pop()
                continue
            if not active:
                if ml == '.macro':  # skip the whole definition
                    i = self.skip_block(lines, i, '.macro', '.endm')
                elif ml == '.loop':
                    i = self.skip_block(lines, i, '.loop', '.endloop')
                continue
            if ml == '.macro':
                name = head[0] if label_field else None
                params = [p.strip() for p in xisa.split_ops(code.split(None, 2)[2])] if len(head) > 2 else []
                body_end = self.skip_block(lines, i, '.macro', '.endm')
                self.asm.macros[name.lower()] = (params, lines[i:body_end - 1], loc)
                i = body_end
                continue
            if ml == '.loop':
                end = self.skip_block(lines, i, '.loop', '.endloop')
                body = lines[i:end - 1]
                arg = code.split(None, 1)[1] if len(head) > 1 else '1024'
                count = self.eval_now(self.forced(arg.strip()))
                for _ in range(count):
                    if self.run(body, loc + '(loop)') == 'break':
                        break
                i = end
                continue
            if ml == '.end':
                break
            r = self.statement(code, loc)
            if r == 'end':
                break
        if cond:
            self.errors.append(f'{loc_name}: .if without .endif')

    def rename_locals(self, line):
        """preasm: "#name" -> "<scope>#name" (outside quotes and comments)."""
        code, comment = split_comment(line)
        parts = re.split(r'("(?:[^"]|"")*"|\'(?:[^\']|\'\')*\')', code)
        out = []
        for k, part in enumerate(parts):
            out.append(part if k % 2 else LOCAL.sub(lambda m: f'{self.scope}#{m.group(1)}', part))
        return ''.join(out) + comment

    def here(self, text, loc):
        """A "$" in an expression: a label at this statement names the location (one per statement)."""
        parts = re.split(r'("(?:[^"]|"")*"|\'(?:[^\']|\'\')*\')', text)  # not inside quotes
        if not any(re.search(r'\$(?!\w)', p) for p in parts[0::2]):
            return text
        self.uid += 1
        name = f'__here{self.uid}'
        self.define_label(name, loc)
        return ''.join(p if k % 2 else re.sub(r'\$(?!\w)', name, p) for k, p in enumerate(parts))

    def skip_block(self, lines, i, opener, closer):
        depth = 1
        while i < len(lines):
            code, _ = split_comment(lines[i])
            i += 1
            words = code.split()
            if not words:
                continue
            w = [x.lower() for x in words[:2]]
            if opener in w:
                depth += 1
            elif closer in w:
                depth -= 1
                if depth == 0:
                    return i
        raise AsmError(f'{opener} without {closer}')

    def cond_value(self, code, loc):
        code = self.forced(code)
        arg = re.split(r'\.(?:if|elseif)\b', code, maxsplit=1, flags=re.I)[1].strip()
        try:
            return bool(self.eval_now(arg))
        except xexpr.ExprError as e:
            # GSPA tolerated a stray ')'
            if arg.count(')') > arg.count('('):
                return bool(self.eval_now(arg[::-1].replace(')', '', 1)[::-1]))
            raise AsmError(f'{loc}: .if {arg}: {e}')

    def statement(self, code, loc):
        code = self.forced(code)
        label = None
        if code[0] not in ' \t':
            parts = code.split(None, 1)
            label = parts[0].rstrip(':')
            rest = parts[1] if len(parts) > 1 else ''
        else:
            rest = code.strip()
        if label is not None and ':' in label:  # "label:mnem"
            label, tail = label.split(':', 1)
            rest = (tail + ' ' + rest).strip()
        parts = rest.split(None, 1)
        mnem = parts[0] if parts else ''
        ops_text = parts[1].strip() if len(parts) > 1 else ''
        ml = mnem.lower()

        if ml in ('set', 'equ'):
            ml = '.' + ml
        if ml in ('.set', '.equ'):
            text = self.here(self.plain(ops_text), loc)  # "$": the location of the definition
            try:
                v = self.eval_now(text)
            except xexpr.ExprError:
                v = text
            self.consts.setdefault(label, []).append((len(self.stmts), v))
            self.const_loc.setdefault(label, loc)
            return
        if ml == '.asg':
            ops = xisa.split_ops(ops_text)
            val = ops[0]
            if val.startswith('"') and val.endswith('"'):
                val = val[1:-1]
            else:
                val = self.plain(val)
            self.sub_set(ops[1].strip(), val)
            return
        if ml == '.eval':
            ops = xisa.split_ops(ops_text)
            self.sub_set(ops[1].strip(), str(self.eval_now(ops[0])))
            return
        if ml == '.var':
            for name in xisa.split_ops(ops_text):
                (self.frames[-1] if self.frames else self.subst)[name.strip()] = ''
            return
        if ml == '.break':
            return 'break'

        if label is not None and ml.lower() not in self.asm.macros:
            self.define_label(label, loc)
        if not mnem:
            return
        if ml in self.asm.macros:
            if label is not None:
                self.define_label(label, loc)
            return self.expand_macro(ml, ops_text, loc)
        if ml in DIRECTIVE_IGNORE:
            return
        if ml in ('.include', '.copy'):
            name = ops_text.split()[0].strip('"')
            self.run(self.asm.files.lines(name), name)
            return
        if ml in ('.def', '.global', '.globl', '.ref'):
            for name in xisa.split_ops(self.plain(ops_text)):
                if ml != '.ref':
                    self.defs.add(name.strip())
                else:
                    self.asm.refs.add(name.strip())
            return
        if ml == '.text':
            self.sect = '.text'
            return
        if ml == '.data':
            self.sect = '.data'
            return
        if ml == '.sect':
            self.sect = ops_text.split(';')[0].strip().strip('"')
            return
        if ml == '.bss':
            ops = xisa.split_ops(self.plain(ops_text))
            keep = self.sect
            self.sect = '.bss'
            self.define_label(ops[0].strip(), loc)
            self.emit('space', ops[1], loc)
            self.sect = keep
            return
        if ml in ('.emsg', '.wmsg', '.mmsg'):
            if ml == '.emsg':
                self.errors.append(f'{loc}: .emsg {ops_text}')
            return
        ops_text = self.plain(ops_text)
        if not ml.startswith('.') or ml in ('.word', '.long', '.byte', '.int', '.hword'):
            ops_text = self.here(ops_text, loc)
        if ml in ('.word', '.long', '.byte', '.string', '.int', '.hword'):
            self.emit('data', (ml, xisa.split_ops(ops_text)), loc)
            return
        if ml in ('.even', '.align'):
            self.emit('align', ml, loc)
            return
        if ml.startswith('.'):
            self.errors.append(f'{loc}: unknown directive {mnem}')
            return
        self.emit('insn', (ml, xisa.split_ops(ops_text) if ops_text else []), loc)

    def expand_macro(self, name, ops_text, loc):
        params, body, _ = self.asm.macros[name]
        args = xisa.split_ops(ops_text) if ops_text.strip() else []
        args = [a.strip() for a in args]
        if len(args) > len(params) and params:
            args = args[:len(params) - 1] + [','.join(args[len(params) - 1:])]
        frame = {}
        for k, p in enumerate(params):
            a = args[k] if k < len(args) else ''
            if len(a) >= 2 and a[0] == '"' and a[-1] == '"':
                a = a[1:-1]
            frame[p] = a
        self.uid += 1
        uniq = self.uid
        lines = [re.sub(r'(?<![\w$])([A-Za-z_][\w]*)\?(?![\w?])', lambda m: f'{m.group(1)}?{uniq}', ln)
                 for ln in body]
        self.frames.append(frame)
        try:
            self.run(lines, f'{loc}>{name}')
        finally:
            self.frames.pop()

    # ---------- layout
    def layout(self, final=False):
        """Sizes and offsets of every statement; returns True when nothing moved."""
        offs = {}
        moved = False
        self.pass_no = getattr(self, 'pass_no', 0) + 1
        self.shift = {}  # how far this pass has moved things so far (for labels further down)
        for st in self.stmts:
            o = offs.get(st.sect, 0)
            if st.kind == 'label':
                if st.off != o:
                    moved = True
                st.off = o
                st.label = self.pass_no
                continue
            if st.off is not None:
                self.shift[st.sect] = o - st.off
            st.off = o
            if st.kind == 'align':
                a = self.asm.align_bits[st.arg]
                size = (-o) % a
            elif st.kind == 'data':
                size = self.data_size(st)
            elif st.kind == 'space':
                size = self.eval_expr(st.arg, st.idx)
            else:
                size = self.insn(st, final)
            if st.size != size:
                moved = True
            st.size = size
            offs[st.sect] = o + size
        self.sizes = offs
        return not moved

    def data_size(self, st):
        kind, items = st.arg
        if kind in ('.word', '.int', '.hword'):
            return 16 * len(items)
        if kind == '.long':
            return 32 * len(items)
        n = 0
        for it in items:
            it = it.strip()
            if it.startswith('"') and it.endswith('"') and len(it) >= 2:
                n += len(it[1:-1].replace('""', '"'))
            else:
                n += 1
        return 8 * n

    def insn(self, st, final):
        mnem, ops = st.arg
        pc = self.pc_of(st)

        def value(text):
            return self.eval_expr(text, st.idx, pc)
        ctx = xisa.Ctx(value, pc, final, st.long)
        ctx.reloc = lambda text: self.relocatable(text, st.idx, pc=pc)
        try:
            words = xisa.encode(mnem, ops, ctx)
        except xexpr.Undefined as e:
            if final:
                self.errors.append(f'{st.loc}: {e}')
            words = [0]
        except (xisa.IsaError, xexpr.ExprError, AsmError) as e:
            self.errors.append(f'{st.loc}: {mnem} {",".join(ops)}: {e}')
            words = [0]
        if not final:
            # a value-dependent long form, once chosen, stays (jumps grow, never shrink)
            if (mnem.startswith('jr') or mnem == 'dsj') and len(words) == 2:
                st.long = True
            if mnem in ('movi', 'addi', 'subi', 'cmpi') and len(words) == 3:
                st.long = True
        elif st.words is not None or True:
            pass
        st.words = words
        if pc % 16:
            self.errors.append(f'{st.loc}: instruction at an odd address')
        return 16 * len(words)

    def pc_of(self, st):
        base = self.bases.get(st.sect)
        if base is None:
            base = self.asm.fake_base(st.sect)
        return base + st.off


class Assembler:
    def __init__(self, orig, gen):
        self.files = Files([gen, orig])
        self.pre = Preasm()
        self.macros = {}
        self.macro_count = 0
        self.refs = set()
        self.modules = []
        self.globals = {}
        self.align_bits = {'.even': 16, '.align': int(os.environ.get('XALIGN', '256'))}
        self.sect_ids = {}

    def fake_base(self, sect):
        """Before linking: a section's labels sit at a large made-up base, so a label never looks like a 16-bit
        constant; differences inside a section are exact."""
        if sect not in self.sect_ids:
            self.sect_ids[sect] = len(self.sect_ids)
        return 0x40000000 + self.sect_ids[sect] * 0x01000000

    def global_value(self, name, mod):
        g = self.globals.get(name)
        if g is None:
            return None
        owner = g
        if name in owner.consts:
            return owner.const_value(name, 1 << 30)
        if name in owner.labels:
            if not owner.bases:
                return None
            return owner.label_value(name)
        return None

    def module(self, name, extra=False):
        src = self.files.lines(name + '.asm')
        mod = Module(name, self)
        mod.extra = extra
        mod.run(src, name.upper() + '.ASM', top=True)
        for _ in range(30):
            if mod.layout():
                break
        else:
            mod.errors.append('layout did not settle')
        self.modules.append(mod)
        return mod


# The layout is the real assembler's (GSPA): checked against the L1.30 ROM with check_real_rom.py.

ROM_SECTS = ['.text', '.data']
RAM_SECTS = ['unzip', 'FIXED', 'OFIXED', '.bss']
ROM_BASE, RAM_BASE, VEC_BASE = 0xFF800000, 0x01000000, 0xFFFFFC00
EXT_ROM_BASE = 0xFF000000  # the extra modules' code (below the program ROM; the board does not decode it)


def link(asm, sect_align=16):
    for mod in asm.modules:
        for name in mod.defs:
            if name in mod.labels or name in mod.consts:
                if name in asm.globals and asm.globals[name] is not mod:
                    mod.errors.append(f'{name} also defined in {asm.globals[name].name}')
                asm.globals[name] = mod
    game = [m for m in asm.modules if not m.extra]
    extra = [m for m in asm.modules if m.extra]
    ram_end = None
    for group, base, mods in ((ROM_SECTS, ROM_BASE, game), (RAM_SECTS, RAM_BASE, game), (['VECTORS'], VEC_BASE, game),
                              (ROM_SECTS, EXT_ROM_BASE, extra), (RAM_SECTS, None, extra)):
        a = base if base is not None else ram_end
        for sect in group:
            for mod in mods:
                if sect in mod.sizes:
                    a += (-a) % sect_align
                    mod.bases[sect] = a
                    a += mod.sizes[sect]
        asm.ends = getattr(asm, 'ends', {})
        if mods is game:
            asm.ends[group[0]] = a
        if group is RAM_SECTS and mods is game:
            ram_end = a
    for mod in asm.modules:
        unknown = set(mod.sizes) - set(ROM_SECTS + RAM_SECTS + ['VECTORS'])
        if unknown:
            mod.errors.append(f'sections not in the link file: {unknown}')
    # the final encoding: every value known; sizes must not change
    for mod in asm.modules:
        before = [s.size for s in mod.stmts]
        mod.layout(final=True)
        if [s.size for s in mod.stmts] != before:
            mod.errors.append('sizes changed in the final pass')
        mod.errors = list(dict.fromkeys(mod.errors))


IMAGE_BASE = 0xFF000000  # rom.bin: 0xFF000000-0xFFFFFFFF, like the reference (the lower half is the mods' ROM)


def data_bytes(mod, st):
    """The bits of a data statement as (bit offset, width, value) items."""
    kind, items = st.arg
    out, o = [], 0
    width = {'.word': 16, '.int': 16, '.hword': 16, '.long': 32}.get(kind, 8)
    for it in items:
        it = it.strip()
        if width == 8 and len(it) >= 2 and it[0] == '"' and it[-1] == '"':
            for ch in it[1:-1].replace('""', '"'):
                out.append((o, 8, ord(ch) & 0xFF))
                o += 8
            continue
        try:
            v = mod.eval_expr(it, st.idx, mod.pc_of(st) + o) if it else 0
        except (xexpr.ExprError, AsmError) as e:
            mod.errors.append(f'{st.loc}: {kind} {it}: {e}')
            v = 0
        out.append((o, width, v & ((1 << width) - 1)))
        o += width
    return out


def image(asm):
    """(rom bytes, kind bytes): the program image and what each byte is (0 unused, 1 code, 2 data)."""
    rom = bytearray(0x200000)  # the reference fills unused space with 0
    kind = bytearray(0x200000)

    def put(addr, width, value, k):
        for b in range(0, width, 8):
            a = addr + b
            if a % 8:
                raise AsmError(f'unaligned data at {a:08X}')
            i = (a - IMAGE_BASE) >> 3
            if 0 <= i < len(rom):
                rom[i] = (value >> b) & 0xFF
                kind[i] = k
    for mod in asm.modules:
        for st in mod.stmts:
            if mod.bases.get(st.sect, 0) < IMAGE_BASE:
                continue
            a = mod.pc_of(st)
            if st.kind == 'insn':
                for k, w in enumerate(st.words or []):
                    put(a + 16 * k, 16, w, 1)
            elif st.kind == 'data':
                for o, width, v in data_bytes(mod, st):
                    put(a + o, width, v, 2)
            elif st.kind == 'align' and st.size:
                put(a, st.size, 0, 2) if st.size % 8 == 0 else None
    return rom, kind


def symbols(asm):
    out = []
    for mod in asm.modules:
        for name, st in mod.labels.items():
            if not name.startswith('__here'):
                out.append((mod.label_value(name), name, mod.name))
    out.sort()
    return out


def link_list(path):
    mods = []
    text = open(path, encoding='latin-1').read()
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    for tok in text.split():
        if tok.lower().endswith('.obj'):
            mods.append(tok[:-4])
    return mods


def assemble(orig=None, gen=None, extras=None, log=None):
    """The whole pipeline in-process (for the code generator): the linked Assembler; raises AsmError on errors."""
    orig = orig or os.path.join(ROOT, 'third_party', 'orig')
    gen = gen or os.path.join(ROOT, 'build', 'engine', 'xlat', 'gen')  # the image tables (ximg.py, the engine's build)
    asm = Assembler(orig, gen)
    mods = link_list(os.path.join(orig, 'WRESTLE.CMD'))
    extra_mods = []
    if extras:
        read_extras(extras, asm.files, extra_mods)
    for name in mods + extra_mods:
        asm.module(name, extra=name in extra_mods and name not in mods)
    link(asm)
    errs = [f'{m.name}: {e}' for m in asm.modules for e in m.errors]
    if errs:
        raise AsmError('\n'.join(errs[:20]))
    return asm


def main(argv):
    orig = os.path.join(ROOT, 'third_party', 'orig')
    gen = os.path.join(ROOT, 'build', 'engine', 'xlat', 'gen')
    out = os.path.join(ROOT, 'build', 'xlat')
    only = None
    if '--orig' in argv:
        orig = argv[argv.index('--orig') + 1]
    if '--gen' in argv:
        gen = argv[argv.index('--gen') + 1]
    if '--out' in argv:
        out = argv[argv.index('--out') + 1]
    if '--module' in argv:
        only = argv[argv.index('--module') + 1].lower()
    asm = Assembler(orig, gen)
    mods = link_list(os.path.join(orig, 'WRESTLE.CMD'))
    extra_mods = []
    if '--extras' in argv:
        read_extras(argv[argv.index('--extras') + 1], asm.files, extra_mods)
    nerr = 0
    for name in mods + extra_mods:
        if only and name.lower() != only:
            continue
        try:
            mod = asm.module(name, extra=name in extra_mods and name not in mods)
        except (AsmError, xexpr.ExprError, xisa.IsaError) as e:
            print(f'{name}: FAILED: {e}')
            nerr += 1
            continue
        n_insn = sum(1 for s in mod.stmts if s.kind == 'insn')
        print(f'{name}: {n_insn} instructions, ' + ', '.join(f'{k} {v // 16:x}w' for k, v in mod.sizes.items())
              + (f', {len(mod.errors)} errors' if mod.errors else ''))
        mod.errors = list(dict.fromkeys(mod.errors))
        for e in mod.errors[:15]:
            print('   ', e)
        nerr += len(mod.errors)
    if not only:
        link(asm)
        rom, kind = image(asm)
        os.makedirs(out, exist_ok=True)
        with open(os.path.join(out, 'rom.bin'), 'wb') as f:
            f.write(rom)
        with open(os.path.join(out, 'rom_kind.bin'), 'wb') as f:
            f.write(kind)
        late = sum(len(m.errors) for m in asm.modules)
        for m in asm.modules:
            for e in m.errors[:10]:
                print(f'  {m.name}: {e}')
        nerr = late
        os.makedirs(out, exist_ok=True)
        with open(os.path.join(out, 'symbols.txt'), 'w') as f:
            for a, name, mod in symbols(asm):
                f.write(f'{a:08X} {name} {mod}\n')
        with open(os.path.join(out, 'program.txt'), 'w') as f:
            for mod in asm.modules:
                for st in mod.stmts:
                    if st.kind in ('insn', 'data'):
                        a = mod.pc_of(st)
                        text = (st.arg[0] + ' ' + ','.join(st.arg[1]))
                        f.write(f'{a:08X} {st.size} {st.kind} {mod.name} {text}\n')
        print('ROM end %08X, RAM end %08X' % (asm.ends['.text'], asm.ends['unzip']))
    print(f'{nerr} errors')
    return 1 if nerr else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
