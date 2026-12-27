#!/usr/bin/env python3
"""Generate engine/games/ssb64/gen/ssb64_tables.h: SSB64's per-fighter motion tables and the
common status -> motion mapping, taken from the decomp's C sources.

These live in code overlays in the ROM, not in relocatable data files, so the importer can't
read them through the file table. The decomp has them as C initializers; this parses those.
File IDs come from the ELF's absolute symbols, script offsets from the decomp's generated
motiondesc_offsets.h, and enum values are evaluated by clang (tools/ssb64_layout.py).

    tools/ssb64_tables.py > engine/games/ssb64/gen/ssb64_tables.h
"""
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(__file__))
import ssb64_layout as L  # noqa: E402

FIGHTERS = ["Mario", "Fox", "Donkey", "Samus", "Luigi", "Link", "Yoshi", "Captain", "Kirby",
            "Pikachu", "Purin", "Ness"]


def elf_absolutes():
    """File IDs: the ELF's absolute symbols, overridden by the decomp's current relocData names."""
    table = {}
    out = subprocess.run([f"{L.LLVM}/llvm-nm", L.ELF], capture_output=True, text=True, check=True).stdout
    for p in (l.split() for l in out.splitlines()):
        if len(p) == 3 and p[1] == "A":
            table[p[2]] = int(p[0], 16)
    # src/relocData/<id>_<Name>.c is file <id>, referenced in C as ll<Name>FileID.
    for fn in os.listdir(os.path.join(L.DECOMP, "src/relocData")):
        m = re.match(r"(\d+)_(\w+)\.c$", fn)
        if m:
            table[f"ll{m.group(2)}FileID"] = int(m.group(1))
    return table


def offsets():
    text = open(os.path.join(L.DECOMP, "include/ft/motiondesc_offsets.h")).read()
    return {m.group(1): int(m.group(2), 16) for m in re.finditer(r"#define (\w+) (0x[0-9A-Fa-f]+)", text)}


FLAGS = {"FTANIM_FLAG_TRANSN_JOINT": 0x80000000, "FTANIM_FLAG_XROTN_JOINT": 0x40000000,
         "FTANIM_FLAG_YROTN_JOINT": 0x20000000, "FTANIM_FLAG_SUBMOTION_SCRIPT": 0x10,
         "FTANIM_FLAG_ANIMJOINT": 0x8, "FTANIM_FLAG_TRANSLATE_SCALES": 0x4,
         "FTANIM_FLAG_SHIELDPOSE": 0x2, "FTANIM_FLAG_ANIMLOCKS": 0x1, "FTANIM_FLAG_NONE": 0}


def value(tok, table):
    tok = tok.strip()
    if re.fullmatch(r"-?0x[0-9A-Fa-f]+|-?\d+", tok):
        return int(tok, 0)
    if tok in table:
        return table[tok]
    sys.exit(f"unknown token {tok!r}")


def motion_tables(absolutes, offs):
    src = open(os.path.join(L.DECOMP, "src/ft/ftdata.c")).read()
    tables = {}
    for f in FIGHTERS:
        m = re.search(r"FTMotionDesc dFT" + f + r"MotionDescs\[\] =\s*\{(.*?)\n\};", src, re.S)
        if not m:
            sys.exit(f"no motion table for {f}")
        rows = []
        # A row is "{ file, script, flags }", or three bare words (a motion with no animation, written
        # out as the raw struct; or the table's last row without its braces, as Pikachu's
        # SpecialAirHiEnd is: brace elision makes it a whole row). A script offset may be "label + 0x8"
        # (rows sharing another motion's script).
        row_re = (r"\{\s*&?(\w+|0x[0-9A-Fa-f]+|0)\s*,\s*(\w+(?:\s*\+\s*\w+)?)\s*,\s*([\w| ]+?)\s*\}"
                  r"|^\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)\s*,"
                  r"|^\s*&(\w+)\s*,\s*(\w+(?:\s*\+\s*\w+)?)\s*,\s*([\w| ]+?)\s*,?\s*$")
        for e in re.finditer(row_re, m.group(1), re.M):
            if e.group(4) is not None:
                file_tok, off_tok, flag_tok = e.group(4), e.group(5), e.group(6)
            elif e.group(7) is not None:
                file_tok, off_tok, flag_tok = e.group(7), e.group(8), e.group(9)
            else:
                file_tok, off_tok, flag_tok = e.group(1), e.group(2), e.group(3)
            file_id = absolutes[file_tok] if file_tok in absolutes else value(file_tok, {})
            off = sum(offs[t.strip()] if t.strip() in offs else value(t, {}) for t in off_tok.split("+"))
            flags = 0
            for part in flag_tok.split("|"):
                flags |= value(part, FLAGS)
            rows.append((file_id, off, flags))
        # Every initializer row must parse: a skipped row shifts every motion after it.
        expect = len(re.findall(r"^\s*(\{|0x[0-9A-Fa-f]+\s*,\s*0x|&\w+\s*,)", m.group(1), re.M))
        if len(rows) != expect:
            sys.exit(f"{f}: parsed {len(rows)} motion rows of {expect}")
        tables[f] = rows
    return tables


