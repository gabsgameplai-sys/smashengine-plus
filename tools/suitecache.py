#!/usr/bin/env python3
"""suitecache.py — the pass cache of tools/suite.sh: a game whose runs would be the same as a run that already passed on this
machine is reported from that pass instead of run again.

A game's fingerprint is made of:
  sims       each program the runs start, by its code and data: the Mach-O / ELF segments the loader maps (debug maps, symbol
             tables, code signatures and the UUID left out, and the source tree's path masked: engine/core/sm_path.c keeps it in a
             fixed-size array), so the same sim sources built in any worktree give the same fingerprint (CMakeLists.txt builds
             with -ffile-prefix-map; tools/suitecache.py binhash BINARY prints it)
  plan       every run suite.sh listed for the game: its scenario, trace, mode, sim arguments and tracediff options (DIFFX), with the
             worktree, build and trace folders written as @ROOT / @BUILD / @TR
  inputs     the content of each scenario file (and any other file of the source tree a run names)
  traces     each expected trace by size and modification time (the shared build-sim; a re-recorded trace is a new mtime), and its
             .sys side file (Smash 4)
  gamedata   the other files the runs name (game images, extracted folders) and those named by the environment below, by size and
             mtime; Ultimate's import caches the sim reads by default, every file: labels and acmd by content (ultprep rewrites the
             labels' const table with the same bytes), arc and the lua2cpp modules by size and mtime
  tracediff  tools/tracediff.py's content (or $TRACEDIFF's) and the Python that runs it
  suite      suite.sh's run_one / run_now (how a run is judged)
  env        the environment the sims and tracediff read (SM_*, ULT*, SM4SH_*, SSB64_*, MELEE_*, BRAWL_*, SUITE_*, and a few more)

  lookup --game G ... --plan FILE --key-out FILE   print the cached pass and exit 0, or write the key and exit 1
  record --game G --key K --root R --lines FILE    store a pass (suite.sh does this when a game has no fail and no sim error)
  binhash BINARY [--root R]                        a program's code fingerprint (what `sims` uses)
  why --game G                                     the components of the last two passes of G, to see what changed

The cache is $SM_CACHE_DIR/suitecache/<game>/<key>.json.gz (entries unused for 30 days are removed, and all but the newest
40 of a game). suite.sh uses it only for
whole-game runs; SUITE_NOCACHE=1 turns it off.
"""
import argparse
import gzip
import hashlib
import json
import os
import platform
import re
import shlex
import socket
import struct
import subprocess
import sys
import time

VERSION = 2
ENV_RE = re.compile(r"^(SM_|SM4SH_|SSB64_|MELEE_|BRAWL_|ULT|SUITE_|PIKMIN_|TF_|SANIM_|NECKS_|HR_|EFLS_|IDS$|XDG_CACHE_HOME$|HOME$|TRACEDIFF$)")
ENV_SKIP = {"SUITE_NOCACHE", "SUITE_DROP_PASS", "SUITE_NOSLOTS", "SM_JOBSLOT", "SM_JOBSLOTS", "SM_JOBSLOT_DIR"}
KEEP_DAYS = 30
KEEP_PER_GAME = 40   # (and at most this many passes per game, the newest; each is a few kB)


def cache_root():
    d = os.environ.get("SM_CACHE_DIR")
    return os.path.join(d, "suitecache") if d else None


# --- program fingerprints -----------------------------------------------------------------------------------------------------

def _mask(buf, masks):
    """buf with every NUL-terminated occurrence of a masked string (the source tree's path) zeroed."""
    for m in masks:
        if m and m in buf:
            buf = buf.replace(m + b"\0", b"\0" * (len(m) + 1))
    return buf


LC_SEGMENT_64, LC_SYMTAB, LC_DYSYMTAB, LC_UUID, LC_CODE_SIGNATURE = 0x19, 0x2, 0xB, 0x1B, 0x1D
LC_LINKEDIT_DATA = {0x1E, 0x26, 0x29, 0x2B, 0x2E, 0x80000033, 0x80000034}   # split info, function starts, data in code, dylib
#                                                       code sign DRs, linker hints, exports trie, chained fixups: their data, not offsets
LC_DYLD_INFO = {0x22, 0x80000022}


