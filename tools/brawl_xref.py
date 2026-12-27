#!/usr/bin/env python3
"""brawl_xref.py: cross-references, class catalog and struct layouts for tools/brawl_lift.py (which imports it; run
it through `brawl_lift.py DUMP xref ...` / `structs ...`).

- Catalog: every vtable in the dump (RTTI {name, bases}, offset-to-top, methods), the class hierarchy from the RTTI
  base lists, and which vtable slots hold each function. Completes the map's truncated class names.
- Index: one pass over every function (main.dol and sora_melee by the map, other REL modules by brawl_lift's
  FuncIndex) with a small type tracker: `this` from `Class::method`, typed parameters from BrawlHeaders, then moves,
  loads of pointer fields whose type is known (research/brawl/structs.toml), calls whose declared return is a class
  pointer, __dynamic_cast, module getters. It records direct calls, virtual calls (class, vtable offset, slot), field
  loads and stores per class, and reads/writes/address-takes of static data (r2/r13-relative and lis-built).
  Cached on the cache drive by the dump's hash (and the struct file's), so later calls load it in about a second.
- Layouts: research/brawl/structs.toml (checked in: offsets, widths, types, names with their source, evidence
  addresses). The lifter prints `this->name/*+0x38*/` for a named field of a known class. `structs --write`
  regenerates the file from the index, BrawlHeaders' member layouts (clang record layouts, validated against the
  code's accesses) and getter/setter methods, keeping hand-set names.
"""
import hashlib
import os
import pickle
import re
import struct
import subprocess
import sys
import time

import brawl_lift as B

ROOT = B.ROOT
CACHE = os.environ.get("BRAWL_LIFT_CACHE", os.path.expandvars("$SM_CACHE_DIR/lift_xref"))
STRUCTS = os.environ.get("BRAWL_STRUCTS", os.path.join(ROOT, "research", "brawl", "structs.toml"))
MASK = B.MASK
# a module getter's slot (soModuleAccesser::getKineticModule -> 31) and each slot's abstract module class (a module
# object's static type when nothing better is known)
MODULE_SLOT = B.MODULE_GETTER
MODULE_CLASS = {k: "so%sModule" % n for n, k in B.MODULE_GETTER.items() if not n.startswith("so")}
UNIQ_SLOTS = B.UNIQ_SLOTS
KIND_TYPE = {"w": "u32", "h": "u16", "hs": "s16", "b": "u8", "bs": "s8", "f": "f32", "d": "f64", "ps": "f32x2",
             "i": "s32", "wr": "u32", "hr": "u16"}
KIND_SIZE = {"w": 4, "h": 2, "hs": 2, "b": 1, "bs": 1, "f": 4, "d": 8, "ps": 8, "i": 4, "wr": 4, "hr": 2}


def log(msg):
    print("# brawl_xref: " + msg, file=sys.stderr)


def dump_key(img):
    """The dump's hash (both RAM halves): caches are keyed by it."""
    k = getattr(img, "_xref_key", None)
    if k is None:
        h = hashlib.blake2b(digest_size=10)
        h.update(bytes(img.m1))
        h.update(bytes(img.m2))
        k = img._xref_key = h.hexdigest()
    return k


def file_key(path):
    try:
        return hashlib.blake2b(open(path, "rb").read(), digest_size=6).hexdigest()
    except OSError:
        return "none"


def cache_path(name):
    d = CACHE
    try:
        os.makedirs(d, exist_ok=True)
    except OSError:
        return None
    return os.path.join(d, name)


def cache_load(name):
    p = cache_path(name)
    if p and os.path.exists(p):
        try:
            with open(p, "rb") as f:
                return pickle.load(f)
        except (OSError, pickle.PickleError, EOFError, AttributeError, ImportError):
            return None
    return None


def cache_save(name, obj, prune=None):
    """Write a cache file; prune: a name prefix whose other files (older versions of this one) are deleted."""
    p = cache_path(name)
    if not p:
        return
    if prune:
        for f in os.listdir(os.path.dirname(p)):
            if f.startswith(prune) and f != name and f.endswith(".pkl"):
                try:
                    os.remove(os.path.join(os.path.dirname(p), f))
                except OSError:
                    pass
    tmp = p + ".tmp%d" % os.getpid()
    try:
        with open(tmp, "wb") as f:
            pickle.dump(obj, f, protocol=pickle.HIGHEST_PROTOCOL)
        os.replace(tmp, p)
    except OSError:
        pass


def bare_class(ty):
    """'const soModuleAccesser*' / 'soKineticEnergy *' -> the class name (pointer types only), else None."""
    if not ty or "*" not in ty or ty.count("*") > 1 or "(" in ty:
        return None
    t = re.sub(r"\b(const|volatile|class|struct)\b", "", ty).replace("*", "").replace("&", "").strip()
    if not re.fullmatch(r"[A-Za-z_][\w:<>, ]*", t) or t in ("void", "char", "u8", "s8", "int", "float", "u32", "s32",
                                                              "u16", "s16", "bool", "double", "f32"):
        return None
    return t.split("::")[-1] if "<" not in t else t


# --- the class catalog: vtables, RTTI, hierarchy ----------------------------------------------------

