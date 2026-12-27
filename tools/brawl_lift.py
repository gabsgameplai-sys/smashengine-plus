#!/usr/bin/env python3
"""brawl_lift.py: a lossy lifter for Brawl's (RSBE01 rev 2) PowerPC code, written to be READ (by a person or an
LLM) in few tokens. It is not a decompiler: nothing it prints recompiles, and it drops what doesn't change the
reading (prologue/epilogue, saved-register and stack shuffles, the CR plumbing of compares).

    brawl_lift.py DUMP func NAME|0xADDR... [--follow N] [-o OUT]   functions (Class::method, Class::, a map-name
                                                                   substring, an address or m91:e824 anywhere inside
                                                                   one, m91: for all of a module's), and the
                                                                   functions they call, N levels down
    brawl_lift.py DUMP fighter NAME [-o OUT] [--all]               a fighter's own uniq status processes, grouped by
                                                                   status id (the live fighter in the dump), then the
                                                                   rest of its code by name (--all lifts it too)
    brawl_lift.py DUMP vtable 0xADDR [-n N]                        a vtable's entries, named
    brawl_lift.py DUMP modules                                     the loaded REL modules (and the classes whose
                                                                   vtables they hold) and the module slots
    brawl_lift.py DUMP funcs MODULE                                a module's functions (found, not named): start,
                                                                   size, vtable slots, bl callers, named calls
    brawl_lift.py DUMP data 0xADDR[:LEN]... [-t TYPE] [-n N]       static data as typed words (auto: floats, ints,
                                                                   pointers named; or f32 s32 u32 ptr h hs b bs d)
    brawl_lift.py DUMP asm 0xADDR[:LEN]...                         the decoder's plain disassembly (no llvm needed)
    brawl_lift.py DUMP xref func NAME|0xADDR [-n N]                who calls it: bl sites, and virtual calls through
                                                                   the slots that hold it (the static class called)
    brawl_lift.py DUMP xref field CLASS OFF [-n N] [--no-lift]     every read/write of CLASS+OFF (and through its base
                                                                   and derived classes), the instruction, the lifted
                                                                   lines that touch it
    brawl_lift.py DUMP xref data 0xADDR[:LEN]|GLOBAL [-n N]        reads/writes/address-takes of static data
    brawl_lift.py DUMP structs CLASS... [--headers] | --write      a class's recovered layout; --write regenerates
                                                                   research/brawl/structs.toml (tools/brawl_xref.py)

Addresses are 0x80a1bf08, 80a1bf08 or m97:e824 (an offset in module 97's .text, as the lift prints it).

Options: --sites (call and store addresses, @addr), --ranges FILE (each lifted function's 0xaddr:len, for
brawl_disasm.py), --fighter-ctx NAME (status/subaction names for func mode; otherwise taken from the class name).
Status and subaction names come from `brawltool ISO subactions/action` ($BRAWLTOOL or the main checkout's
build/brawltool, $BRAWL_ISO); without them statuses print as numbers.

DUMP is the prefix of a probe RAM dump (<DUMP>.mem1/.mem2: BRAWL_PROBE_DUMP, docs/porting/brawl.md step 4). All
vanilla fighters' status code lives in sora_melee.rel (module 27), which loads at the map's addresses, so any dump
taken in a match lifts any fighter's functions; the status-id grouping (and the module method names) need that
fighter alive in the dump. Code in other modules (ft_<name>.rel, stage modules, a mod's modules) has no map names
and is shown as `m<id>:<offset>`; its function boundaries are found from the module's own `bl` targets, the code
pointers in data (vtables; jump tables left out) and the code each function reaches, and its headers name the
vtable slots that hold it (`## m97:e824 (vt ftFoxStatusUniqProcessReflectorImpl+0x40)`).

Reading the output (same conventions as tools/ultimate_lift.py): one statement per line, one space of indent per
level. `if c {` / `} else {` / `loop {` / `while c {` / `do { } while c` / `switch v { 0,1: ...}` / `break` /
`continue` / `ret v` / `goto L<addr>` with `L<addr>:` (what didn't structure). `tN = call(..)` is a call whose
result is used twice or that has effects; single-use getters are folded into their use. `rN`/`fN`/`spN` are values
that differ where paths join (a register, a stack slot at frame offset N). Names: `this`, `ma` (the
soModuleAccesser argument of a uniq process), `aN` the N-th argument; module calls through the accessor print as
`Status.getStatusKind()` (the module slot named from soModuleEnumeration, the method from the live fighter's
vtable); `x->Status...` is another accessor's module. `[p+0x10]` a word load, `.f` float, `.h`/`.hs` halfword,
`.b` byte, `.d` double, `.ps` a paired-single pair; `IC[3121]` an IC-Basic constant (labels in the `# IC` line
under the function), `RA_Bit[16]` / `LA_Float[3:Guard_Shield]` work variables (RA-Basic/Float/Bit = 0x20/21/22..,
LA = 0x10/11/12..), `0x115:SpecialLwStart` a status (own statuses named after their first subaction),
`KE_Gravity` a kinetic energy id, `cast<T>(x)` a __dynamic_cast, `&{a,b,c}` a stack struct passed by address
(its words in order, `_` unset; `&t4` a call's returned struct passed on whole), `@80a1bf08` a call site (cite
it). `?(what @addr)` was not lifted. Data: a float or double loaded from a fixed address in initialised data
(.rodata/.data of a module, the DOL's r2/r13 small data) prints as its value; `[0x80b0ef84]` is a word read from
a fixed address and `tbl_80b0ef80[i]` element i of a static table (stride from the index's scaling), both listed
under the function as `# data` lines with the dump's values (the first 8 elements of a table, typed by the load;
pointers named); `&vt<C>` a vtable, `&obj<C>` a static object of class C, `&rtti<C>` an RTTI record.
`this->lr/*+0x38*/` is a field research/brawl/structs.toml names, on a value whose class is known (`this`, the
accessor, a module, a cast, a typed parameter or pointer field, a call's declared return); unnamed fields stay
`[this+0x34]`. A virtual call that resolved gets `/* soGroundModuleImpl @80732324 */` on the first line that uses
it (the concrete class, the method when it differs from the label, the address: `func` it); `(the fighter's)` marks a
weapon's module read off the fighter (no live weapon in the dump), `/* soX vt+0x2c: 3 targets */` a slot whose class
is known but not its override. The class catalog (every vtable, the RTTI hierarchy, where MWCC put each vtable
pointer) and the xref index are built by tools/brawl_xref.py and cached on the cache drive (lift_xref/).

Lossy: a load is printed where its value is used, not where it ran (a store or call between may have changed
it); a call's argument count comes from BrawlHeaders' declaration when the callee is named there, else from the
argument registers written before the call (an argument passed through untouched is dropped); argument order
between int and float registers is a guess without a declaration; a function's return value is shown only when
declared or computed (a bare `ret` may return a callee's result); assignments at a join print at the end of the
predecessor; carry-bit and other bit tricks print as their operations; `# data` values and resolved floats are
the dump's (a static the game writes shows its value at the dump's tick).

The summary on stderr compares the output's bytes with tools/brawl_disasm.py-style disassembly of the same
functions (address, word, instruction, branch-target names); tokens ~ bytes/4. Outputs of game code stay on the
cache drive ($SM_CACHE_DIR/brawllift/), never in the repo.
"""
import argparse
import glob
import os
import re
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MAP = os.path.expanduser(os.environ.get("BRAWL_MAP", "~/decomps/brawl_refs/BrawlFuncMap.map"))
REFS = os.path.expanduser(os.environ.get("BRAWL_REFS", "~/decomps/brawl_refs"))
HEADERS = os.path.join(REFS, "BrawlHeaders")
GEN_H = os.path.join(ROOT, "engine", "games", "brawl", "gen", "brawl_data.h")
ISO = os.environ.get("BRAWL_ISO", os.path.expandvars("$SM_CACHE_DIR/brawl_extract"))
OS_MODULE_LIST = 0x800030C8
MA_ENUM = 0xD8           # soModuleAccesser: the module enumeration pointer (lwz rX,216(ma))
SO_MA = 0x60             # StageObject.m_moduleAccesser
MASK = 0xFFFFFFFF

def ft_kind_of(name):
    """A fighter's ftKind from BrawlHeaders' ft/ft_entry.h (Fighter_Falco = 0x13 -> "falco"), None if unknown."""
    path = os.path.join(HEADERS, "Brawl", "Include", "ft", "ft_entry.h")
    if not os.path.exists(path):
        return None
    for m in re.finditer(r"Fighter_(\w+)\s*=\s*(0x[0-9A-Fa-f]+|\d+)", open(path, errors="replace").read()):
        if m.group(1).lower() == name.lower():
            return int(m.group(2), 0)
    return None


# soModuleEnumeration order (BrawlHeaders so/so_module_accesser.h), short names
MODULES = ["Resource", "Model", "Motion", "Posture", "Ground", "Situation", "Team", "Attack", "Hit", "Shield",
           "Reflector", "Absorber", "CatchColl", "Search", "Damage", "Catch", "Capture", "Stop", "Turn", "Shake",
           "Sound", "Link", "Visibility", "Controller", "Camera", "Work", "Debug", "AnimCmd", "Status", "GenTerm",
           "Switch", "Kinetic", "EventManage", "Article", "Effect", "Combo", "Area", "Territory", "TargetSearch",
           "Physics", "Slope", "Shadow", "ItemManage", "ColorBlend", "Jostle", "Abnormal", "Slow", "Reflect", "Heap",
           "ParamCustomize", "Glow"]
UNIQ_SLOTS = ["__dt", "initStatus", "exitStatus", "execStatus", "execStop", "execMapCorrection", "execFixPosCounter",
              "execFixPos", "execFixCamera", "checkDamage", "checkAttack", "onChangeLr", "leaveStop",
              "checkTransitionPrecede"]
WORK_KIND = {0x10: "LA_Basic", 0x11: "LA_Float", 0x12: "LA_Bit", 0x20: "RA_Basic", 0x21: "RA_Float", 0x22: "RA_Bit"}


def s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


def s32(v):
    v &= MASK
    return v - 0x100000000 if v & 0x80000000 else v


def f32_of(w):
    return struct.unpack(">f", struct.pack(">I", w & MASK))[0]


def fmt_f32(x):
    """Shortest decimal that round-trips through f32."""
    if x != x:
        return "nan"
    if x in (float("inf"), float("-inf")):
        return "inf" if x > 0 else "-inf"
    try:
        want = struct.pack(">f", x)
    except OverflowError:
        return repr(x)
    for p in range(1, 10):
        s = "%.*g" % (p, x)
        try:
            if struct.pack(">f", float(s)) == want:
                break
        except OverflowError:
            continue
    if "e" not in s and "." not in s and "n" not in s:
        s += ".0"
    return s


# --- the RAM image ---------------------------------------------------------------------------------

SEC_NAMES = {1: ".text", 2: ".ctors", 3: ".dtors", 4: ".rodata", 5: ".data", 6: ".bss"}


class Image:
    def __init__(self, prefix):
        self.m1 = open(prefix + ".mem1", "rb").read()
        self.m2 = open(prefix + ".mem2", "rb").read() if os.path.exists(prefix + ".mem2") else b""
        self.modules = []           # (id, [(addr, size, exec)])
        self.headers = {}           # id -> OSModuleHeader address
        a = self.w32(OS_MODULE_LIST)
        seen = set()
        while a and self.ok(a) and a not in seen:
            seen.add(a)
            mid, n, si = self.w32(a), self.w32(a + 12), self.w32(a + 16)
            secs = []
            for i in range(min(n or 0, 32)):
                w, size = self.w32(si + 8 * i), self.w32(si + 8 * i + 4)
                secs.append((w & ~1, size, w & 1))
            self.modules.append((mid, secs))
            self.headers[mid] = a
            a = self.w32(a + 4)

    def ok(self, a):
        return 0x80000000 <= a < 0x80000000 + len(self.m1) or 0x90000000 <= a < 0x90000000 + len(self.m2)

    def read(self, a, n):
        if 0x80000000 <= a and a + n <= 0x80000000 + len(self.m1):
            return self.m1[a - 0x80000000:a - 0x80000000 + n]
        if 0x90000000 <= a and a + n <= 0x90000000 + len(self.m2):
            return self.m2[a - 0x90000000:a - 0x90000000 + n]
        return None

    def w32(self, a):
        b = self.read(a, 4) if a is not None else None
        return struct.unpack(">I", b)[0] if b else None

    def cstr(self, a, lim=80):
        b = self.read(a, lim)
        if not b:
            return None
        b = b.split(b"\0")[0]
        if len(b) < 2 or not all(32 <= c < 127 for c in b):
            return None
        return b.decode()

    def text(self, a, lim=48):
        """A printable string at a (newlines and tabs escaped, cut at lim with ..), or None."""
        b = self.read(a, lim + 1) or self.read(a, 8)
        if not b:
            return None
        cut = b"\0" not in b
        b = b.split(b"\0")[0][:lim]
        if len(b) < 2 or not all(32 <= c < 127 or c in (9, 10) for c in b):
            return None
        t = b.decode().replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\t", "\\t")
        return t + ".." if cut else t

    def module_of(self, a):
        for mid, secs in self.modules:
            for i, (s, n, x) in enumerate(secs):
                if s and s <= a < s + n:
                    return mid, i, s
        return None

    def section(self, mid, idx):
        for m, secs in self.modules:
            if m == mid and idx < len(secs):
                return secs[idx]
        return None

    def is_const(self, a):
        """Read-only data: a REL's .rodata (section 4), the DOL below the first module (lossy: its .data too)."""
        m = self.module_of(a)
        if m:
            return m[1] in (1, 4)
        return 0x80004000 <= a < 0x80600000

    def region(self, a):
        """Where an address is: (module id or None, section) with section .text/.rodata/.data/.bss/... for a
        module, .sdata2/.sdata for the DOL's small-data areas (r2 / r13), dol for the rest of the DOL (its text and
        data are not told apart), heap for other mapped RAM, None when unmapped."""
        m = self.module_of(a)
        if m:
            return m[0], SEC_NAMES.get(m[1], "s%d" % m[1])
        r2, r13 = self.__dict__.get("sda") or (None, None)
        if r2 and r2 - 0x8000 <= a < r2 + 0x8000:
            return None, ".sdata2"
        if r13 and r13 - 0x8000 <= a < r13 + 0x8000:
            return None, ".sdata"
        if 0x80004000 <= a < 0x80600000:
            return None, "dol"
        return (None, "heap") if self.ok(a) else None

    def is_static(self, a):
        """Initialised static data or code (not .bss, not the heap): what a load from a fixed address reads."""
        r_ = self.region(a)
        return bool(r_) and r_[1] in (".text", ".rodata", ".data", ".ctors", ".dtors", ".sdata2", ".sdata", "dol")

    def data_ranges(self):
        out = []
        for mid, secs in self.modules:
            for i, (s, n, x) in enumerate(secs):
                if s and n and not x and i in (4, 5):
                    out.append((s, n))
        return out


def branch_target(w, a):
    """The target of a b/bl (I-form) or bc (B-form) word at a."""
    if w >> 26 == 18:
        li = w & 0x03FFFFFC
        if li & 0x02000000:
            li -= 0x04000000
    else:
        li = w & 0xFFFC
        if li & 0x8000:
            li -= 0x10000
    return (li if w & 2 else a + li) & MASK


def table_base(word, a):
    """A `bctr` at a dispatching through `lwzx rX, rT, rI` from a lis/addi table: (table address, bound or None),
    else None (a call through a pointer). word(addr) reads code; the table's `lis` may be far before (hoisted)."""
    back = []
    for k in range(1, 24):
        w = word(a - 4 * k)
        if w is None:
            break
        back.append(decode(w, a - 4 * k))
    lw = next((i for i in back if i.mn == "lwzx"), None)
    if lw is None:
        return None
    lo_ = hi_ = None
    for n, i in enumerate(back):
        if i.mn == "addi" and i.rd in (lw.ra, lw.rb):
            lo_ = i.simm
            for k in range(n + 2, 400):         # the register's last definition before the addi
                w = word(a - 4 * k)
                if w is None:
                    break
                j = decode(w, a - 4 * k)
                if j.mn == "addis" and j.rd == i.ra and j.ra == 0:
                    hi_ = j.simm
                    break
                if r(i.ra) in ud(j)[1] or is_blr(j):
                    break
            break
    if lo_ is None or hi_ is None:
        return None
    bound = None
    for k in range(1, 40):
        w = word(a - 4 * k)
        if w is None:
            break
        i = decode(w, 0)
        if i.mn == "cmpli":
            bound = i.imm + 1
            break
    return ((hi_ << 16) + lo_) & MASK, bound