def _macho64(data, masks, h):
    ncmds, sizeofcmds = struct.unpack_from("<II", data, 16)
    hdr_end = 32 + sizeofcmds
    h.update(data[:16])   # (magic, cpu type, subtype, file type)
    off = 32
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", data, off)
        body = data[off:off + size]
        if cmd == LC_SEGMENT_64:
            name = body[8:24].rstrip(b"\0")
            fileoff, filesize = struct.unpack_from("<QQ", body, 40)
            if name != b"__LINKEDIT":
                h.update(body)
                lo = max(fileoff, hdr_end)   # (__TEXT maps the header and load commands too: those are hashed above, command by command)
                h.update(_mask(data[lo:fileoff + filesize], masks))
        elif cmd in (LC_UUID, LC_CODE_SIGNATURE, LC_SYMTAB, LC_DYSYMTAB):
            pass
        elif cmd in LC_LINKEDIT_DATA:
            doff, dsize = struct.unpack_from("<II", body, 8)
            h.update(struct.pack("<I", cmd))
            h.update(data[doff:doff + dsize])
        elif cmd in LC_DYLD_INFO:
            h.update(struct.pack("<I", cmd))
            for i in range(5):
                doff, dsize = struct.unpack_from("<II", body, 8 + 8 * i)
                h.update(data[doff:doff + dsize])
        else:
            h.update(body)
        off += size