class Catalog:
    """vtables found in the dump's data (a vtable is [RTTI {name, bases}][offset to top][methods...])."""

    def __init__(self):
        self.vts = {}           # vtable -> (class, offset of the subobject, [entries])
        self.by_cls = {}        # class -> {subobject offset: vtable}
        self.bases = {}         # class -> [(base, offset)] (RTTI base list: every base, transitively)
        self.rtti = {}          # RTTI record -> class
        self.slots = {}         # function -> [(vtable, entry offset)]
        self.derived = {}       # class -> {derived classes}
        self.vptr = {}          # (class, offset in the object) -> vtable, from the ctors

    @classmethod
    def build(cls, img, nm):
        t0 = time.time()
        cat = cls()
        code = Code(img, nm)
        lo_mod = min([s for _, secs in img.modules for s, n, x in secs if s] + [0x80600000])
        regions = [(0x80004000, lo_mod - 0x80004000)]
        for mid, secs in img.modules:
            for i, (s, n, x) in enumerate(secs):
                if s and n and not x and i in (4, 5):
                    regions.append((s, n))
        name_ok = re.compile(r"[A-Za-z_][\w<>:,\* ]*")
        rtti_cache = {}

        def rtti_name(rt):
            if rt in rtti_cache:
                return rtti_cache[rt]
            res = None
            nmp = img.w32(rt)
            if nmp and img.ok(nmp):
                s = img.cstr(nmp, 120)
                if s and name_ok.fullmatch(s):
                    bl = img.w32(rt + 4)
                    if bl == 0 or (bl and img.ok(bl)):
                        res = s
            rtti_cache[rt] = res
            return res
        for s, n in regions:
            b = img.read(s, n & ~3)
            if not b:
                continue
            ws = struct.unpack(">%dI" % (len(b) // 4), b)
            nw = len(ws)
            j = 0
            while j < nw - 2:
                w = ws[j]
                if 0x80000000 <= w < 0x81800000 and not w & 3:
                    top = ws[j + 1]
                    if (top == 0 or top >= 0xFFFF0000) and code.is_code(ws[j + 2]):
                        name = rtti_name(w)
                        if name:
                            ents = []
                            k = j + 2
                            while k < nw and (code.is_code(ws[k]) or (ws[k] == 0 and k + 1 < nw and
                                                                       code.is_code(ws[k + 1]))):
                                ents.append(ws[k])
                                k += 1
                            vt = s + 4 * j
                            off = -B.s32(top)
                            cat.vts[vt] = (name, off, ents)
                            cat.by_cls.setdefault(name, {}).setdefault(off, vt)
                            cat.rtti[w] = name
                            j = k
                            continue
                j += 1
        for rt, name in list(cat.rtti.items()):
            bl = img.w32(rt + 4)
            out = []
            if bl and img.ok(bl):
                for k in range(48):
                    t, o = img.w32(bl + 8 * k), img.w32(bl + 8 * k + 4)
                    if not t or not img.ok(t):
                        break
                    bn = rtti_name(t)
                    if not bn:
                        break
                    cat.rtti.setdefault(t, bn)
                    out.append((bn, B.s32(o or 0)))
            cat.bases[name] = out
        cat.finish()
        cat.scan_ctors(img, nm)
        log("catalog: %d vtables, %d classes, %d vtable pointers from ctors (%.1fs)" % (
            len(cat.vts), len(cat.by_cls), len(cat.vptr), time.time() - t0))
        return cat

    def scan_ctors(self, img, nm):
        """vptr[(class, offset)] = vtable: each named ctor's stores of its own class's vtables into `this`."""
        sda = B.find_sda(img)
        shifted = []
        for a, n, full in nm.syms:
            if n < 8 or not full.startswith("__ct/"):
                continue
            cls = nm.split(a)[0]
            if cls not in self.by_cls:
                continue
            b = img.read(a, n)
            if not b:
                continue
            this = {3: 0}           # register -> offset from this
            addr = {}               # register -> constant / address
            for k, w in enumerate(struct.unpack(">%dI" % (len(b) // 4), b)):
                i = B.decode(w, a + 4 * k)
                mn = i.mn
                if mn == "addis" and i.ra == 0:
                    addr[i.rd] = (i.simm << 16) & MASK
                    this.pop(i.rd, None)
                elif mn == "addi" and i.ra in addr:
                    addr[i.rd] = (addr[i.ra] + i.simm) & MASK
                    this.pop(i.rd, None)
                elif mn == "addi" and i.ra in (2, 13) and sda[0 if i.ra == 2 else 1]:
                    addr[i.rd] = (sda[0 if i.ra == 2 else 1] + i.simm) & MASK
                    this.pop(i.rd, None)
                elif mn == "addi" and i.ra in this:
                    this[i.rd] = this[i.ra] + i.simm
                    addr.pop(i.rd, None)
                elif mn == "or" and i.rs == i.rb:
                    if i.rs in this:
                        this[i.ra] = this[i.rs]
                    else:
                        this.pop(i.ra, None)
                    if i.rs in addr:
                        addr[i.ra] = addr[i.rs]
                    else:
                        addr.pop(i.ra, None)
                elif mn == "stw" and i.ra in this and i.rt in addr:
                    vt = addr[i.rt]
                    if vt in self.vts and self.vts[vt][0] == cls:
                        self.vptr[(cls, this[i.ra] + i.d)] = vt
                    else:
                        # a pointer a few words before one of the class's vtables (soGroundModuleImpl +8 holds its
                        # primary vtable - 8): calls through it index from there; kept as a shifted copy
                        for delta in range(4, 0x44, 4):
                            v0 = vt + delta
                            if v0 in self.vts and self.vts[v0][0] == cls:
                                n = len(self.vts[v0][2]) + delta // 4
                                ents = [img.w32(vt + 8 + 4 * k) or 0 for k in range(n)]
                                shifted.append((vt, (cls, self.vts[v0][1], ents)))
                                self.vptr[(cls, this[i.ra] + i.d)] = vt
                                break
                elif mn in ("bl", "bcctrl"):
                    keep3 = this.get(3) == 0
                    for r_ in list(this):
                        if 3 <= r_ <= 12 or r_ == 0:
                            del this[r_]
                    for r_ in list(addr):
                        if 3 <= r_ <= 12 or r_ == 0:
                            del addr[r_]
                    if keep3:
                        this[3] = 0         # a ctor returns this
                elif mn in ("bclr",) and i.bo & 0x14 == 0x14:
                    break
                else:
                    for r_ in B.ud(i)[1]:
                        if r_[0] == "r" and r_[1:].isdigit():
                            this.pop(int(r_[1:]), None)
                            addr.pop(int(r_[1:]), None)
        for vt, info in shifted:
            if vt not in self.vts:
                self.vts[vt] = info       # not in by_cls: no subobject starts there
        self.finish()

    def finish(self):
        self.slots = {}
        for vt, (c, off, ents) in self.vts.items():
            for k, fn in enumerate(ents):
                if fn:
                    self.slots.setdefault(fn, []).append((vt, 8 + 4 * k))
        self.derived = {}
        for c, bs in self.bases.items():
            for b, o in bs:
                self.derived.setdefault(b, set()).add(c)

    def vtable(self, cls, sub=0):
        """cls's vtable for its subobject at offset sub (the RTTI offset-to-top)."""
        return self.by_cls.get(cls, {}).get(sub)

    def vtable_at(self, cls, voff):
        """The vtable whose pointer sits at voff in a cls object. MWCC puts a class's vtable pointer after the data
        members of its first polymorphic base (StageObject's at +0x3C, after gfTask's), so this is read from the
        ctors' stores (vptr), inherited through the RTTI bases, else taken as the subobject's start."""
        key = (cls, voff)
        cache = self.__dict__.setdefault("_vat", {})
        if key in cache:
            return cache[key]
        res = self.vptr.get(key)
        bnames = {b for b, bo in self.bases.get(cls, [])}
        if res is None:
            for b, bo in [(cls, 0)] + list(self.bases.get(cls, [])):
                if (b, voff - bo) in self.vptr:
                    res = self.vtable(cls, bo)
                    if res is not None:
                        break
        if res is None and not any(c == cls or c in bnames for c, o in self.vptr):
            res = self.vtable(cls, voff)
        cache[key] = res
        return res

    def entry(self, cls, voff, off):
        """The function in the slot at off of the vtable whose pointer is at voff in a cls object."""
        vt = self.vtable_at(cls, voff)
        if vt is None:
            return None
        ents = self.vts[vt][2]
        k = (off - 8) // 4
        return ents[k] if 0 <= k < len(ents) and off >= 8 else None

    def has_vptr(self, cls, voff):
        """A vtable pointer lives at voff in cls (or, for an abstract class whose vtable the linker dropped, in the
        classes derived from it)."""
        key = (cls, voff)
        hv = self.__dict__.setdefault("_hv", {})
        if key not in hv:
            res = self.vtable_at(cls, voff) is not None
            if not res:
                for d in self.derived.get(cls, ()):
                    bo = self.base_off(d, cls)
                    if bo is not None and self.vtable_at(d, bo + voff) is not None:
                        res = True
                        break
            hv[key] = res
        return hv[key]

    def primary_voff(self, cls):
        """Where cls's primary vtable pointer sits (from cls's ctor, else a class that has cls as its primary base)."""
        vt = self.vtable(cls, 0)
        v = self.voff_of(cls, vt) if vt else None
        if v is None:
            for d in sorted(self.derived.get(cls, ())):
                if self.base_off(d, cls) == 0 and self.vtable(d, 0):
                    v = self.voff_of(d, self.vtable(d, 0))
                    if v is not None:
                        break
        return v

    def voff_of(self, cls, vt):
        """Where in a cls object the pointer to its vtable vt sits."""
        cands = {o for c, o in self.vptr if c == cls}
        for b, bo in self.bases.get(cls, []):
            cands |= {o + bo for c, o in self.vptr if c == b}
        for o in sorted(cands | {self.vts[vt][1]}):
            if self.vtable_at(cls, o) == vt:
                return o
        return None

    def sub_of(self, cls, voff):
        """The subobject (offset to top) whose vtable pointer is at voff in cls, None if unknown."""
        vt = self.vtable_at(cls, voff)
        if vt is not None:
            return self.vts[vt][1]
        for d in self.derived.get(cls, ()):
            bo = self.base_off(d, cls)
            if bo is not None:
                v2 = self.vtable_at(d, bo + voff)
                if v2 is not None:
                    return self.vts[v2][1] - bo
        return None

    def slot_targets(self, cls, voff, off):
        """{function: [classes]} a virtual call through the vtable pointer at voff of a cls, entry off, can
        reach: cls's own entry and each derived class's."""
        out = {}
        fn = self.entry(cls, voff, off)
        if fn:
            out.setdefault(fn, []).append(cls)
        for d in sorted(self.derived.get(cls, ())):
            bo = self.base_off(d, cls)
            if bo is not None:
                f2 = self.entry(d, bo + voff, off)
                if f2:
                    out.setdefault(f2, []).append(d)
        return out

    def ancestors(self, cls):
        """[(base, offset)] including (cls, 0)."""
        return [(cls, 0)] + list(self.bases.get(cls, []))

    def is_a(self, cls, base):
        return cls == base or any(b == base for b, o in self.bases.get(cls, []))

    def base_off(self, cls, base):
        if cls == base:
            return 0
        for b, o in self.bases.get(cls, []):
            if b == base:
                return o
        return None


class Code:
    """Is an address code: a REL module's .text, or a function the map names in the DOL."""

    def __init__(self, img, nm):
        import bisect
        self.bisect = bisect
        rs = []
        for mid, secs in img.modules:
            if len(secs) > 1 and secs[1][0] and secs[1][1]:
                rs.append((secs[1][0], secs[1][0] + secs[1][1]))
        for a, n, full in nm.syms:
            if n and a < 0x80600000:
                rs.append((a, a + n))
        rs.sort()
        merged = []
        for a, e in rs:
            if merged and a <= merged[-1][1]:
                merged[-1][1] = max(merged[-1][1], e)
            else:
                merged.append([a, e])
        self.lo = [m[0] for m in merged]
        self.hi = [m[1] for m in merged]

    def is_code(self, a):
        if a & 3 or not 0x80000000 <= a < 0x81800000:
            return False
        k = self.bisect.bisect_right(self.lo, a) - 1
        return k >= 0 and a < self.hi[k]


def catalog(img, nm):
    """The dump's catalog, from the cache when it has one."""
    c = getattr(nm, "_catalog", None)
    if c is not None:
        return c
    name = "catalog_%s_%s.pkl" % (dump_key(img), file_key(__file__))
    c = cache_load(name)
    if not isinstance(c, Catalog):
        c = Catalog.build(img, nm)
        cache_save(name, c, "catalog_%s_" % dump_key(img))
    nm._catalog = c
    return c


# --- struct layouts (research/brawl/structs.toml) ---------------------------------------------------

class Layouts:
    """Field names and pointer types per class, from structs.toml; lookups follow the catalog's bases."""

    def __init__(self, path=STRUCTS):
        self.path = path
        self.classes = {}       # class -> {"size":, "bases": [(b, o)], "fields": {off: dict}}
        if os.path.exists(path):
            try:
                import tomllib
                with open(path, "rb") as f:
                    data = tomllib.load(f)
            except Exception as e:      # a broken file must not stop the lifter
                log("cannot read %s: %s" % (path, e))
                data = {}
            for cls, d in data.items():
                if not isinstance(d, dict):
                    continue
                fields = {}
                for fd in d.get("fields", []):
                    if isinstance(fd, dict) and "off" in fd:
                        fields[int(fd["off"])] = fd
                bases = []
                for b in d.get("bases", []):
                    m = re.fullmatch(r"(.+)@(?:0x)?([0-9a-fA-F]+)", b)
                    if m:
                        bases.append((m.group(1), int(m.group(2), 16)))
                self.classes[cls] = {"size": d.get("size"), "bases": bases, "fields": fields}
        self.cat = None

    def chain(self, cls):
        """(class, offset) pairs whose fields this class holds: itself, its bases (catalog, else the file's)."""
        out = [(cls, 0)]
        bs = self.cat.bases.get(cls) if self.cat else None
        if not bs:
            bs = self.classes.get(cls, {}).get("bases", [])
        out.extend(bs)
        return out

    def field(self, cls, off):
        """The field dict at this exact offset of cls (or of a base holding it), None if unknown."""
        if not cls:
            return None
        for c, o in self.chain(cls):
            d = self.classes.get(c)
            if d and off - o in d["fields"]:
                return d["fields"][off - o]
        return None

    def name(self, cls, off):
        f = self.field(cls, off)
        return f.get("name") if f else None

    def ptr(self, cls, off):
        """The class a pointer field points to."""
        f = self.field(cls, off)
        if f:
            t = f.get("ty", "")
            if t.endswith("*"):
                return bare_class(t)
        return None


def layouts(nm):
    lay = getattr(nm, "_layouts", None)
    if lay is None:
        lay = nm._layouts = Layouts()
    return lay


# built-in pointer fields the scan needs before structs.toml exists (the file overrides nothing here: same facts)
BUILTIN_PTR = {("StageObject", 0x60): "soModuleAccesser", ("soModuleAccesser", 0x8): "StageObject",
               ("soModuleAccesser", 0xD8): "soModuleEnumeration"}


# --- the index ----------------------------------------------------------------------------------

class Index:
    def __init__(self):
        self.funcs = {}         # start -> (end, class or "", method label)
        self.calls = {}         # target -> [(site, caller)]
        self.vcalls = {}        # (class, subobject, slot offset) -> [(site, caller)]
        self.fields = {}        # class -> {offset: [(site, caller, 'R'|'W', kind, value source)]}
        self.data = {}          # address -> [(site, caller, 'R'|'W'|'&', kind)]
        self.ptrs = {}          # (class, offset) -> {pointee class or '?': count}
        self.news = {}          # class -> [(size, site)]
        self.embeds = {}        # (class, offset) -> {class: [site]}
        self.meta = {}

    def add(self, d, k, v):
        d.setdefault(k, []).append(v)


class Scanner:
    """One linear pass per function with a small register type tracker (see the module docstring)."""

    def __init__(self, img, nm, cat, lay):
        self.img, self.nm, self.cat, self.lay = img, nm, cat, lay
        self.sda = B.find_sda(img)
        self.ix = Index()
        self.new_fns = set()
        for a, n, full in nm.syms:
            c, m = B.split_name(full)
            if m in ("__nw", "__nwa"):
                self.new_fns.add(a)
        self.helpers = B.HELPERS
        self.sig_cache = {}

    # -- names and signatures
    def split(self, a):
        return self.nm.split(a)

    def ret_class(self, cls, meth):
        key = (cls, meth)
        if key in self.sig_cache:
            return self.sig_cache[key]
        res = None
        if meth and re.fullmatch(r"get(\w+)Module", meth) and cls in ("soModuleAccesser", "soExternalValueAccesser",
                                                                      "ftExternalValueAccesser"):
            k = MODULE_SLOT.get(re.fullmatch(r"get(\w+)Module", meth).group(1))
            if k is not None:
                res = MODULE_CLASS[k]
        if res is None and cls and meth:
            s = self.nm.sig(cls, meth)
            if s:
                res = bare_class(s[0])
        self.sig_cache[key] = res
        return res

    @staticmethod
    def returns_struct(ins):
        """An undeclared getter that writes floats to r3+0 and r3+4 and never reads through r3: it returns a struct
        through the hidden pointer, and `this` is r4."""
        base = {3}
        st, ld = set(), False
        for i in ins[:64]:
            if i.mn == "or" and i.rs == i.rb and i.rs in base:
                base.add(i.ra)
            elif "kind" in i.f and "d" in i.f and i.ra in base:
                if i.st and i.kind in ("f", "ps"):
                    st.add(i.d)
                elif not i.st:
                    ld = True
            elif i.mn in ("bl", "bcctrl"):
                break
        return {0, 4} <= st and not ld

    def entry_types(self, a, cls, meth, ins=None):
        T = {}
        sig = self.nm.sig(cls, meth) if cls and meth else None
        static = bool(sig and sig[3]) or cls.endswith(("Utility", "Util")) or not cls
        g = 3
        if sig and B.STRUCT_RET.match(sig[0].strip()):
            g = 4                       # a struct returned through a hidden pointer in r3
        elif not sig and ins and re.match(r"(get|calc)", meth or "") and self.returns_struct(ins):
            g = 4
        if not static:
            T[g] = ("C", cls)
            g += 1
        if meth in UNIQ_SLOTS and "UniqProcess" in cls:
            T[4] = ("C", "soModuleAccesser")
            return T
        if sig:
            for p in sig[1]:
                ty = p.split("=")[0]
                words = ty.replace("*", " * ").replace("&", " & ").split()
                if any(w in B.PRIM_F for w in words) and "*" not in ty and "&" not in ty:
                    continue
                if g > 10:
                    break
                c = bare_class(" ".join(w for w in words[:-1] if w) if len(words) > 2 else ty)
                if c:
                    T[g] = ("C", c)
                g += 1
        return T

    def owner_class(self, cls):
        """The owner of a uniq process / module of class wnX... or ftX...: the object class X when catalogued."""
        m = re.match(r"((?:wn|ft)[A-Z]\w*?)(?:StatusUniqProcess|Transactor|Kinetic|ModuleAccesser)", cls or "")
        if m and m.group(1) in self.cat.by_cls:
            return m.group(1)
        return None

    def functions(self):
        """(start, end, class, method) of every function: the map's (DOL, sora_melee, other mapped modules), then
        each other REL module's FuncIndex."""
        out = []
        mapped_mods = set()
        for a, n, full in self.nm.syms:
            if n < 4:
                continue
            m = self.img.module_of(a)
            if m:
                if m[1] != 1:
                    continue
                mapped_mods.add(m[0])
            elif not 0x80004000 <= a < 0x80600000:
                continue
            c, meth = self.split(a)
            out.append((a, a + n, c, meth))
        for mid, secs in self.img.modules:
            if mid in mapped_mods or len(secs) < 2 or not secs[1][1]:
                continue
            fi = self.nm.funcs(mid)
            for a in fi.starts:
                e = fi.ends.get(a, a + 4)
                c, meth = "", None
                for vt, off in self.cat.slots.get(a, [])[:1]:
                    c = self.cat.vts[vt][0]
                    k = (off - 8) // 4
                    meth = UNIQ_SLOTS[k] if "UniqProcess" in c and 0 <= k < len(UNIQ_SLOTS) else "vf%x" % off
                    if self.cat.vts[vt][1]:
                        c = ""          # a secondary vtable's thunk target: `this` is not the class start
                out.append((a, e, c, meth))
        return out

    def build(self):
        t0 = time.time()
        fns = self.functions()
        for a, e, c, m in fns:
            self.ix.funcs[a] = (e, c, m or "")
        n = 0
        for a, e, c, m in fns:
            try:
                n += self.scan(a, e, c, m)
            except Exception as ex:      # one odd function must not lose the index
                if os.environ.get("BRAWL_LIFT_DEBUG"):
                    raise
                log("scan %08x failed: %s: %s" % (a, type(ex).__name__, ex))
        self.ix.meta = {"functions": len(fns), "instructions": n, "seconds": round(time.time() - t0, 1)}
        log("index: %d functions, %d instructions, %d field classes, %d data addresses (%.1fs)" % (
            len(fns), n, len(self.ix.fields), len(self.ix.data), time.time() - t0))
        return self.ix

    # -- one function
    def scan(self, f, end, cls, meth):  # noqa: C901
        img, ix, cat = self.img, self.ix, self.cat
        b = img.read(f, end - f)
        if not b:
            return 0
        ws = struct.unpack(">%dI" % (len(b) // 4), b)
        ins = [B.decode(w, f + 4 * k) for k, w in enumerate(ws)]
        leaders = set()
        defs = {}
        for i in ins:
            if i.mn in ("b", "bc") and f <= i.target < end:
                leaders.add(i.target)
            if i.mn == "b" or (i.mn in ("bclr", "bcctr") and i.bo & 0x14 == 0x14):
                leaders.add(i.a + 4)
            d = B.ud(i)[1]
            for r_ in d:
                if r_[0] == "r" and r_[1:].isdigit() and int(r_[1:]) >= 14:
                    if "kind" in i.f and not i.st and i.ra == 1:
                        continue                    # a restore from the stack
                    if i.mn in ("lmw",):
                        continue
                    defs[int(r_[1:])] = defs.get(int(r_[1:]), 0) + 1
        stable = {r_ for r_, n in defs.items() if n == 1}
        T = [None] * 32
        FT = [None] * 32
        for r_, t in self.entry_types(f, cls, meth, ins).items():
            T[r_] = t
        sda = {2: self.sda[0], 13: self.sda[1]}
        owner = self.owner_class(cls)
        ctr = None
        stack = {}
        lay = self.lay

        def ptr_of(c, off):
            p = BUILTIN_PTR.get((c, off))
            if p:
                return p
            if c == "soModuleEnumeration" and off % 4 == 0 and 0 <= off // 4 < len(MODULE_CLASS):
                return MODULE_CLASS[off // 4]
            return lay.ptr(c, off)

        def obj(t):
            """(class, offset inside it) of a register value pointing into an object, or None."""
            if t is None:
                return None
            if t[0] == "C":
                return t[1], 0
            if t[0] == "E":
                return t[1], t[2]
            return None

        def data_ref(addr, rw, kind, site):
            addr &= MASK
            r_ = img.region(addr)
            if r_ and r_[1] not in (".text", "heap"):
                ix.add(ix.data, addr, (site, f, rw, kind))

        def src_of(t):
            if t is None:
                return None
            if t[0] == "R":
                return t[1]
            if t[0] == "K":
                return t[1]
            if t[0] == "F":
                return "%s+0x%x" % (t[1], t[2])
            return None

        for i in ins:
            a = i.a
            if a in leaders:
                for r_ in range(32):
                    if r_ not in stable or r_ < 14:
                        if r_ not in (1, 2, 13):
                            T[r_] = None
                    FT[r_] = None
                ctr = None
            mn = i.mn
            fl = i.f
            if mn == "addi":
                ra, rd, simm = i.ra, i.rd, i.simm
                if ra == 0:
                    T[rd] = ("K", simm)
                elif ra in (2, 13) and sda.get(ra):
                    data_ref(sda[ra] + simm, "&", "a", a)
                    T[rd] = ("A", (sda[ra] + simm) & MASK)
                else:
                    t = T[ra]
                    o = obj(t)
                    if o:
                        T[rd] = ("C", o[0]) if o[1] + simm == 0 else ("E", o[0], o[1] + simm)
                    elif t and t[0] == "H":
                        v = (t[1] + simm) & MASK
                        data_ref(v, "&", "a", a)
                        T[rd] = ("A", v)
                    elif t and t[0] == "A":
                        T[rd] = ("A", (t[1] + simm) & MASK)
                    elif ra == 1:
                        T[rd] = ("S", simm)
                    else:
                        T[rd] = None
                continue
            if mn == "addis":
                T[i.rd] = ("H", (i.simm << 16) & MASK) if i.ra == 0 else None
                continue
            if mn == "ori" and T[fl["rs"]] and T[fl["rs"]][0] == "H":
                v = T[fl["rs"]][1] | fl["uimm"]
                T[fl["ra"]] = ("A", v)
                continue
            if mn == "or" and fl["rs"] == fl["rb"]:
                T[fl["ra"]] = T[fl["rs"]]
                continue
            if mn == "fmr":
                FT[fl["fd"]] = FT[fl["fb"]]
                continue
            if "kind" in fl and "d" in fl and mn not in ("psq_l", "psq_lu", "psq_st", "psq_stu") or \
                    mn in ("psq_l", "psq_st", "psq_lu", "psq_stu"):
                kind = fl["kind"]
                ra, rt, d = fl["ra"], fl["rt"], fl["d"]
                isf = kind in ("f", "d", "ps")
                st = fl["st"]
                t = T[ra] if ra else None
                val = None
                if st:
                    val = FT[rt] if isf else T[rt]
                if ra == 1:
                    if st:
                        stack[d] = val
                    elif not isf:
                        T[rt] = stack.get(d)
                    else:
                        FT[rt] = None
                    if fl["upd"]:
                        T[1] = None
                    continue
                if ra in (2, 13) and sda.get(ra):
                    data_ref(sda[ra] + d, "W" if st else "R", kind, a)
                    if not st:
                        if isf:
                            FT[rt] = None
                        else:
                            T[rt] = None
                    continue
                o = obj(t)
                if o:
                    c, off = o[0], o[1] + d
                    if not st and kind == "w" and cat.has_vptr(c, off):
                        T[rt] = ("V", c, off)       # the vtable pointer of a subobject
                    else:
                        ix.fields.setdefault(c, {}).setdefault(off, []).append(
                            (a, f, "W" if st else "R", kind, src_of(val) if st else None))
                        if not st:
                            if isf:
                                FT[rt] = ("F", c, off)
                            else:
                                p = None
                                if kind == "w":
                                    p = ptr_of(c, off)
                                    if c == "soModuleAccesser" and off == 8 and owner:
                                        p = owner
                                T[rt] = ("C", p) if p else ("F", c, off)
                elif t and t[0] in ("H", "A"):
                    data_ref(t[1] + d, "W" if st else "R", kind, a)
                    if not st:
                        if isf:
                            FT[rt] = None
                        else:
                            T[rt] = ("G", (t[1] + d) & MASK) if kind == "w" else None
                elif t and t[0] == "V" and not st:
                    T[rt] = ("VF", t[1], t[2], d)
                elif t and t[0] == "F" and not st:
                    ix.ptrs.setdefault((t[1], t[2]), {}).setdefault("?", 0)
                    ix.ptrs[(t[1], t[2])]["?"] += 1
                    if isf:
                        FT[rt] = None
                    else:
                        T[rt] = None
                elif not st:
                    if isf:
                        FT[rt] = None
                    else:
                        T[rt] = None
                if fl["upd"] and ra:
                    T[ra] = ("E", o[0], o[1] + d) if o else None
                continue
            if "kind" in fl and "rb" in fl:            # indexed
                kind = fl["kind"]
                ra, rb, rt = fl["ra"], fl["rb"], fl["rt"]
                for base in (ra, rb):
                    t = T[base] if base else None
                    if t and t[0] in ("A", "H"):
                        data_ref(t[1], "W" if fl["st"] else "R", kind, a)
                        break
                if not fl["st"]:
                    if kind in ("f", "d", "ps", "i"):
                        FT[rt] = None
                    else:
                        T[rt] = None
                if fl["upd"]:
                    T[ra] = None
                continue
            if mn == "mtctr":
                ctr = T[fl["rt"]]
                continue
            if mn in ("bl", "bcctrl") or (mn == "b" and not f <= i.target < end):
                if mn == "bl" and i.target in self.helpers:
                    continue
                r3 = T[3]
                ret = None
                fret = None
                if mn == "bcctrl":
                    if ctr and ctr[0] == "VF":
                        c, sub, slot = ctr[1], ctr[2], ctr[3]
                        ix.add(ix.vcalls, (c, sub, slot), (a, f))
                        fn = cat.entry(c, sub, slot) or next(iter(cat.slot_targets(c, sub, slot)), None)
                        if fn:
                            fc, fm = self.split(fn)
                            if fc and fm:
                                rc = self.ret_class(fc, fm)
                                ret = ("C", rc) if rc else ("R", fm)
                                fret = ("R", fm)
                else:
                    tgt = i.target
                    ix.add(ix.calls, tgt, (a, f))
                    fc, fm = self.split(tgt)
                    if tgt in self.new_fns:
                        sz = T[3]
                        ret = ("N", sz[1]) if sz and sz[0] == "K" else None
                    elif fm == "__dynamic_cast":
                        t6 = T[6]
                        dc = cat.rtti.get(t6[1]) if t6 and t6[0] == "A" else None
                        src = obj(T[3])
                        if dc and src and cat.is_a(src[0], dc) and src[1] == 0:
                            dc = src[0]              # a cast to a base of what it already is
                        ret = ("C", dc) if dc else None
                    elif fc and fm:
                        sig = self.nm.sig(fc, fm)
                        member = not (sig and sig[3]) and not fc.endswith(("Utility", "Util"))
                        if member and r3:
                            if fm == "__ct":
                                if r3[0] == "N":
                                    ix.add(ix.news, fc, (r3[1], a))
                                elif r3[0] == "E":
                                    ix.embeds.setdefault((r3[1], r3[2]), {}).setdefault(fc, []).append(a)
                                elif r3[0] == "C" and r3[1] != fc:
                                    ix.embeds.setdefault((r3[1], 0), {}).setdefault(fc, []).append(a)
                            if r3[0] == "F":
                                ix.ptrs.setdefault((r3[1], r3[2]), {}).setdefault(fc, 0)
                                ix.ptrs[(r3[1], r3[2])][fc] += 1
                        rc = self.ret_class(fc, fm)
                        if rc:
                            ret = ("C", rc)
                        elif fm:
                            ret = ("R", fm)
                            fret = ("R", fm)
                    if mn == "b":
                        continue
                for r_ in (0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
                    T[r_] = None
                for r_ in range(14):
                    FT[r_] = None
                T[3] = ret
                FT[1] = fret
                ctr = None
                continue
            # anything else: what it defines is unknown
            if mn in ("b", "bc", "bclr", "bcctr", "cmpi", "cmpli", "cmp", "cmpl", "fcmpu", "fcmpo"):
                continue
            for r_ in B.ud(i)[1]:
                if r_[0] == "r" and r_[1:].isdigit():
                    T[int(r_[1:])] = None
                elif r_[0] == "f" and r_[1:].isdigit():
                    FT[int(r_[1:])] = None
        return len(ins)


def index(img, nm, build=True):
    """The dump's index (cached by the dump's and structs.toml's hashes)."""
    ix = getattr(nm, "_index", None)
    if ix is not None:
        return ix
    name = "index_%s_%s_%s.pkl" % (dump_key(img), file_key(STRUCTS), file_key(__file__))
    ix = cache_load(name)
    if not isinstance(ix, Index):
        if not build:
            return None
        cat = catalog(img, nm)
        lay = layouts(nm)
        lay.cat = cat
        ix = Scanner(img, nm, cat, lay).build()
        cache_save(name, ix, "index_%s_" % dump_key(img))
    nm._index = ix
    return ix


# --- BrawlHeaders member layouts (tier 4), through clang ---------------------------------------------

HDR_TMP = os.environ.get("BRAWL_XREF_TMP", "/tmp/smashengine/lift_xref/hdr")
PRIM_SIZE = {"_Bool": 1, "bool": 1, "char": 1, "u8": 1, "s8": 1, "signed char": 1, "unsigned char": 1, "short": 2,
             "u16": 2, "s16": 2, "unsigned short": 2, "int": 4, "u32": 4, "s32": 4, "unsigned int": 4, "long": 4,
             "unsigned long": 4, "float": 4, "f32": 4, "double": 8, "f64": 8, "u64": 8, "s64": 8,
             "long long": 8, "unsigned long long": 8}
JUNK_NAME = re.compile(r"^(?:m_)?_*(?:spacer\w*|pad\w*|unk\w*|0x[0-9a-fA-F]+|[0-9a-fA-F]+|field\w*|_\d+|x[0-9a-fA-F]{2,})$",
                       re.I)


def headers_key():
    inc = os.path.join(B.HEADERS, "Brawl", "Include")
    h = hashlib.blake2b(digest_size=6)
    for dp, dn, fs in os.walk(inc):
        dn.sort()
        for f in sorted(fs):
            p = os.path.join(dp, f)
            try:
                st = os.stat(p)
            except OSError:
                continue
            h.update(("%s %d %d\n" % (p, st.st_size, int(st.st_mtime))).encode())
    return h.hexdigest()


def norm_cls(t):
    t = re.sub(r"\b(class|struct|union|enum)\s+", "", t).strip()
    return re.sub(r"\s*([<>,])\s*", r"\1", t).replace(" *", "*")


def parse_layouts(text):
    """clang -fdump-record-layouts output -> {class: {"size": n, "fields": [(off, type, name, in_class)]}}."""
    out = {}
    blocks = text.split("*** Dumping AST Record Layout")
    line_re = re.compile(r"^\s*(\d+)(?::(\d+)-(\d+))? \|( +)(.*)$")
    for blk in blocks[1:]:
        size = None
        entries = []
        for ln in blk.split("\n"):
            m = line_re.match(ln)
            if m:
                entries.append((int(m.group(1)), m.group(2) is not None, (len(m.group(4)) - 1) // 2,
                                m.group(5).rstrip()))
                continue
            ms = re.search(r"\[sizeof=(\d+)", ln)
            if ms and size is None and entries:
                size = int(ms.group(1))
        if not entries:
            continue
        mr = re.match(r"(?:class|struct|union) (.+)$", entries[0][3])
        if not mr:
            continue
        root = norm_cls(mr.group(1))
        if "(anonymous" in root or "::" in root or root in out:
            continue
        stack = []          # (depth, member name or None for a base, class of a base)
        fields = []
        vptrs = []
        for k, (off, isbit, depth, txt) in enumerate(entries[1:], 1):
            while stack and stack[-1][0] >= depth:
                stack.pop()
            nxt_depth = entries[k + 1][2] if k + 1 < len(entries) else -1
            mb = re.match(r"(?:class|struct) (.+?) \((?:primary )?(?:virtual )?base\)", txt)
            if mb:
                stack.append((depth, None, norm_cls(mb.group(1))))
                continue
            mv = re.match(r"\((.+) vtable pointer\)", txt)
            if mv:
                vptrs.append((off, norm_cls(mv.group(1))))
                continue
            parts = txt.rsplit(" ", 1)
            ty, nm_ = (parts[0], parts[1]) if len(parts) == 2 else (txt, "")
            if nxt_depth > depth:
                stack.append((depth, nm_ if "(anonymous" not in txt else "", None))
                continue
            if isbit:
                continue
            path = [s[1] for s in stack if s[1]]
            name = ".".join(path + [nm_]) if nm_ else ".".join(path)
            owner = next((s[2] for s in reversed(stack) if s[2]), root)
            fields.append((off, norm_cls(ty), name, owner))
        out[root] = {"size": size, "fields": fields, "vptrs": vptrs}
    return out


def mwcc_fields(h, cat):
    """A clang (Itanium) layout moved to MWCC's: a class whose data members are declared before its first
    virtual function has its vtable pointer after them (gfTask's at +0x3C), where clang puts it first. Its members
    move down 4 bytes, up to where the dump's ctors put the pointer."""
    fields = h["fields"]
    for o, X in h.get("vptrs", []):
        r = cat.primary_voff(X) if cat else None
        if not r:
            continue
        fields = [(off - 4, ty, nm, own) if own == X and o + 4 <= off < o + r + 4 else (off, ty, nm, own)
                  for off, ty, nm, own in fields]
    return fields


def header_classes():
    inc = os.path.join(B.HEADERS, "Brawl", "Include")
    names, files = [], []
    for dp, dn, fs in os.walk(inc):
        dn.sort()
        for f in sorted(fs):
            if not f.endswith(".h"):
                continue
            p = os.path.join(dp, f)
            files.append(os.path.relpath(p, inc))
            prev = ""
            depth = 0
            for line in open(p, errors="replace"):
                m = re.match(r"(?:class|struct)\s+(\w+)\s*(?::[^;{]*)?\{", line)
                if m and "template" not in prev and depth == 0:
                    names.append(m.group(1))
                depth += line.count("{") - line.count("}")
                if line.strip():
                    prev = line
    return sorted(set(names)), files


def header_layouts(refresh=False):
    """{class: {"size", "fields", "vptrs", "alt"}} from BrawlHeaders through clang's record layouts (cached). The
    headers pad the empty soNull to 4 bytes for clang; MWCC gives it 4 bytes in some multiple-inheritance cases
    and none in others, so both are laid out: "alt" is the padded variant (recover() keeps the one the code fits)."""
    name = "headers_%s_%s.pkl" % (headers_key(), file_key(__file__))
    if not refresh:
        res = cache_load(name)
        if isinstance(res, dict):
            return res
    empty = clang_layouts(True)
    padded = clang_layouts(False)
    res = {}
    for c in set(empty) | set(padded):
        d = dict(empty.get(c) or padded[c])
        if c in padded and c in empty and padded[c]["fields"] != empty[c]["fields"]:
            d["alt"] = padded[c]
        res[c] = d
    log("headers: %d record layouts" % len(res))
    cache_save(name, res, "headers_")
    return res


def clang_layouts(empty_null):
    clang = os.environ.get("CLANGXX") or "clang++"
    H = B.HEADERS
    inc_dir = os.path.join(HDR_TMP, "inc_empty" if empty_null else "inc_padded")
    os.makedirs(os.path.join(inc_dir, "so"), exist_ok=True)
    with open(os.path.join(inc_dir, "decomp.h"), "w") as f:
        f.write("#pragma once\n#define CONCAT_(a,b) a##b\n#define CONCAT(a,b) CONCAT_(a,b)\n"
                "typedef unsigned long size_t;\ntypedef long ptrdiff_t;\n#define NULL 0\ntypedef int BOOL;\n"
                "typedef int UNKWORD;\ntypedef void UNKTYPE;\nenum { FALSE, TRUE };\n")
    null_h = os.path.join(inc_dir, "so", "so_null.h")
    if empty_null:
        src = open(os.path.join(H, "Brawl", "Include", "so", "so_null.h"), errors="replace").read()
        with open(null_h, "w") as f:
            f.write(src.replace("#ifndef __MWERKS__", "#if 0"))
    elif os.path.exists(null_h):
        os.remove(null_h)
    classes, files = header_classes()
    skip = set()
    text = ""
    tu = os.path.join(HDR_TMP, "tu_%s.cpp" % ("empty" if empty_null else "padded"))
    for attempt in range(60):
        inc = [p for p in files if p not in skip]
        with open(tu, "w") as f:
            for p in inc:
                f.write("#include <%s>\n" % p)
            for k, c in enumerate(classes):
                f.write("int __sz%d = sizeof(::%s);\n" % (k, c))
        cmd = [clang, "-target", "powerpc-unknown-eabi", "-std=c++11", "-fsyntax-only", "-ferror-limit=0", "-w",
               "-Xclang", "-fdump-record-layouts", "-nostdinc", "-include", os.path.join(inc_dir, "decomp.h"),
               "-I" + inc_dir, "-I" + os.path.join(H, "std", "Include"),
               "-I" + os.path.join(H, "Brawl", "Include"), "-I" + os.path.join(H, "OpenRVL", "include"),
               "-I" + os.path.join(H, "OpenRVL", "include", "stl"),
               "-I" + os.path.join(H, "OpenRVL", "include", "stl", "internal"),
               "-I" + os.path.join(H, "nw4r", "include"), "-I" + os.path.join(H, "utils", "include"),
               "-I" + os.path.join(H, "hk410", "include"), "-I" + os.path.join(H, "OpenRVL", "include", "revolution"),
               tu]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=900)
        except (OSError, subprocess.SubprocessError) as e:
            log("clang failed: %s" % e)
            return {}
        text = r.stdout
        if "fatal error:" not in r.stderr:
            break
        # drop the header of the TU that led to the fatal error and retry
        bad = None
        for ln in r.stderr.split("\n"):
            m = re.match(r"In file included from %s:(\d+):" % re.escape(tu), ln) or \
                re.match(r"%s:(\d+):\d+: fatal error" % re.escape(tu), ln)
            if m:
                bad = int(m.group(1))
            if "fatal error:" in ln:
                break
        if bad is None or bad > len(inc):
            break
        skip.add(inc[bad - 1])
    res = parse_layouts(text)
    if skip:
        log("headers (soNull %s): skipped %s" % ("empty" if empty_null else "padded", ", ".join(sorted(skip))))
    return res


def leaf_size(ty):
    t = ty.strip()
    if t.endswith("*"):
        return 4
    m = re.fullmatch(r"(.+?)\[(\d+)\]", t)
    if m:
        s = leaf_size(m.group(1))
        return s * int(m.group(2)) if s else None
    return PRIM_SIZE.get(t)


def leaf_float(ty):
    return ty.strip() in ("float", "double", "f32", "f64")


def expand_header(fields):
    """Header leaves -> {offset: [(type, name, owner)]}, arrays of primitives and pointers split into elements."""
    out = {}
    for off, ty, name, owner in fields:
        if name and JUNK_NAME.match(name.split(".")[-1].split("[")[0]):
            continue                # a spacer standing for members nobody named
        m = re.fullmatch(r"(.+?)\[(\d+)\]", ty)
        if m and leaf_size(m.group(1)) and int(m.group(2)) <= 64:
            es = leaf_size(m.group(1))
            for k in range(int(m.group(2))):
                out.setdefault(off + k * es, []).append((m.group(1), "%s[%d]" % (name, k), owner))
            continue
        out.setdefault(off, []).append((ty, name, owner))
    return out


def kind_fits(kind, ty):
    """An access of this kind reads a header member of this type: True, False, or None (type size unknown). A
    paired-single access reads a float (and the next); a word access may copy a float."""
    s = leaf_size(ty)
    if s is None:
        return None
    if kind == "ps":
        return leaf_float(ty) and s == 4
    if KIND_SIZE.get(kind) != s:
        return False
    if kind in ("f", "d"):
        return leaf_float(ty)
    return kind == "w" or not leaf_float(ty)


# --- struct recovery ------------------------------------------------------------------------------

CORE = re.compile(r"^(Fighter|StageObject|Weapon|wnSimple|soModuleAccesser|soModuleEnumeration|soArticle|"
                  r"ftKineticEnergy\w*|soKineticEnergy\w*|soKineticModule\w*|ftKineticModule\w*|soGroundModule\w*|"
                  r"soGroundShape\w*|soStatusModule\w*|ftStatusModule\w*|soMotionModule\w*|soPostureModule\w*|"
                  r"soWorkManageModule\w*|soGeneralWork\w*|soCollisionAttackModule\w*|soArticleManageModule\w*|"
                  r"soGenerateArticleManageModule\w*|soLinkModule\w*|soArticleMediator\w*|wnSimple\w*)$")


def trivial_access(img, fn, end):
    """The function is one load or store, a conversion at most, and blr."""
    loads = 0
    for a in range(fn, end, 4):
        i = B.decode(img.w32(a) or 0, a)
        if "kind" in i.f:
            loads += 1
        elif B.is_blr(i):
            return loads == 1 and a == end - 4
        elif i.mn.rstrip(".") not in ("extsb", "extsh", "rlwinm", "frsp", "fmr", "or", "neg", "fneg"):
            return False
    return False


def method_names(ix, cls, img=None):
    """Field names from a class's tiny getters/setters: getLr() { return this->+0x38; } -> 'lr'."""
    out = {}
    by_fn = {}
    for off, lst in ix.fields.get(cls, {}).items():
        for site, fn, rw, kind, src in lst:
            by_fn.setdefault(fn, []).append((off, rw, kind))
    for fn, lst in by_fn.items():
        end, c, m = ix.funcs.get(fn, (fn, "", ""))
        if c != cls or end - fn > 0xC or len(lst) != 1 or (img is not None and not trivial_access(img, fn, end)):
            continue                # only `lwz r3, off(r3); blr` (a conversion at most): the field itself
        mm = re.fullmatch(r"(get|set|is|on|off)([A-Z]\w*)", m or "")
        if not mm:
            continue
        verb, what = mm.group(1), mm.group(2)
        off = lst[0][0]
        if (verb in ("get", "is") and any(x[1] == "W" for x in lst)) or \
                (verb in ("set", "on", "off") and any(x[1] == "R" for x in lst)):
            continue
        name = verb + what if verb == "is" else what[0].lower() + what[1:]
        out.setdefault(off, set()).add((name, "%s::%s @%08x" % (B.short_cls(cls), m, fn)))
    return out


def name_agreement(hf, mnames):
    """(getter names whose field the header names alike at that offset, getter names the header puts elsewhere)."""
    def key(n):
        n = n.split(".")[-1].split("[")[0]
        return re.sub(r"^m_", "", n).lower().replace("_", "")
    where = {}
    for o, cs in hf.items():
        for t, n, _ in cs:
            if n:
                where.setdefault(key(n), set()).add(o)
    agree = clash = 0
    for off, names in mnames.items():
        for n, ev in names:
            k = key(n)
            if k in where:
                if off in where[k]:
                    agree += 1
                else:
                    clash += 1
    return agree, clash


def header_fit(h, cat, cls, acc):
    """(header members by offset, accessed offsets that fit them, offsets that don't)."""
    hf = expand_header(mwcc_fields(h, cat)) if h else {}
    good = bad = 0
    for off, lst in acc.items():
        kinds = {x[3] for x in lst}
        if hf and cat.has_vptr(cls, off) and off in hf:
            bad += 1                # the header puts a member where the code keeps a vtable pointer
            continue
        cands = hf.get(off, [])
        if not cands:
            if h and h.get("size") and off >= h["size"]:
                continue            # past the class's end: a derived class's field reached through a base pointer
            if any(o < off < o + (leaf_size(t) or 1) and not JUNK_NAME.match(n.split(".")[-1].split("[")[0])
                   for o, cs in hf.items() for t, n, _ in cs):
                bad += 1            # inside a header member (not a spacer standing for unknown members)
            continue
        if any(all(kind_fits(k, t) is not False for k in kinds) for t, _, _ in cands):
            good += 1
        else:
            bad += 1
    return hf, good, bad


def recover(img, nm, ix, cat, hdr, cls, old=None):
    """One class's layout: {"size", "size_src", "bases", "vtable", "header", "fields": {off: dict}}."""
    lay = {"fields": {}}
    acc = ix.fields.get(cls, {})
    sizes = {}
    for size, site in ix.news.get(cls, []):
        sizes.setdefault(size, []).append(site)
    if sizes:
        sz = max(sizes, key=lambda k: len(sizes[k]))
        lay["size"] = sz
        lay["size_src"] = "new(0x%x) then __ct @%08x" % (sz, sizes[sz][0])
    h = hdr.get(cls)
    if h and h.get("size"):
        lay["size_hdr"] = h["size"]
    lay["bases"] = list(cat.bases.get(cls, []))
    vt = cat.vtable(cls, 0)
    if vt:
        lay["vtable"] = vt
    # header names, checked against the accesses
    mnames = method_names(ix, cls, img)
    best = None
    for var in [h, h.get("alt")] if h else []:
        if not var:
            continue
        for shift in (0, 4, -4, 8, -8):
            v2 = dict(var)
            if shift:
                v2["fields"] = [(o + shift if own == cls else o, t, n, own) for o, t, n, own in var["fields"]]
            hf_, g_, b_ = header_fit(v2, cat, cls, acc)
            agree, clash = name_agreement(hf_, mnames)
            score = g_ - 2 * b_ + 3 * agree - 6 * clash - (1 if shift else 0)
            if best is None or score > best[0]:
                best = (score, hf_, g_, b_, agree, clash, shift)
    hf, good, bad, agree, clash, shift = best[1:] if best else ({}, 0, 0, 0, 0, 0)
    hdr_ok = bool(hf) and good >= 1 and bad * 4 <= good and not clash
    if hf and (good or bad):
        lay["header"] = "%d accessed offsets fit BrawlHeaders' members, %d don't%s%s%s" % (
            good, bad, ", %d getters agree" % agree if agree else "", ", %d disagree" % clash if clash else "",
            "" if hdr_ok else ": its names are not used")
        if shift and hdr_ok:
            lay["header"] += " (the class's own members %+d bytes from clang's layout of the header)" % shift

    offs = set(acc)
    for (c2, off2), d in ix.embeds.items():
        if c2 == cls and off2:
            offs.add(off2)
    if old:
        offs |= {o for o, fd in old.get("fields", {}).items() if fd.get("src") == "manual"}
    for off in sorted(offs):
        lst = acc.get(off, [])
        fd = {"off": off}
        # CodeWarrior zeroes a float with an integer store of 0: that store says nothing about the type
        if any(x[3] in ("f", "d") for x in lst):
            lst = [x for x in lst if not (x[2] == "W" and x[3] == "w" and x[4] == 0)] or lst
        kinds = sorted({x[3] for x in lst}, key=lambda k: (-KIND_SIZE.get(k, 0), k))
        ty = "|".join(dict.fromkeys(KIND_TYPE.get(k, k) for k in kinds))
        ptr = ix.ptrs.get((cls, off), {})
        named = {k: v for k, v in ptr.items() if k != "?"}
        if kinds == ["w"] and named:
            ty = max(named, key=named.get) + "*"
        elif kinds == ["w"] and (cls, off) in BUILTIN_PTR:
            ty = BUILTIN_PTR[(cls, off)] + "*"
        elif kinds == ["w"] and ptr:
            ty = "ptr"
        emb = ix.embeds.get((cls, off))
        if emb:
            ec = max(emb, key=lambda k: len(emb[k]))
            fd["embeds"] = "%s (__ct @%08x)" % (ec, emb[ec][0])
        if kinds == ["w"] and cat.has_vptr(cls, off) and all(x[2] == "W" for x in lst):
            ty = "vptr"
        if ty:
            fd["ty"] = ty
        name = src = None
        # 1. a getter/setter whose whole body is this access (BrawlHeaders' name wins when it has one)
        if off in mnames and len({n for n, _ in mnames[off]}) == 1:
            name, ev = sorted(mnames[off])[0]
            src = "method"
            fd["name_ev"] = ev
        # 2. the header's member, when the class's header fits the code
        if hdr_ok and off in hf:
            fit = [(t, n, o) for t, n, o in hf[off] if all(kind_fits(k, t) is not False for k in kinds)]
            if fit:
                t, n, o = fit[0]
                if t.endswith("*") and kinds == ["w"] and ty in ("u32", "ptr", ""):
                    pc = bare_class(t)
                    if pc:
                        fd["ty"] = pc + "*"
                leaf = n.split(".")[-1].split("[")[0] if n else ""
                if n and not JUNK_NAME.match(leaf):
                    name, src = n, "header"
                    if o != cls:
                        fd["in"] = o
        # 3. a guess from what is stored there
        if name is None:
            srcs = {x[4] for x in lst if x[2] == "W" and isinstance(x[4], str) and re.fullmatch(r"get[A-Z]\w*", x[4])}
            if len(srcs) == 1:
                g = next(iter(srcs))
                if not re.match(r"(Instance|Value|Int|Float|Param|Flag|Constant|Variable|Work)", g[3:]):
                    name, src = g[3].lower() + g[4:], "guess"
                    w = next(x for x in lst if x[2] == "W" and x[4] == g)
                    fd["name_ev"] = "stored from %s() in %s @%08x" % (g, nm.fn_label(w[1]), w[0])
        # a name set by hand wins (and keeps its note)
        if old and off in old.get("fields", {}) and old["fields"][off].get("src") == "manual":
            o_ = old["fields"][off]
            name, src = o_.get("name"), "manual"
            if o_.get("note"):
                fd["note"] = o_["note"]
        if name:
            fd["name"] = name
            fd["src"] = src
        reads = [x for x in lst if x[2] == "R"]
        writes = [x for x in lst if x[2] == "W"]
        fd["nr"], fd["nw"] = len(reads), len(writes)
        ctor = [x for x in writes if ix.funcs.get(x[1], (0, "", ""))[2] == "__ct"]
        if ctor:
            fd["init"] = "%s @%08x" % (nm.fn_label(ctor[0][1]), ctor[0][0])
        if writes:
            w = next((x for x in writes if x not in ctor), writes[0])
            if w not in ctor:
                fd["w"] = "%s @%08x" % (nm.fn_label(w[1]), w[0])
        if reads:
            fd["r"] = "%s @%08x" % (nm.fn_label(reads[0][1]), reads[0][0])
        lay["fields"][off] = fd
    return lay


def core_classes(ix, cat, hdr):
    names = {c for c in set(ix.fields) | set(cat.by_cls) if CORE.match(c)}
    out = set(names)
    for c in names:
        for b, o in cat.bases.get(c, []):
            if b in ix.fields and not b.startswith(("soEvent", "gfTask")):
                out.add(b)
    return sorted(c for c in out if c in ix.fields)


def toml_str(s):
    return '"' + str(s).replace("\\", "\\\\").replace('"', '\\"') + '"'


HEADER_TEXT = """# Brawl (RSBE01 rev 2) struct layouts recovered from the game's code in a RAM dump. Generated by
# `tools/brawl_lift.py DUMP structs --write` (research/brawl/lift.md), then curated. brawl_lift.py prints a named
# field as `this->name/*+0x38*/`; brawl_xref.py types the registers that pointer fields are loaded into.
#
# Per class: size (operator new's argument before the ctor), size_hdr (BrawlHeaders' sizeof, tier 4), bases
# (RTTI, `Class@offset`), vtable (its address in the dump: sora_melee loads at fixed addresses), header (how many
# accessed offsets fit BrawlHeaders' members), then one line per offset the code reads or writes through a pointer
# known to be that class: ty (from the loads and stores: f32, u32, u8, ...; `C*` when the value is passed as a C
# `this` or the header says so; `ptr` when only dereferenced; `a|b` mixed widths), nr/nw (reads and writes the index
# saw), init (the ctor's write), w/r (a writer and a reader to start from; `brawl_lift.py DUMP xref field CLASS OFF`
# lists them all), embeds (a ctor run on this+off). An offset accessed through a base class shows under the base.
# Offsets, widths and types are what the instructions do. Names are tier 4 or guesses (DESIGN §3); src says which:
#   method  a getter/setter in BrawlFuncMap whose whole body is this access (getLr -> lr)
#   header  the member at this offset in BrawlHeaders (clang's record layout of the header), for classes whose
#           header fits the accesses
#   guess   from what is stored there (a getX() result -> x): read the evidence (name_ev) before relying on it
#   manual  set by hand (note says why); regeneration keeps it
# Unnamed offsets are fine. Claim brawl.code.structs.
"""


def write_structs(path, lays, meta):
    keyorder = ["off", "ty", "name", "src", "in", "embeds", "nr", "nw", "init", "w", "r", "name_ev", "note"]
    out = [HEADER_TEXT + "# " + meta, ""]
    for cls in sorted(lays):
        L = lays[cls]
        out.append("[%s]" % (cls if re.fullmatch(r"[A-Za-z0-9_]+", cls) else toml_str(cls)))
        if L.get("size") is not None:
            out.append("size = 0x%x" % L["size"])
            out.append("size_src = %s" % toml_str(L.get("size_src", "")))
        if L.get("size_hdr") is not None:
            out.append("size_hdr = 0x%x" % L["size_hdr"])
        bs = [(b, o) for b, o in L.get("bases", []) if not b.startswith("soEventObserver<")]
        if bs:
            out.append("bases = [%s]" % ", ".join(toml_str("%s@0x%x" % (b, o)) for b, o in bs))
        if L.get("vtable"):
            out.append("vtable = 0x%08x" % L["vtable"])
        if L.get("header"):
            out.append("header = %s" % toml_str(L["header"]))
        out.append("fields = [")
        for off in sorted(L["fields"]):
            fd = L["fields"][off]
            parts = []
            for k in keyorder:
                if k not in fd:
                    continue
                v = fd[k]
                if k == "off":
                    parts.append("off = 0x%x" % v)
                elif isinstance(v, int):
                    parts.append("%s = %d" % (k, v))
                else:
                    parts.append("%s = %s" % (k, toml_str(v)))
            out.append("  { %s }," % ", ".join(parts))
        out.append("]")
        out.append("")
    with open(path, "w") as f:
        f.write("\n".join(out))


# --- queries --------------------------------------------------------------------------------------

def ins_text(img, a):
    w = img.w32(a)
    return B.asm_text(B.decode(w, a)) if w is not None else "?"


class Queries:
    def __init__(self, ss, opts):
        self.ss, self.img, self.nm, self.opts = ss, ss.img, ss.nm, opts
        self.cat = catalog(self.img, self.nm)
        self.ix = index(self.img, self.nm)
        self.lifted = {}
        self.out = ss.out

    def label(self, f):
        return self.nm.fn_label(f)

    def lift_lines(self, f):
        """The lifted function's lines (each function lifted once)."""
        if f not in self.lifted:
            sub = B.Session(self.img, self.nm, self.opts)
            sub.lift_fn(f, self.label(f))
            self.lifted[f] = "\n".join(sub.out).split("\n")[1:]
        return self.lifted[f]

    def show_lines(self, f, pats, limit=3):
        if getattr(self.opts, "no_lift", False):
            return
        rx = re.compile("|".join(pats))
        hits = [l.strip() for l in self.lift_lines(f) if rx.search(l) and not l.lstrip().startswith("#")]
        for l in hits[:limit]:
            self.out.append("     | " + (l if len(l) <= 160 else l[:157] + "..."))
        if len(hits) > limit:
            self.out.append("     | (+%d more lines)" % (len(hits) - limit))

    # -- callers of a function
    def func(self, what):
        ix, cat = self.ix, self.cat
        targets = self.ss.resolve(what)
        for t in targets[:8]:
            vts = cat.slots.get(t, [])
            real = [(vt, off) for vt, off in vts if cat.vtable(cat.vts[vt][0], cat.vts[vt][1]) == vt]
            vt_txt = ", ".join("%s%s+0x%x" % (B.short_cls(cat.vts[vt][0]), "(sub 0x%x)" % cat.vts[vt][1]
                                               if cat.vts[vt][1] else "", off) for vt, off in real[:4])
            if len(real) > 4:
                vt_txt += " +%d" % (len(real) - 4)
            self.out.append("# %s @%08x%s" % (self.label(t), t, " (vt %s)" % vt_txt if real else ""))
            sites = [(a, c, "bl", "") for a, c in ix.calls.get(t, [])]
            # virtual calls through the slot: recorded as (static class, vtable pointer offset, slot); one reaches t
            # when the static class is t's vtable's class or a base of it at the same subobject
            want = {}
            for vt, off in vts:
                k, sub = cat.vts[vt][0], cat.vts[vt][1]
                for c, b in cat.ancestors(k):
                    if sub - b >= 0:
                        want.setdefault((c, off), set()).add(sub - b)
            for (c, voff, off), lst in ix.vcalls.items():
                subs = want.get((c, off))
                if not subs:
                    continue
                sub_c = cat.sub_of(c, voff)
                if (sub_c if sub_c is not None else voff) not in subs:
                    continue
                n = len(cat.slot_targets(c, voff, off))
                for a, caller in lst:
                    sites.append((a, caller, "virtual", "%s vt+0x%x%s" % (
                        B.short_cls(c), off, ", 1 of %d targets" % n if n > 1 else "")))
            seen = set()
            sites = [s for s in sites if not (s[0] in seen or seen.add(s[0]))]
            self.out.append("# %d call sites: %d bl, %d virtual" % (
                len(sites), sum(1 for s in sites if s[2] == "bl"), sum(1 for s in sites if s[2] != "bl")))
            for a, caller, how, extra in sorted(sites, key=lambda s: (s[2] != "bl", s[0]))[:self.opts.limit]:
                self.out.append(" %-7s @%08x  %s%s" % (how, a, self.label(caller), "  (" + extra + ")" if extra else ""))
            if len(sites) > self.opts.limit:
                self.out.append(" (+%d more: -n N)" % (len(sites) - self.opts.limit))

    # -- a class's field
    def field(self, cls, off):
        ix, cat = self.ix, self.cat
        lay = layouts(self.nm)
        lay.cat = cat
        fd = lay.field(cls, off)
        groups = [(cls, off, "")]
        for b, o in cat.bases.get(cls, []):
            if off - o >= 0 and off - o in ix.fields.get(b, {}) and (b, off - o, "") not in groups:
                groups.append((b, off - o, "through a %s* (a base%s: check the object is a %s)" % (
                    b, " at +0x%x" % o if o else "", cls)))
        for d in sorted(cat.derived.get(cls, ())):
            o = cat.base_off(d, cls)
            if o is not None and off + o in ix.fields.get(d, {}):
                groups.append((d, off + o, "in the derived %s" % d))
        total = sum(len(ix.fields.get(c, {}).get(o, [])) for c, o, _ in groups)
        nr = sum(1 for c, o, _ in groups for x in ix.fields.get(c, {}).get(o, []) if x[2] == "R")
        desc = ""
        if fd:
            desc = " %s%s" % (fd.get("ty", "?"), " %s (%s)" % (fd["name"], fd.get("src")) if fd.get("name") else "")
        self.out.append("# %s +0x%x%s: %d reads, %d writes" % (cls, off, desc, nr, total - nr))
        shown = set()
        n = 0
        for c, o, how in groups:
            if how:
                self.out.append("# +0x%x %s" % (o, how))
            for site, f, rw, kind, src in sorted(ix.fields.get(c, {}).get(o, []), key=lambda x: (x[2] != "W", x[0])):
                n += 1
                if n > self.opts.limit:
                    break
                self.out.append(" %s %-5s @%08x  %-24s %s%s" % (rw, KIND_TYPE.get(kind, kind), site,
                                                                 ins_text(self.img, site), self.label(f),
                                                                 "  <- " + src + "()" if isinstance(src, str) and src.startswith("get")
                                                                 else ""))
                if (f, o) not in shown:
                    shown.add((f, o))
                    self.show_lines(f, [r"/\*\+0x%x\*/" % o, r"\+0x%x\]" % o])
        if n > self.opts.limit:
            self.out.append(" (+%d more: -n N)" % (total - self.opts.limit))

    # -- static data
    def data(self, what):
        nm, ix = self.nm, self.ix
        a, size = B.parse_range(self.img, what, 4)
        if a is None:
            rev = {v: k for k, v in nm.globals.items()}
            if what not in rev:
                sys.exit("brawl_lift.py: xref data takes ADDR[:LEN] or a global's name (RSBE01.lst)")
            a, size = rev[what], 4
        hits = []
        for x in range(a, a + size):
            for site, f, rw, kind in ix.data.get(x, []):
                hits.append((x, site, f, rw, kind))
        reg = self.img.region(a)
        where = ("m%d %s" % reg if reg[0] is not None else reg[1]) if reg else "unmapped"
        self.out.append("# %08x:%x (%s%s): %d reads, %d writes, %d address-takes" % (
            a, size, where, ", " + nm.globals[a] if a in nm.globals else "", sum(1 for h in hits if h[3] == "R"),
            sum(1 for h in hits if h[3] == "W"), sum(1 for h in hits if h[3] == "&")))
        shown = set()
        for x, site, f, rw, kind in sorted(hits, key=lambda h: ("W&R".index(h[3]), h[1]))[:self.opts.limit]:
            self.out.append(" %s %-5s %08x @%08x  %-24s %s" % (rw, KIND_TYPE.get(kind, "&"), x, site,
                                                                ins_text(self.img, site), self.label(f)))
            if (f, x) not in shown:
                shown.add((f, x))
                pats = [r"%08x" % x]
                if x in nm.globals:
                    pats.append(r"\b%s\b" % re.escape(nm.globals[x]))
                if kind in ("f", "d") and self.img.is_static(x):       # the lifter prints such a float's value
                    b = self.img.read(x, 8 if kind == "d" else 4)
                    if b:
                        v = struct.unpack(">d" if kind == "d" else ">f", b)[0]
                        pats.append(r"(?<![\w.])%s(?![\w])" % re.escape(B.fmt_f32(v)))
                self.show_lines(f, pats, 2)
        if len(hits) > self.opts.limit:
            self.out.append(" (+%d more: -n N)" % (len(hits) - self.opts.limit))

    # -- recovered layouts
    def structs(self, classes, write):
        nm, ix, cat = self.nm, self.ix, self.cat
        hdr = header_layouts() if (write or getattr(self.opts, "headers", False)) else {}
        old = Layouts()
        if write and not classes:
            classes = core_classes(ix, cat, hdr)
        lays = {}
        for c in classes:
            if c not in ix.fields and c not in cat.by_cls and c not in hdr:
                self.out.append("# %s: no accesses, vtable or header layout" % c)
                continue
            lays[c] = recover(self.img, nm, ix, cat, hdr, c, old.classes.get(c))
        if write:
            merged = dict(lays)
            for c, d in old.classes.items():
                if c not in merged:       # a class the core set no longer names: kept as it was
                    merged[c] = {"fields": d["fields"], "bases": d["bases"]}
                    if d.get("size") is not None:
                        merged[c]["size"], merged[c]["size_src"] = d["size"], "kept"
            write_structs(STRUCTS, merged, "Last regenerated %s from dump %s." % (time.strftime("%Y-%m-%d"),
                                                                                  dump_key(self.img)))
            nf = sum(len(L["fields"]) for L in merged.values())
            by = {}
            for L in merged.values():
                for fd in L["fields"].values():
                    if fd.get("src"):
                        by[fd["src"]] = by.get(fd["src"], 0) + 1
            self.out.append("# wrote %s: %d classes, %d fields, %d named (%s)" % (
                os.path.relpath(STRUCTS, ROOT), len(merged), nf, sum(by.values()),
                ", ".join("%s %d" % kv for kv in sorted(by.items()))))
            return
        for c, L in lays.items():
            self.out.append("# %s%s%s%s" % (c, " size 0x%x (%s)" % (L["size"], L["size_src"]) if L.get("size") else "",
                                            ", BrawlHeaders sizeof 0x%x" % L["size_hdr"] if L.get("size_hdr") else "",
                                            ", vt %08x" % L["vtable"] if L.get("vtable") else ""))
            bs = [bo for bo in L.get("bases", []) if not bo[0].startswith("soEventObserver<")]
            if bs:
                self.out.append("#  bases " + ", ".join("%s@0x%x" % bo for bo in bs))
            if L.get("header"):
                self.out.append("#  " + L["header"])
            for off in sorted(L["fields"]):
                fd = L["fields"][off]
                extra = ["%s %s" % (k, fd[k]) for k in ("init", "w", "r", "embeds", "name_ev") if fd.get(k)]
                self.out.append(" +0x%-5x %-12s %-30s r%-3d w%-3d %s" % (
                    off, fd.get("ty", "?"), fd.get("name", "") + (" (%s)" % fd["src"] if fd.get("src") else ""),
                    fd["nr"], fd["nw"], "; ".join(extra)))


def main_xref(ss, args, opts):
    kind = args[0] if args else ""
    if not ((kind == "func" and len(args) >= 2) or (kind == "field" and len(args) == 3) or
            (kind == "data" and len(args) >= 2)):
        sys.exit("usage: brawl_lift.py DUMP xref func NAME|0xADDR | field CLASS OFF | data 0xADDR[:LEN]|GLOBAL "
                 "[-n N] [--no-lift]")
    q = Queries(ss, opts)
    if kind == "func":
        for w in args[1:]:
            q.func(w)
    elif kind == "field":
        try:
            off = int(args[2], 16)
        except ValueError:
            sys.exit("brawl_lift.py: xref field CLASS OFF (OFF in hex)")
        q.field(args[1], off)
    else:
        for w in args[1:]:
            q.data(w)


def main_structs(ss, args, opts):
    Queries(ss, opts).structs(list(args), opts.write)