class FuncIndex:
    """Function boundaries in a REL module's .text, without names: the module's own `bl` targets, the code
    pointers in any module's data (vtables, callback tables; jump-table entries left out), the module's prolog /
    epilog / unresolved, map entries; then each function's code is followed (branches, jump tables) up to the next
    start, and code past its end (after the last blr) that nothing reached starts another function."""

    def __init__(self, img, mid, map_ranges=()):
        sec = img.section(mid, 1)
        self.mid = mid
        self.lo, n = (sec[0], sec[1]) if sec else (0, 0)
        self.hi = self.lo + n
        lo, hi = self.lo, self.hi
        b = img.read(lo, n) if n else None
        self.words = words = struct.unpack(">%dI" % (n // 4), b) if b else ()
        self.tables = {}                    # bctr address -> its jump table's targets
        seeds = {lo} if words else set()
        self.mapped = sorted((a, n_) for a, n_ in map_ranges if lo <= a < hi)
        seeds.update(a for a, _ in self.mapped)
        self.calls_to = {}                  # target -> number of bl sites
        entries = set()                     # data words that are jump-table entries (not function starts)
        for k, w in enumerate(words):
            if w >> 26 == 18 and w & 1:
                t = branch_target(w, lo + 4 * k)
                if lo <= t < hi:
                    seeds.add(t)
                    self.calls_to[t] = self.calls_to.get(t, 0) + 1
            elif w == 0x4E800420:
                tb = table_base(img.w32, lo + 4 * k)
                if tb:
                    base, bound = tb
                    out = []
                    for j in range(bound or 512):
                        t = img.w32(base + 4 * j)
                        if t is None or not lo <= t < hi or t & 3:
                            break
                        out.append(t)
                        entries.add(base + 4 * j)
                    self.tables[lo + 4 * k] = out
        self.ptr_refs = {}                  # code address -> data addresses holding it
        weak = set()
        for m, secs in img.modules:
            for i, (s_, n_, x) in enumerate(secs):
                if not s_ or not n_ or x or i in (1, 6):
                    continue
                data = img.read(s_, n_)
                if not data:
                    continue
                for j, w in enumerate(struct.unpack(">%dI" % (len(data) // 4), data[:len(data) & ~3])):
                    if lo <= w < hi and not w & 3 and s_ + 4 * j not in entries:
                        weak.add(w)
                        self.ptr_refs.setdefault(w, []).append(s_ + 4 * j)
        h = img.headers.get(mid)
        if h:
            for off in (0x34, 0x38, 0x3C):
                t = img.w32(h + off)
                if t and lo <= t < hi:
                    seeds.add(t)
        # a code pointer the flow of a function before it already reaches is a label (a jump table this didn't
        # recognise), not a function
        import bisect
        starts = sorted(seeds)
        cache = {}
        for w in sorted(weak):
            if not self.after_end(w) or self.in_map(w):
                continue
            k = bisect.bisect_right(starts, w) - 1
            if k >= 0:
                key = (starts[k], starts[k + 1] if k + 1 < len(starts) else hi)
                if key not in cache:
                    cache[key] = self.extent(*key)[1]
                if w in cache[key]:
                    continue
            bisect.insort(starts, w)
        self.starts = self.split(starts)
        self.ends = {}
        for k, a in enumerate(self.starts):
            nxt = self.starts[k + 1] if k + 1 < len(self.starts) else hi
            self.ends[a] = self.extent(a, nxt)[0]
        for a, n_ in self.mapped:
            self.ends[a] = max(self.ends.get(a, a), a + n_)

    def word(self, a):
        return self.words[(a - self.lo) >> 2]

    def in_map(self, a):
        """a is inside (not at the start of) a function the map names."""
        import bisect
        k = bisect.bisect_right(self.mapped, (a, 1 << 32)) - 1
        return k >= 0 and self.mapped[k][0] < a < self.mapped[k][0] + self.mapped[k][1]

    def after_end(self, a):
        """Code at a can start a function: the word before ends one (blr, b, bctr, rfi) or is padding. A data word
        that only looks like a pointer into code (a float 0x80800000) mostly lands after something else."""
        if a <= self.lo:
            return True
        w = self.word(a - 4)
        return w == 0 or w >> 26 == 18 and not w & 1 or w in (0x4E800020, 0x4E800420, 0x4C000064)

    def extent(self, f, bound):
        """(end, reached) of the code reached from f before bound: branches inside followed, b/bl out are calls."""
        seen, todo, end = set(), [f], f
        while todo:
            a = todo.pop()
            while f <= a < bound and a not in seen:
                seen.add(a)
                w = self.word(a)
                end = max(end, a + 4)
                op = w >> 26
                if w == 0:
                    break
                if op == 18:
                    if w & 1:
                        a += 4
                        continue
                    t = branch_target(w, a)
                    if f <= t < bound:
                        todo.append(t)
                    break
                if op == 16:
                    t = branch_target(w, a)
                    if not w & 1 and f <= t < bound:
                        todo.append(t)
                    if (w >> 21) & 0x14 == 0x14:
                        break
                elif op == 19 and (w >> 1) & 0x3FF in (16, 528) and not w & 1 and (w >> 21) & 0x14 == 0x14:
                    todo.extend(t for t in self.tables.get(a, ()) if f <= t < bound)
                    break
                a += 4
        return end, seen

    def split(self, starts):
        """Code past a function's reach that nothing reached: another function (a static only called through a
        pointer the dump no longer holds, or one whose callers were relocated away)."""
        starts = list(starts)
        changed = True
        while changed:
            changed = False
            out = []
            for k, a in enumerate(starts):
                out.append(a)
                nxt = starts[k + 1] if k + 1 < len(starts) else self.hi
                end = self.extent(a, nxt)[0]
                while end < nxt and self.word(end) == 0:
                    end += 4
                if end < nxt and not self.in_map(end):
                    out.append(end)
                    changed = True
            starts = sorted(set(out))
        return starts

    def containing(self, a):
        import bisect
        k = bisect.bisect_right(self.starts, a) - 1
        if k >= 0 and a < self.ends.get(self.starts[k], 0):
            return self.starts[k], self.ends[self.starts[k]]
        if k >= 0 and self.lo <= a < self.hi:
            return self.starts[k], self.starts[k + 1] if k + 1 < len(self.starts) else self.hi
        return None


def parse_addr(img, what):
    """0x80a1bf08, 80a1bf08, or m97:e824 (an offset in module 97's .text, as the lift labels it) -> address."""
    m = re.fullmatch(r"m(\d+):(?:0x)?([0-9a-fA-F]+)", what)
    if m:
        sec = img.section(int(m.group(1)), 1)
        return sec[0] + int(m.group(2), 16) if sec else None
    if re.fullmatch(r"(0x)?[0-9a-fA-F]{8}", what):
        return int(what, 16)
    return None


def parse_range(img, what, default):
    """ADDR[:LEN] with ADDR as parse_addr takes it (m97:e824:0x40 too), LEN hex -> (addr, len) or (None, 0)."""
    m = re.fullmatch(r"(m\d+:(?:0x)?[0-9a-fA-F]+|(?:0x)?[0-9a-fA-F]+)(?::(?:0x)?([0-9a-fA-F]+))?", what)
    if not m:
        return None, 0
    return parse_addr(img, m.group(1)), int(m.group(2), 16) if m.group(2) else default


def find_sda(img):
    r2 = r13 = None
    for a in range(0x80004000, 0x80010000, 4):
        w, n = img.w32(a), img.w32(a + 4)
        if w is None or n is None:
            break
        if w >> 16 == 0x3C40 and n >> 16 == 0x6042 and r2 is None:
            r2 = ((w & 0xFFFF) << 16) | (n & 0xFFFF)
        if w >> 16 == 0x3DA0 and n >> 16 == 0x61AD and r13 is None:
            r13 = ((w & 0xFFFF) << 16) | (n & 0xFFFF)
    return r2, r13


# --- the PowerPC 750CL (Gekko/Broadway) decoder ------------------------------------------------------

class Ins:
    __slots__ = ("a", "w", "mn", "f")

    def __init__(self, a, w, mn, **f):
        self.a, self.w, self.mn, self.f = a, w, mn, f

    def __getattr__(self, k):
        try:
            return self.f[k]
        except KeyError:
            raise AttributeError(k)


OP31 = {266: "add", 10: "addc", 138: "adde", 234: "addme", 202: "addze", 40: "subf", 8: "subfc", 136: "subfe",
        232: "subfme", 200: "subfze", 104: "neg", 235: "mullw", 75: "mulhw", 11: "mulhwu", 491: "divw", 459: "divwu"}
LOG31 = {28: "and", 60: "andc", 444: "or", 412: "orc", 316: "xor", 124: "nor", 476: "nand", 284: "eqv",
         24: "slw", 536: "srw", 792: "sraw"}
MEMX = {23: ("lwzx", "w", 0, 0), 55: ("lwzux", "w", 0, 1), 87: ("lbzx", "b", 0, 0), 119: ("lbzux", "b", 0, 1),
        279: ("lhzx", "h", 0, 0), 311: ("lhzux", "h", 0, 1), 343: ("lhax", "hs", 0, 0), 375: ("lhaux", "hs", 0, 1),
        151: ("stwx", "w", 1, 0), 183: ("stwux", "w", 1, 1), 215: ("stbx", "b", 1, 0), 247: ("stbux", "b", 1, 1),
        407: ("sthx", "h", 1, 0), 439: ("sthux", "h", 1, 1), 535: ("lfsx", "f", 0, 0), 567: ("lfsux", "f", 0, 1),
        599: ("lfdx", "d", 0, 0), 631: ("lfdux", "d", 0, 1), 663: ("stfsx", "f", 1, 0), 695: ("stfsux", "f", 1, 1),
        727: ("stfdx", "d", 1, 0), 759: ("stfdux", "d", 1, 1), 983: ("stfiwx", "i", 1, 0), 534: ("lwbrx", "wr", 0, 0),
        662: ("stwbrx", "wr", 1, 0), 790: ("lhbrx", "hr", 0, 0), 918: ("sthbrx", "hr", 1, 0)}
MEMD = {32: ("lwz", "w", 0, 0), 33: ("lwzu", "w", 0, 1), 34: ("lbz", "b", 0, 0), 35: ("lbzu", "b", 0, 1),
        40: ("lhz", "h", 0, 0), 41: ("lhzu", "h", 0, 1), 42: ("lha", "hs", 0, 0), 43: ("lhau", "hs", 0, 1),
        36: ("stw", "w", 1, 0), 37: ("stwu", "w", 1, 1), 38: ("stb", "b", 1, 0), 39: ("stbu", "b", 1, 1),
        44: ("sth", "h", 1, 0), 45: ("sthu", "h", 1, 1), 48: ("lfs", "f", 0, 0), 49: ("lfsu", "f", 0, 1),
        50: ("lfd", "d", 0, 0), 51: ("lfdu", "d", 0, 1), 52: ("stfs", "f", 1, 0), 53: ("stfsu", "f", 1, 1),
        54: ("stfd", "d", 1, 0), 55: ("stfdu", "d", 1, 1)}
FA59 = {18: "fdivs", 20: "fsubs", 21: "fadds", 25: "fmuls", 24: "fres", 28: "fmsubs", 29: "fmadds", 30: "fnmsubs",
        31: "fnmadds"}
FA63 = {18: "fdiv", 20: "fsub", 21: "fadd", 25: "fmul", 26: "frsqrte", 23: "fsel", 28: "fmsub", 29: "fmadd",
        30: "fnmsub", 31: "fnmadd"}
FX63 = {0: "fcmpu", 32: "fcmpo", 12: "frsp", 14: "fctiw", 15: "fctiwz", 40: "fneg", 72: "fmr", 136: "fnabs",
        264: "fabs", 583: "mffs", 711: "mtfsf", 38: "mtfsb1", 70: "mtfsb0", 134: "mtfsfi", 64: "mcrfs"}
PSA = {18: "ps_div", 20: "ps_sub", 21: "ps_add", 23: "ps_sel", 24: "ps_res", 25: "ps_mul", 26: "ps_rsqrte",
       28: "ps_msub", 29: "ps_madd", 30: "ps_nmsub", 31: "ps_nmadd", 10: "ps_sum0", 11: "ps_sum1", 12: "ps_muls0",
       13: "ps_muls1", 14: "ps_madds0", 15: "ps_madds1"}
PSX = {0: "ps_cmpu0", 32: "ps_cmpo0", 64: "ps_cmpu1", 96: "ps_cmpo1", 40: "ps_neg", 72: "ps_mr", 136: "ps_nabs",
       264: "ps_abs", 528: "ps_merge00", 560: "ps_merge01", 592: "ps_merge10", 624: "ps_merge11", 1014: "dcbz_l"}
CROPS = {257: "crand", 449: "cror", 193: "crxor", 225: "crnand", 33: "crnor", 289: "creqv", 129: "crandc",
         417: "crorc"}
SPRS = {8: "lr", 9: "ctr", 1: "xer"}


def decode(w, a=0):
    """One instruction word -> Ins(mnemonic, fields). Unknown words decode as '.long'."""
    op = w >> 26
    rd, ra, rb, rc = (w >> 21) & 31, (w >> 16) & 31, (w >> 11) & 31, (w >> 6) & 31
    simm, uimm, Rc = s16(w), w & 0xFFFF, w & 1
    if op == 14:
        return Ins(a, w, "addi", rd=rd, ra=ra, simm=simm)
    if op == 15:
        return Ins(a, w, "addis", rd=rd, ra=ra, simm=simm)
    if op in (12, 13):
        return Ins(a, w, "addic." if op == 13 else "addic", rd=rd, ra=ra, simm=simm)
    if op == 8:
        return Ins(a, w, "subfic", rd=rd, ra=ra, simm=simm)
    if op == 7:
        return Ins(a, w, "mulli", rd=rd, ra=ra, simm=simm)
    if op in (10, 11):
        return Ins(a, w, "cmpli" if op == 10 else "cmpi", crf=rd >> 2, ra=ra, imm=uimm if op == 10 else simm)
    if op in (24, 25, 26, 27, 28, 29):
        mn = {24: "ori", 25: "oris", 26: "xori", 27: "xoris", 28: "andi.", 29: "andis."}[op]
        return Ins(a, w, mn, ra=ra, rs=rd, uimm=uimm)
    if op in (20, 21, 23):
        mn = {20: "rlwimi", 21: "rlwinm", 23: "rlwnm"}[op] + ("." if Rc else "")
        return Ins(a, w, mn, ra=ra, rs=rd, sh=rb, rb=rb, mb=(w >> 6) & 31, me=(w >> 1) & 31)
    if op == 18:
        li = w & 0x03FFFFFC
        if li & 0x02000000:
            li -= 0x04000000
        t = (li if w & 2 else a + li) & MASK
        return Ins(a, w, "bl" if w & 1 else "b", target=t)
    if op == 16:
        bd = w & 0xFFFC
        if bd & 0x8000:
            bd -= 0x10000
        t = (bd if w & 2 else a + bd) & MASK
        return Ins(a, w, "bcl" if w & 1 else "bc", bo=rd, bi=ra, target=t)
    if op == 17:
        return Ins(a, w, "sc")
    if op == 19:
        xo = (w >> 1) & 0x3FF
        if xo == 16:
            return Ins(a, w, "bclrl" if w & 1 else "bclr", bo=rd, bi=ra)
        if xo == 528:
            return Ins(a, w, "bcctrl" if w & 1 else "bcctr", bo=rd, bi=ra)
        if xo in CROPS:
            return Ins(a, w, CROPS[xo], bd=rd, ba=ra, bb=rb)
        if xo == 0:
            return Ins(a, w, "mcrf", crf=rd >> 2, crs=ra >> 2)
        if xo in (150, 50, 18):
            return Ins(a, w, {150: "isync", 50: "rfi", 18: "rfid"}[xo])
    if op in MEMD:
        mn, kind, st, upd = MEMD[op]
        return Ins(a, w, mn, rt=rd, ra=ra, d=simm, kind=kind, st=st, upd=upd)
    if op in (46, 47):
        return Ins(a, w, "lmw" if op == 46 else "stmw", rt=rd, ra=ra, d=simm)
    if op in (56, 57, 60, 61):
        d = w & 0xFFF
        if d & 0x800:
            d -= 0x1000
        mn = {56: "psq_l", 57: "psq_lu", 60: "psq_st", 61: "psq_stu"}[op]
        return Ins(a, w, mn, rt=rd, ra=ra, d=d, pw=(w >> 15) & 1, qi=(w >> 12) & 7, st=op >= 60, upd=op in (57, 61),
                   kind="ps")
    if op == 59:
        xo = (w >> 1) & 31
        if xo in FA59:
            return Ins(a, w, FA59[xo] + ("." if Rc else ""), fd=rd, fa=ra, fb=rb, fc=rc)
    if op == 63:
        xo5 = (w >> 1) & 31
        if xo5 in FA63:
            return Ins(a, w, FA63[xo5] + ("." if Rc else ""), fd=rd, fa=ra, fb=rb, fc=rc)
        xo = (w >> 1) & 0x3FF
        if xo in FX63:
            return Ins(a, w, FX63[xo] + ("." if Rc else ""), fd=rd, fa=ra, fb=rb, crf=rd >> 2, fm=(w >> 17) & 0xFF)
    if op == 4:
        xo6 = (w >> 1) & 0x3F
        if xo6 in (6, 7, 38, 39):
            mn = {6: "psq_lx", 7: "psq_stx", 38: "psq_lux", 39: "psq_stux"}[xo6]
            return Ins(a, w, mn, rt=rd, ra=ra, rb=rb, pw=(w >> 10) & 1, qi=(w >> 7) & 7, st=xo6 in (7, 39),
                       upd=xo6 in (38, 39), kind="ps")
        xo5 = (w >> 1) & 31
        if xo5 in PSA:
            return Ins(a, w, PSA[xo5] + ("." if Rc else ""), fd=rd, fa=ra, fb=rb, fc=rc)
        xo = (w >> 1) & 0x3FF
        if xo in PSX:
            return Ins(a, w, PSX[xo], fd=rd, fa=ra, fb=rb, crf=rd >> 2)
    if op == 31:
        xo = (w >> 1) & 0x3FF
        xo9 = (w >> 1) & 0x1FF
        if xo9 in OP31:
            return Ins(a, w, OP31[xo9] + ("o" if w & 0x400 else "") + ("." if Rc else ""), rd=rd, ra=ra, rb=rb)
        if xo in LOG31:
            return Ins(a, w, LOG31[xo] + ("." if Rc else ""), ra=ra, rs=rd, rb=rb)
        if xo == 824:
            return Ins(a, w, "srawi" + ("." if Rc else ""), ra=ra, rs=rd, sh=rb)
        if xo in (26, 954, 922):
            return Ins(a, w, {26: "cntlzw", 954: "extsb", 922: "extsh"}[xo] + ("." if Rc else ""), ra=ra, rs=rd)
        if xo in (0, 32):
            return Ins(a, w, "cmp" if xo == 0 else "cmpl", crf=rd >> 2, ra=ra, rb=rb)
        if xo in MEMX:
            mn, kind, st, upd = MEMX[xo]
            return Ins(a, w, mn, rt=rd, ra=ra, rb=rb, kind=kind, st=st, upd=upd)
        if xo in (339, 467):
            spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5)
            return Ins(a, w, ("mf" if xo == 339 else "mt") + SPRS.get(spr, "spr%d" % spr), rt=rd, spr=spr)
        if xo == 19:
            return Ins(a, w, "mfcr", rt=rd)
        if xo == 144:
            return Ins(a, w, "mtcrf", rs=rd, crm=(w >> 12) & 0xFF)
        if xo == 512:
            return Ins(a, w, "mcrxr", crf=rd >> 2)
        if xo in (83, 146, 210, 242, 595, 659, 371):
            return Ins(a, w, {83: "mfmsr", 146: "mtmsr", 210: "mtsr", 242: "mtsrin", 595: "mfsr", 659: "mfsrin",
                              371: "mftb"}[xo], rt=rd)
        if xo in (86, 54, 278, 246, 470, 1014, 982, 598, 854, 4, 306, 566, 310, 438, 978, 150):
            return Ins(a, w, {86: "dcbf", 54: "dcbst", 278: "dcbt", 246: "dcbtst", 470: "dcbi", 1014: "dcbz",
                              982: "icbi", 598: "sync", 854: "eieio", 4: "tw", 306: "tlbie", 566: "tlbsync",
                              310: "eciwx", 438: "ecowx", 978: "tlbld", 150: "stwcx."}[xo], ra=ra, rb=rb)
        if xo == 20:
            return Ins(a, w, "lwarx", rt=rd, ra=ra, rb=rb)
    if op == 3:
        return Ins(a, w, "twi")
    return Ins(a, w, ".long")


def r(n):
    return "r%d" % n


def asm_text(i):
    """Plain assembly text (simplified mnemonics like llvm's: li, lis, mr, slwi, blr, beq...)."""
    mn, f = i.mn, i.f
    if mn == ".long":
        return ".long 0x%08x" % i.w
    if mn in ("addi", "addis"):
        if f["ra"] == 0:
            return "%s %s, %d" % ("li" if mn == "addi" else "lis", r(f["rd"]), f["simm"])
        return "%s %s, %s, %d" % (mn, r(f["rd"]), r(f["ra"]), f["simm"])
    if mn in ("addic", "addic.", "subfic", "mulli"):
        return "%s %s, %s, %d" % (mn, r(f["rd"]), r(f["ra"]), f["simm"])
    if mn in ("cmpi", "cmpli"):
        return "%s cr%d, %s, %d" % ("cmpwi" if mn == "cmpi" else "cmplwi", f["crf"], r(f["ra"]), f["imm"])
    if mn in ("cmp", "cmpl"):
        return "%s cr%d, %s, %s" % ("cmpw" if mn == "cmp" else "cmplw", f["crf"], r(f["ra"]), r(f["rb"]))
    if mn in ("ori", "oris", "xori", "xoris", "andi.", "andis."):
        if mn == "ori" and f["ra"] == f["rs"] == 0 and f["uimm"] == 0:
            return "nop"
        return "%s %s, %s, 0x%x" % (mn, r(f["ra"]), r(f["rs"]), f["uimm"])
    if mn.startswith("rlwinm"):
        sh, mb, me = f["sh"], f["mb"], f["me"]
        dot = "." if mn.endswith(".") else ""
        if mb == 0 and me == 31 - sh:
            return "slwi%s %s, %s, %d" % (dot, r(f["ra"]), r(f["rs"]), sh)
        if me == 31 and sh and mb == 32 - sh:
            return "srwi%s %s, %s, %d" % (dot, r(f["ra"]), r(f["rs"]), mb)
        if sh == 0 and me == 31:
            return "clrlwi%s %s, %s, %d" % (dot, r(f["ra"]), r(f["rs"]), mb)
        return "%s %s, %s, %d, %d, %d" % (mn, r(f["ra"]), r(f["rs"]), sh, mb, me)
    if mn.startswith("rlwimi"):
        return "%s %s, %s, %d, %d, %d" % (mn, r(f["ra"]), r(f["rs"]), f["sh"], f["mb"], f["me"])
    if mn.startswith("rlwnm"):
        return "%s %s, %s, %s, %d, %d" % (mn, r(f["ra"]), r(f["rs"]), r(f["rb"]), f["mb"], f["me"])
    if mn in ("b", "bl"):
        return "%s 0x%08x" % (mn, f["target"])
    if mn in ("bc", "bcl", "bclr", "bclrl", "bcctr", "bcctrl"):
        bo, bi = f["bo"], f["bi"]
        tail = {"bc": "", "bcl": "l", "bclr": "lr", "bclrl": "lrl", "bcctr": "ctr", "bcctrl": "ctrl"}[mn]
        tgt = " 0x%08x" % f["target"] if "target" in f else ""
        if bo & 0x14 == 0x14:
            return "b%s%s" % (tail, tgt)
        cr = bi >> 2
        crs = "" if cr == 0 else "cr%d" % cr
        if bo & 4:
            name = ["lt", "gt", "eq", "so"][bi & 3]
            if not bo & 8:
                name = {"lt": "ge", "gt": "le", "eq": "ne", "so": "ns"}[name]
            ops = ", ".join(x for x in (crs, tgt.strip()) if x)
            return "b%s%s %s" % (name, tail, ops) if ops else "b%s%s" % (name, tail)
        return "bdnz%s%s" % (tail, tgt) if not bo & 2 else "bdz%s%s" % (tail, tgt)
    if mn in CROPS.values():
        return "%s %d, %d, %d" % (mn, f["bd"], f["ba"], f["bb"])
    if "kind" in f and "d" in f:
        reg = ("f%d" if f["kind"] in ("f", "d", "ps") else "r%d") % f["rt"]
        if f["kind"] == "ps":
            return "%s %s, %d(%s), %d, qr%d" % (mn, reg, f["d"], r(f["ra"]), f["pw"], f["qi"])
        return "%s %s, %d(%s)" % (mn, reg, f["d"], r(f["ra"]))
    if "kind" in f and "rb" in f:
        reg = ("f%d" if f["kind"] in ("f", "d", "ps", "i") else "r%d") % f["rt"]
        return "%s %s, %s, %s" % (mn, reg, r(f["ra"]), r(f["rb"]))
    if mn in ("lmw", "stmw"):
        return "%s %s, %d(%s)" % (mn, r(f["rt"]), f["d"], r(f["ra"]))
    if mn.startswith(("mf", "mt")) and "spr" in f:
        return "%s %s" % (mn, r(f["rt"]))
    if mn in ("mfcr", "mfmsr", "mftb"):
        return "%s %s" % (mn, r(f["rt"]))
    if mn == "mtcrf":
        return "mtcrf 0x%x, %s" % (f["crm"], r(f["rs"]))
    base = mn.rstrip(".").rstrip("o")
    if base in LOG31.values() or base in ("srawi", "cntlzw", "extsb", "extsh"):
        if base == "or" and f["rs"] == f["rb"]:
            return "mr%s %s, %s" % ("." if mn.endswith(".") else "", r(f["ra"]), r(f["rs"]))
        if base == "nor" and f["rs"] == f["rb"]:
            return "not %s, %s" % (r(f["ra"]), r(f["rs"]))
        if base == "srawi":
            return "%s %s, %s, %d" % (mn, r(f["ra"]), r(f["rs"]), f["sh"])
        if base in ("cntlzw", "extsb", "extsh"):
            return "%s %s, %s" % (mn, r(f["ra"]), r(f["rs"]))
        return "%s %s, %s, %s" % (mn, r(f["ra"]), r(f["rs"]), r(f["rb"]))
    if base in OP31.values() or mn.rstrip(".").rstrip("o") in OP31.values():
        if base in ("neg", "addze", "addme", "subfze", "subfme"):
            return "%s %s, %s" % (mn, r(f["rd"]), r(f["ra"]))
        return "%s %s, %s, %s" % (mn, r(f["rd"]), r(f["ra"]), r(f["rb"]))
    if mn.startswith(("fcmp", "ps_cmp")):
        return "%s cr%d, f%d, f%d" % (mn, f["crf"], f["fa"], f["fb"])
    if "fd" in f:
        fb = f["fb"]
        if mn.rstrip(".") in ("fmr", "fneg", "fabs", "fnabs", "frsp", "fctiw", "fctiwz", "fres", "frsqrte", "ps_neg",
                              "ps_mr", "ps_abs", "ps_nabs", "ps_res", "ps_rsqrte"):
            return "%s f%d, f%d" % (mn, f["fd"], fb)
        if mn.rstrip(".") in ("fmuls", "fmul", "ps_mul", "ps_muls0", "ps_muls1"):
            return "%s f%d, f%d, f%d" % (mn, f["fd"], f["fa"], f["fc"])
        if mn.rstrip(".") in FA59.values() or mn.rstrip(".") in FA63.values() or mn.rstrip(".") in PSA.values():
            if mn.rstrip(".") in ("fmadds", "fmsubs", "fnmadds", "fnmsubs", "fmadd", "fmsub", "fnmadd", "fnmsub",
                                  "fsel", "ps_madd", "ps_msub", "ps_nmadd", "ps_nmsub", "ps_sel", "ps_sum0",
                                  "ps_sum1", "ps_madds0", "ps_madds1"):
                return "%s f%d, f%d, f%d, f%d" % (mn, f["fd"], f["fa"], f["fc"], fb)
            return "%s f%d, f%d, f%d" % (mn, f["fd"], f["fa"], fb)
        if mn.startswith("ps_merge"):
            return "%s f%d, f%d, f%d" % (mn, f["fd"], f["fa"], fb)
        if mn.startswith("mffs"):
            return "mffs f%d" % f["fd"]
        return "%s f%d, f%d" % (mn, f["fd"], fb)
    if mn == "mcrf":
        return "mcrf cr%d, cr%d" % (f["crf"], f["crs"])
    return mn


def is_blr(i):
    return i.mn == "bclr" and i.bo & 0x14 == 0x14


# --- names ---------------------------------------------------------------------------------------

def split_name(full):
    """'method/[Class]/file.o' -> (Class, method); 'fn/file.o' -> ('', fn). The map cuts names at 57 characters:
    'method/[ClassPrefix' gives the prefix (Names.split completes it)."""
    m = re.match(r"([^/]*)/\[(.*)\]/", full + "/")
    if m:
        return m.group(2), m.group(1)
    m = re.match(r"([^/]*)/\[([^\]/]+)$", full)
    if m:
        return m.group(2), m.group(1)
    return "", full.split("/")[0]


def truncated(full):
    """The map's name field was cut inside the class name."""
    return bool(re.match(r"[^/]*/\[[^\]]*$", full or ""))


def short_cls(c):
    """Template arguments kept when short (wnExtendParamAccesser<3999,2,23999,1,0,0>), else <..>."""
    if len(c) <= 48:
        return c
    return re.sub(r"<.*>", "<..>", c) if c.endswith(">") else c[:46] + ".."    # (an RTTI name cut at 80)


class Names:
    def __init__(self, img, args):
        self.img = img
        self.syms = []
        self.by_addr = {}
        for line in open(MAP, errors="replace"):
            p = line.split(None, 4)
            if len(p) < 5 or not re.fullmatch(r"[0-9a-f]{8}", p[0]):
                continue
            a, n, full = int(p[0], 16), int(p[1], 16), p[4].strip()
            self.syms.append((a, n, full))
            self.by_addr[a] = (n, full)
            if re.match(r"(_save|_rest)(gpr|fpr)_\d+|__save_|__restore_", full):
                HELPERS.add(a)
        # modules brawl_relimg.py added over other modules' addresses (marker 'RELI' in their header): the map's
        # names for what used to load there are wrong
        added = [(sa, sa + n) for mid, secs in img.modules if img.w32(img.headers[mid] + 0x20) == 0x52454C49
                 for sa, n, x in secs if sa and n]
        if added:
            self.syms = [t for t in self.syms if not any(lo <= t[0] < hi for lo, hi in added)]
            self.by_addr = {a: v for a, v in self.by_addr.items() if not any(lo <= a < hi for lo, hi in added)}
        self.syms.sort()
        self.starts = [s[0] for s in self.syms]
        self.globals = self.load_globals()
        self.enums = self.load_enums()
        self.vorder = {}
        self.sigs, self.bases = self.load_headers()
        self.ic = self.load_ic()
        self.rtti_vt = {}
        self.vt_cache = {}
        self.fighter = None             # (Fighter*, accessor, enumeration) of the fighter in context
        self.module_vts = {}            # module slot -> vtable (from a live fighter)
        self.module_objs = {}
        self.status_names = {}
        self.motion_names = {}
        self.names_for = None
        self.live_kind = {}
        self.findex = {}                # module id -> FuncIndex
        self.live = self.live_fighters()
        if self.live:
            self.set_fighter(self.live[0])

    # -- the map
    def sym(self, a):
        """Exact map entry at a -> full name."""
        e = self.by_addr.get(a)
        return e[1] if e else None

    def containing(self, a):
        import bisect
        k = bisect.bisect_right(self.starts, a) - 1
        if k >= 0:
            s = self.syms[k]
            if s[0] <= a < s[0] + max(s[1], 4):
                return s
        return None

    def split(self, a):
        """(class, method) of the function at a; a class the map cut short is completed (the vtable holding the
        function, else the one class the map or the catalog knows by that prefix)."""
        cache = self.__dict__.setdefault("_split", {})
        if a in cache:
            return cache[a]
        full = self.sym(a)
        if not full:
            res = ("", None)
        else:
            c, m = split_name(full)
            if c and truncated(full):
                c = self.complete_class(c, a)
            res = (c, m)
        cache[a] = res
        return res

    def complete_class(self, p, a=None):
        cat = self.catalog()
        if cat and a is not None:
            for vt, off in cat.slots.get(a, []):
                c = cat.vts[vt][0]
                if c.startswith(p):
                    return c
        cands = [c for c in self.full_classes() if c.startswith(p)]
        if cat:
            cands += [c for c in cat.by_cls if c.startswith(p) and c not in cands]
        if p in cands:
            return p
        return cands[0] if len(cands) == 1 else p

    def full_classes(self):
        fc = self.__dict__.get("_full_classes")
        if fc is None:
            fc = set()
            for s in self.syms:
                if not truncated(s[2]):
                    c, m = split_name(s[2])
                    if c:
                        fc.add(c)
            self._full_classes = fc
        return fc

    def catalog(self):
        """The dump's vtable/RTTI catalog (tools/brawl_xref.py, cached on the cache drive), None without one."""
        if "_catalog" not in self.__dict__:
            self._catalog = None
            try:
                import brawl_xref
                brawl_xref.catalog(self.img, self)
            except Exception as e:      # the lifter works without it
                if os.environ.get("BRAWL_LIFT_DEBUG"):
                    raise
                print("# brawl_lift: no class catalog (%s: %s)" % (type(e).__name__, e), file=sys.stderr)
        return self._catalog

    def layouts(self):
        """research/brawl/structs.toml (field names, pointer types), None when absent."""
        if "_layouts" not in self.__dict__:
            self._layouts = None
            try:
                import brawl_xref
                lay = brawl_xref.layouts(self)
                lay.cat = self.catalog()
            except Exception as e:
                if os.environ.get("BRAWL_LIFT_DEBUG"):
                    raise
                print("# brawl_lift: no struct layouts (%s: %s)" % (type(e).__name__, e), file=sys.stderr)
        return self._layouts

    def fn_label(self, a, full=False):
        n = self.sym(a)
        if n:
            c, m = self.split(a)
            lab = "%s::%s" % (short_cls(c), m) if c else m
            # an overloaded name (ftKineticTransactor::changeKineticSub is one per kinetic type) gets its address
            if not hasattr(self, "_name_count"):
                self._name_count = {}
                for s in self.syms:
                    self._name_count[s[2]] = self._name_count.get(s[2], 0) + 1
            if self._name_count.get(n, 0) > 1:
                lab += "@%x" % a
            return lab
        m = self.img.module_of(a)
        if m and m[0] != 27:
            return "m%d:%x" % (m[0], a - m[2])
        return "fn_%08x" % a

    # -- function boundaries where the map has none (REL modules: ft_<name>.rel, stage and mod modules)
    def funcs(self, mid):
        if mid not in self.findex:
            sec = self.img.section(mid, 1)
            ranges = []
            if sec:
                import bisect
                k = bisect.bisect_left(self.starts, sec[0])
                while k < len(self.syms) and self.syms[k][0] < sec[0] + sec[1]:
                    ranges.append((self.syms[k][0], self.syms[k][1]))
                    k += 1
            self.findex[mid] = FuncIndex(self.img, mid, ranges)
        return self.findex[mid]

    def func_bounds(self, a):
        """(start, end) of the function holding a: the map's entry, else the module's function index; None for
        an unmapped DOL address."""
        s_ = self.containing(a)
        if s_ and s_[1]:
            return s_[0], s_[0] + s_[1]
        m = self.img.module_of(a)
        if m and m[1] == 1:
            return self.funcs(m[0]).containing(a)
        return None

    def module_classes(self, mid):
        """Classes with a vtable in module mid's data (RTTI names), in address order."""
        out = []
        for i in (4, 5):
            sec = self.img.section(mid, i)
            if not sec or not sec[1]:
                continue
            for h in range(sec[0], sec[0] + sec[1] - 8, 4):
                top = self.img.w32(h + 4)
                if top is not None and -0x1000 < s32(top) <= 0 and self.img.ok(self.img.w32(h) or 0):
                    c = self.vt_class(h)
                    if c and c not in out and re.fullmatch(r"[A-Za-z_][\w<>:,\* .]*", c):
                        out.append(c)
        return out

    def vt_slots(self, fn):
        """[(class, offset)] of the vtables holding fn (a virtual method of those classes)."""
        m = self.img.module_of(fn)
        if not m or m[1] != 1:
            return []
        out = []
        for d in self.funcs(m[0]).ptr_refs.get(fn, []):
            for back in range(8, 0x800, 4):
                h = d - back
                if self.img.w32(h + 4) == 0 and self.vt_class(h):
                    out.append((self.vt_class(h), back))
                    break
                w = self.img.w32(h)
                if w is None or not (self.img.ok(w) or w == 0):
                    break
        return out

    def vt_label(self, fn, limit=2):
        """vt Class+0x40 (Class::slot for a uniq process), the first few."""
        sl = self.vt_slots(fn)
        if not sl:
            return ""
        txt = []
        for cls, off in sl[:limit]:
            k = (off - 8) // 4
            if "UniqProcess" in cls and 0 <= k < len(UNIQ_SLOTS):
                txt.append("%s::%s" % (short_cls(cls), UNIQ_SLOTS[k]))
            else:
                txt.append("%s+0x%x" % (short_cls(cls), off))
        return "vt " + ", ".join(txt) + (" +%d" % (len(sl) - limit) if len(sl) > limit else "")

    # -- RSBE01.lst globals: "addr: name" or "module,section,off: name"
    def load_globals(self):
        out = {}
        path = os.path.join(HEADERS, "RSBE01.lst")
        if not os.path.exists(path):
            return out
        for line in open(path, errors="replace"):
            m = re.match(r"\s*([0-9A-Fa-f]{8})\s*:\s*(\w+)", line)
            if m:
                out[int(m.group(1), 16)] = m.group(2)
                continue
            m = re.match(r"\s*(\d+),(\d+),([0-9A-Fa-f]+)\s*:\s*(\w+)", line)
            if m:
                sec = self.img.section(int(m.group(1)), int(m.group(2)))
                if sec and sec[0]:
                    out[sec[0] + int(m.group(3), 16)] = m.group(4)
        return out

    # -- enums from BrawlHeaders (ft/fighter.h, wn/weapon.h, situation)
    def load_enums(self):
        out = {}
        inc = os.path.join(HEADERS, "Brawl", "Include")
        for rel in ("ft/fighter.h", "wn/weapon.h", "so/situation/so_situation_event_presenter.h"):
            path = os.path.join(inc, rel)
            if not os.path.exists(path):
                continue
            stack = []
            pending = None
            for line in open(path, errors="replace"):
                line = line.split("//")[0]
                m = re.match(r"\s*(?:struct|class|enum)\s+(\w+)[^;{]*\{", line)
                if m:
                    stack.append(m.group(1))
                    continue
                for v in re.finditer(r"(\w+)\s*=\s*(-?0x[0-9A-Fa-f]+|-?\d+)", line):
                    if stack:
                        out.setdefault("::".join([os.path.basename(rel)] + stack), {})[int(v.group(2), 0)] = v.group(1)
                if "}" in line and stack:
                    stack.pop()
        return out

    def addr_name(self, a):
        """&symbol, &global, "string", &vt<Class>, &rtti<Class>, &m91:e824 (a function in an unnamed module), or
        the address."""
        img = self.img
        s = self.sym(a)
        if s:
            return "&" + self.fn_label(a)
        if a in self.globals:
            return "&" + self.globals[a]
        st = img.text(a)
        if st and len(st) >= 3:
            return '"%s"' % st
        top = img.w32(a + 4)
        if top is not None and -0x1000 < s32(top) <= 0:      # [rtti][offset to top]: a vtable (a second one < 0)
            rt = img.w32(a)
            if rt and img.ok(rt):
                nmp = img.w32(rt)
                cs = img.cstr(nmp) if nmp and img.ok(nmp) else None
                if cs and re.fullmatch(r"\w[\w<>:, \*]*", cs):
                    return "&vt<%s>%s" % (short_cls(cs), "" if not top else "%d" % s32(top))
        nmp = img.w32(a)
        if nmp and img.ok(nmp):
            cs = img.cstr(nmp)
            if cs and re.fullmatch(r"[a-z][a-zA-Z]+[A-Z][\w<>:,\* ]+", cs) and img.w32(a + 4) is not None:
                return "&rtti<%s>" % short_cls(cs)
            if img.w32(nmp + 4) == 0 and self.vt_class(nmp) and not self.img.region(a)[1] == ".text":
                return "&obj<%s>" % short_cls(self.vt_class(nmp))     # a static object (its vtable first)
        m = img.module_of(a)
        if m and m[0] != 27 and m[1] == 1:
            return "&" + self.fn_label(a)
        return "0x%08x" % a

    def data_elem(self, a, kind="auto"):
        """The value at a of a load kind (w/auto, f, d, h, hs, b, bs), as text; None if unmapped."""
        if kind == "d":
            b = self.img.read(a, 8)
            return fmt_f32(struct.unpack(">d", b)[0]) if b else None
        if kind in ("h", "hs", "b", "bs"):
            n = 2 if kind[0] == "h" else 1
            b = self.img.read(a, n)
            if not b:
                return None
            v = int.from_bytes(b, "big")
            if kind.endswith("s") and v >> (8 * n - 1):
                v -= 1 << (8 * n)
            return str(v)
        w = self.img.w32(a)
        return None if w is None else self.word_text(w, kind)

    def word_text(self, w, kind="auto"):
        """One data word, typed: a float, an int, or a pointer named (auto guesses which)."""
        w &= MASK
        if kind in ("f", "f32"):
            return fmt_f32(f32_of(w))
        if kind in ("i", "s32", "int"):
            return str(s32(w))
        if kind in ("u32", "x", "hex"):
            return "0x%x" % w
        if kind in ("p", "ptr") or (kind == "auto" and w and self.img.ok(w) and w & 3 == 0 and
                                    (0x80004000 <= w < 0x81800000 or 0x90000000 <= w < 0x94000000)):
            return self.addr_name(w) if w else "0"
        if kind == "auto":
            e = (w >> 23) & 0xFF
            if w == 0:
                return "0"
            if 0x60 <= e <= 0x9E and w & 0xFFF == 0 or 0x70 <= e <= 0x8E:
                t = fmt_f32(f32_of(w))
                if len(t.lstrip("-")) <= 9:
                    return t
            v = s32(w)
            return str(v) if -0x10000 < v < 0x10000 else "0x%x" % w
        return "0x%x" % w

    def enum(self, suffix, v, where=None):
        for k, d in self.enums.items():
            if k.endswith(suffix) and v in d and (where is None or k.startswith(where)):
                return d[v]
        return None

    # -- BrawlHeaders declarations: (class, method) -> [(ret, [param types], virtual, static)]
    def load_headers(self):
        sigs, bases = {}, {}
        inc = os.path.join(HEADERS, "Brawl", "Include")
        decl = re.compile(r"^\s*(virtual\s+|static\s+|inline\s+)*([\w:<>,\s\*&]+?)[\s\*&]+(~?\w+)\s*\(([^()]*)\)")
        for path in glob.glob(os.path.join(inc, "**", "*.h"), recursive=True):
            depth = 0
            cls = []
            try:
                text = open(path, errors="replace").read()
            except OSError:
                continue
            for line in text.split("\n"):
                line = line.split("//")[0]
                m = re.match(r"\s*(?:class|struct)\s+(\w+)\s*(?::\s*([^{]*))?\{", line)
                if m:
                    cls.append((m.group(1), depth))
                    if m.group(2):
                        bases[m.group(1)] = [b.split()[-1].split("<")[0] for b in m.group(2).split(",") if b.strip()]
                elif cls and depth == cls[-1][1] + 1:
                    dt = re.match(r"\s*virtual\s+~(\w+)\s*\(", line)
                    if dt:
                        self.vorder.setdefault(cls[-1][0], []).append(("__dt", 0))
                    d = None if dt else decl.match(line)
                    if d and "(" in line and d.group(3) not in ("if", "while", "for", "return", "switch"):
                        ret = d.group(2).strip()
                        star = line[d.start(2):d.start(3)]
                        if "*" in star[len(d.group(2)):] or "&" in star[len(d.group(2)):]:
                            ret += "*"
                        params = [p.strip() for p in d.group(4).split(",") if p.strip() and p.strip() != "void"]
                        virt = "virtual" in (d.group(1) or "") or line.strip().startswith("virtual")
                        stat = "static" in line.split("(")[0]
                        sigs.setdefault((cls[-1][0], d.group(3)), []).append((ret, params, virt, stat))
                        if virt:
                            self.vorder.setdefault(cls[-1][0], []).append((d.group(3), len(params)))
                depth += line.count("{") - line.count("}")
                while cls and depth <= cls[-1][1]:
                    cls.pop()
        return sigs, bases

    def virtuals(self, cls, depth=0):
        """A class's primary vtable from BrawlHeaders: [(method, nparams)], the first base's first."""
        bases = self.bases.get(cls, [])
        out = self.virtuals(bases[0], depth + 1) if bases and depth < 12 else []
        for n, np in self.vorder.get(cls, []):
            if any(x[0] == n and x[1] == np for x in out):
                continue
            if n == "__dt" and any(x[0] == "__dt" for x in out):
                continue
            out.append((n, np))
        return out

    def header_slot(self, cls, off):
        vs = self.virtuals(cls)
        k = (off - 8) // 4
        if 0 <= k < len(vs):
            nth = sum(1 for x in vs[:k] if x[0] == vs[k][0])
            return vs[k][0], nth
        return None, 0

    def sig(self, cls, meth, nth=0):
        seen = set()
        todo = [cls]
        while todo:
            c = todo.pop(0)
            if c in seen or not c:
                continue
            seen.add(c)
            s = self.sigs.get((c, meth))
            if s:
                return s[min(nth, len(s) - 1)]
            todo.extend(self.bases.get(c, []))
            cat = self.catalog() if hasattr(self, "img") else None
            if cat:
                todo.extend(b for b, o in cat.bases.get(c, []) if o == 0)
            # soXModuleImpl -> soXModule
            if c.endswith("Impl"):
                todo.append(c[:-4])
            if c.startswith("ft") and c.endswith("ModuleImpl"):
                todo.append("so" + c[2:])
        # a method declared alike everywhere (getSpeed -> Vec2f)
        same = [v[0] for (c, m), v in self.sigs.items() if m == meth]
        if same and len({(x[0], len(x[1])) for x in same}) == 1:
            return same[0]
        return None

    # -- IC-Basic labels (gen/brawl_data.h)
    def load_ic(self):
        out = {}
        if os.path.exists(GEN_H):
            for m in re.finditer(r'\{ (\d+), "((?:[^"\\]|\\.)*)" \},', open(GEN_H, errors="replace").read()):
                out[int(m.group(1))] = m.group(2)
        return out

    # -- live fighters, their module vtables and status tables
    def live_fighters(self):
        img = self.img
        sec = img.section(27, 6)
        if not sec:
            return []
        ftm = img.w32(sec[0] + 0x2E68)
        out = []
        if not ftm or not img.ok(ftm):
            return out
        em = img.w32(ftm + 0x154)
        if not em or not img.ok(em):
            return out
        ents, cnt = img.w32(em), img.w32(em + 4) or 0
        for i in range(min(cnt, 16)):
            e = ents + i * 0x244
            if img.w32(e + 4) == MASK:
                continue
            idx = img.read(e + 0xA, 1)[0]
            if idx > 3:
                continue
            ft = img.w32(e + 0x30 + 8 * idx + 4)
            if not ft or not img.ok(ft):
                continue
            ma = img.w32(ft + SO_MA)
            en = img.w32(ma + MA_ENUM) if ma and img.ok(ma) else None
            if en and img.ok(en):
                out.append((ft, ma, en))
                # ftEntry.m_instances[i] = {ftKind, Fighter*}: the fighter's kind, to find a fighter whose uniq
                # processes are another's classes (Falco and Wolf run ftFox*, ...)
                self.live_kind[ft] = img.w32(e + 0x30 + 8 * idx)
        return out

    def set_fighter(self, f):
        self.fighter = f
        ft, ma, en = f
        self.module_vts, self.module_objs = {}, {}
        for k in range(len(MODULES)):
            o = self.img.w32(en + 4 * k)
            vt = self.img.w32(o) if o and self.img.ok(o) else None
            if vt and self.img.ok(vt):
                self.module_vts[k] = vt
                self.module_objs[k] = o

    def energy(self, i):
        """The live fighter's kinetic energy i (soKineticModuleImpl instance manager units {energy*, id, attr})."""
        o = self.module_objs.get(31)
        mgr = self.img.w32(o + 0x14) if o else None
        e = self.img.w32(mgr + 0x1C + 0xC * i) if mgr and self.img.ok(mgr) and 0 <= i < 16 else None
        return e if e and self.img.ok(e) else None

    def status_table(self, f):
        """status kind -> uniq process object, from the fighter's soStatusModuleImpl.m_statusUniqProcessArr."""
        ft, ma, en = f
        sm = self.img.w32(en + 4 * 28)
        arr = self.img.w32(sm + 0x30) if sm else None
        out = {}
        if not arr or not self.img.ok(arr):
            return out
        for k in range(0, 0x200):
            o = self.img.w32(arr + 0xC + 4 * k)
            if o is None:
                break
            if o and self.img.ok(o):
                vt = self.img.w32(o)
                if not vt or not self.img.ok(vt) or "UniqProcess" not in (self.vt_class(vt) or ""):
                    break                   # past the array's end
                out[k] = vt
        return out

    def vt_class(self, vt):
        """A vtable's class, from its RTTI record (vt[0] -> {name, bases})."""
        rt = self.img.w32(vt)
        if rt and self.img.ok(rt):
            nm = self.img.w32(rt)
            if nm and self.img.ok(nm):
                s = self.img.cstr(nm)
                if s and re.fullmatch(r"[\w<>:,\* ]+", s):
                    return s
        e = self.img.w32(vt + 8)
        if e and self.sym(e):
            return split_name(self.sym(e))[0]
        return None

    def modules_of(self, obj):
        """({slot: vtable}, {slot: module object}) of a live StageObject (its accessor +0x60 -> enumeration)."""
        ma = self.img.w32(obj + SO_MA)
        en = self.img.w32(ma + MA_ENUM) if ma and self.img.ok(ma) else None
        vts, objs = {}, {}
        if en and self.img.ok(en):
            for k in range(len(MODULES)):
                o = self.img.w32(en + 4 * k)
                vt = self.img.w32(o) if o and self.img.ok(o) else None
                if vt and self.img.ok(vt):
                    vts[k], objs[k] = vt, o
        return vts, objs

    def live_object(self, cls):
        """A live object of cls in the dump (the first word-aligned heap word holding its vtable, with a module
        accessor at +0x60), or None."""
        cache = self.__dict__.setdefault("_live_obj", {})
        if cls in cache:
            return cache[cls]
        cat = self.catalog()
        vt = cat.vtable(cls, 0) if cat else None
        voff = cat.voff_of(cls, vt) if vt else None
        res = None
        if vt and voff is not None:
            # weapons are pooled: an inactive one has Null modules; take the instance with the fewest
            pat = struct.pack(">I", vt)
            best = None
            for base, mem in ((0x80000000, self.img.m1), (0x90000000, self.img.m2)):
                k = mem.find(pat)
                while k >= 0:
                    a = base + k - voff
                    if not k & 3 and self.img.region(a) and self.img.region(a)[1] == "heap":
                        vts = self.modules_of(a)[0]
                        if vts:
                            nulls = sum(1 for v in vts.values() if (self.vt_class(v) or "").endswith("Null"))
                            ground = self.vt_class(vts.get(4, 0)) or "Null"
                            if not ground.endswith("Null") and (best is None or nulls < best[0]):
                                best = (nulls, a)
                    k = mem.find(pat, k + 1)
            res = best[1] if best else None
        cache[cls] = res
        return res

    def class_vtable(self, cls, sub=0):
        """The vtable of cls (its subobject at sub): the catalog's, else the vtable whose RTTI names it."""
        cat = self.catalog()
        if cat and cat.vtable_at(cls, sub):
            return cat.vtable_at(cls, sub)
        if sub:
            return None
        if cls in self.vt_cache:
            return self.vt_cache[cls]
        found = None
        rtti = self.find_rtti(cls)
        if rtti:
            for s, n in self.img.data_ranges():
                b = self.img.read(s, n)
                needle = struct.pack(">II", rtti, 0)
                k = b.find(needle)
                while k >= 0:
                    if k % 4 == 0:
                        found = s + k
                        break
                    k = b.find(needle, k + 1)
                if found:
                    break
        self.vt_cache[cls] = found
        return found

    def find_rtti(self, cls):
        if cls in self.rtti_vt:
            return self.rtti_vt[cls]
        target = cls.encode() + b"\0"
        res = None
        for s, n in self.img.data_ranges():
            b = self.img.read(s, n)
            k = b.find(target)
            while k >= 0:
                if k == 0 or b[k - 1] == 0:
                    sa = s + k
                    pat = struct.pack(">I", sa)
                    j = b.find(pat)
                    while j >= 0:
                        if j % 4 == 0:
                            res = s + j
                            break
                        j = b.find(pat, j + 1)
                    if res:
                        break
                k = b.find(target, k + 1)
            if res:
                break
        self.rtti_vt[cls] = res
        return res

    def fn_vtable(self, fn):
        """A vtable holding fn (a virtual method's class vtable), searched in the modules' data."""
        if fn in self.vt_cache:
            return self.vt_cache[fn]
        pat = struct.pack(">I", fn)
        found = None
        for s, n in self.img.data_ranges():
            b = self.img.read(s, n)
            k = b.find(pat)
            while k >= 0 and not found:
                if k % 4 == 0:
                    # walk back to the vtable head: [rtti][0]
                    for back in range(8, 0x400, 4):
                        h = s + k - back
                        if h < s:
                            break
                        if self.img.w32(h + 4) == 0 and self.vt_class(h):
                            c = split_name(self.sym(fn) or "")[0]
                            if not c or (self.vt_class(h) or "").startswith(c):
                                found = h
                            break
                k = b.find(pat, k + 1)
            if found:
                break
        self.vt_cache[fn] = found
        return found

    # -- the fighter's own status and motion names
    def load_fighter_names(self, name):
        if self.names_for == name:
            return
        self.names_for = name
        self.status_names, self.motion_names = {}, {}
        tool = find_brawltool()
        if not tool or not os.path.exists(ISO):
            return
        try:
            out = subprocess.run([tool, ISO, "subactions", name], capture_output=True, text=True, timeout=60).stdout
        except (OSError, subprocess.SubprocessError):
            return
        for line in out.splitlines():
            m = re.match(r"\s*(\d+)\s+0x[0-9A-Fa-f]+\s+(\S+)", line)
            if m and m.group(2) != "-":
                self.motion_names[int(m.group(1))] = m.group(2)
        for st in range(0x112, 0x140):
            try:
                o = subprocess.run([tool, ISO, "action", name, "0x%x" % st], capture_output=True, text=True,
                                   timeout=30).stdout
            except (OSError, subprocess.SubprocessError):
                break
            if not o.strip():
                break
            m = re.search(r"Change Subaction\s+(\d+)", o)
            if m and int(m.group(1)) in self.motion_names:
                self.status_names[st] = self.motion_names[int(m.group(1))]
            else:
                self.status_names[st] = ""

    def status_name(self, v):
        if v in self.status_names and self.status_names[v]:
            return self.status_names[v]
        if v < 0x112:
            return self.enum("Status::Kind", v, "fighter.h")
        return None

    def work_name(self, v, ctx="ft"):
        kind = WORK_KIND.get((v >> 24) & 0xFF)
        if not kind or v & 0x00FF0000:
            return None
        n = v & 0xFFFF
        nm = None
        if kind.startswith("LA") and ctx in ("ft", "wn"):
            nm = self.enum("Instance::Work::" + {"LA_Basic": "Int", "LA_Float": "Float", "LA_Bit": "Flag"}[kind], v,
                           "fighter.h" if ctx == "ft" else "weapon.h")
            if nm:
                nm = nm.split("_", 1)[1] if "_" in nm else nm
        return "%s[%d%s]" % (kind, n, ":" + nm if nm else "")


def find_brawltool():
    for p in (os.environ.get("BRAWLTOOL"), os.path.join(ROOT, "build", "brawltool")):
        if p and os.path.exists(p):
            return p
    try:
        common = subprocess.run(["git", "-C", ROOT, "rev-parse", "--git-common-dir"], capture_output=True,
                                text=True).stdout.strip()
        if common:
            p = os.path.join(os.path.dirname(os.path.abspath(os.path.join(ROOT, common))), "build", "brawltool")
            if os.path.exists(p):
                return p
    except OSError:
        pass
    return shutil.which("brawltool")


# --- register use/def (liveness) ------------------------------------------------------------------

HELPERS = set()         # _savegpr_N / _restgpr_N and friends: frame plumbing, not calls
VOLATILE = ["r0"] + ["r%d" % k for k in range(3, 13)] + ["f%d" % k for k in range(0, 14)] + \
    ["cr0", "cr1", "cr5", "cr6", "cr7", "ctr", "ca"]
ARGREGS = ["r%d" % k for k in range(3, 11)] + ["f%d" % k for k in range(1, 9)]


def ud(i):
    """(uses, defs) of one instruction, as resource names (rN fN crN ctr lr ca)."""
    mn, f = i.mn, i.f
    U, D = set(), set()
    m = mn.rstrip(".")
    if mn == "bl" and f["target"] in HELPERS:
        return {"r11"}, set()
    if mn.endswith(".") and "fd" not in f:
        D.add("cr0")
    if mn in ("bl", "bcl", "bcctrl", "bclrl"):
        U.update(ARGREGS)
        if mn == "bcctrl":
            U.add("ctr")
        D.update(VOLATILE)
        D.add("lr")
        return U, D
    if mn in ("b", "bc", "bclr", "bcctr"):
        if mn in ("bc", "bclr", "bcctr") and not f["bo"] & 0x10:
            U.add("cr%d" % (f["bi"] >> 2))
        if mn in ("bc", "bclr", "bcctr") and not f["bo"] & 4:
            U.add("ctr")
            D.add("ctr")
        if mn == "bclr":
            U.update(("r3", "f1", "r1"))
        if mn == "bcctr":
            U.add("ctr")
            U.update(ARGREGS)
        return U, D
    if "kind" in f:                             # loads and stores
        if f["ra"]:
            U.add(r(f["ra"]))
        if "rb" in f:
            U.add(r(f["rb"]))
        reg = ("f%d" if f["kind"] in ("f", "d", "ps", "i") else "r%d") % f["rt"]
        (U if f["st"] else D).add(reg)
        if f["upd"]:
            D.add(r(f["ra"]))
        return U, D
    if m in ("lmw", "stmw"):
        U.add(r(f["ra"]))
        regs = {r(k) for k in range(f["rt"], 32)}
        (U if m == "stmw" else D).update(regs)
        return U, D
    if "rd" in f:                               # arithmetic: rd <- ra, rb
        D.add(r(f["rd"]))
        if f["ra"] or m not in ("addi", "addis"):
            U.add(r(f["ra"]))
        if "rb" in f and m not in ("neg", "addze", "addme", "subfze", "subfme"):
            U.add(r(f["rb"]))
        if m in ("adde", "addze", "addme", "subfe", "subfze", "subfme"):
            U.add("ca")
        if m in ("addc", "adde", "addic", "addic.", "subfc", "subfe", "subfic", "addze", "subfze", "addme", "subfme"):
            D.add("ca")
        return U, D
    if "rs" in f and "ra" in f and m not in ("mtcrf",):     # logical / rotate: ra <- rs, rb
        D.add(r(f["ra"]))
        U.add(r(f["rs"]))
        if m in LOG31.values() or m == "rlwnm":
            U.add(r(f["rb"]))
        if m == "rlwimi":
            U.add(r(f["ra"]))
        if m in ("srawi", "sraw"):
            D.add("ca")
        return U, D
    if m in ("cmpi", "cmpli", "cmp", "cmpl"):
        U.add(r(f["ra"]))
        if "rb" in f:
            U.add(r(f["rb"]))
        D.add("cr%d" % f["crf"])
        return U, D
    if m in ("fcmpu", "fcmpo", "ps_cmpu0", "ps_cmpo0", "ps_cmpu1", "ps_cmpo1"):
        U.update(("f%d" % f["fa"], "f%d" % f["fb"]))
        D.add("cr%d" % f["crf"])
        return U, D
    if "fd" in f:
        D.add("f%d" % f["fd"])
        for k in ("fa", "fb", "fc"):
            if k in f:
                U.add("f%d" % f[k])
        if mn.endswith("."):
            D.add("cr1")
        return U, D
    if m in CROPS.values():
        U.update(("cr%d" % (f["ba"] >> 2), "cr%d" % (f["bb"] >> 2), "cr%d" % (f["bd"] >> 2)))
        D.add("cr%d" % (f["bd"] >> 2))
        return U, D
    if m == "mcrf":
        U.add("cr%d" % f["crs"])
        D.add("cr%d" % f["crf"])
        return U, D
    if m.startswith("mf") and "spr" in f:
        U.add(SPRS.get(f["spr"], "spr"))
        D.add(r(f["rt"]))
        return U, D
    if m.startswith("mt") and "spr" in f:
        U.add(r(f["rt"]))
        D.add(SPRS.get(f["spr"], "spr"))
        return U, D
    if m == "mfcr":
        U.update("cr%d" % k for k in range(8))
        D.add(r(f["rt"]))
        return U, D
    if m == "mtcrf":
        U.add(r(f["rs"]))
        D.update("cr%d" % k for k in range(8) if f["crm"] & (0x80 >> k))
        return U, D
    return U, D


# --- values ----------------------------------------------------------------------------------------
# ('c', int) ('f', float) ('a', name) ('var', name) ('in', reg) ('clob',) ('sp', off) ('slot', off)
# ('addr', A) ('g', name) ('ret', k) ('field', v, off) ('ld', base, off, kind) ('bin', op, a, b) ('un', op, a)
# ('cmp', op, a, b) ('not', c) ('and', a, b) ('or', a, b) ('sel', a, c, b) ('cvt', ty, x) ('dyn', cls, x)
# ('struct', items) ('crword', k) ('i2fraw', x) ('ctr',) ('unk', text)

CLOB = ("clob",)
CSE_KINDS = ("bin", "un", "sel", "cvt", "ld")


def vsize(v, d=0):
    if not isinstance(v, tuple) or d > 40:
        return 0
    if v and v[0] == "ret":
        return 1
    return 1 + sum(vsize(x, d + 1) for x in v if isinstance(x, tuple))
INV = {"<": ">=", ">=": "<", ">": "<=", "<=": ">", "==": "!=", "!=": "=="}


def C(v):
    return ("c", s32(v))


def is_c(v):
    return v[0] == "c"


def add(a, b):
    if is_c(b) and b[1] == 0:
        return a
    if is_c(a) and is_c(b):
        return C(a[1] + b[1])
    if is_c(a) and not is_c(b):
        a, b = b, a
    if a[0] == "sp" and is_c(b):
        return ("sp", a[1] + b[1])
    if a[0] == "addr" and is_c(b):
        return ("addr", (a[1] + b[1]) & MASK)
    if a[0] == "c" and b[0] == "addr":
        return ("addr", (a[1] + b[1]) & MASK)
    if a[0] == "bin" and a[1] == "+" and is_c(a[3]) and is_c(b):
        return add(a[2], C(a[3][1] + b[1]))
    if a[0] == "bin" and a[1] == "-" and is_c(a[3]) and is_c(b):
        return add(a[2], C(b[1] - a[3][1]))
    if is_c(b) and b[1] < 0:
        return ("bin", "-", a, C(-b[1]))
    return ("bin", "+", a, b)


def bin_(op, a, b):
    if is_c(a) and is_c(b):
        x, y = a[1] & MASK, b[1] & MASK
        v = {"&": x & y, "|": x | y, "^": x ^ y, "<<": (x << (y & 31)), ">>": x >> (y & 31),
             "*": a[1] * b[1], "-": a[1] - b[1]}.get(op)
        if v is not None:
            return C(v)
    if op == "-" and is_c(b):
        return add(a, C(-b[1]))
    if op == "-" and is_c(a) and a[1] == 0:
        return ("un", "-", b)
    if op in ("|", "^") and is_c(b) and b[1] == 0:
        return a
    if op == "&" and is_c(b) and b[1] & MASK == MASK:
        return a
    if op in ("<<", ">>", ">>s") and is_c(b) and b[1] == 0:
        return a
    if op == "*" and is_c(b) and b[1] == 1:
        return a
    if op == "&" and is_c(b) and a[0] == "ld" and ((a[3] == "b" and b[1] == 0xFF) or (a[3] == "h" and b[1] == 0xFFFF)):
        return a
    if op == "&" and is_c(b) and b[1] == 1 and a[0] in ("cmp", "not", "and", "or"):
        return a
    if op == ">>" and is_c(b) and b[1] == 5 and a[0] == "un" and a[1] == "clz":
        return ("cmp", "==", a[2], C(0))
    if op == "&" and is_c(b) and b[1] == 1 and a[0] == "bin" and a[1] == ">>" and a[2][0] == "un" and \
            a[2][1] == "clz" and a[3] == C(5):
        return ("cmp", "==", a[2][2], C(0))
    return ("bin", op, a, b)


def not_(c):
    if c[0] == "not":
        return c[1]
    if c[0] == "cmp":
        return ("cmp", INV[c[1]], c[2], c[3])
    if c[0] == "c":
        return C(0 if c[1] else 1)
    if c[0] == "and":
        return ("or", not_(c[1]), not_(c[2]))
    if c[0] == "or":
        return ("and", not_(c[1]), not_(c[2]))
    return ("not", c)


def and_(a, b):
    if a[0] == "c":
        return b if a[1] else a
    if b[0] == "c":
        return a if b[1] else b
    if a == b:
        return a
    return ("and", a, b)


def or_(a, b):
    if a[0] == "c":
        return a if a[1] else b
    if b[0] == "c":
        return b if b[1] else a
    if a == b:
        return a
    if a[0] == "cmp" and b[0] == "cmp" and a[2:] == b[2:]:     # (x < y) || (x == y) -> x <= y
        ops = {a[1], b[1]}
        for x, y, z in (("<", "==", "<="), (">", "==", ">="), ("<", ">", "!=")):
            if ops == {x, y}:
                return ("cmp", z, a[2], a[3])
    return ("or", a, b)


def subst(v, frm, to, d=0):
    if v == frm:
        return to
    if d > 40 or not isinstance(v, tuple):
        return v
    return tuple(subst(x, frm, to, d + 1) if isinstance(x, tuple) else x for x in v)


def contains(v, x, d=0):
    if v == x:
        return True
    if d > 40 or not isinstance(v, tuple):
        return False
    return any(contains(y, x, d + 1) for y in v if isinstance(y, tuple))


class Call:
    __slots__ = ("k", "label", "cls", "meth", "recv", "args", "pure", "addr", "fn", "mod", "special", "nargs_known",
                 "ret_cls", "vnote")

    def __init__(self, k, **kw):
        self.k = k
        for s in self.__slots__[1:]:
            setattr(self, s, kw.get(s))


class St:
    def __init__(self):
        self.reg = {}
        self.slot = {}          # stack offset (from the entry sp) -> (value, kind)
        self.crf = {}           # field -> ('cmp3', kind, a, b)
        self.crb = {}           # bit -> condition
        self.fresh = set()      # argument registers written since the last call
        self.ca = None

    def copy(self):
        s = St()
        s.reg, s.slot, s.crf, s.crb, s.fresh = dict(self.reg), dict(self.slot), dict(self.crf), dict(self.crb), \
            set(self.fresh)
        s.ca = self.ca
        return s


PRIM_F = ("float", "double", "f32", "f64")
MATH = {n: ("float", ["float"] * k, False, True) for n, k in (
    ("sin", 1), ("cos", 1), ("tan", 1), ("asin", 1), ("acos", 1), ("atan", 1), ("atan2", 2), ("sqrt", 1),
    ("sqrtf", 1), ("rsqrtf", 1), ("fmod", 2), ("pow", 2), ("floor", 1), ("ceil", 1), ("fabs", 1), ("fabsf", 1),
    ("sinf", 1), ("cosf", 1), ("tanf", 1), ("atan2f", 2), ("acosf", 1), ("asinf", 1), ("atanf", 1), ("exp", 1),
    ("log", 1), ("log10", 1), ("frexp", 1), ("ldexp", 1))}
STRUCT_RET = re.compile(r"^(?:const\s+)?(Vec[34]f|Rect\w*|nw4r::math::VEC[34]\w*|soVector\w*)$")
PAIR_RET = re.compile(r"^(?:const\s+)?(Vec2f|nw4r::math::VEC2)$")     # 8-byte structs come back in r3:r4


def struct_size(ty):
    """Bytes of a struct returned through the hidden pointer (Vec3f 12, Vec4f 16), None when unknown."""
    m = re.search(r"(?:Vec|VEC)([234])", ty or "")
    return 4 * int(m.group(1)) if m else None


def ptr_class(ty):
    """'soModuleAccesser*' / 'const Vec3f *' -> the class it points to (one level), else None."""
    if not ty or ty.count("*") != 1 or "(" in ty:
        return None
    t = re.sub(r"\b(const|volatile|class|struct)\b", "", ty.split("=")[0]).replace("&", "")
    t = t.split("*")[0].strip()
    if not re.fullmatch(r"[A-Za-z_][\w:<>, ]*", t) or t in ("void", "char", "u8", "s8", "int", "float", "u32", "s32",
                                                           "u16", "s16", "bool", "double", "f32", "u64", "s64"):
        return None
    return t.split("::")[-1] if "<" not in t else t


# soModuleEnumeration member names, for soModuleAccesser::getXModule / soExternalValueAccesser::getXModule
MODULE_GETTER = {n: k for k, n in enumerate(
    ["Resource", "Model", "Motion", "Posture", "Ground", "Situation", "Team", "CollisionAttack", "CollisionHit",
     "CollisionShield", "CollisionReflector", "CollisionAbsorber", "CollisionCatch", "CollisionSearch", "Damage",
     "Catch", "Capture", "Stop", "Turn", "Shake", "Sound", "Link", "Visibility", "Controller", "Camera", "WorkManage",
     "Debug", "AnimCmd", "Status", "GeneralTermDecide", "SwitchDecide", "Kinetic", "EventManage",
     "GenerateArticleManage", "Effect", "Combo", "Area", "Territory", "TargetSearch", "Physics", "Slope", "Shadow",
     "ItemManage", "ColorBlend", "Jostle", "Abnormal", "Slow", "Reflect", "Heap", "ParamCustomize", "Glow"])}
MODULE_GETTER["soCollisionHit"] = 8
MODULE_ABSTRACT = {k: "so%sModule" % n for n, k in MODULE_GETTER.items() if not n.startswith("so")}


class Lifter:
    def __init__(self, img, names, sda):
        self.img, self.nm, self.sda = img, names, sda
        self.ncall = 0
        self.callees = []
        self.param_cls = {}

    def setup_modules(self):
        """Which object's modules name the module calls: the live fighter's, or for a weapon's code (wnX...) a live
        wnX's when the dump has one. mod_src is "" when they are the right object's, else what they are."""
        nm = self.nm
        self.mod_vts, self.mod_objs, self.mod_src = nm.module_vts, nm.module_objs, ""
        own = self.owner_cls()
        if own and own.startswith("wn"):
            o = nm.live_object(own) if hasattr(nm, "live_object") else None
            if o:
                self.mod_vts, self.mod_objs = nm.modules_of(o)
            elif nm.module_vts:
                self.mod_src = "the fighter's"

    def owner_cls(self):
        """The class of the object that owns this code ([ma+8]): wnX for wnX..., ftX (else Fighter) for ftX...."""
        c = self.this_cls or self.fn_cls or ""
        m = re.match(r"((?:wn|ft)[A-Z]\w*?)(?:StatusUniqProcess|Transactor|Kinetic|ModuleAccesser|ExtendParam)", c)
        cat = self.nm.catalog() if hasattr(self.nm, "catalog") else None
        if m and cat and m.group(1) in cat.by_cls:
            return m.group(1)
        if c.startswith("ft") and m:
            return "Fighter"
        if c.startswith("wn") and m:
            return "Weapon"
        return None

    def module_cls(self, k):
        vt = self.mod_vts.get(k)
        c = self.nm.vt_class(vt) if vt else None
        return c or None

    def cls_of(self, v, d=0):
        """The class a value points to (the start of an object), None when not known."""
        if d > 8 or not isinstance(v, tuple) or not v:
            return None
        k = v[0]
        if v == ("a", "this"):
            return self.this_cls or None
        if k == "a":
            return self.param_cls.get(v[1])
        if k == "dyn":
            inner = self.cls_of(v[2], d + 1)
            if inner is None and v[2][0] == "ret" and v[2][1] in self.calls and self.calls[v[2][1]].args:
                inner = self.cls_of(self.calls[v[2][1]].args[0], d + 1)
            cat = self.nm.catalog() if hasattr(self.nm, "catalog") else None
            if inner and v[1] != "?" and cat and cat.is_a(inner, v[1]) and cat.base_off(inner, v[1]) == 0:
                return inner
            return v[1] if v[1] != "?" else None
        if k == "ret":
            c = self.calls.get(v[1])
            return c.ret_cls if c else None
        mo = self.module_of(v)
        if mo:
            return self.module_cls(mo[1])
        if k == "ld" and v[3] == "w":
            if v[1] == ("a", "ma") and v[2] == 8:
                return self.owner_cls() or "StageObject"
            b = self.cls_of(v[1], d + 1)
            if b:
                if b == "soModuleAccesser" and v[2] == MA_ENUM:
                    return "soModuleEnumeration"
                if b == "soModuleAccesser" and v[2] == 8:
                    return "StageObject"
                if b == "StageObject" and v[2] == SO_MA or v[2] == SO_MA and b.startswith(("ft", "wn", "Fighter")):
                    return "soModuleAccesser"
                lay = self.nm.layouts() if hasattr(self.nm, "layouts") else None
                return lay.ptr(b, v[2]) if lay else None
        return None

    # -- the function's code and blocks
    def code(self, entry):
        nm = self.nm
        e = nm.by_addr.get(entry)
        lo, hi = entry, (entry + e[0]) if e and e[0] else None
        if hi is None and self.img.module_of(entry):
            fb = nm.func_bounds(entry)              # an unnamed module function: its index's bounds
            if fb and fb[0] == entry:
                hi = fb[1]

        def inside(t):
            if hi is not None:
                return lo <= t < hi
            return t >= lo and t - lo < 0x8000 and (t == entry or t not in nm.by_addr)
        ins = {}
        tables = {}
        todo = [entry]
        while todo:
            a = todo.pop()
            while a not in ins:
                w = self.img.w32(a)
                if w is None:
                    break
                i = decode(w, a)
                ins[a] = i
                if i.mn == "b":
                    if inside(i.target):
                        todo.append(i.target)
                    break
                if i.mn == "bc" and inside(i.target):
                    todo.append(i.target)
                if i.mn in ("bclr", "bcctr") and i.bo & 0x14 == 0x14:
                    if i.mn == "bcctr":
                        tb = self.jump_table(ins, a, inside)
                        if tb:
                            tables[a] = tb
                            todo.extend(tb)
                    break
                if i.mn == ".long" and w == 0:
                    break
                a += 4
        return ins, tables, inside

    def jump_table(self, ins, a, inside):
        """bctr after `lwzx rX, rT, rI; mtctr rX` with rT = lis/addi table: the entries (up to the cmplwi bound)."""
        tb = table_base(self.img.w32, a)
        if not tb:
            return None
        base, bound = tb
        out = []
        for n in range(bound or 256):
            t = self.img.w32(base + 4 * n)
            if t is None or not inside(t) or t & 3:
                break
            out.append(t)
        return out or None

    def blocks(self, entry, ins, tables):
        lead = {entry}
        for a, i in ins.items():
            if i.mn in ("b", "bc") and i.target in ins:
                lead.add(i.target)
            if i.mn in ("b", "bc", "bclr", "bcctr"):
                lead.add(a + 4)
            if a in tables:
                lead.update(tables[a])
        blocks = {}
        for s in sorted(a for a in lead if a in ins):
            body = []
            a = s
            while a in ins:
                body.append(ins[a])
                i = ins[a]
                if i.mn in ("b", "bc", "bclr", "bcctr") or a + 4 in lead:
                    break
                a += 4
            blocks[s] = body
        succ = {}
        for s, body in blocks.items():
            i = body[-1]
            nx = i.a + 4
            if i.mn == "b":
                succ[s] = [i.target] if i.target in blocks else []
            elif i.mn == "bc":
                ss = [nx] if nx in blocks else []
                if i.target in blocks and i.target not in ss:
                    ss.append(i.target)
                succ[s] = ss
            elif i.mn == "bclr":
                ret = ("ret", i.a)
                succ[s] = [] if i.bo & 0x14 == 0x14 else ([nx, ret] if nx in blocks else [ret])
            elif i.mn == "bcctr":
                succ[s] = list(dict.fromkeys(tables.get(i.a, []))) if i.bo & 0x14 == 0x14 else [nx]
            else:
                succ[s] = [nx] if nx in blocks else []
        return blocks, succ

    def ret_regs(self):
        if self.uniq:
            return {"r3"} if self.uniq in ("checkDamage", "onChangeLr", "checkTransitionPrecede") else set()
        if self.sig:
            ret = self.sig[0].strip()
            if ret == "void" or STRUCT_RET.match(ret):
                return set()
            return {"f1"} if ret in PRIM_F else {"r3"}
        return self.guess_ret

    def guess_ret_regs(self, blocks, succ):
        """Without a declaration: r3 / f1 is a return value when an instruction other than a call writes it
        after the last call on some path to a return."""
        def is_call(i):
            return i.mn == "bcctrl" or (i.mn == "bl" and i.target not in HELPERS)
        calls = {b: any(is_call(i) for i in body) for b, body in blocks.items()}
        rets = {b for b, body in blocks.items() if body[-1].mn == "bclr"}
        pred = {b: [] for b in blocks}
        for b in blocks:
            for t in succ[b]:
                if t in pred:
                    pred[t].append(b)
        reach = set(rets)            # blocks whose end reaches a return through call-free blocks
        todo = list(rets)
        while todo:
            b = todo.pop()
            for p in pred[b]:
                if p not in reach:
                    reach.add(p)
                    if not calls[b]:
                        todo.append(p)
        out = set()
        for b in reach:
            body = blocks[b]
            tail = []
            for i in reversed(body):
                if is_call(i):
                    break
                tail.append(i)
            for i in tail:
                d = ud(i)[1]
                out |= d & {"r3", "f1"}
        return out

    # -- liveness
    def liveness(self, blocks, succ):
        use, dfn = {}, {}
        for b, body in blocks.items():
            u, d = set(), set()
            for i in body:
                iu, idf = ud(i)
                if i.mn == "bclr":
                    iu = (iu - {"r3", "f1"}) | self.ret_regs()
                u |= iu - d
                d |= idf
            use[b], dfn[b] = u, d
        live_in = {b: set() for b in blocks}
        changed = True
        while changed:
            changed = False
            for b in reversed(list(blocks)):
                out = set()
                for t in succ[b]:
                    out |= live_in.get(t, self.ret_regs() if isinstance(t, tuple) else set())
                new = use[b] | (out - dfn[b])
                if new != live_in[b]:
                    live_in[b] = new
                    changed = True
        return live_in, dfn

    # -- lifting
    def lift(self, entry, sig=None, this_cls=None, uniq=False, ma_arg=False):
        self.entry = entry
        self.ma_arg = ma_arg
        full = self.nm.sym(entry)
        self.fn_cls = self.nm.split(entry)[0] if full and hasattr(self.nm, "split") else \
            split_name(full)[0] if full else ""
        if not full and hasattr(self.nm, "catalog") and self.nm.catalog():
            cat = self.nm.catalog()        # an unnamed module function: the class whose vtable holds it
            self.fn_cls = next((cat.vts[vt][0] for vt, o in cat.slots.get(entry, []) if not cat.vts[vt][1]), "")
        ins, tables, inside = self.code(entry)
        if entry not in ins:
            return None
        self.inside = inside
        blocks, succ = self.blocks(entry, ins, tables)
        self.blocks_, self.succ_, self.tables = blocks, succ, tables
        self.ins = ins
        self.sig, self.this_cls, self.uniq = sig, this_cls, uniq
        self.calls = {}
        self.setup_modules()
        self.guess_ret = self.guess_ret_regs(blocks, succ)
        live_in, dfn = self.liveness(blocks, succ)
        self.calls = {}
        self.callees = []
        self.crwords = {}
        self.defsite = {}
        self.frame = 0
        self.ret_stmt_for = {}
        self.taken = sorted({i.simm for i in ins.values() if i.mn == "addi" and i.ra == 1})
        order, seen = [], set()

        def dfs(b):
            stack = [(b, iter(succ[b]))]
            seen.add(b)
            while stack:
                n, it = stack[-1]
                nx = next(it, None)
                if nx is None:
                    order.append(n)
                    stack.pop()
                elif nx in blocks and nx not in seen:
                    seen.add(nx)
                    stack.append((nx, iter(succ[nx])))
        dfs(entry)
        order.reverse()
        pos = {b: k for k, b in enumerate(order)}
        preds = {b: [] for b in order}
        for b in order:
            for t in succ[b]:
                if t in preds:
                    preds[t].append(b)
        loopdefs = {}
        for b in order:
            for t in succ[b]:
                if t in pos and pos[t] <= pos[b]:
                    body = {t}
                    todo = [b]
                    while todo:
                        x = todo.pop()
                        if x in body:
                            continue
                        body.add(x)
                        todo.extend(p for p in preds[x] if pos[p] >= pos[t])
                    d = loopdefs.setdefault(t, set())
                    for x in body:
                        d |= dfn[x]
        self.stmts = {b: [] for b in order}
        self.term = {}
        out_st = {}
        hdr_vars = {}
        for b in order:
            ps = [p for p in preds[b] if p in out_st]
            if b == entry:
                st = self.entry_state()
            else:
                st = self.join(b, ps, out_st, live_in[b], loopdefs.get(b), hdr_vars,
                               any(p not in out_st for p in preds[b]))
            self.cur = b
            self.run_block(st, blocks[b], b, succ[b])
            out_st[b] = st
            for t in succ[b]:
                if t in hdr_vars and t in pos and pos[t] <= pos[b]:
                    self.assign_join(b, st, hdr_vars[t])
        self.order, self.pos = order, pos
        for b in list(order):
            for t in succ[b]:
                if isinstance(t, tuple) and t not in self.stmts:
                    self.stmts[t] = [self.ret_stmt_for.get(t, ("ret", None))]
                    self.term[t] = ([], None)
                    self.order.append(t)
                    self.pos[t] = len(self.pos)
        self.fold_compare_trees(preds)
        return True

    # -- a tree of compares of one value against constants (a compiled switch) -> one switch
    @staticmethod
    def cmp_of(cond):
        if cond and cond[0] == "cmp" and cond[1] in INV and is_c(cond[3]) and cond[2][0] in ("ret", "var", "a", "ld",
                                                                                             "slot", "ic"):
            return cond[2], cond[1], cond[3][1]
        return None

    def fold_compare_trees(self, preds):
        LO, HI = -(1 << 31), (1 << 31) - 1
        done = set()
        for b in list(self.order):
            if b in done or b not in self.term:
                continue
            succs, cond = self.term[b]
            c0 = self.cmp_of(cond) if len(succs) == 2 else None
            if not c0:
                continue
            x = c0[0]
            leaves, inner = {}, set()

            def split(op, k, lo, hi):
                if op == "==":
                    return [(k, k)], [(lo, k - 1), (k + 1, hi)]
                if op == "!=":
                    return [(lo, k - 1), (k + 1, hi)], [(k, k)]
                if op == "<":
                    return [(lo, min(hi, k - 1))], [(max(lo, k), hi)]
                if op == "<=":
                    return [(lo, min(hi, k))], [(max(lo, k + 1), hi)]
                if op == ">":
                    return [(max(lo, k + 1), hi)], [(lo, min(hi, k))]
                return [(max(lo, k), hi)], [(lo, min(hi, k - 1))]

            def walk(blk, lo, hi, first=False):
                if lo > hi:
                    return
                if not first:
                    ok = blk in self.term and not self.stmts.get(blk) and len(self.term[blk][0]) == 2 and \
                        all(p in inner or p == b for p in preds.get(blk, [])) and blk not in done
                    cc = self.cmp_of(self.term[blk][1]) if ok else None
                    if not cc or cc[0] != x:
                        seen_ = set()
                        while blk in self.term and not self.stmts.get(blk) and len(self.term[blk][0]) == 1 and \
                                blk not in seen_:
                            seen_.add(blk)
                            blk = self.term[blk][0][0]
                        leaves.setdefault(blk, []).append((lo, hi))
                        return
                inner.add(blk)
                ss, cnd = self.term[blk]
                _, op, k = self.cmp_of(cnd)
                t_iv, f_iv = split(op, k, lo, hi)
                for lo2, hi2 in t_iv:
                    walk(ss[0], max(lo, lo2), min(hi, hi2))
                for lo2, hi2 in f_iv:
                    walk(ss[1], max(lo, lo2), min(hi, hi2))
            walk(b, LO, HI, True)
            if len(inner) < 2 or len(leaves) < 2:
                continue
            inf = [t for t, ivs in leaves.items() if any(lo == LO or hi == HI for lo, hi in ivs)]
            default = inf[0] if len(inf) == 1 else None
            cases = []
            for t, ivs in sorted(leaves.items(), key=lambda kv: min(lo for lo, hi in kv[1])):
                if t == default:
                    continue
                labs = []
                for lo, hi in sorted(ivs):
                    if hi - lo < 8:
                        labs.extend(range(lo, hi + 1))
                    else:
                        labs.append(("range", lo, hi))
                cases.append((tuple(labs), t))
            if default is not None:
                cases.append((("default",), default))
            self.term[b] = ([t for _, t in cases], ("cases", x, tuple(cases)))
            for blk in inner - {b}:
                done.add(blk)
                self.order.remove(blk)
                self.pos.pop(blk, None)
            self.pos = {blk: k for k, blk in enumerate(self.order)}

    def entry_state(self):
        st = St()
        for k in range(32):
            st.reg["r%d" % k] = ("in", "r%d" % k)
            st.reg["f%d" % k] = ("in", "f%d" % k)
        st.reg["r1"] = ("sp", 0)
        if self.sda[0]:
            st.reg["r2"] = ("addr", self.sda[0])
        if self.sda[1]:
            st.reg["r13"] = ("addr", self.sda[1])
        gi, fi = 3, 1
        for nmn, isf in self.param_names():
            if isf and fi <= 8:
                st.reg["f%d" % fi] = ("a", nmn)
                fi += 1
            elif not isf and gi <= 10:
                st.reg["r%d" % gi] = ("a", nmn)
                gi += 1
        for k in range(gi, 11):
            st.reg["r%d" % k] = ("a", "a%d" % (k - 3))
        for k in range(fi, 9):
            st.reg["f%d" % k] = ("a", "af%d" % k)
        return st

    def param_names(self):
        out = []
        self.param_cls = {"ma": "soModuleAccesser"}
        if self.this_cls is not None:
            out.append(("this", False))
        if self.uniq or self.ma_arg:
            if self.ma_arg and not out:
                out.append(("this", False))
            out.append(("ma", False))
            if self.uniq == "exitStatus":
                out.append(("next", False))        # the status being changed to
            return out
        if self.sig:
            ret, params, virt, stat = self.sig
            if stat and out:
                out = []
            if STRUCT_RET.match(ret.strip()):
                out.insert(0, ("ret_ptr", False))
            for k, p in enumerate(params):
                ty = p.split("=")[0].strip()
                words = ty.replace("*", " * ").replace("&", " & ").split()
                nmn = words[-1] if len(words) > 1 and re.fullmatch(r"[a-z]\w*", words[-1]) and words[-1] not in (
                    "int", "float", "u32", "bool", "s32", "char", "double", "u8", "u16", "s16", "s8") \
                    else "a%d" % (len(out))
                if "soModuleAccesser" in ty:
                    nmn = "ma"
                isf = any(w in PRIM_F for w in words) and "*" not in ty and "&" not in ty
                pc = ptr_class(ty)
                if pc and nmn not in self.param_cls:
                    self.param_cls[nmn] = pc
                out.append((nmn, isf))
        return out

    def join(self, b, ps, out_st, live, ldefs, hdr_vars, has_back):
        if not ps:
            return self.entry_state()
        st = out_st[ps[0]].copy()
        keys = set()
        for p in ps:
            keys |= set(out_st[p].reg)
        joinv = {}
        for k in keys:
            vals = [out_st[p].reg.get(k, CLOB) for p in ps]
            loopvar = has_back and ldefs is not None and k in ldefs and k in live
            if not loopvar and all(v == vals[0] for v in vals):
                st.reg[k] = vals[0]
                continue
            if k in live and (loopvar or all(v != CLOB for v in vals)) and k[0] in "rf" and k != "r1":
                nmv = ("var", k)
                st.reg[k] = nmv
                joinv[k] = nmv
            else:
                st.reg[k] = CLOB
        skeys = set()
        for p in ps:
            skeys |= set(out_st[p].slot)
        for k in skeys:
            vals = [out_st[p].slot.get(k) for p in ps]
            if all(v == vals[0] for v in vals) and not has_back:
                st.slot[k] = vals[0]
            elif not has_back and not any(v is not None and self.saved(v[0]) for v in vals):
                # a local that differs (or is set on some paths only): a variable, assigned where it is set
                nmv = ("var", self.slot_name(k))
                st.slot[k] = (nmv, next(v for v in vals if v is not None)[1])
                joinv[("slot", k)] = nmv
            else:
                st.slot.pop(k, None)
        for k in set(st.crf):
            if not all(out_st[p].crf.get(k) == st.crf[k] for p in ps):
                st.crf.pop(k)
        for k in set(st.crb):
            if not all(out_st[p].crb.get(k) == st.crb[k] for p in ps):
                st.crb.pop(k)
        st.fresh = set().union(*(out_st[p].fresh for p in ps))
        for p in ps:
            self.assign_join(p, out_st[p], joinv)
        if has_back:
            hdr_vars[b] = joinv
        return st

    def slot_name(self, k):
        o = k + self.frame
        return "sp%x" % o if o >= 0 else "spm%x" % -o

    def assign_join(self, p, pst, joinv):
        sets = []
        for k, var in sorted(joinv.items(), key=lambda kv: str(kv[0])):
            if isinstance(k, tuple):
                v = pst.slot.get(k[1])
                v = v[0] if v else CLOB
            else:
                v = pst.reg.get(k, CLOB)
            if v != var and v != CLOB:
                sets.append(("set", var[1], v))
        if not sets:
            return
        self.stmts[p].extend(sets)
        if p in self.term:
            succs, cond = self.term[p]
            if cond is not None and not (isinstance(cond, tuple) and cond[0] == "switch"):
                for s in sets:
                    if s[2][0] in ("bin", "un") and contains(cond, s[2]):
                        cond = subst(cond, s[2], ("var", s[1]))
                self.term[p] = (succs, cond)

    # -- one block, symbolically
    def R(self, st, n):
        return st.reg.get("r%d" % n, CLOB)

    def R0(self, st, n):
        return C(0) if n == 0 else st.reg.get("r%d" % n, CLOB)

    def F(self, st, n):
        return st.reg.get("f%d" % n, CLOB)

    def setr(self, st, n, v):
        st.reg["r%d" % n] = v
        if 3 <= n <= 10:
            st.fresh.add("r%d" % n)
        self.note_def(v)

    def setf(self, st, n, v):
        st.reg["f%d" % n] = v
        if 1 <= n <= 8:
            st.fresh.add("f%d" % n)
        self.note_def(v)

    def note_def(self, v):
        """Where a computed value first exists (a long expression used twice is named there)."""
        if v[0] in CSE_KINDS:
            site = (self.cur, len(self.stmts[self.cur]))
            ds = self.defsite.setdefault(v, [])
            if site not in ds:
                ds.append(site)

    def stmt(self, s):
        self.stmts[self.cur].append(s)

    def run_block(self, st, body, b, succs):
        for i in body:
            if i.mn in ("b", "bc", "bclr", "bcctr"):
                break
            self.exec(st, i)
        last = body[-1]
        mn = last.mn
        nx = last.a + 4
        if mn == "b":
            if succs:
                self.term[b] = (succs, None)
            else:
                k = self.call_direct(st, last.target, last.a)
                self.stmt(("ret", ("ret", k) if k is not None and self.calls[k].nargs_known == "val" and
                           (self.ret_regs() or not (self.sig or self.uniq)) else None))
                self.term[b] = ([], None)
        elif mn == "bc":
            c = self.branch_cond(st, last)
            if len(succs) == 2:
                self.term[b] = (succs, not_(c))      # [fallthrough, taken]
            else:
                self.term[b] = (succs, None)
        elif mn == "bclr":
            if last.bo & 0x14 == 0x14:
                self.stmt(self.ret_stmt(st))
                self.term[b] = ([], None)
            else:
                c = self.branch_cond(st, last)
                self.ret_stmt_for[("ret", last.a)] = self.ret_stmt(st)
                self.term[b] = (succs, not_(c)) if len(succs) == 2 else (succs, c)
        elif mn == "bcctr":
            if last.a in self.tables:
                idx = self.find_index(st.reg.get("ctr", CLOB))
                self.term[b] = (succs, ("switch", idx, tuple(self.tables[last.a])))
            else:
                k = self.call_ctr(st, last.a)
                self.stmt(("ret", ("ret", k) if k is not None and self.calls[k].nargs_known == "val" and
                           (self.ret_regs() or not (self.sig or self.uniq)) else None))
                self.term[b] = ([], None)
        else:
            self.term[b] = (succs, None)

    def find_index(self, v, d=0):
        if d > 12 or not isinstance(v, tuple):
            return ("unk", "?")
        if v[0] == "bin" and v[1] == "<<" and v[3] == C(2):
            return v[2]
        for x in v:
            if isinstance(x, tuple):
                y = self.find_index(x, d + 1)
                if y != ("unk", "?"):
                    return y
        return ("unk", "?")

    def crbit(self, st, bit):
        if bit in st.crb:
            return st.crb[bit]
        f = st.crf.get(bit >> 2)
        if f is None:
            return ("unk", "cr%d.%s" % (bit >> 2, "lt gt eq so".split()[bit & 3]))
        kind, a, b = f[1], f[2], f[3]
        w = bit & 3
        if w == 3:
            return ("unk", "unordered") if kind == "f" else C(0)
        op = ("<", ">", "==")[w]
        if is_c(a) and not is_c(b):
            a, b, op = b, a, {"<": ">", ">": "<", "==": "=="}[op]
        return ("cmp", op, a, b)

    def branch_cond(self, st, i):
        bo, bi = i.bo, i.bi
        c = None
        if not bo & 4:
            c = ("unk", "--ctr") if not bo & 2 else ("not", ("unk", "--ctr"))
        if not bo & 0x10:
            x = self.crbit(st, bi)
            if not bo & 8:
                x = not_(x)
            c = x if c is None else and_(c, x)
        return c if c is not None else C(1)

    def set_cr(self, st, field, kind, a, b):
        st.crf[field] = ("cmp3", kind, a, b)
        for k in range(4 * field, 4 * field + 4):
            st.crb.pop(k, None)

    def ret_stmt(self, st):
        if self.uniq:
            m = self.uniq
            if m in ("checkDamage", "onChangeLr", "checkTransitionPrecede"):
                return ("ret", self.R(st, 3))
            return ("ret", None)
        if self.sig:
            ret = self.sig[0].strip()
            if ret == "void" or STRUCT_RET.match(ret):
                return ("ret", None)
            if ret in PRIM_F:
                return ("ret", self.F(st, 1))
            return ("ret", self.R(st, 3))
        if "r3" in self.guess_ret and self.R(st, 3) not in (CLOB,) and self.R(st, 3)[0] != "in":
            return ("ret", self.R(st, 3))
        if "f1" in self.guess_ret and self.F(st, 1) != CLOB and self.F(st, 1)[0] != "in":
            return ("ret", self.F(st, 1))
        return ("ret", None)

    def rlw(self, st, x, sh, mb, me):
        if mb <= me:
            mask = ((MASK >> mb) & (MASK << (31 - me))) & MASK
        else:
            mask = ((MASK >> mb) | (MASK << (31 - me))) & MASK
        if x[0] == "crword" and mask and mask & (mask - 1) == 0:
            pos = 31 - (mask.bit_length() - 1)          # MSB-numbered position of the kept bit
            bit = (pos + sh) % 32
            crf, crb = self.crwords[x[1]]
            tmp = St()
            tmp.crf, tmp.crb = crf, crb
            c = self.crbit(tmp, bit)
            return c if mask == 1 else bin_("<<", c, C(31 - pos))
        if mb == 0 and me == 31 - sh:
            return bin_("<<", x, C(sh))
        if me == 31 and sh and mb == 32 - sh:
            return bin_(">>", x, C(mb))
        if sh == 0:
            return bin_("&", x, C(mask))
        rs = (32 - sh) % 32
        if mask <= (MASK >> rs):
            return bin_("&", bin_(">>", x, C(rs)), C(mask))
        if mask & ((1 << sh) - 1) == 0:
            return bin_("&", bin_("<<", x, C(sh)), C(mask))
        return bin_("&", ("bin", "rotl", x, C(sh)), C(mask))

    def exec(self, st, i):
        mn, f = i.mn, i.f
        m = mn.rstrip(".")
        dot = mn.endswith(".") and "fd" not in f
        R, F = self.R, self.F
        res = None
        if m in ("addi", "addis"):
            imm = i.simm << 16 if m == "addis" else i.simm
            res = add(self.R0(st, i.ra), C(imm))
            self.setr(st, i.rd, res)
            return
        if m in ("addic",):
            a = R(st, i.ra)
            res = add(a, C(i.simm))
            st.ca = ("ne0", a) if i.simm == -1 else None
            self.setr(st, i.rd, res)
        elif m == "subfic":
            a = R(st, i.ra)
            res = bin_("-", C(i.simm), a)
            st.ca = ("eq0", a) if i.simm == 0 else None
            self.setr(st, i.rd, res)
        elif m == "mulli":
            res = bin_("*", R(st, i.ra), C(i.simm))
            self.setr(st, i.rd, res)
        elif m in ("add", "addc", "addo"):
            res = add(R(st, i.ra), R(st, i.rb))
            self.setr(st, i.rd, res)
        elif m in ("subf", "subfc", "subfo"):
            res = bin_("-", R(st, i.rb), R(st, i.ra))
            self.setr(st, i.rd, res)
        elif m == "subfe":
            a, b = R(st, i.ra), R(st, i.rb)
            if st.ca and st.ca[0] == "ne0" and b == st.ca[1] and a == add(b, C(-1)):
                res = ("cmp", "!=", b, C(0))
            else:
                res = ("bin", "-c", b, a)
            self.setr(st, i.rd, res)
        elif m == "adde":
            a, b = R(st, i.ra), R(st, i.rb)
            if st.ca and st.ca[0] == "eq0" and b == st.ca[1] and a == ("un", "-", b):
                res = ("cmp", "==", b, C(0))
            else:
                res = ("bin", "+c", a, b)
            self.setr(st, i.rd, res)
        elif m == "addze":
            a = R(st, i.ra)
            if st.ca and st.ca[0] == "sra" and a == bin_(">>s", st.ca[1], C(st.ca[2])):
                res = bin_("/", st.ca[1], C(1 << st.ca[2]))
            else:
                res = ("bin", "+c", a, C(0))
            self.setr(st, i.rd, res)
        elif m in ("addme", "subfze", "subfme"):
            res = ("un", m, R(st, i.ra))
            self.setr(st, i.rd, res)
        elif m == "neg":
            a = R(st, i.ra)
            res = C(-a[1]) if is_c(a) else ("un", "-", a)
            self.setr(st, i.rd, res)
        elif m in ("mullw", "divw", "divwu", "mulhw", "mulhwu"):
            op = {"mullw": "*", "divw": "/", "divwu": "/u", "mulhw": "*hi", "mulhwu": "*hiu"}[m]
            res = bin_(op, R(st, i.ra), R(st, i.rb))
            self.setr(st, i.rd, res)
        elif m in LOG31.values():
            a, b = R(st, i.rs), R(st, i.rb)
            if m == "or" and i.rs == i.rb:
                res = a
            elif m == "nor" and i.rs == i.rb:
                res = not_(a) if a[0] in ("cmp", "not", "and", "or") else ("un", "~", a)
            elif m == "andc":
                res = bin_("&", a, ("un", "~", b))
            elif m == "orc":
                res = bin_("|", a, ("un", "~", b))
            elif m in ("nand", "eqv", "nor"):
                res = ("un", "~", bin_({"nand": "&", "eqv": "^", "nor": "|"}[m], a, b))
            else:
                op = {"and": "&", "or": "|", "xor": "^", "slw": "<<", "srw": ">>", "sraw": ">>s"}[m]
                res = bin_(op, a, b)
                if op == "|" and a[0] in ("cmp", "and", "or", "not") and b[0] in ("cmp", "and", "or", "not"):
                    res = or_(a, b)
                if op == "&" and a[0] in ("cmp", "and", "or", "not") and b[0] in ("cmp", "and", "or", "not"):
                    res = and_(a, b)
            self.setr(st, i.ra, res)
        elif mn in ("ori", "oris", "xori", "xoris", "andi.", "andis."):
            m = mn
            imm = i.uimm << 16 if m.endswith("s") or m == "andis." else i.uimm
            op = {"o": "|", "x": "^", "a": "&"}[m[0]]
            res = bin_(op, R(st, i.rs), C(imm))
            self.setr(st, i.ra, res)
            if m.startswith("and"):
                dot = True
        elif m == "srawi":
            a = R(st, i.rs)
            res = bin_(">>s", a, C(i.sh))
            st.ca = ("sra", a, i.sh)
            self.setr(st, i.ra, res)
        elif m == "rlwinm":
            res = self.rlw(st, R(st, i.rs), i.sh, i.mb, i.me)
            self.setr(st, i.ra, res)
        elif m == "rlwimi":
            if i.mb <= i.me:
                mask = ((MASK >> i.mb) & (MASK << (31 - i.me))) & MASK
            else:
                mask = ((MASK >> i.mb) | (MASK << (31 - i.me))) & MASK
            ins_ = self.rlw(st, R(st, i.rs), i.sh, i.mb, i.me)
            res = bin_("|", bin_("&", R(st, i.ra), C(~mask & MASK)), ins_)
            self.setr(st, i.ra, res)
        elif m == "rlwnm":
            res = bin_("&", ("bin", "rotl", R(st, i.rs), R(st, i.rb)), C(MASK))
            self.setr(st, i.ra, res)
        elif m == "cntlzw":
            res = ("un", "clz", R(st, i.rs))
            self.setr(st, i.ra, res)
        elif m in ("extsb", "extsh"):
            a = R(st, i.rs)
            if a[0] == "ld" and a[3] in ("b", "h"):
                res = a[:3] + (a[3] + "s",)
            elif is_c(a) or a[0] in ("cmp", "not", "and", "or"):
                res = a
            else:
                res = ("cvt", "s8" if m == "extsb" else "s16", a)
            self.setr(st, i.ra, res)
        elif m in ("cmpi", "cmpli"):
            self.set_cr(st, i.crf, "s" if m == "cmpi" else "u", R(st, i.ra), C(i.imm))
        elif m in ("cmp", "cmpl"):
            self.set_cr(st, i.crf, "s" if m == "cmp" else "u", R(st, i.ra), R(st, i.rb))
        elif m in ("fcmpu", "fcmpo", "ps_cmpu0", "ps_cmpo0", "ps_cmpu1", "ps_cmpo1"):
            self.set_cr(st, i.crf, "f", F(st, i.fa), F(st, i.fb))
        elif m in CROPS.values():
            a, b = self.crbit(st, i.ba), self.crbit(st, i.bb)
            if m == "cror":
                v = or_(a, b)
            elif m == "crnor":
                v = not_(or_(a, b)) if i.ba != i.bb else not_(a)
            elif m == "crand":
                v = and_(a, b)
            elif m == "crandc":
                v = and_(a, not_(b))
            elif m == "crorc":
                v = or_(a, not_(b))
            elif m == "crxor":
                v = C(0) if i.ba == i.bb else ("cmp", "!=", a, b)
            elif m == "creqv":
                v = C(1) if i.ba == i.bb else ("cmp", "==", a, b)
            else:
                v = not_(and_(a, b))
            st.crb[i.bd] = v
        elif m == "mcrf":
            st.crf[i.crf] = st.crf.get(i.crs)
            for k in range(4):
                if 4 * i.crs + k in st.crb:
                    st.crb[4 * i.crf + k] = st.crb[4 * i.crs + k]
                else:
                    st.crb.pop(4 * i.crf + k, None)
        elif "kind" in f:
            self.mem(st, i)
            return
        elif m in ("lmw", "stmw"):
            base = add(self.R0(st, i.ra), C(i.d))
            for k in range(i.rt, 32):
                ea = add(base, C(4 * (k - i.rt)))
                if ea[0] == "sp":
                    if m == "stmw":
                        st.slot[ea[1]] = (R(st, k), "w")
                    else:
                        s = st.slot.get(ea[1])
                        st.reg["r%d" % k] = s[0] if s else ("slot", ea[1])
                elif m == "lmw":
                    st.reg["r%d" % k] = CLOB
            return
        elif m.startswith(("mf", "mt")) and "spr" in f:
            spr = SPRS.get(i.spr)
            if m.startswith("mf"):
                st.reg["r%d" % i.rt] = st.reg.get(spr, ("in", spr)) if spr in ("lr", "ctr") else CLOB
            elif spr in ("lr", "ctr"):
                st.reg[spr] = R(st, i.rt)
            return
        elif m == "mfcr":
            k = len(self.crwords)
            self.crwords[k] = (dict(st.crf), dict(st.crb))
            st.reg["r%d" % i.rt] = ("crword", k)
            return
        elif m == "mtcrf":
            for k in range(8):
                if i.crm & (0x80 >> k):
                    st.crf.pop(k, None)
            return
        elif "fd" in f:
            self.fexec(st, i, m)
            return
        elif mn in ("bl", "bcl"):
            self.call_direct(st, i.target, i.a)
            return
        elif mn == "bcctrl":
            self.call_ctr(st, i.a)
            return
        elif mn == "bclrl":
            self.stmt(("unk", "bclrl", i.a))
            return
        elif m in ("sync", "isync", "eieio", "dcbf", "dcbst", "dcbt", "dcbtst", "dcbi", "dcbz", "icbi", "sc", "tw",
                   "twi", "nop", "mtmsr", "mtsr", "mtsrin"):
            return
        elif m in ("mfmsr", "mftb", "mfsr", "mfsrin", "lwarx"):
            st.reg["r%d" % i.rt] = ("unk", m)
            return
        else:
            self.stmt(("unk", mn, i.a))
            return
        if dot and res is not None:
            self.set_cr(st, 0, "s", res, C(0))

    def fexec(self, st, i, m):
        F = self.F
        a, b, c = F(st, i.f.get("fa", 0)), F(st, i.fb), F(st, i.f.get("fc", 0))
        for k in ("fa", "fb", "fc"):
            if k in i.f:
                st.fresh.discard("f%d" % i.f[k])
        base = m[3:] if m.startswith("ps_") else m.rstrip("s") if m not in ("fabs", "fres") else m
        if m.startswith("ps_"):
            base = m[3:]
        if base in ("fadd", "add"):
            v = ("bin", "+", a, b)
        elif base in ("fsub", "sub"):
            if a[0] == "i2fraw":
                v = ("cvt", "f", a[1])
            else:
                v = ("bin", "-", a, b)
        elif base in ("fmul", "mul"):
            v = ("bin", "*", a, c)
        elif base in ("fdiv", "div"):
            v = ("bin", "/", a, b)
        elif base in ("fmadd", "madd"):
            v = ("bin", "+", ("bin", "*", a, c), b)
        elif base in ("fmsub", "msub"):
            v = ("bin", "-", ("bin", "*", a, c), b)
        elif base in ("fnmadd", "nmadd"):
            v = ("un", "-", ("bin", "+", ("bin", "*", a, c), b))
        elif base in ("fnmsub", "nmsub"):
            v = ("bin", "-", b, ("bin", "*", a, c))
        elif base in ("fres", "res"):
            v = ("bin", "/", ("f", 1.0), b)
        elif base in ("frsqrte", "rsqrte"):
            v = ("un", "rsqrt", b)
        elif base in ("fsel", "sel"):
            v = ("sel", a, c, b)
        elif base in ("fmr", "mr", "frsp"):
            v = b
        elif base in ("fneg", "neg"):
            v = ("f", -b[1]) if b[0] == "f" else ("un", "-", b)
        elif base in ("fabs", "abs"):
            v = ("un", "abs", b)
        elif base in ("fnabs", "nabs"):
            v = ("un", "-", ("un", "abs", b))
        elif base in ("fctiw", "fctiwz"):
            v = ("cvt", "i", b)
        elif base in ("sum0", "sum1"):
            v = ("un", base, ("struct", ((0, a, "f"), (4, b, "f"), (8, c, "f"))))
        elif base in ("muls0", "muls1"):
            v = ("bin", "*", a, ("lane", c, int(base[-1])))
        elif base in ("madds0", "madds1"):
            v = ("bin", "+", ("bin", "*", a, ("lane", c, int(base[-1]))), b)
        elif base.startswith("merge"):
            v = ("merge", base[5:], a, b)
        else:
            v = ("unk", m)
        self.setf(st, i.fd, v)

    # -- memory
    def mem(self, st, i):
        kind = i.kind
        if "rb" in i.f:
            base, d = add(self.R0(st, i.ra), self.R(st, i.rb)), 0
        else:
            base, d = self.R0(st, i.ra), i.d
        ea = add(base, C(d))
        if i.mn == "stwu" and i.ra == 1 and not self.frame and ea[0] == "sp":
            self.frame = -ea[1]
        if i.st:
            if kind in ("f", "d", "ps", "i"):
                val = self.F(st, i.rt)
                st.fresh.discard("f%d" % i.rt)
            else:
                val = self.R(st, i.rt)
            self.store(st, ea, kind, val, i.a)
        else:
            v = self.load(st, ea, kind)
            if kind in ("f", "d", "ps"):
                if i.mn.startswith("psq") and i.pw:
                    kind = "f"
                self.setf(st, i.rt, v)
            else:
                self.setr(st, i.rt, v)
        if i.upd and i.ra:
            st.reg["r%d" % i.ra] = ea

    def store(self, st, ea, kind, val, site):
        if ea[0] == "sp":
            st.slot[ea[1]] = (val, kind)
            if kind == "d":
                st.slot.pop(ea[1] + 4, None)
            return
        self.stmt(("store", self.place(ea, kind), val, site))

    def place(self, ea, kind):
        if ea[0] in ("c", "addr"):
            return ("g", ea[1] & MASK, kind)
        if ea[0] == "bin" and ea[1] in ("+", "-") and is_c(ea[3]):
            off = ea[3][1] if ea[1] == "+" else -ea[3][1]
            return ("ld", ea[2], off, kind)
        return ("ld", ea, 0, kind)

    def load(self, st, ea, kind):
        if ea[0] == "sp":
            o = ea[1]
            s = st.slot.get(o)
            if kind == "d" and s and is_c(s[0]) and s[0][1] & MASK == 0x43300000:
                lo = st.slot.get(o + 4)
                if lo:
                    x = lo[0]
                    if x[0] == "bin" and x[1] == "^" and x[3] == C(0x80000000):
                        x = x[2]
                    return ("i2fraw", x)
            if s is None and kind == "w":
                p = st.slot.get(o - 4)
                if p and p[1] == "d" and p[0][0] == "cvt":
                    return p[0]
            if s is not None:
                return s[0]
            return ("slot", o)
        if ea[0] in ("c", "addr"):
            A = ea[1] & MASK
            # a float at a fixed address in initialised data (a REL's .rodata/.data, the DOL's .sdata2/.sdata or
            # data) is a literal: its value. Named globals and .bss stay loads.
            if kind in ("f", "d") and self.img.is_static(A) and A not in self.nm.globals:
                if kind == "f":
                    return ("f", f32_of(self.img.w32(A) or 0))
                b = self.img.read(A, 8)
                return ("f", struct.unpack(">d", b)[0]) if b else ("g", A, kind)
            reg = self.img.region(A)
            if reg and reg[1] in (".rodata", ".sdata2") and kind == "w":
                return C(self.img.w32(A) or 0)
            return ("g", A, kind)
        return self.place(ea, kind)

    # -- calls
    def new_call(self, **kw):
        self.ncall += 1
        k = self.ncall
        self.calls[k] = Call(k, **kw)
        return k

    def clobber(self, st):
        for x in VOLATILE:
            st.reg[x] = CLOB
        st.crf = {k: v for k, v in st.crf.items() if k in (2, 3, 4)}
        st.crb = {k: v for k, v in st.crb.items() if k >> 2 in (2, 3, 4)}
        st.fresh = set()
        st.ca = None

    def take_args(self, st, sig, member, struct_ret):
        """(receiver, args, struct pointer, return kind) from a declaration, else from the written registers."""
        gi, fi = 3, 1
        sptr = None
        self.sret_size = None
        if sig and STRUCT_RET.match(sig[0].strip()):
            struct_ret = True
            self.sret_size = struct_size(sig[0])
        if struct_ret:
            sptr = self.R(st, 3)
            gi = 4
        recv = None
        if member:
            recv = self.R(st, gi)
            gi += 1
        if sig:
            args = []
            self.ptypes = list(sig[1])
            for p in sig[1]:
                ty = p.split("=")[0]
                words = ty.replace("*", " * ").replace("&", " & ").split()
                if any(w in PRIM_F for w in words) and "*" not in ty and "&" not in ty:
                    args.append(self.F(st, fi) if fi <= 8 else CLOB)
                    fi += 1
                else:
                    args.append(self.R(st, gi) if gi <= 10 else CLOB)
                    gi += 1
            ret = sig[0].strip()
            rk = "void" if ret == "void" or struct_ret else "f" if ret in PRIM_F else "pair" if PAIR_RET.match(ret) \
                else "r"
            return recv, args, sptr, rk
        self.ptypes = []
        hi = max([int(x[1:]) for x in st.fresh if x[0] == "r" and not self.addr_hi(self.R(st, int(x[1:])))] + [0])
        hf = max([int(x[1:]) for x in st.fresh if x[0] == "f"] + [0])
        args = [self.R(st, k) for k in range(gi, hi + 1)]
        while args and self.addr_hi(args[0]) and not member:
            args.pop(0)                     # a lis'd base left in r3 by a constant load, not an argument
        args += [self.F(st, k) for k in range(1, hf + 1)]
        while args and args[-1] == CLOB:
            args.pop()
        return recv, args, sptr, "?"

    def finish_call(self, st, k, sptr, rk):
        c = self.calls[k]
        # stack structs passed by address: their words at the call; afterwards the callee may have written them
        new = []
        # the call's other stack addresses bound each struct (two locals passed side by side)
        bounds = [v[1] for v in list(c.args) + [c.recv, sptr] if v is not None and v[0] == "sp"]
        for j, v in enumerate(c.args):
            if v[0] == "sp" and v[1] < 0:
                ty = self.ptypes[j] if j < len(self.ptypes) else ""
                if not ty and re.fullmatch(r"Vec[234]f", c.cls or ""):
                    ty = c.cls + "*"                # Vec2f::angle(const Vec2f*): its own kind
                m = re.search(r"Vec([234])f\s*[\*&]", ty)
                new.append(self.stack_struct(st, v[1], 4 * int(m.group(1)) if m else None, bounds))
            else:
                new.append(v)
        c.args = new
        if c.recv is not None and c.recv[0] == "sp" and c.recv[1] < 0:
            c.recv = self.stack_struct(st, c.recv[1], None, bounds)
        ssize = getattr(self, "sret_size", None)
        for j, v in enumerate(list(c.args) + ([sptr] if sptr else [])):
            if v and v[0] in ("sp", "struct_at"):
                o = v[1] if v[0] == "sp" else v[2]
                self.regions.add(o)
                # what the callee may write: the returned struct's size, else up to the next address-taken local
                size = ssize if j == len(c.args) and ssize else None
                if size is None and j < len(self.ptypes):
                    size = struct_size(self.ptypes[j])
                end = min([t - self.frame for t in self.taken if t - self.frame > o] + [o + 0x40])
                if size:
                    end = o + size
                for kk in [x for x in st.slot if o <= x < end and not self.saved(st.slot[x][0])]:
                    st.slot.pop(kk)
        self.clobber(st)
        if sptr is not None and sptr[0] == "sp":
            for off in range(0, ssize or 16, 4):
                st.slot[sptr[1] + off] = (("field", ("ret", k), off), "w")
        if rk == "pair":
            st.reg["r3"] = ("field", ("ret", k), 0)
            st.reg["r4"] = ("field", ("ret", k), 4)
        if rk in ("r", "?"):
            st.reg["r3"] = ("ret", k)
        if rk in ("f", "?"):
            st.reg["f1"] = ("ret", k)
        c.nargs_known = "val" if rk in ("r", "f", "pair") else rk
        self.stmt(("call", k))

    @staticmethod
    def saved(v):
        return v[0] == "in"

    @staticmethod
    def addr_hi(v):
        return v[0] == "c" and v[1] & 0xFFFF == 0 and 0x80000000 <= v[1] & MASK < 0x94000000

    def stack_struct(self, st, o, size=None, bounds=()):
        items = []
        nxt = min([t - self.frame for t in self.taken if t - self.frame > o] + [o + (size or 0x40)] +
                  [b for b in bounds if b > o])
        at = o
        for k in sorted(x for x in st.slot if o <= x < nxt):
            v, kind = st.slot[k]
            if self.saved(v) or k > at:
                break                       # a gap ends the struct (what follows is other locals)
            items.append((k - o, v, kind))
            at = k + (8 if kind == "d" else 2 if kind in ("h", "hs") else 1 if kind in ("b", "bs") else 4)
            if kind not in ("h", "hs", "b", "bs"):
                at = (at + 3) & ~3
        if not items:
            return ("sp", o)
        return ("struct_at", tuple(items), o)

    def call_direct(self, st, target, site):
        nm = self.nm
        full = nm.sym(target)
        cls, meth = (nm.split(target) if hasattr(nm, "split") else split_name(full)) if full else ("", None)
        label = nm.fn_label(target)
        if label.startswith(("_savegpr", "_restgpr", "_savefpr", "_restfpr", "__save", "__restore")):
            return None
        if meth and re.match(r"get(Constant|Variable|Value)(Float|Int|Indefinite)(Kirby)?$", meth) and \
                cls in ("soValueAccesser", "ftValueAccesser", "soModuleAccesser", "wnValueAccesser"):
            what = self.R(st, 4)
            kind = "IC" if "Constant" in meth else "VAR" if "Variable" in meth else "VAL"
            self.clobber(st)
            v = ("ic", kind, what, "f" if "Float" in meth else "i")
            st.reg["r3"] = v
            st.reg["f1"] = v
            return None
        if label == "__dynamic_cast":
            obj, dst = self.R(st, 3), self.R(st, 6)
            dname = self.rtti_name(dst) or "?"
            self.clobber(st)
            k = self.new_call(label="cast<%s>" % dname, cls=None, meth="cast", recv=None, args=[obj], addr=site,
                              fn=None, pure=True, mod=None, special=dname)
            self.stmt(("call", k))
            st.reg["r3"] = ("dyn", dname, ("ret", k))
            return k
        if label in ("__cvt_fp2unsigned", "__cvt_dbl_usll", "__cvt_fp2signed"):
            v = ("cvt", "u", self.F(st, 1))
            self.clobber(st)
            st.reg["r3"] = v
            return None
        mg = re.fullmatch(r"get(\w+)Module", meth or "")
        if mg and mg.group(1) in MODULE_GETTER and cls in ("soModuleAccesser", "soExternalValueAccesser",
                                                           "ftExternalValueAccesser"):
            # a module getter: the module itself, as if read from the enumeration (Kinetic.x(), X->Kinetic.x())
            arg = self.R(st, 3)
            ma = arg if cls == "soModuleAccesser" else ("ld", arg, SO_MA, "w")
            self.clobber(st)
            st.reg["r3"] = ("ld", ("ld", ma, MA_ENUM, "w"), 4 * MODULE_GETTER[mg.group(1)], "w")
            return None
        sig = None
        if cls and meth:
            sig = nm.sig(cls, meth.split("@")[-1])
        elif label in MATH:
            sig = MATH[label]
        member = bool(cls) and not (sig and sig[3]) and not cls.endswith(("Utility", "Util")) and \
            not re.match(r"^(mt|ut|gf|nw4r|EGG|OS|GX|VI|PAD|DVD)", cls)
        if sig is None and cls and cls.endswith(("Utility", "Util")):
            member = False
        recv, args, sptr, rk = self.take_args(st, sig, member, False)
        k = self.new_call(label=label, cls=cls, meth=meth or label, recv=recv, args=args, addr=site, fn=target,
                          pure=is_pure(meth or label), mod=None)
        self.calls[k].ret_cls = ptr_class(sig[0]) if sig else None
        self.callees.append(target)
        self.finish_call(st, k, sptr, rk)
        return k

    def rtti_name(self, v):
        if v and v[0] == "c":
            a = v[1] & MASK
            nmp = self.img.w32(a)
            if nmp and self.img.ok(nmp):
                return self.img.cstr(nmp)
        return None

    def module_of(self, obj):
        """(accessor, slot) when obj is accessor->m_enumerationStart[slot]."""
        if obj[0] == "ld" and obj[3] == "w" and obj[2] % 4 == 0 and obj[1][0] == "ld" and obj[1][2] == MA_ENUM:
            k = obj[2] // 4
            if 0 <= k < len(MODULES):
                return obj[1][1], k
        return None

    def static_class(self, obj):
        if obj[0] == "dyn" and obj[1] != "?":
            return obj[1]
        if obj == ("a", "this") and self.this_cls:
            return self.this_cls
        return None

    def vtable_of(self, obj, voff=0):
        """(vtable, module slot or None, note) of the object a virtual call goes through: a module of the live
        fighter (or weapon), the owner, a live kinetic energy, else the catalog's vtable of the value's class. note
        says when the vtable is a stand-in (a weapon's module read from the fighter)."""
        nm = self.nm
        mo = self.module_of(obj)
        if mo:
            if voff:
                o = self.mod_objs.get(mo[1])
                return (self.img.w32(o + voff) if o else None), mo, self.mod_src
            return self.mod_vts.get(mo[1]), mo, self.mod_src
        if obj == ("ld", ("a", "ma"), 8, "w"):
            oc = self.owner_cls()
            live = nm.fighter[0] if nm.fighter else None
            cat = nm.catalog() if hasattr(nm, "catalog") else None
            if oc and oc.startswith("wn"):
                live = nm.live_object(oc) if hasattr(nm, "live_object") else None
            elif live and oc and oc != "Fighter" and cat and not cat.is_a(nm.vt_class(self.img.w32(live)) or "", oc):
                live = None             # the dump's fighter is another fighter
            if live:
                return self.img.w32(live + voff), None, ""
            if oc:
                return nm.class_vtable(oc, voff), None, ""
        inner = obj[2] if obj[0] == "dyn" else obj
        if inner[0] == "ret" and inner[1] in self.calls and self.calls[inner[1]].special:
            inner = self.calls[inner[1]].args[0]          # the cast's operand
        if inner[0] == "ret" and inner[1] in self.calls:
            c = self.calls[inner[1]]
            if c.mod and c.mod[1] == 31 and c.meth == "getEnergy" and c.args and is_c(c.args[0]):
                e = nm.energy(c.args[0][1])
                if e:
                    return self.img.w32(e + voff), None, ""
        if obj == ("a", "this") and not voff:
            vt = nm.fn_vtable(self.entry)
            if vt:
                return vt, None, ""
        c = self.cls_of(obj)
        if c:
            return nm.class_vtable(c, voff), None, ""
        return None, None, ""

    def vnote(self, fn, label, src=""):
        """`soGroundModuleImpl::isTouch @807311d0` for a resolved virtual call (the class alone when the label
        already says the method)."""
        cls, meth = self.nm.split(fn) if hasattr(self.nm, "split") else ("", None)
        if cls and meth:
            t = short_cls(cls) if meth == label.split("::")[-1] else "%s::%s" % (short_cls(cls), meth)
        else:
            t = self.nm.fn_label(fn)
        return "%s @%08x%s" % (t, fn, " (%s)" % src if src else "")

    def call_ctr(self, st, site):
        ctr = st.reg.get("ctr", CLOB)
        if ctr[0] == "ld" and ctr[1][0] == "ld" and 0 <= ctr[1][2] < 0x100 and ctr[1][3] == "w":
            obj, off, voff = ctr[1][1], ctr[2], ctr[1][2]
            vt, mo, src = self.vtable_of(obj, voff)
            cls = meth = None
            fn = None
            nth = 0
            guess = False
            note = None
            nm = self.nm
            if vt:
                fn = self.img.w32(vt + off)
                if fn is not None and not (self.img.module_of(fn) or 0x80004000 <= fn < 0x80600000):
                    fn = None
            if not fn:
                static = self.cls_of(obj) or (MODULE_ABSTRACT.get(mo[1]) if mo else None)
                cat = nm.catalog() if hasattr(nm, "catalog") else None
                tg = cat.slot_targets(static, voff, off) if static and cat else {}
                if len(tg) == 1:
                    fn = next(iter(tg))
                elif tg:
                    names = {nm.split(f)[1] for f in tg} - {None}
                    if len(names) == 1:
                        meth = names.pop()
                        cls = static
                    note = "%s vt+0x%x: %d targets" % (short_cls(static), off, len(tg))
                elif static:
                    note = "%s vt+0x%x" % (short_cls(static), off)
                if not fn and not meth and voff == 0:
                    hc = self.static_class(obj)
                    if hc:
                        meth, nth = nm.header_slot(hc, off)
                        cls = hc if meth else None
                        guess = True
            if fn:
                full = nm.sym(fn)
                if full:
                    cls, meth = nm.split(fn) if hasattr(nm, "split") else split_name(full)
                    meth = meth.split("@")[-1] if meth.startswith("@") else meth
                    if vt:
                        for o2 in range(8, off, 4):
                            f2 = self.img.w32(vt + o2)
                            if f2 and nm.sym(f2) and split_name(nm.sym(f2))[1] == meth:
                                nth += 1
            sig = nm.sig(cls, meth, nth) if cls and meth else None
            recv, args, sptr, rk = self.take_args(st, sig, True, False)
            label = meth or ("vf%x@%s" % (off, nm.fn_label(fn)) if fn and self.img.module_of(fn) else "vf%x" % off)
            if guess and meth:
                label = meth = meth + "?"         # named from BrawlHeaders' declaration order, not a live vtable
            k = self.new_call(label=label, cls=cls, meth=label, recv=obj, args=args, addr=site, fn=fn,
                              pure=is_pure(label) if meth else False, mod=mo)
            c = self.calls[k]
            c.vnote = self.vnote(fn, label, src) if fn else note
            c.ret_cls = ptr_class(sig[0]) if sig else None
            if mo and mo[1] == 31 and label == "getEnergy" and args and is_c(args[0]):
                e = nm.energy(args[0][1])
                if e and not src:
                    c.ret_cls = nm.vt_class(self.img.w32(e)) or c.ret_cls
            if fn:
                self.callees.append(fn)
            self.finish_call(st, k, sptr, rk)
            return k
        recv, args, sptr, rk = self.take_args(st, None, False, False)
        k = self.new_call(label=None, cls=None, meth=None, recv=ctr, args=args, addr=site, fn=None, pure=False,
                          mod=None)
        self.finish_call(st, k, sptr, rk)
        return k


def is_pure(name):
    return bool(re.match(r"(get|is|check|calc|search|cast)", name or "")) and not name.startswith("getInstance")


# --- structuring (the dominator/postdominator region walk of tools/ultimate_lift.py) ----------------

def neg(c):
    return not_(c)


class Structurer:
    """Blocks -> a tree: ('s', stmt) | ('if', cond, then, else) | ('loop', body) | ('switch', v, cases) |
    ('break',) | ('continue',) | ('goto', block) | ('label', block)."""

    def __init__(self, lf):
        self.lf = lf
        order = lf.order
        self.entry = order[0]
        empty = {b for b in order if b != self.entry and len(lf.term[b][0]) == 1 and not lf.stmts[b]
                 and not (isinstance(lf.term[b][1], tuple) and lf.term[b][1] and lf.term[b][1][0] in ("switch",
                                                                                                    "cases"))}

        def fwd(t):
            seen = set()
            while t in empty and t not in seen:
                seen.add(t)
                t = lf.term[t][0][0]
            return t
        self.order = [b for b in order if b not in empty]
        self.pos = {b: k for k, b in enumerate(self.order)}
        self.succ = {b: [fwd(t) for t in lf.term[b][0]] for b in self.order}
        for b in self.order:
            if len(self.succ[b]) == 2 and self.succ[b][0] == self.succ[b][1]:
                self.succ[b] = self.succ[b][:1]
        self.cond = {b: lf.term[b][1] for b in self.order}
        for b in self.order:
            c = self.cond[b]
            if isinstance(c, tuple) and c and c[0] == "switch":
                self.cond[b] = ("switch", c[1], tuple(fwd(t) for t in c[2]))
                self.succ[b] = list(dict.fromkeys(self.cond[b][2]))
            elif isinstance(c, tuple) and c and c[0] == "cases":
                self.cond[b] = ("cases", c[1], tuple((labs, fwd(t)) for labs, t in c[2]))
                self.succ[b] = list(dict.fromkeys(t for _, t in self.cond[b][2]))
        self.pred = {b: [] for b in self.order}
        for b in self.order:
            for t in self.succ[b]:
                if t in self.pred:
                    self.pred[t].append(b)
        self.dom = self.dominators()
        self.ipdom = self.postdominators()
        self.headers = {}
        for b in self.order:
            for t in self.succ[b]:
                if t in self.pos and self.pos[t] <= self.pos[b] and self.dominates(t, b):
                    self.headers.setdefault(t, []).append(b)
        self.body = {h: self.loop_body(h, ls) for h, ls in self.headers.items()}
        self.follow = {h: self.loop_follow(h) for h in self.headers}
        self.done = set()
        self.labels = set()
        self.unplaced = []

    def dominators(self):
        idom = {self.entry: self.entry}
        changed = True
        while changed:
            changed = False
            for b in self.order[1:]:
                ps = [p for p in self.pred[b] if p in idom]
                if not ps:
                    continue
                new = ps[0]
                for p in ps[1:]:
                    new = self.intersect(idom, p, new, self.pos)
                if idom.get(b) != new:
                    idom[b] = new
                    changed = True
        return idom

    @staticmethod
    def intersect(idom, a, b, pos):
        while a != b:
            while pos[a] > pos[b]:
                a = idom[a]
            while pos[b] > pos[a]:
                b = idom[b]
        return a

    def dominates(self, a, b):
        while True:
            if a == b:
                return True
            nb = self.dom.get(b)
            if nb is None or nb == b:
                return False
            b = nb

    def postdominators(self):
        X = "exit"
        rsucc = {b: (self.succ[b] or [X]) for b in self.order}
        rpred = {X: [b for b in self.order if not self.succ[b]]}
        for b in self.order:
            rpred.setdefault(b, [])
        for b in self.order:
            for t in self.succ[b]:
                rpred.setdefault(t, []).append(b)
        seen, post = {X}, []
        stack = [(X, iter(rpred[X]))]
        while stack:
            n, it = stack[-1]
            nx = next(it, None)
            if nx is None:
                post.append(n)
                stack.pop()
            elif nx not in seen:
                seen.add(nx)
                stack.append((nx, iter(rpred.get(nx, []))))
        rorder = list(reversed(post))
        rpos = {b: k for k, b in enumerate(rorder)}
        ipd = {X: X}
        changed = True
        while changed:
            changed = False
            for b in rorder[1:]:
                ps = [s for s in rsucc[b] if s in ipd]
                if not ps:
                    continue
                new = ps[0]
                for p in ps[1:]:
                    new = self.intersect(ipd, p, new, rpos)
                if ipd.get(b) != new:
                    ipd[b] = new
                    changed = True
        return {b: (None if ipd.get(b) in (None, X) else ipd[b]) for b in self.order}

    def loop_body(self, h, latches):
        body = {h}
        todo = list(latches)
        while todo:
            b = todo.pop()
            if b in body:
                continue
            body.add(b)
            todo.extend(p for p in self.pred[b] if p not in body)
        return body

    def loop_follow(self, h):
        body = self.body[h]
        exits = [t for b in body for t in self.succ[b] if t not in body]
        if not exits:
            return None
        latch_exits = [t for l in self.headers[h] for t in self.succ[l] if t not in body]
        if latch_exits:
            return min(latch_exits, key=lambda t: self.pos[t])
        ip = self.ipdom.get(h)
        if ip is not None and ip not in body:
            return ip
        return min(exits, key=lambda t: self.pos[t])

    def run(self):
        out = self.region(self.entry, None, None, None)
        while True:
            todo = sorted((b for b in self.labels if b not in self.done), key=lambda b: self.pos[b])
            if not todo:
                # a block the walk never placed (nothing jumps to it in the tree): printed after, so no
                # statement is lost
                todo = [b for b in self.order if b not in self.done and self.lf.stmts.get(b)]
                if not todo:
                    break
                self.unplaced.append(todo[0])
                self.labels.add(todo[0])
            out.extend(self.region(todo[0], None, None, None))
        return out

    def region(self, cur, stop, hdr, fol, first=False):
        out = []
        while cur is not None and cur != stop:
            if hdr is not None and not first:
                if cur == hdr:
                    out.append(("continue",))
                    return out
                if cur == fol:
                    out.append(("break",))
                    return out
                if cur not in self.body[hdr] and cur not in self.done and \
                        not all(p in self.body[hdr] for p in self.pred[cur]):
                    out.append(("goto", cur))
                    self.labels.add(cur)
                    return out
            if cur in self.done:
                out.append(("goto", cur))
                self.labels.add(cur)
                return out
            if cur in self.headers and not (first and cur == hdr):
                f = self.follow[cur]
                body = self.region(cur, None, cur, f, first=True)
                out.append(("loop", body))
                if f is None:
                    return out
                cur = f
                continue
            first = False
            self.done.add(cur)
            out.append(("label", cur))
            out.extend(("s", s) for s in self.lf.stmts[cur])
            if cur not in self.succ:   # (a jump-table entry outside the lifted blocks: aiInput::update)
                out.append(("s", "?(jump to %08x not lifted)" % cur))
                return out
            live, cond = self.succ[cur], self.cond[cur]
            if not live:
                return out
            sw = isinstance(cond, tuple) and cond and cond[0] in ("switch", "cases")
            if len(live) == 1 and not sw:
                cur = live[0]
                continue
            if sw:
                join = self.ipdom.get(cur)
                if hdr is not None and join is not None and join not in self.body[hdr]:
                    join = None
                cases = []
                for t in live:
                    if cond[0] == "switch":
                        vals = [k for k, x in enumerate(cond[2]) if x == t]
                    else:
                        vals = [v for labs, x in cond[2] if x == t for v in labs]
                    cases.append((vals, self.region(t, join, hdr, fol)))
                out.append(("switch", cond[1], cases))
                cur = join
                continue
            t, f = live
            join = self.ipdom.get(cur)
            if hdr is not None and join is not None and join not in self.body[hdr]:
                join = None
            a = self.region(t, join, hdr, fol)
            b = self.region(f, join, hdr, fol)
            out.append(("if", cond, a, b))
            cur = join
        return out


def lab(b):
    return "L%x" % b if isinstance(b, int) else "Lr%x" % b[1]


def is_term(node):
    return node[0] in ("break", "continue", "goto") or (node[0] == "s" and node[1][0] == "ret")


# --- printing --------------------------------------------------------------------------------------

PREC = {"||": 20, "&&": 30, "|": 36, "^": 38, "&": 40, "cmp": 50, "<<": 60, ">>": 60, ">>s": 60, "+": 70, "-": 70,
        "*": 80, "/": 80, "/u": 80, "%": 80}
FIELD = {0: ".x", 4: ".y", 8: ".z", 12: ".w"}
KSUF = {"w": "", "h": ".h", "hs": ".hs", "b": ".b", "bs": ".sb", "f": ".f", "d": ".d", "ps": ".ps", "i": ".i",
        "wr": ".rev", "hr": ".hrev"}


class Printer:
    def __init__(self, lf, opts):
        self.lf, self.nm, self.img = lf, lf.nm, lf.img
        self.opts = opts
        self.ics = set()
        self.data = {}          # static data the function reads: addr -> (kind, stride) (stride: a table's)
        self.notes = None       # resolved virtual calls on the line being printed (collected only while emitting)
        self.noted = set()
        c = lf.this_cls or lf.fn_cls or ""
        self.ctx = "wn" if c.startswith(("wn", "Weapon")) else "ft" if lf.uniq or c.startswith(("ft", "Fighter")) \
            else None

    # -- references and inlining
    def count(self, v, refs, d=0):
        if d > 60 or not isinstance(v, tuple):
            return
        if v and v[0] == "ret":
            refs[v[1]] = refs.get(v[1], 0) + 1
            return
        for x in v:
            if isinstance(x, tuple):
                self.count(x, refs, d + 1)

    def stmt_vals(self, s):
        if s[0] == "call":
            c = self.lf.calls[s[1]]
            return list(c.args) + ([c.recv] if c.recv is not None else [])
        if s[0] == "set":
            return [s[2]]
        if s[0] == "store":
            return [s[1], s[2]]
        if s[0] == "ret":
            return [s[1]] if s[1] is not None else []
        return []

    def cse(self):
        """A long expression used twice or more gets a name (eN = ...) where it was computed."""
        lf = self.lf
        nexp = 0
        for _ in range(40):
            counts = {}

            def walk(v, d=0):
                if not isinstance(v, tuple) or d > 40 or not v:
                    return
                if v[0] == "ret":
                    return
                if v[0] in CSE_KINDS and vsize(v) >= 5:
                    counts[v] = counts.get(v, 0) + 1
                for x in v:
                    if isinstance(x, tuple):
                        walk(x, d + 1)
            for b in lf.order:
                for st_ in lf.stmts[b]:
                    for v in self.stmt_vals(st_):
                        if v and v[0] == "ret" and v[1] in lf.calls and st_[0] != "call":
                            walk(v)
                        walk(v)
                c = lf.term[b][1]
                if c is not None:
                    walk(c[1] if c[0] in ("switch", "cases") else c)
            for c in lf.calls.values():
                for a in c.args:
                    walk(a)
            cands = [v for v, n in counts.items() if n >= 2 and len(lf.defsite.get(v, ())) == 1]
            if not cands:
                break
            v = max(cands, key=vsize)
            nexp += 1
            name = "e%d" % nexp
            var = ("var", name)
            for b in lf.order:
                lf.stmts[b] = [subst(x, v, var) if x[0] != "call" else x for x in lf.stmts[b]]
                succs, c = lf.term[b]
                if c is not None:
                    lf.term[b] = (succs, subst(c, v, var))
            for c in lf.calls.values():
                c.args = [subst(a, v, var) for a in c.args]
                if c.recv is not None:
                    c.recv = subst(c.recv, v, var)
            (b, idx), = lf.defsite[v]
            lf.stmts[b].insert(idx, ("set", name, v))
            for k, sites in lf.defsite.items():         # later sites in that block move down one
                lf.defsite[k] = [(bb, i + 1) if bb == b and i > idx else (bb, i) for bb, i in sites]

    def prepare(self):
        lf = self.lf
        self.cse()
        # join variables nothing reads: their assignments go
        uses, sets = set(), {}
        for b in lf.order:
            for s in lf.stmts[b]:
                if s[0] == "set":
                    sets.setdefault(s[1], []).append(s[2])
                else:
                    for v in self.stmt_vals(s):
                        self.var_refs(v, uses)
            c = lf.term[b][1]
            if c is not None:
                self.var_refs(c, uses)
        todo = list(uses)
        while todo:
            n = todo.pop()
            for v in sets.get(n, []):
                new = set()
                self.var_refs(v, new)
                for x in new - uses:
                    uses.add(x)
                    todo.append(x)
        self.live_vars = uses
        self.slot_refs = set()

        def slots(v, d=0):
            if isinstance(v, tuple) and d < 40 and v:
                if v[0] == "slot":
                    self.slot_refs.add(v[1])
                for x in v:
                    slots(x, d + 1)
        for b in lf.order:
            for s_ in lf.stmts[b]:
                for v in self.stmt_vals(s_):
                    slots(v)
            slots(lf.term[b][1])
        for c in lf.calls.values():
            for v in c.args:
                slots(v)
        refs = {}
        for b in lf.order:
            for s in lf.stmts[b]:                   # every call's arguments count once, inlined or not
                if s[0] == "set" and s[1] not in uses:
                    continue
                for v in self.stmt_vals(s):
                    self.count(v, refs)
            c = lf.term[b][1]
            if c is not None:
                self.count(c, refs)
        self.refs = refs
        self.inl = {}
        for k, c in lf.calls.items():
            # a call whose result nothing reads has an effect (or the compiler would have dropped it): it prints
            self.inl[k] = c.pure and refs.get(k, 0) == 1
        # a non-pure call used once by the very next statement (or the block's branch) folds into it
        for b in lf.order:
            ss = lf.stmts[b]
            for j, s in enumerate(ss):
                if s[0] != "call" or self.inl.get(s[1]) or refs.get(s[1], 0) != 1:
                    continue
                nxt = [v for v in self.stmt_vals(ss[j + 1])] if j + 1 < len(ss) else \
                    ([lf.term[b][1]] if lf.term[b][1] is not None else [])
                if any(self.uses(v, s[1]) for v in nxt):
                    self.inl[s[1]] = True

    def var_refs(self, v, out, d=0):
        if d > 60 or not isinstance(v, tuple):
            return
        if v and v[0] == "var":
            out.add(v[1])
            return
        if v and v[0] == "ret":
            c = self.lf.calls.get(v[1])
            if c:
                for a in c.args + ([c.recv] if c.recv is not None else []):
                    self.var_refs(a, out, d + 1)
            return
        for x in v:
            if isinstance(x, tuple):
                self.var_refs(x, out, d + 1)

    def uses(self, v, k, d=0):
        if d > 60 or not isinstance(v, tuple):
            return False
        if v == ("ret", k):
            return True
        if v and v[0] == "ret":
            c = self.lf.calls.get(v[1])
            return bool(c and self.inl.get(v[1]) and any(self.uses(a, k, d + 1) for a in c.args))
        return any(self.uses(x, k, d + 1) for x in v if isinstance(x, tuple))

    # -- expressions
    def num(self, n):
        u = n & MASK
        if 0x80004000 <= u < 0x81800000 or 0x90000000 <= u < 0x94000000:
            return self.addr_name(u)
        if -0x1000 < n < 0x1000:
            return str(n)
        return "-0x%x" % -n if n < 0 else "0x%x" % n

    def addr_name(self, a):
        t = self.nm.addr_name(a)
        if t.startswith("0x") and self.img.region(a) and self.img.region(a)[1] not in (".text", "heap") and a & 0xFFFF:
            self.data.setdefault(a, ("ptr", None))       # an unnamed static's address: its words in # data
        return t

    def is_ma(self, x):
        return x == ("a", "ma") or (x[0] == "ld" and x[2] == SO_MA and x[1] == ("a", "this"))

    def slot_text(self, o):
        lf = self.lf
        for base in sorted(lf.regions, reverse=True):
            if base <= o < base + 0x10:
                f = o - base
                if f == 0 and not any(base < x < base + 0x10 for x in self.slot_refs):
                    return lf.slot_name(base)       # a word the callee wrote (an out parameter), not a struct
                return lf.slot_name(base) + FIELD.get(f, "[%d]" % f)
        return lf.slot_name(o)

    def ex(self, v, prec=0):
        k = v[0]
        if k == "c":
            return self.num(v[1])
        if k == "f":
            return fmt_f32(v[1])
        if k in ("a", "var"):
            return v[1]
        if k == "in":
            return v[1] + "_in"
        if k == "clob":
            return "?"
        if k == "sp":
            return "&" + self.lf.slot_name(v[1])
        if k == "slot":
            return self.slot_text(v[1])
        if k == "g":
            a = v[1]
            nmg = self.nm.globals.get(a)
            if not nmg and self.img.region(a) and self.img.region(a)[1] not in (".text", "heap"):
                self.data.setdefault(a, (v[2], None))
            return (nmg if nmg else "[0x%08x]" % a) + KSUF.get(v[2], "")
        if k == "ret":
            c = self.lf.calls.get(v[1])
            if c and self.inl.get(v[1]):
                return self.call_text(c)
            return "t%d" % v[1]
        if k == "field":
            return self.ex(v[1], 100) + FIELD.get(v[2], "[%d]" % v[2])
        if k == "ld":
            return self.ld_text(v)
        if k == "bin":
            return self.bin_text(v, prec)
        if k == "un":
            op, a = v[1], v[2]
            if op in ("-", "~", "!"):
                return self.paren(op + self.ex(a, 90), 90, prec)
            return "%s(%s)" % (op, self.ex(a))
        if k == "cmp":
            return self.cmp_text(v, prec)
        if k == "not":
            return self.paren("!" + self.ex(v[1], 90), 90, prec)
        if k in ("and", "or"):
            op = "&&" if k == "and" else "||"
            p = PREC[op]
            return self.paren("%s%s%s" % (self.ex(v[1], p), op, self.ex(v[2], p + 1)), p, prec)
        if k == "sel":
            return self.paren("%s>=0 ? %s : %s" % (self.ex(v[1], 51), self.ex(v[2], 11), self.ex(v[3], 11)), 10, prec)
        if k == "cvt":
            ty = {"f": "float", "i": "int", "u": "u32"}.get(v[1], v[1])
            return self.paren("(%s)%s" % (ty, self.ex(v[2], 90)), 90, prec)
        if k == "i2fraw":
            return self.paren("(float)%s" % self.ex(v[1], 90), 90, prec)
        if k == "dyn":
            return self.ex(v[2], prec) if v[2][0] == "ret" else "cast<%s>(%s)" % (v[1], self.ex(v[2]))
        if k == "ic":
            what = v[2]
            if is_c(what):
                if v[1] == "IC":
                    self.ics.add(what[1])
                    return "IC[%d]" % what[1]
                wn = self.nm.work_name(what[1] & MASK, self.ctx)
                return "%s[%s]" % (v[1], wn or self.ex(what))
            return "%s[%s]" % (v[1], self.ex(what))
        if k == "struct_at":
            return self.struct_text(v[1])
        if k == "struct":
            return "{" + ",".join(self.ex(x[1]) for x in v[1]) + "}"
        if k == "crword":
            return "cr"
        if k == "lane":
            return self.ex(v[1], 100) + (".x", ".y")[v[2]]
        if k == "merge":
            return "merge%s(%s,%s)" % (v[1], self.ex(v[2]), self.ex(v[3]))
        if k == "unk":
            return "?(%s)" % v[1]
        return "?%r" % (v,)

    @staticmethod
    def paren(s, p, prec):
        return "(%s)" % s if p < prec else s

    def struct_text(self, items, motion=False):
        rets = {v[1] for _, v, _ in items if v[0] == "field" and v[1][0] == "ret"}
        if len(items) >= 2 and len(rets) == 1 and all(v[0] == "field" and v[2] == off for off, v, _ in items):
            return "&" + self.ex(rets.pop(), 100)       # a call's returned struct, passed on whole
        out = []
        at = 0
        for off, val, kind in items:
            while at < off:
                out.append("_")
                at += 4
            t = self.ex(val)
            if motion and off == 0 and is_c(val):
                t = self.motion_label(val[1])
            out.append(t)
            at = off + (8 if kind == "d" else 2 if kind in ("h", "hs") else 1 if kind in ("b", "bs") else 4)
            at = (at + 3) & ~3 if kind not in ("h", "hs", "b", "bs") else at
        return "&{" + ",".join(out) + "}"

    def ld_text(self, v):
        _, b, off, kind = v
        mo = self.lf.module_of(v)
        if mo:
            X, k = mo
            return MODULES[k] if self.is_ma(X) else "%s->%s" % (self.ex(X, 100), MODULES[k])
        if off == MA_ENUM and kind == "w":
            return self.ex(b, 100) + ".mods"
        if b == ("a", "ma") and off == 8 and kind == "w":
            return "owner"
        if off == SO_MA and kind == "w" and b[0] in ("a", "dyn"):
            return self.ex(b, 100) + ".ma"
        if b[0] == "c":
            return self.ex(("g", (b[1] + off) & MASK, kind))
        tb = self.table_access(b, off & MASK, kind)
        if tb:
            return tb
        fn_ = self.field_text(b, off, kind)
        if fn_:
            return fn_
        base = self.ex(b, 70)
        if off == 0:
            return "[%s]%s" % (base, KSUF.get(kind, ""))
        return "[%s%s0x%x]%s" % (base, "+" if off > 0 else "-", abs(off), KSUF.get(kind, ""))

    def field_text(self, b, off, kind):
        """`this->lr_reset/*+0x38*/` for a named field of a value whose class is known (structs.toml)."""
        lay = self.nm.layouts() if hasattr(self.nm, "layouts") else None
        if not lay or not lay.classes:
            return None
        cls = self.lf.cls_of(b)
        fd = lay.field(cls, off) if cls else None
        if not fd or not fd.get("name"):
            return None
        ty = fd.get("ty", "").split("|")[0]
        want = {"f": "f32", "d": "f64", "h": "u16", "hs": "s16", "b": "u8", "bs": "s8"}.get(kind)
        suf = "" if (want == ty or (kind == "w" and ty not in ("f32", "f64", "u16", "s16", "u8", "s8"))) else \
            KSUF.get(kind, "")
        return "%s->%s/*+0x%x*/%s" % (self.ex(b, 100), fd["name"], off, suf)

    def table_access(self, idx, a, kind):
        """[i*4 + 0x80b0ef80] (a static table indexed by a value) -> tbl_80b0ef80[i], its words in # data."""
        reg = self.img.region(a)
        if not reg or reg[1] in (".text", "heap") or a in self.nm.globals or is_c(idx):
            return None
        stride, i = 1, idx
        if idx[0] == "bin" and idx[1] == "<<" and is_c(idx[3]) and 0 < idx[3][1] < 8:
            stride, i = 1 << idx[3][1], idx[2]
        elif idx[0] == "bin" and idx[1] == "*" and is_c(idx[3]) and 0 < idx[3][1] < 0x1000:
            stride, i = idx[3][1], idx[2]
        old = self.data.get(a)
        if not old or old[1] is None or old[1] < stride:
            self.data[a] = (kind, stride)
        return "tbl_%08x[%s]%s" % (a, self.ex(i), KSUF.get(kind, ""))

    def data_lines(self):
        """# data lines: each static word or table the function reads, from the dump."""
        out = []
        for a in sorted(self.data)[:24]:
            kind, stride = self.data[a]
            reg = self.img.region(a)
            where = ("m%d %s" % reg if reg[0] is not None else reg[1]) if reg else "?"
            if stride:                                  # a table: 8 elements
                ek = {"f": "f", "d": "d", "h": "h", "hs": "hs", "b": "b", "bs": "bs"}.get(kind, "auto")
                vals = [self.nm.data_elem(a + n * stride, ek) for n in range(8)]
                out.append("# data tbl_%08x %s, stride %d: %s ..." % (a, where, stride, ", ".join(
                    x for x in vals if x is not None)))
            elif kind == "ptr":
                vals = [self.nm.word_text(self.img.w32(a + 4 * n) or 0) for n in range(4)]
                out.append("# data 0x%08x %s: {%s ...}" % (a, where, ",".join(vals)))
            else:
                ek = {"w": "auto"}.get(kind, kind)
                out.append("# data 0x%08x %s: %s" % (a, where, self.nm.data_elem(a, ek)))
        return out

    def bin_text(self, v, prec):
        _, op, a, b = v
        if op in ("*hi", "*hiu", "rotl", "+c", "-c"):
            fn = {"*hi": "mulhi", "*hiu": "mulhiu", "rotl": "rotl", "+c": "addc", "-c": "subc"}[op]
            return "%s(%s,%s)" % (fn, self.ex(a), self.ex(b))
        sym = {">>s": ">>", "/u": "/"}.get(op, op)
        p = PREC.get(op, 70)
        if op == "&" and is_c(b) and b[1] & MASK > 0xFFFF:
            bt = "0x%x" % (b[1] & MASK)
        else:
            bt = self.ex(b, p + 1)
        return self.paren("%s%s%s" % (self.ex(a, p), sym, bt), p, prec)

    def getter_kind(self, v):
        """What a compared value is: 'status', 'motion', 'situation', or None."""
        if v == ("a", "next"):
            return "status"
        if v[0] == "ret":
            c = self.lf.calls.get(v[1])
            if c and c.mod:
                slot, m = c.mod[1], c.meth or ""
                if slot == 28 and m in ("getStatusKind", "getPrevStatusKind"):
                    return "status"
                if slot == 2 and m == "getKind":
                    return "motion"
                if slot == 5 and m == "getKind":
                    return "situation"
                if slot == 31 and m == "getKineticType":
                    return None
        return None

    def labelled(self, kind, n):
        if kind == "status":
            return self.status_label(n)
        if kind == "motion":
            return self.motion_label(n)
        if kind == "situation":
            s = self.nm.enum("SituationKind", n)
            return "SIT_" + s.split("_", 1)[1] if s else str(n)
        return self.num(n)

    def status_label(self, n):
        s = self.nm.status_name(n) if self.ctx == "ft" else None
        return "0x%X:%s" % (n, s) if s else "0x%X" % n

    def motion_label(self, n):
        s = self.nm.motion_names.get(n)
        if not s and n < 0x112:
            s = self.nm.enum("Motion::Kind", n)
        return "0x%X:%s" % (n, s) if s else "0x%X" % n

    def cmp_text(self, v, prec):
        _, op, a, b = v
        if is_c(b) and b[1] == 0 and op in ("==", "!=") and a[0] in ("cmp", "not", "and", "or"):
            return self.ex(a if op == "!=" else not_(a), prec)
        if is_c(b) and b[1] == 0 and op in ("==", "!=") and a[0] == "ret":
            c = self.lf.calls.get(a[1])
            if c and c.meth and re.match(r"(is|check)", c.meth):
                return self.paren(("" if op == "!=" else "!") + self.ex(a, 90), 90, prec)
        kind = self.getter_kind(a)
        bt = self.labelled(kind, b[1]) if kind and is_c(b) else self.ex(b, 51)
        return self.paren("%s%s%s" % (self.ex(a, 51), op, bt), 50, prec)

    # -- calls
    def arg_texts(self, c):
        args = [a for a in c.args if not self.is_ma(a)]
        meth = c.meth or ""
        slot = c.mod[1] if c.mod else None
        out = []
        for j, a in enumerate(args):
            t = None
            if is_c(a):
                n = a[1]
                if slot == 28 and j == 0 and "Status" in meth and "change" in meth:
                    t = self.status_label(n)
                elif (slot == 31 and j == 0 and meth in ("getEnergy", "isContain", "eraseEnergy")) or \
                        (c.cls and "Kinetic" in c.cls and "Utility" in c.cls and j == 0):
                    e = self.nm.enum("Energy::Id", n)
                    t = "KE_" + e.split("_", 1)[1] if e else None
                elif slot in (28, 29) and "TermGroup" in meth:
                    g = self.nm.enum("TermGroupId", n)
                    t = g.replace("Group_", "G_") if g else None
                elif slot in (28, 29) and 10000 <= n < 10400:
                    g = self.nm.enum("TermId", n)
                    t = g if g else None
                elif slot == 2 and j == 0 and "Motion" in meth:
                    t = self.motion_label(n)
            elif a[0] == "struct_at" and slot == 2 and "Motion" in meth:
                t = self.struct_text(a[1], motion=True)
            out.append(t if t is not None else self.ex(a))
        return out

    def work_text(self, c):
        m = c.meth or ""
        a = c.args

        def wn(v):
            if is_c(v):
                s = self.nm.work_name(v[1] & MASK, self.ctx)
                if s:
                    return s
            return "work[%s]" % self.ex(v)
        try:
            if m in ("getInt", "getFloat", "isFlag"):
                return wn(a[0])
            if m in ("setInt", "setFloat", "setFlag"):
                return "%s = %s" % (wn(a[1]), self.ex(a[0]))
            if m == "onFlag":
                return "%s = 1" % wn(a[0])
            if m == "offFlag":
                return "%s = 0" % wn(a[0])
            if m in ("incInt", "decInt"):
                return "%s%s" % (wn(a[0]), "++" if m == "incInt" else "--")
            if m in ("addInt", "addFloat", "subInt", "subFloat"):
                return "%s %s= %s" % (wn(a[1]), "+" if m.startswith("add") else "-", self.ex(a[0]))
            if m in ("turnOffFlag", "clearAll"):
                return "%s(%s)" % (m, wn(a[0]))
            if m == "countDownInt":
                return "countDown(%s,%s)" % (wn(a[0]), self.ex(a[1]))
            if m in ("rndInt", "rndFloat"):
                return "%s = rnd(%s,%s)" % (wn(a[2]), self.ex(a[0]), self.ex(a[1]))
        except IndexError:
            pass
        return None

    def call_text(self, c):
        if c.vnote and self.notes is not None and c.vnote not in self.noted and not (
                c.mod and c.mod[1] == 25 and self.work_text(c)):
            self.noted.add(c.vnote)
            self.notes.append(c.vnote)
        args = self.arg_texts(c)
        if c.mod:
            X, k = c.mod
            if k == 25:
                w = self.work_text(c)
                if w:
                    return w if self.is_ma(X) else "%s->%s" % (self.ex(X, 100), w)
            recv = MODULES[k] if self.is_ma(X) else "%s->%s" % (self.ex(X, 100), MODULES[k])
            return "%s.%s(%s)" % (recv, c.meth, ",".join(args))
        if c.label is None:
            return "(*%s)(%s)" % (self.ex(c.recv, 90), ",".join(args))
        if c.recv is not None:
            name = c.label
            if c.recv == ("a", "this") and c.cls and c.cls == self.lf.this_cls:
                name = c.meth
            return "%s.%s(%s)" % (self.ex(c.recv, 100), name, ",".join(args))
        return "%s(%s)" % (c.label, ",".join(args))

    # -- statements and the tree
    def stmt_text(self, s):
        k = s[0]
        if k == "call":
            c = self.lf.calls[s[1]]
            if self.inl.get(c.k):
                return None
            t = self.call_text(c)
            if self.opts.sites:
                t += "  @%x" % c.addr
            if self.refs.get(c.k):
                return "t%d = %s" % (c.k, t)
            return t
        if k == "set":
            if s[1] not in self.live_vars:
                return None
            return "%s = %s" % (s[1], self.ex(s[2]))
        if k == "store":
            v = s[2]
            if v[0] == "bin" and v[1] in ("|", "&", "+", "-", "^") and v[2] == s[1]:
                t = "%s %s= %s" % (self.ex(s[1]), v[1], self.ex(v[3], 71))
            else:
                t = "%s = %s" % (self.ex(s[1]), self.ex(v))
            return t + ("  @%x" % s[3] if self.opts.sites else "")
        if k == "ret":
            return "ret" if s[1] is None else "ret %s" % self.ex(s[1])
        if k == "unk":
            return "?(%s @%x)" % (s[1], s[2])
        if k == "eval":
            return self.ex(s[1])
        return "?(%r)" % (s,)

    def simplify(self, tree):
        out = []
        for node in tree:
            if node[0] == "if":
                c, a, b = node[1], self.simplify(node[2]), self.simplify(node[3])
                if not self.has_text(a) and not self.has_text(b):
                    if self.has_call(c):
                        out.append(("s", ("eval", c)))      # both arms empty: the test's calls still run
                    continue
                if not self.has_text(a):
                    c, a, b = neg(c), b, []
                if a == b:
                    out.extend(a)
                    continue
                if len(a) == 1 and a[0][0] == "if" and not a[0][3] and not b:
                    c, a = and_(c, a[0][1]), a[0][2]
                out.append(("if", c, a, b))
                if b and a and is_term(a[-1]):
                    out[-1] = ("if", c, a, [])
                    out.extend(b)
                continue
            if node[0] == "loop":
                out.append(("loop", self.simplify(node[1])))
                continue
            if node[0] == "switch":
                out.append(("switch", node[1], [(v, self.simplify(b)) for v, b in node[2]]))
                continue
            out.append(node)
        return out

    def has_call(self, v, d=0):
        if not isinstance(v, tuple) or d > 40:
            return False
        if v and v[0] == "ret" and self.inl.get(v[1]):
            return True
        return any(self.has_call(x, d + 1) for x in v if isinstance(x, tuple))

    def has_text(self, nodes):
        saved, self.notes = self.notes, None
        try:
            for n in nodes:
                if n[0] == "s" and self.stmt_text(n[1]) is None:
                    continue
                if n[0] == "label":
                    continue
                return True
            return False
        finally:
            self.notes = saved

    def flush(self, out):
        """The notes of the line just printed: `  /* soGroundModuleImpl::isTouch @807311d0 */`."""
        if self.notes:
            out[-1] += "  /* %s */" % "; ".join(self.notes)
        self.notes = []

    def lines(self):
        self.prepare()
        stc = Structurer(self.lf)
        tree = stc.run()
        if stc.unplaced and os.environ.get("BRAWL_LIFT_DEBUG"):
            print("# unplaced blocks in %08x: %s" % (self.lf.entry, [lab(b) for b in stc.unplaced]), file=sys.stderr)
        tree = self.simplify(tree)
        out = []
        self.emit(tree, 0, out)
        used = set(re.findall(r"goto (L[0-9a-fr]+)", "\n".join(out)))
        out = [l for l in out if not (re.fullmatch(r"L[0-9a-fr]+:", l.strip()) and l.strip()[:-1] not in used)]
        # a trailing bare `ret` says nothing
        while out and out[-1].strip() == "ret" and len(out[-1]) - len(out[-1].lstrip()) == 0:
            out.pop()
        order = []
        for l in out:
            m = re.match(r"\s*(e\d+) = ", l)
            if m and m.group(1) not in order:
                order.append(m.group(1))
        ren = {old: "e%d" % (k + 1) for k, old in enumerate(order)}
        if ren:
            out = [re.sub(r"\be\d+\b", lambda m: ren.get(m.group(0), m.group(0)), l) for l in out]
        return dedup(out)

    def emit(self, tree, ind, out):
        pad = " " * ind
        for node in tree:
            kind = node[0]
            if kind == "label":
                out.append("%s%s:" % (pad, lab(node[1])))
            elif kind == "s":
                self.notes = []
                t = self.stmt_text(node[1])
                if t is not None:
                    out.append(pad + t)
                    self.flush(out)
                self.notes = []
            elif kind == "if":
                self.emit_if(node, ind, out, "")
            elif kind == "loop":
                body = node[1]
                if body and body[-1] == ("continue",):
                    body = body[:-1]
                if body and body[0][0] == "label":
                    out.append("%s%s:" % (pad, lab(body[0][1])))
                    body = body[1:]
                lead = [n for n in body if n[0] != "label"]
                if lead and lead[0][0] == "if" and lead[0][2] == [("break",)] and not lead[0][3]:
                    idx = body.index(lead[0])
                    if not any(n[0] == "s" and self.stmt_text(n[1]) for n in body[:idx]):
                        self.notes = []
                        out.append("%swhile %s {" % (pad, self.ex(neg(lead[0][1]))))
                        self.flush(out)
                        rest = body[idx + 1:]
                        if rest and rest[-1] == ("continue",):
                            rest = rest[:-1]
                        self.emit(rest, ind + 1, out)
                        out.append(pad + "}")
                        continue
                tail = [n for n in body if n[0] != "label"]
                if len(tail) >= 2 and tail[-1] == ("break",) and tail[-2][0] == "if" and \
                        tail[-2][2] == [("continue",)] and not tail[-2][3]:
                    cut = len(body) - 1 - body[::-1].index(tail[-2])
                    out.append(pad + "do {")
                    self.emit(body[:cut], ind + 1, out)
                    self.notes = []
                    out.append("%s} while %s" % (pad, self.ex(tail[-2][1])))
                    self.flush(out)
                    continue
                out.append(pad + "loop {")
                self.emit(body, ind + 1, out)
                out.append(pad + "}")
                continue
            elif kind == "switch":
                self.notes = []
                out.append("%sswitch %s {" % (pad, self.ex(node[1])))
                self.flush(out)
                gk = self.getter_kind(node[1])
                for vals, body in node[2]:
                    if not self.has_text(body) and any(v == "default" or (isinstance(v, tuple) and (
                            v[1] == -(1 << 31) or v[2] == (1 << 31) - 1)) for v in vals):
                        continue
                    labs = []
                    for v in vals:
                        if isinstance(v, int):
                            labs.append(self.labelled(gk, v) if gk else str(v))
                        elif v == "default":
                            labs.append("default")
                        else:
                            labs.append("%s..%s" % (self.labelled(gk, v[1]) if gk and v[1] > -(1 << 31) else
                                                    "" if v[1] == -(1 << 31) else v[1],
                                                    self.labelled(gk, v[2]) if gk and v[2] < (1 << 31) - 1 else
                                                    "" if v[2] == (1 << 31) - 1 else v[2]))
                    out.append("%s %s:" % (pad, ",".join(labs)))
                    self.emit(body, ind + 2, out)
                out.append(pad + "}")
            elif kind in ("break", "continue"):
                out.append(pad + kind)
            elif kind == "goto":
                out.append("%sgoto %s" % (pad, lab(node[1])))

    def emit_if(self, node, ind, out, prefix):
        pad = " " * ind
        _, c, a, b = node
        self.notes = []
        out.append("%s%sif %s {" % (pad if not prefix else "", prefix, self.ex(c)))
        self.flush(out)
        self.emit(a, ind + 1, out)
        rest = [n for n in b if n[0] != "label"]
        if len(rest) == 1 and rest[0][0] == "if":
            sub = []
            self.emit_if(rest[0], ind, sub, pad + "} else ")
            out.extend(sub)
            return
        if self.has_text(b):
            out.append(pad + "} else {")
            self.emit(b, ind + 1, out)
        out.append(pad + "}")


def dedup(lines):
    """A block of 4+ lines (an if/loop body) that repeats an earlier one: `= same as #k`."""
    def body_end(i):
        ind = len(lines[i]) - len(lines[i].lstrip())
        j = i + 1
        while j < len(lines) and (len(lines[j]) - len(lines[j].lstrip()) > ind):
            j += 1
        return j
    seen, out, marks = {}, [], {}
    i = tag = 0
    while i < len(lines):
        line = lines[i]
        if line.rstrip().endswith("{"):
            j = body_end(i)
            if j - i - 1 >= 4:
                ind = len(line) - len(line.lstrip())
                key = "\n".join(l[ind:] for l in lines[i + 1:j])
                if key in seen:
                    first = seen[key]
                    if first not in marks:
                        tag += 1
                        marks[first] = tag
                    out.append(line)
                    out.append(" " * (ind + 1) + "= same as #%d" % marks[first])
                    i = j
                    continue
                seen[key] = len(out)
        out.append(line)
        i += 1
    for at, t in marks.items():
        out[at] = out[at] + " #%d" % t
    return out


# --- modes -----------------------------------------------------------------------------------------

RUNTIME = re.compile(r"^(__|_savegpr|_restgpr|memcpy|memset|strcmp|strlen|OSReport|sprintf|snprintf)")


class Session:
    def __init__(self, img, nm, opts):
        self.img, self.nm, self.opts = img, nm, opts
        self.sda = find_sda(img)
        img.sda = self.sda
        self.out = []
        self.lifted = {}            # addr -> header (identical bodies print once)
        self.bodies = {}
        self.stats = [0, 0, 0]      # functions, instructions, disasm bytes
        self.ranges = []            # (start, length) of each lifted function (--ranges)
        self.disasm_lines = 0

    def lift_fn(self, a, header, slot_hint=None):
        nm = self.nm
        full = nm.sym(a)
        cls, meth = split_name(full) if full else ("", None)
        uniq = meth if meth in UNIQ_SLOTS and "UniqProcess" in cls else None
        ma_arg = False
        if slot_hint and not full:          # an unnamed uniq-process method (a module's override)
            uniq = slot_hint if slot_hint in UNIQ_SLOTS else None
            ma_arg = True
        sig = nm.sig(cls, meth) if cls and meth and not uniq else None
        this_cls = cls if cls and not (sig and sig[3]) and not cls.endswith(("Utility", "Util")) and \
            not re.match(r"^(mt|ut|gf|nw4r|EGG)", cls) else None
        if not full:
            this_cls = None
        m = re.match(r"ft([A-Z][a-z]+)(?=Status|Transactor|Kinetic)", cls)
        if m and nm.names_for != m.group(1).lower() and not self.opts.fighter_ctx:
            nm.load_fighter_names(m.group(1).lower())
        lf = Lifter(self.img, nm, self.sda)
        lf.regions = set()
        try:
            ok = lf.lift(a, sig, this_cls, uniq, ma_arg)
        except Exception as e:     # a lifter bug must not lose the rest of the output
            if os.environ.get("BRAWL_LIFT_DEBUG"):
                raise
            self.out.append("## %s @%08x\n ?(lift failed: %s: %s)" % (header, a, type(e).__name__, e))
            return []
        if not ok:
            self.out.append("## %s @%08x\n ?(no code)" % (header, a))
            return []
        pr = Printer(lf, self.opts)
        try:
            lines = pr.lines()
        except Exception as e:
            lines = ["?(print failed: %s: %s)" % (type(e).__name__, e)]
        self.stats[0] += 1
        self.stats[1] += len(lf.ins)
        self.ranges.append((min(lf.ins), max(lf.ins) + 4 - min(lf.ins)))
        self.stats[2] += self.disasm_size(lf.ins)
        body = "\n".join(" " + l for l in lines)
        if pr.ics:
            labs = []
            for n in sorted(pr.ics):
                t = nm.ic.get(n, "")
                labs.append("%d %s" % (n, t[:48]) if t else str(n))
            body += ("\n" if body else "") + " # IC " + "; ".join(labs)
        for dl in pr.data_lines():
            body += ("\n" if body else "") + " " + dl
        key = body
        if key in self.bodies and len(lines) > 1:
            self.out.append("## %s @%08x\n = same as %s" % (header, a, self.bodies[key]))
        else:
            self.bodies.setdefault(key, header.split(" ")[0])
            self.out.append("## %s @%08x%s" % (header, a, "\n" + body if body else ""))
        self.lifted[a] = header
        return [t for t in lf.callees if t]

    def disasm_size(self, ins):
        """Bytes of tools/brawl_disasm.py-style output for these instructions."""
        n = 0
        nm = self.nm
        for a in sorted(ins):
            i = ins[a]
            note = ""
            if i.mn in ("b", "bl", "bc", "bcl"):
                s = nm.containing(i.target)
                lab_ = None
                if s:
                    lab_ = s[2] if s[0] == i.target else "%s+0x%x" % (s[2], i.target - s[0])
                note = "  # -> %08x%s" % (i.target, " " + lab_ if lab_ else "")
            line = "%08x: %08x  %-32s%s" % (a, i.w, asm_text(i), note)
            n += len(line) + 1
            self.disasm_lines += 1
        return n

    def follow(self, roots, depth):
        todo = [(a, 0) for a in roots]
        seen = set(roots)
        while todo:
            a, d = todo.pop(0)
            head = self.nm.fn_label(a)
            hint = None
            if not self.nm.sym(a) and self.nm.vt_slots(a):
                head += " (%s)" % self.nm.vt_label(a)
                cls, off = self.nm.vt_slots(a)[0]
                if "UniqProcess" in cls:        # a uniq process's method: (this, ma[, next])
                    k = (off - 8) // 4
                    hint = UNIQ_SLOTS[k] if 0 <= k < len(UNIQ_SLOTS) else "vf%x" % off
            callees = self.lift_fn(a, head, slot_hint=hint)
            if d >= depth:
                continue
            for t in callees:
                lab_ = self.nm.fn_label(t)
                if t in seen or RUNTIME.match(lab_):
                    continue
                seen.add(t)
                todo.append((t, d + 1))

    def resolve(self, what):
        """Functions for a func argument: an address or m<id>:<off> anywhere inside one (its start), m<id>: (every
        function of module id), Class::method, Class::, or a map-name substring."""
        nm = self.nm
        mm = re.fullmatch(r"m(\d+):", what)
        if mm:
            fi = nm.funcs(int(mm.group(1)))
            if not fi.starts:
                print("# module %s has no code in this dump" % mm.group(1), file=sys.stderr)
            return [a for a in fi.starts if not self.trivial(a)]
        a = parse_addr(self.img, what)
        if a is not None:
            fb = nm.func_bounds(a)
            if fb and fb[0] != a:
                print("# %s is inside %s (%08x..%08x): lifting that" % (what, nm.fn_label(fb[0]), fb[0], fb[1]),
                      file=sys.stderr)
                return [fb[0]]
            return [a]
        if "::" in what:
            c, m = what.rsplit("::", 1)
            hits = [s_[0] for s_ in nm.syms if split_name(s_[2])[0] == c and (not m or split_name(s_[2])[1] == m)]
        else:
            hits = [s_[0] for s_ in nm.syms if what in s_[2]]
        if not hits:
            print("# no map entry matches %s" % what, file=sys.stderr)
        if len(hits) > 60:
            print("# %s matches %d functions; lifting the first 60" % (what, len(hits)), file=sys.stderr)
            hits = hits[:60]
        return hits

    def funcs(self, what):
        """A module's functions: start, size, vtable slots, how many bl sites call it, the named calls it makes."""
        img, nm = self.img, self.nm
        mm = re.fullmatch(r"m?(\d+):?", what)
        if mm:
            mid = int(mm.group(1))
        else:
            a = parse_addr(img, what)
            m = img.module_of(a) if a is not None else None
            if not m:
                sys.exit("brawl_lift.py: funcs takes a module id (91, m91) or an address in a module")
            mid = m[0]
        fi = nm.funcs(mid)
        if not fi.starts:
            sys.exit("brawl_lift.py: module %d has no code in this dump (see: modules)" % mid)
        self.out.append("# m%d .text %08x:%x, %d functions (label, address, size, vtable slots, bl callers, named "
                        "calls)" % (mid, fi.lo, fi.hi - fi.lo, len(fi.starts)))
        for a in fi.starts:
            end = min(fi.ends.get(a, a + 4), fi.hi)
            calls = []
            for x in range(a, end, 4):
                w = fi.word(x)
                if w >> 26 == 18 and (w & 1 or x == end - 4):
                    t = branch_target(w, x)
                    if fi.lo <= t < fi.hi and not w & 1 and t >= a and t < end:
                        continue
                    lab_ = nm.fn_label(t)
                    if not re.match(r"m\d+:|fn_|_savegpr|_restgpr|__", lab_) and lab_ not in calls:
                        calls.append(lab_)
            info = [nm.vt_label(a)] if nm.vt_slots(a) else []
            if fi.calls_to.get(a):
                info.append("%d bl" % fi.calls_to[a])
            if self.trivial(a):
                info.append("trivial")
            if calls:
                info.append("-> " + ", ".join(calls[:3]) + (" .." if len(calls) > 3 else ""))
            self.out.append(" %-10s %08x %5x  %s" % (nm.fn_label(a), a, end - a, "; ".join(info)))

    def data(self, what, kind, nwords):
        """Static data as typed words: floats, ints, pointers named (functions, vtables, strings, globals)."""
        img, nm = self.img, self.nm
        a, size = parse_range(img, what, 4 * nwords)
        if a is None:
            sys.exit("brawl_lift.py: data takes ADDR[:LEN] (0x80b0ef80, 0x80b0ef80:40, m91:a0c0)")
        reg = img.region(a)
        where = ("m%d %s" % reg if reg[0] is not None else reg[1]) if reg else "unmapped"
        self.out.append("# data %08x:%x (%s)%s" % (a, size, where, " as " + kind if kind != "auto" else ""))
        step = {"h": 2, "hs": 2, "b": 1, "bs": 1, "d": 8}.get(kind, 4)
        o = 0
        while o < size:
            x = a + o
            top = img.w32(x + 4)
            if step == 4 and kind == "auto" and top is not None and -0x1000 < s32(top) <= 0 and nm.vt_class(x) and \
                    img.w32(img.w32(x) or 0) is not None:
                self.out.append("%08x: vtable %s" % (x, nm.vt_class(x)))
            w = img.w32(x & ~3)
            if w is None:
                self.out.append("%08x: unmapped" % x)
                break
            t = nm.data_elem(x, {"f32": "f", "s32": "i", "u32": "x", "ptr": "p"}.get(kind, kind))
            self.out.append("%08x: %08x  %s" % (x, w, t) if step == 4 else "%08x: %s" % (x, t))
            o += step

    def fighter(self, name, lift_all):  # noqa: C901
        nm = self.nm
        pre = re.compile(r"^(ft|wn)%s" % re.escape(name), re.I)
        uniq_re = re.compile(r"^ft%sStatusUniqProcess" % re.escape(name), re.I)
        gpre = pre   # the classes the status groups take (another fighter's for Falco)
        live = None
        for f in nm.live:
            tab = nm.status_table(f)
            if any(uniq_re.match(nm.vt_class(vt) or "") for k, vt in tab.items()):
                live = (f, tab)
                break
        if not live:
            # a fighter that runs another's uniq-process classes (Falco: ftFox*): find it by its ftKind
            kind = ft_kind_of(name)
            for f in nm.live:
                if kind is not None and nm.live_kind.get(f[0]) == kind:
                    live = (f, nm.status_table(f))
                    own = {re.match(r"^ft(\w+?)StatusUniqProcess", nm.vt_class(vt) or "") for vt in live[1].values()}
                    own = sorted({m.group(1) for m in own if m})
                    if own:
                        self.out.append("# %s runs %s's uniq-process classes (ftKind 0x%X)" % (name, "/".join(own), kind))
                        gpre = re.compile(r"^(ft|wn)(%s|%s)" % (re.escape(name), "|".join(map(re.escape, own))), re.I)
                    break
        nm.load_fighter_names(name)
        if live:
            top = max([k for k, vt in live[1].items() if gpre.match(nm.vt_class(vt) or "")] + [0x111])
        else:
            top = max([k for k, v in nm.status_names.items() if v] + [0x111])
        nm.status_names = {k: v for k, v in nm.status_names.items() if k <= top}
        if nm.status_names:
            self.out.append("# statuses (named after their action's first subaction): " + ", ".join(
                "0x%X %s" % (k, v or "?") for k, v in sorted(nm.status_names.items())))
        done = set()
        if live:
            f, tab = live
            nm.set_fighter(f)
            groups = {}
            for k, vt in sorted(tab.items()):
                cls = nm.vt_class(vt) or "?"
                if k < 0x112 and not gpre.match(cls):
                    continue
                groups.setdefault(vt, []).append(k)
            for vt, kinds in sorted(groups.items(), key=lambda kv: kv[1][0]):
                cls = nm.vt_class(vt) or "?"
                short = re.sub(r"^ft\w+?StatusUniqProcess", "", cls) or cls
                sts = ",".join("0x%X%s" % (k, ":" + nm.status_name(k) if nm.status_name(k) else "") for k in kinds)
                self.out.append("# %s %s (%s)" % (sts, short, cls))
                for slot in range(40):
                    mname = UNIQ_SLOTS[slot] if slot < len(UNIQ_SLOTS) else "vf%x" % (8 + 4 * slot)
                    fn = self.img.w32(vt + 8 + 4 * slot)
                    if not fn or not self.is_code(fn):
                        break
                    full = nm.sym(fn)
                    if mname == "__dt":
                        continue
                    if full:
                        fc, fm = split_name(full)
                        if fc.startswith("so") or (fc.startswith("ftStatusUniqProcess") and not pre.match(fc)):
                            continue          # the default (empty) or a common process
                    elif self.trivial(fn):
                        continue              # a module's copy of an empty default
                    if fn in done:
                        self.out.append("## %s.%s @%08x = see above" % (short, mname, fn))
                        continue
                    if self.trivial(fn):
                        continue
                    done.add(fn)
                    self.lift_fn(fn, "%s.%s" % (short, mname), slot_hint=mname)
        else:
            self.out.append("# %s is not alive in this dump: the uniq processes by class, without status ids" % name)
            for s in self.nm.syms:
                c, m = split_name(s[2])
                if uniq_re.match(c) and m in UNIQ_SLOTS and m != "__dt" and s[0] not in done and s[1] > 4:
                    done.add(s[0])
                    self.lift_fn(s[0], "%s.%s" % (re.sub(r"^ft\w+?StatusUniqProcess", "", c), m))
        rest = []
        for s in self.nm.syms:
            c, m = split_name(s[2])
            if pre.match(c) and s[0] not in done and m not in ("__dt", "__ct") and s[1] > 4 and not m.startswith("@"):
                rest.append(s)
        if lift_all:
            for s in rest:
                self.lift_fn(s[0], self.nm.fn_label(s[0]))
        elif rest:
            self.out.append("# the rest of %s's code (lift with: func NAME, or fighter --all):" % name)
            for s in rest:
                self.out.append("#  %08x %4x %s" % (s[0], s[1], self.nm.fn_label(s[0])))
        # the fighter's own ft_<name>.rel (no map names): the module whose data holds the ft<Name> class
        for mid, secs in self.img.modules:
            if mid != 27 and sum(n for i, (s_, n, x) in enumerate(secs) if i in (4, 5)) < 0x40000 and \
                    any(c.lower() == "ft" + name.lower() for c in nm.module_classes(mid)):
                self.out.append("# ft_%s.rel is module %d (unnamed, m%d:<offset>): `funcs m%d` lists its %d functions "
                                "with their vtable slots, `func m%d:` lifts them all" % (
                                    name.lower(), mid, mid, mid, len(nm.funcs(mid).starts), mid))

    def is_code(self, a):
        m = self.img.module_of(a)
        if m:
            return m[1] == 1
        return 0x80004000 <= a < 0x80600000 and a & 3 == 0

    def trivial(self, a):
        """blr, or li r3,x / blr, or a lone fmr/lfs + blr: an empty default."""
        w0, w1 = self.img.w32(a), self.img.w32(a + 4)
        if w0 == 0x4E800020:
            return True
        if w1 == 0x4E800020 and w0 is not None and (w0 >> 26 in (14, 48, 50) or w0 >> 16 == 0x3860):
            return True
        return False

    def vtable(self, a, n):
        nm = self.nm
        cls = nm.vt_class(a)
        self.out.append("# vtable %08x %s" % (a, cls or ""))
        for k in range(n):
            fn = self.img.w32(a + 8 + 4 * k)
            if fn is None or not (0x80000000 <= fn < 0x81800000):
                break
            self.out.append(" +0x%02x %08x %s" % (8 + 4 * k, fn, nm.fn_label(fn)))

    def modules(self):
        img, nm = self.img, self.nm
        self.out.append("# modules (id: sections addr:size; the classes whose vtables it holds, for the small ones)")
        for mid, secs in img.modules:
            self.out.append(" %3d: %s" % (mid, " ".join("%d:%08x:%x" % (i, s, n) for i, (s, n, x) in enumerate(secs)
                                                      if s and n)))
            if sum(n for i, (s, n, x) in enumerate(secs) if i in (4, 5)) < 0x40000:
                cls = nm.module_classes(mid)
                own = [c for c in cls if not c.startswith(("so", "Stage", "gf", "ac", "nw4r", "mt", "ut"))] or cls
                if own:
                    self.out.append("      classes: %s%s" % (", ".join(own[:6]), " .. (%d)" % len(own) if len(own) > 6
                                                            else ""))
        for f in nm.live:
            ft, ma, en = f
            nm.set_fighter(f)
            tab = nm.status_table(f)
            own = sorted({nm.vt_class(vt) for k, vt in tab.items() if k >= 0x112} - {None})
            self.out.append("# fighter %08x accessor %08x: %s" % (ft, ma, ", ".join(own[:4]) + (" ..." if len(own) > 4
                                                                                             else "")))
            for k, vt in sorted(nm.module_vts.items()):
                self.out.append("  %2d %-14s vt %08x %s" % (k, MODULES[k], vt, nm.vt_class(vt) or ""))


USAGE = {"func": (1, "NAME|0xADDR|m91:e824|m91: ... [--follow N] [--sites]"), "fighter": (1, "NAME [--all]"),
         "vtable": (1, "0xADDR [-n N]"), "modules": (0, ""), "asm": (1, "0xADDR[:LEN] ..."),
         "funcs": (1, "MODULE (91, m91, or an address in it)"), "data": (1, "0xADDR[:LEN] ... [-t f32|s32|u32|ptr|h|b|d]"),
         "xref": (2, "func NAME|0xADDR | field CLASS OFF | data 0xADDR[:LEN]|GLOBAL [-n N] [--no-lift]"),
         "structs": (0, "[CLASS ...] [--write] [--headers]")}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dump", help="dump prefix (<dump>.mem1 / .mem2)")
    ap.add_argument("mode", choices=sorted(USAGE))
    ap.add_argument("what", nargs="*")
    ap.add_argument("--follow", type=int, default=0, help="func: also lift callees, N levels down")
    ap.add_argument("--all", action="store_true", help="fighter: also lift the rest of its code")
    ap.add_argument("--sites", action="store_true", help="print call and store addresses (@addr)")
    ap.add_argument("-n", type=int, default=None, help="vtable: entries (64); xref: sites listed (40)")
    ap.add_argument("--no-lift", action="store_true", help="xref: don't print the lifted lines")
    ap.add_argument("--write", action="store_true", help="structs: regenerate research/brawl/structs.toml")
    ap.add_argument("--headers", action="store_true", help="structs: also check BrawlHeaders' member layouts")
    ap.add_argument("-o", "--out", help="write here (default stdout)")
    ap.add_argument("--fighter-ctx", help="func: use this fighter's statuses/subactions for names")
    ap.add_argument("--ranges", help="write each lifted function's 0xaddr:len here (for brawl_disasm.py)")
    ap.add_argument("-t", "--type", default="auto", choices=("auto", "f32", "s32", "u32", "ptr", "h", "hs", "b", "bs",
                                                             "d"), help="data: how to read the words")
    a = ap.parse_args()
    a.limit = a.n if a.n is not None else 40
    if a.n is None:
        a.n = 64
    need = USAGE[a.mode][0]
    if len(a.what) < need or (a.mode in ("fighter", "vtable", "funcs") and len(a.what) > 1):
        ap.exit(2, "usage: brawl_lift.py DUMP %s %s\n" % (a.mode, USAGE[a.mode][1]))
    if not os.path.exists(a.dump + ".mem1"):
        ap.exit(2, "brawl_lift.py: no dump at %s.mem1\n" % a.dump)
    img = Image(a.dump)
    nm = Names(img, a)
    ss = Session(img, nm, a)
    if a.mode == "asm":
        for w in a.what:
            addr, n = parse_range(img, w, 0x40)
            if addr is None:
                ap.exit(2, "usage: brawl_lift.py DUMP asm %s\n" % USAGE["asm"][1])
            for o in range(0, n, 4):
                i = decode(img.w32(addr + o) or 0, addr + o)
                ss.out.append("%08x: %08x  %s" % (addr + o, i.w, asm_text(i)))
    elif a.mode == "func":
        if a.fighter_ctx:
            nm.load_fighter_names(a.fighter_ctx)
        roots = []
        for w in a.what:
            roots.extend(ss.resolve(w))
        ss.follow(roots, a.follow)
    elif a.mode == "fighter":
        ss.fighter(a.what[0], a.all)
    elif a.mode == "vtable":
        va = parse_addr(img, a.what[0])
        if va is None:
            ap.exit(2, "usage: brawl_lift.py DUMP vtable %s\n" % USAGE["vtable"][1])
        ss.vtable(va, a.n)
    elif a.mode == "funcs":
        ss.funcs(a.what[0])
    elif a.mode == "data":
        for w in a.what:
            ss.data(w, a.type, a.n if a.n != 64 else 16)
    elif a.mode == "modules":
        ss.modules()
    elif a.mode in ("xref", "structs"):
        import brawl_xref
        (brawl_xref.main_xref if a.mode == "xref" else brawl_xref.main_structs)(ss, a.what, a)
    text = "\n".join(ss.out) + "\n"
    if a.out:
        with open(a.out, "w") as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    if a.ranges:
        with open(a.ranges, "w") as f:
            f.write("".join("0x%08x:%x\n" % r_ for r_ in ss.ranges))
    if a.mode in ("func", "fighter") and ss.stats[0]:
        lifted = len(text.encode())
        lines = text.count("\n")
        print("# brawl_lift: %d functions, %d instructions; %d bytes / %d lines lifted vs %d bytes / %d lines of "
              "disassembly: %.1fx bytes, %.1fx lines" % (ss.stats[0], ss.stats[1], lifted, lines, ss.stats[2],
                                                          ss.disasm_lines, ss.stats[2] / max(lifted, 1),
                                                          ss.disasm_lines / max(lines, 1)), file=sys.stderr)


if __name__ == "__main__":
    sys.modules.setdefault("brawl_lift", sys.modules["__main__"])     # brawl_xref imports this module by name
    main()