def _elf(data, masks, h):
    is64 = data[4] == 2
    end = "<" if data[5] == 1 else ">"
    if is64:
        shoff, = struct.unpack_from(end + "Q", data, 0x28)
        shentsize, shnum, shstrndx = struct.unpack_from(end + "HHH", data, 0x3A)
    else:
        shoff, = struct.unpack_from(end + "I", data, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from(end + "HHH", data, 0x2E)
    secs = []
    for i in range(shnum):
        b = shoff + i * shentsize
        if is64:
            name, typ, flags, _addr, off, size = struct.unpack_from(end + "IIQQQQ", data, b)
        else:
            name, typ, flags, _addr, off, size = struct.unpack_from(end + "IIIIII", data, b)
        secs.append((name, typ, flags, off, size))
    stroff = secs[shstrndx][3] if shstrndx < len(secs) else 0
    for name, typ, flags, off, size in secs:
        nm = data[stroff + name:data.index(b"\0", stroff + name)] if stroff else b""
        if not (flags & 2) or typ == 8 or nm == b".note.gnu.build-id":   # (allocated sections only; no NOBITS; no build id)
            continue
        h.update(nm + b"\0")
        h.update(_mask(data[off:off + size], masks))


def binhash(path, masks=()):
    with open(path, "rb") as f:
        data = f.read()
    h = hashlib.sha256()
    magic = data[:4]
    if magic == b"\xcf\xfa\xed\xfe":
        _macho64(data, masks, h)
    elif magic == b"\xca\xfe\xba\xbe":   # (universal: each slice)
        n, = struct.unpack_from(">I", data, 4)
        for i in range(n):
            _cpu, _sub, off, size, _align = struct.unpack_from(">IIIII", data, 8 + 20 * i)
            _macho64(data[off:off + size], masks, h)
    elif magic == b"\x7fELF":
        _elf(data, masks, h)
    else:   # (another format: the whole file; a build that isn't reproducible there just misses)
        h.update(_mask(data, masks))
    return h.hexdigest()


def source_masks(root, build):
    """The source tree paths a build compiled in (SM_RUNTIME_SOURCE_DIR, CMakeCache.txt), as bytes."""
    paths = {root, os.path.realpath(root)}
    try:
        with open(os.path.join(build, "CMakeCache.txt"), errors="replace") as f:
            for line in f:
                if line.startswith(("SM_RUNTIME_SOURCE_DIR:", "CMAKE_HOME_DIRECTORY:")):
                    p = line.split("=", 1)[1].strip()
                    paths |= {p, os.path.realpath(p)}
    except OSError:
        pass
    return sorted((p.encode() for p in paths if p), key=len, reverse=True)


# --- the fingerprint ----------------------------------------------------------------------------------------------------------

def stat_sig(p):
    try:
        st = os.stat(p)
    except OSError:
        return "absent"
    return "dir" if os.path.isdir(p) else "%d:%d" % (st.st_size, st.st_mtime_ns)


def file_sha(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def dir_sig(d, content=False):
    """A folder's files, recursively: by size and mtime, or by content (content=True: small folders that a tool rewrites
    with the same bytes, such as Ultimate's labels, regenerated by ultprep)."""
    if not os.path.isdir(d):
        return "absent"
    h = hashlib.sha256()
    for top, dirs, files in os.walk(d):
        dirs.sort()
        for n in sorted(files):
            p = os.path.join(top, n)
            sig = file_sha(p) if content else stat_sig(p)
            h.update(("%s %s\n" % (os.path.relpath(p, d), sig)).encode())
    return h.hexdigest()


def run_functions(suite):
    """The text of suite.sh's run_one and run_now (how each run is made and judged)."""
    try:
        text = open(suite).read()
    except OSError:
        return ""
    out = []
    for fn in ("run_one", "run_now"):
        m = re.search(r"^%s\(\) \{\n.*?^\}\n" % fn, text, re.S | re.M)
        out.append(m.group(0) if m else "")
    return "".join(out)


def components(a):
    root, build, tr = (os.path.abspath(x) for x in (a.root, a.build, a.traces))
    subs = []
    for real, tok in ((build, "@BUILD"), (tr, "@TR"), (root, "@ROOT")):
        for v in {real, os.path.realpath(real)}:
            subs.append((v, tok))
    subs.sort(key=lambda s: len(s[0]), reverse=True)

    def norm(s):
        for v, tok in subs:
            s = s.replace(v, tok)
        return s

    masks = source_masks(root, build)
    with open(a.plan) as f:
        plan = [line.rstrip("\n") for line in f if line.strip()]
    sims, inputs, traces, data = {}, {}, {}, {}
    for line in plan:
        argstr = line.split("\t", 1)[0]
        try:
            toks = shlex.split(argstr)
        except ValueError:
            toks = argstr.split()
        if len(toks) >= 3:
            t = toks[2]
            traces[norm(t)] = stat_sig(t) + " " + stat_sig(t + ".sys")
        for t in toks[4:]:
            if "/" not in t or t in sims or t in inputs or t in data:
                continue
            ap = t if os.path.isabs(t) else os.path.join(root, t)
            n = norm(ap)
            if n in sims or n in inputs or n in data:
                continue
            if ap.startswith(build + "/") and os.path.isfile(ap):
                sims[n] = binhash(ap, masks)
            elif ap.startswith(root + "/") and os.path.isfile(ap):
                inputs[n] = file_sha(ap)
            else:
                data[n] = stat_sig(ap)
    env = {}
    for k, v in sorted(os.environ.items()):
        if ENV_RE.match(k) and k not in ENV_SKIP:
            env[k] = norm(v)
            if os.path.isfile(v):
                data["$" + k] = stat_sig(v)
    if a.game == "ultimate":   # (the import caches the sim reads by default; ult_match.c, ult_lua.c nro_dir)
        cache = os.environ.get("SM_CACHE_DIR", "")
        for d, content in ((os.environ.get("ULT_LABELS_DIR") or os.path.join(cache, "ultimate/labels"), True),
                           (os.path.join(cache, "ultimate/acmd"), True), (os.path.join(cache, "ultimate/arc"), False),
                           (os.environ.get("ULT_NRO_DIR") or os.path.expanduser("~/emulator_codebases/dumps/ultimate_13.0.2/nro"), False)):
            data["dir:" + norm(d)] = dir_sig(d, content)
        ultx = os.environ.get("ULTX") or os.path.join(root, "tools/import/ultimate/target/release/ultx")
        data["ultx"] = stat_sig(ultx)
    td = os.path.abspath(a.tracediff)
    comp = {
        "version": str(VERSION),
        "game": a.game,
        "host": platform.system() + " " + platform.machine(),
        "sims": json.dumps(sims, sort_keys=True),
        "plan": hashlib.sha256("\n".join(norm(x) for x in plan).encode()).hexdigest(),
        "inputs": json.dumps(inputs, sort_keys=True),
        "traces": json.dumps(traces, sort_keys=True),
        "gamedata": json.dumps(data, sort_keys=True),
        "tracediff": file_sha(td) + " " + sys.version.split()[0],
        "suite": hashlib.sha256(run_functions(a.suite).encode()).hexdigest(),
        "env": json.dumps(env, sort_keys=True),
    }
    return comp, len(plan)


def key_of(comp):
    h = hashlib.sha256()
    for k in sorted(comp):
        h.update(k.encode() + b"=" + comp[k].encode() + b"\n")
    return h.hexdigest()[:40]


def short(comp):
    """The components as short digests (stored with a pass, to name what changed on a later miss)."""
    return {k: hashlib.sha256(v.encode()).hexdigest()[:16] for k, v in comp.items()}


# --- the store ----------------------------------------------------------------------------------------------------------------

def entries(game):
    root = cache_root()
    d = os.path.join(root, game) if root else None
    if not d or not os.path.isdir(d):
        return []
    out = []
    for n in os.listdir(d):
        if n.endswith(".json.gz"):
            p = os.path.join(d, n)
            try:
                out.append((os.stat(p).st_mtime, p))
            except OSError:
                pass
    return sorted(out, reverse=True)


def load(p):
    try:
        with gzip.open(p, "rt") as f:
            return json.load(f)
    except (OSError, ValueError, EOFError):
        return None


def describe(rec):
    when = time.strftime("%Y-%m-%d %H:%M", time.localtime(rec.get("when", 0)))
    where = rec.get("root", "?")
    br = rec.get("branch") or "?"
    head = (rec.get("head") or "?")[:10]
    return "%s in %s (%s at %s)" % (when, where, br, head)


def git(root, *args):
    try:
        return subprocess.run(["git", "-C", root] + list(args), capture_output=True, text=True, timeout=10).stdout.strip()
    except (OSError, subprocess.SubprocessError):
        return ""


def cmd_lookup(a):
    comp, nplan = components(a)
    key = key_of(comp)
    with open(a.key_out, "w") as f:
        f.write(key + "\n")
    root = cache_root()
    p = os.path.join(root, a.game, key + ".json.gz") if root else None
    rec = load(p) if p and os.path.exists(p) else None
    if rec and rec.get("lines"):
        os.utime(p)
        lines = rec["lines"]
        print("-- %s: not rerun: the same sims, %d runs, scenarios, traces, tracediff, game data and environment passed %s "
              "(suite cache %s; SUITE_NOCACHE=1 reruns)" % (a.game, nplan, describe(rec), key[:12]))
        for line in lines[:-1]:
            print(line)
        print(lines[-1] + " (cached)")
        sys.stdout.flush()
        return 0
    # A miss: name what differs from the newest pass of this game on this machine.
    for _, q in entries(a.game)[:1]:
        last = load(q)
        if last and last.get("components"):
            now = short(comp)
            diff = [k for k in sorted(now) if last["components"].get(k) != now[k]]
            if diff:
                print("-- %s: running: no cached pass for this fingerprint (since the last pass, %s: %s changed)"
                      % (a.game, describe(last), ", ".join(diff)))
                sys.stdout.flush()
    with open(a.key_out + ".comp", "w") as f:
        json.dump(short(comp), f)
    return 1


def cmd_record(a):
    root = cache_root()
    if not root:
        return 0
    with open(a.lines) as f:
        lines = [line.rstrip("\n") for line in f]
    if not lines or not lines[-1].startswith("== "):
        return 0
    comp = {}
    try:
        with open(a.key + ".comp") as f:   # (the components lookup wrote next to the key)
            comp = json.load(f)
    except (OSError, ValueError):
        pass
    d = os.path.join(root, a.game)
    os.makedirs(d, exist_ok=True)
    key = open(a.key).read().strip() if os.path.isfile(a.key) else a.key
    rec = {"key": key, "game": a.game, "when": time.time(), "root": a.root, "host": socket.gethostname(),
           "branch": git(a.root, "rev-parse", "--abbrev-ref", "HEAD"), "head": git(a.root, "rev-parse", "HEAD"),
           "dirty": bool(git(a.root, "status", "--porcelain", "--untracked-files=no")), "components": comp, "lines": lines}
    tmp = os.path.join(d, ".%s.%d.tmp" % (key, os.getpid()))
    with gzip.open(tmp, "wt") as f:
        json.dump(rec, f)
    os.replace(tmp, os.path.join(d, key + ".json.gz"))
    cut = time.time() - KEEP_DAYS * 86400
    for i, (mt, p) in enumerate(entries(a.game)):
        if mt < cut or i >= KEEP_PER_GAME:
            try:
                os.remove(p)
            except OSError:
                pass
    return 0


def cmd_why(a):
    es = entries(a.game)[:2]
    recs = [load(p) for _, p in es]
    for r in recs:
        if r:
            print("%s %s" % (r.get("key", "?")[:12], describe(r)))
    if len(recs) == 2 and all(recs):
        c0, c1 = recs[0].get("components", {}), recs[1].get("components", {})
        print("differ:", ", ".join(k for k in sorted(c0) if c0.get(k) != c1.get(k)) or "nothing")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    lk = sub.add_parser("lookup")
    for o in ("--game", "--root", "--build", "--traces", "--tracediff", "--suite", "--plan", "--key-out"):
        lk.add_argument(o, required=True)
    rc = sub.add_parser("record")
    for o in ("--game", "--key", "--root", "--lines"):
        rc.add_argument(o, required=True)
    bh = sub.add_parser("binhash")
    bh.add_argument("binary", nargs="+")
    bh.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    bh.add_argument("--build")
    wy = sub.add_parser("why")
    wy.add_argument("--game", required=True)
    a = ap.parse_args()
    if a.cmd == "lookup":
        return cmd_lookup(a)
    if a.cmd == "record":
        return cmd_record(a)
    if a.cmd == "why":
        return cmd_why(a)
    for b in a.binary:
        print(binhash(b, source_masks(a.root, a.build or os.path.dirname(os.path.abspath(b)))), b)
    return 0


if __name__ == "__main__":
    sys.exit(main())