def char_data(absolutes):
    """FTData per fighter: main file, main-motion file, o_attributes (ref: src/ft/ftdata.c)."""
    src = open(os.path.join(L.DECOMP, "src/ft/ftdata.c")).read()
    out = {}
    for f in FIGHTERS:
        m = re.search(r"FTData dFT" + f + r"Data =\s*\{(.*?)\};", src, re.S)
        if not m:
            sys.exit(f"no FTData for {f}")
        fields = [x.strip() for x in m.group(1).split(",") if x.strip()]
        main = absolutes[fields[0].lstrip("&")]
        motion = absolutes[fields[1].lstrip("&")]
        attr = int(fields[24], 0)   # o_attributes is FTData's 25th field
        out[f] = (main, motion, attr)
    return out


STATUS_RE = r"// Status (\d+) \(0x[0-9A-Fa-f]+\): (\w+)[^\n]*\s*\{\s*/+ Motion Info /+\s*(-?\w+),\s*(?://[^\n]*)?\s*(\w+),"


def status_entries(path, table):
    """(status, name, motion id, motion attack id) for each FTStatusDesc in a status table."""
    text = open(os.path.join(L.DECOMP, path)).read()
    body = text[text.index(table):]
    entries = re.findall(STATUS_RE, body)
    names = sorted({m for _, _, m, _ in entries} | {a for _, _, _, a in entries})
    vals = dict(zip(names, L.evaluate(names)))
    return [(int(s), n, vals[m], vals[a]) for s, n, m, a in entries]


def status_motions():
    return status_entries("src/ft/ftcommon/ftcommonstatus.h", "dFTCommonActionStatusDescs")


def special_statuses(f):
    """A fighter's own statuses (from nFTCommonStatusSpecialStart), from its <f>status.h."""
    path = f"src/ft/ftchar/ft{f.lower()}/ft{f.lower()}status.h"
    if not os.path.exists(os.path.join(L.DECOMP, path)):
        return []
    return status_entries(path, f"dFT{f}SpecialStatusDescs")


def main():
    absolutes, offs = elf_absolutes(), offsets()
    out = ["// Generated by tools/ssb64_tables.py from the SSB64 decomp. Do not edit.", "#pragma once",
           "#include <stdint.h>", "",
           "// FTMotionDesc: animation file, move-script offset in <Char>MainMotion (-1 = none), anim flags",
           "typedef struct SSB64MotionDesc { uint32_t anim_file; int32_t script; uint32_t flags; } SSB64MotionDesc;",
           "#define SSB64_ANIM_TRANSN 0x40000000u  // FTAnimDesc.is_use_transn_joint (bitfield order, MSB first)", ""]
    global motion_tables_cache
    motion_tables_cache = motion_tables(absolutes, offs)
    for f, rows in motion_tables_cache.items():
        out.append(f"static const SSB64MotionDesc kSSB64Motions{f}[{len(rows)}] = {{")
        for file_id, off, flags in rows:
            script = -1 if off == 0x80000000 else off
            out.append(f"    {{ 0x{file_id:X}, {script}, 0x{flags:08X}u }},")
        out.append("};")
    out.append("")
    out.append("// Per fighter kind (nFTKind order): name, main file, main-motion file, FTData.o_attributes")
    out.append("typedef struct SSB64CharDesc { const char *name; uint32_t main_file, motion_file, attr_off; "
               "const SSB64MotionDesc *motions; int32_t nmotions; } SSB64CharDesc;")
    out.append(f"static const SSB64CharDesc kSSB64Chars[{len(FIGHTERS)}] = {{")
    for f, (main, motion, attr) in char_data(absolutes).items():
        n = len(motion_tables_cache[f])
        out.append(f'    {{ "{f.lower()}", 0x{main:X}, 0x{motion:X}, 0x{attr:X}, kSSB64Motions{f}, {n} }},')
    out.append("};")
    out.append("")
    st = status_motions()
    top = max(s for s, _, _, _ in st) + 1
    out.append("// Common status id -> motion id (dFTCommonActionStatusDescs); -1 = no motion / not a common status")
    out.append(f"static const int16_t kSSB64StatusMotion[{top}] = {{")
    table = {s: m for s, _, m, _ in st}
    for s in range(top):
        out.append(f"    {table.get(s, -1)},")
    out.append("};")
    out.append("")
    out.append("// Common status id -> motion attack id (FTStatusDesc mflags.attack_id; staleness identity)")
    out.append(f"static const int16_t kSSB64StatusAttackID[{top}] = {{")
    atk = {s: a for s, _, _, a in st}
    for s in range(top):
        out.append(f"    {atk.get(s, 0)},")
    out.append("};")
    out.append("")
    out.append("// Each fighter's own statuses (status id >= 220, in order): name, motion id, motion attack id")
    out.append("typedef struct SSB64SpecialStatus { const char *name; int16_t motion, attack_id; } SSB64SpecialStatus;")
    counts = []
    for f in FIGHTERS:
        sp = special_statuses(f)
        if not sp:
            counts.append((f, 0))
            continue
        out.append(f"static const SSB64SpecialStatus kSSB64Special{f}[{len(sp)}] = {{")
        for st_id, n, m, a in sorted(sp):
            out.append(f'    {{ "{n}", {m}, {a} }},  // {st_id}')
        out.append("};")
        counts.append((f, len(sp)))
    out.append(f"static const struct {{ const SSB64SpecialStatus *s; int32_t n; }} kSSB64Specials[{len(FIGHTERS)}] = {{")
    for f, n in counts:
        out.append(f"    {{ {'kSSB64Special' + f if n else 'NULL'}, {n} }},")
    out.append("};")
    print("\n".join(out))


if __name__ == "__main__":
    main()
