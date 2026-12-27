#!/usr/bin/env python3
"""Generate engine/games/ssb64/gen/ssb64_data.h from the SSB64 decomp.

Game data (relocatable files from the ROM) stays in the game's own format in our arena:
big-endian, with 32-bit pointers relocated to arena addresses. This header gives the engine
typed accessors for every field of the data structs we read, e.g.

    float FTAttributes_gravity(const uint8_t *p)            // f32 at +0x58
    uint32_t FTAttributes_p_file_main_v(const uint8_t *p)   // pointer field -> arena vaddr

Layouts come from clang's record-layout dump of the decomp's own headers compiled for
big-endian o32 MIPS (the ABI IDO uses), and constants from the ELF of a matching build.
Nothing is typed in by hand.

    tools/ssb64_gen.py > engine/games/ssb64/gen/ssb64_data.h
"""
import os
import re
import subprocess
import sys
import tempfile

DECOMP = os.path.expanduser(os.environ.get("SSB64_DECOMP", "~/decomps/ssb64"))
ELF = os.path.expanduser(os.environ.get("SSB64_ELF", "~/ssb-decomp-re/build/smashbrothers.us.elf"))
LLVM = "/opt/homebrew/opt/llvm/bin"
CLANG = [f"{LLVM}/clang", "-target", "mips-unknown-none-elf", "-mabi=32", "-march=mips3", "-EB", "-w",
         "-I", f"{DECOMP}/include", "-I", f"{DECOMP}/src",
         "-DF3DEX_GBI_2", "-D_MIPS_SZLONG=32", "-DNDEBUG", "-D_FINALROM", "-DREGION_US",
         "-DNON_MATCHING", "-D_LANGUAGE_C"]
HEADERS = ["ft/fighter.h", "wp/weapon.h", "it/item.h", "sys/controller.h", "sc/scene.h", "gr/ground.h", "mp/map.h", "sys/obj.h", "sys/interp.h"]

# Data structs read out of relocatable files, one list per module so parallel ports don't
# collide. Extend as the port needs more.
DATA_TYPES_FT = ["FTAttributes", "FTDamageCollDesc", "FTCommonPartContainer", "FTCommonPart", "FTHiddenPart",
                 "FTThrowHitDesc", "FTThrownStatusArray"]
DATA_TYPES_OBJ_EXTRA = ["DObjDesc", "SYInterpDesc"]
DATA_TYPES_OBJ = []
# Weapons (projectiles) and the fighters' reflector / absorber volumes.
DATA_TYPES_WP = ["WPAttributes", "FTSpecialColl", "ITAttributes"]   # (ITAttributes: the fighters' items, Ness's PK Fire pillar)
DATA_TYPES_MP = ["MPGroundData", "MPGeometryData", "MPLineInfo", "MPLineData", "MPVertexLinks",
                 "MPVertexData", "MPMapObjData"]
DATA_TYPES = DATA_TYPES_FT + DATA_TYPES_OBJ + DATA_TYPES_OBJ_EXTRA + DATA_TYPES_MP + DATA_TYPES_WP

# Absolute ELF symbols to export as constants (regexes).
CONSTANT_SYMBOLS = [r"^lLBRelocTable(Addr|FilesNum)$", r"^ll\w+FileID$", r"^llGR\w+MapMapHeader$",
                    r"^ll\w+WeaponAttributes$", r"^ll\w+ItemAttributes$", r"^ll\w+FTSpecialColl$", r"^ll\w+Vec2h$"]

SCALARS = {
    "unsigned char": ("uint8_t", "be_u8"), "signed char": ("int8_t", "be_s8"), "char": ("int8_t", "be_s8"),
    "short": ("int16_t", "be_s16"), "unsigned short": ("uint16_t", "be_u16"), "unsigned int": ("uint32_t", "be_u32"),
    "long": ("int32_t", "be_s32"), "unsigned long": ("uint32_t", "be_u32"), "bool": ("uint8_t", "be_u8"),
    "f32": ("float", "be_f32"), "float": ("float", "be_f32"),
    "s32": ("int32_t", "be_s32"), "sb32": ("int32_t", "be_s32"), "int": ("int32_t", "be_s32"),
    "u32": ("uint32_t", "be_u32"), "ub32": ("uint32_t", "be_u32"), "uintptr_t": ("uint32_t", "be_u32"),
    "intptr_t": ("int32_t", "be_s32"), "size_t": ("uint32_t", "be_u32"),
    "s16": ("int16_t", "be_s16"), "u16": ("uint16_t", "be_u16"), "sb16": ("int16_t", "be_s16"),
    "ub16": ("uint16_t", "be_u16"),
    "s8": ("int8_t", "be_s8"), "u8": ("uint8_t", "be_u8"), "sb8": ("int8_t", "be_s8"), "ub8": ("uint8_t", "be_u8"),
}
SIZES = {"float": 4, "int32_t": 4, "uint32_t": 4, "int16_t": 2, "uint16_t": 2, "int8_t": 1, "uint8_t": 1}


def layouts(types):
    src = "".join(f"#include <{h}>\n" for h in HEADERS)
    src += "".join(f"int q{i} = sizeof({t});\n" for i, t in enumerate(types))
    with tempfile.TemporaryDirectory() as tmp:
        c = os.path.join(tmp, "q.c")
        open(c, "w").write(src)
        pre = subprocess.run(CLANG + ["-E", c], capture_output=True, text=True, cwd=DECOMP).stdout
        pre = "\n".join(l for l in pre.splitlines() if not re.match(r"^extern (FTStatusDesc|FTMotionDesc) ", l))
        i = os.path.join(tmp, "q.i")
        open(i, "w").write(pre)
        out = subprocess.run(CLANG + ["-fsyntax-only", "-Xclang", "-fdump-record-layouts-complete", "-x", "c", i],
                             capture_output=True, text=True).stdout
    # Split into records: "*** Dumping AST Record Layout" ... "[sizeof=N, align=M]"
    records = {}
    for block in out.split("*** Dumping AST Record Layout")[1:]:
        lines = block.strip().splitlines()
        m = re.match(r"\s*0 \| (?:struct|union) (\w+)$", lines[0])
        if not m:
            continue
        size = int(re.search(r"sizeof=(\d+)", block).group(1))
        records[m.group(1)] = (lines[1:], size)
    return records


def parse_fields(lines):
    """Yield (path, bit_offset, bit_width or None, ctype) for leaf fields, with nesting."""
    stack = []  # (indent, name)
    for line in lines:
        m = re.match(r"\s*(\d+)(?::(\d+)-(\d+))? \|( +)(.+)$", line)
        if not m:
            continue
        off, b0, b1, indent, decl = int(m.group(1)), m.group(2), m.group(3), len(m.group(4)), m.group(5).strip()
        dm = re.match(r"(.+?)\s*(\w+)$", decl)
        if not dm:
            continue
        ctype, name = dm.group(1).strip(), dm.group(2)
        while stack and stack[-1][0] >= indent:
            stack.pop()
        path = [n for _, n in stack] + [name]
        stack.append((indent, name))
        bits = None if b0 is None else (off * 8 + int(b0), int(b1) - int(b0) + 1)
        yield path, off, bits, ctype


FIELD_TABLES = []   # (type, [(name, offset, kind)]) for emit_field_tables


def emit_type(name, lines, size, out):
    out.append(f"\n// {name} (sizeof 0x{size:X})")
    out.append(f"#define {name}_SIZE 0x{size:X}")
    fields = []
    FIELD_TABLES.append((name, fields))
    for path, off, bits, ctype in parse_fields(lines):
        ident = f"{name}_{'_'.join(path)}"
        arr = re.match(r"(.+?)\[(\d+)\]$", ctype)
        base = arr.group(1).strip() if arr else ctype
        count = int(arr.group(2)) if arr else None
        if base.startswith(("struct ", "union ")) or (base not in SCALARS and not base.endswith("*")):
            # Aggregate (or a typedef'd aggregate): offset, plus stride for arrays. Leaves follow.
            out.append(f"#define {ident}_OFF 0x{off:X}")
            continue
        if bits is not None:
            bitoff, width = bits
            word = (bitoff // 32) * 4
            shift = 32 - (bitoff % 32) - width
            mask = (1 << width) - 1
            out.append(f"static inline uint32_t {ident}(const uint8_t *p) "
                       f"{{ return (be_u32(p + 0x{word:X}) >> {shift}) & 0x{mask:X}u; }}")
            continue
        if base.endswith("*"):
            ret, rd, esz, suffix = "uint32_t", "be_u32", 4, "_v"
        else:
            ret, rd = SCALARS[base]
            esz, suffix = SIZES[ret], ""
        if count is None and not base.endswith("*"):
            kind = {"float": "SM_FIELD_F32", "int32_t": "SM_FIELD_S32", "uint32_t": "SM_FIELD_U32",
                    "int16_t": "SM_FIELD_S16", "uint16_t": "SM_FIELD_U16", "int8_t": "SM_FIELD_S8",
                    "uint8_t": "SM_FIELD_U8"}[ret]
            fields.append(("_".join(path), off, kind))
        if count is None:
            out.append(f"static inline {ret} {ident}{suffix}(const uint8_t *p) {{ return {rd}(p + 0x{off:X}); }}")
        else:
            out.append(f"static inline {ret} {ident}{suffix}(const uint8_t *p, int i) "
                       f"{{ return {rd}(p + 0x{off:X} + {esz} * i); }}")


def constants():
    out = subprocess.run([f"{LLVM}/llvm-nm", ELF], capture_output=True, text=True, check=True).stdout
    res = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] == "A" and any(re.match(p, parts[2]) for p in CONSTANT_SYMBOLS):
            res.append((parts[2], int(parts[0], 16)))
    return sorted(res)


def main():
    recs = layouts(DATA_TYPES)
    out = ["// Generated by tools/ssb64_gen.py from the SSB64 decomp (US). Do not edit.",
           "#pragma once", "#include <stdint.h>", '#include "ssb64_be.h"', ""]
    for name, value in constants():
        out.append(f"#define {name} 0x{value:X}u")
    for t in DATA_TYPES:
        if t not in recs:
            sys.exit(f"no layout for {t}")
        emit_type(t, *recs[t], out)
    print("\n".join(out))


# --- render-side data (--render): model, material and UI sprite structs, the CSS/results demo motions ---
# Read by the model and UI importers (engine/games/ssb64/ssb64_model.c, ssb64_ui.c), never by the sim,
# so it is a header of its own: tools/ssb64_gen.py --render > engine/games/ssb64/gen/ssb64_render_data.h
DATA_TYPES_RENDER = ["MObjSub", "FTModelPart", "FTTexturePart", "sprite", "bitmap", "MPGroundDesc"]
RENDER_SYMBOLS = [r"^llMNPlayersPortraits\w+Sprite$", r"^llMNSelectCommon\w+Sprite$", r"^llMNMaps\w+Sprite$",
                  r"^llIFCommonGameStatus\w+Sprite$", r"^llIFCommonPlayerDamage\w+Sprite$", r"^llIFCommonDigits\w+Sprite$",
                  r"^llIFCommonPlayerTags\w+Sprite$"]
# Fighter kinds (nFTKind order) whose demo motion tables are exported, by their decomp file names.
DEMO_FIGHTERS = ["mario", "fox", "donkey", "samus", "luigi", "link", "yoshi", "captain", "kirby", "pikachu", "purin",
                 "ness"]
DEMO_MOTIONS = 6   # submotion[0..5]: nFTDemoStatusNull, Win1..Win4, Lose


def demo_motions(consts):
    """Each fighter's first submotion descs (ref: src/sc/scsubsys/scsubsysdata<name>.c dFT<Name>SubMotionDescs)."""
    rows = []
    # File ids missing from the ELF come from the decomp's reloc file table ("-357: FTMarioAnimWin2").
    table = open(os.path.join(DECOMP, "tools", "relocFileDescriptions.us.txt")).read()
    for m in re.finditer(r"^-(\d+): (\w+)$", table, re.M):
        consts.setdefault(f"ll{m.group(2)}FileID", int(m.group(1)))
    for name in DEMO_FIGHTERS:
        src = open(os.path.join(DECOMP, "src", "sc", "scsubsys", f"scsubsysdata{name}.c")).read()
        m = re.search(r"FTMotionDesc\s+dFT\w+SubMotionDescs\[\]\s*=\s*\{(.*?)\};", src, re.S)
        if not m:
            sys.exit(f"no submotion table for {name}")
        descs = []
        for line in m.group(1).splitlines():
            parts = [x.strip() for x in line.split(",") if x.strip()]
            if len(parts) < 3:
                continue
            fid = parts[0].lstrip("&")
            fid = consts[fid] if fid in consts else int(fid, 0)
            descs.append((fid, int(parts[2], 0)))
            if len(descs) == DEMO_MOTIONS:
                break
        rows.append((name, descs))
    return rows


def main_render():
    recs = layouts(DATA_TYPES_RENDER)
    out = ["// Generated by tools/ssb64_gen.py --render from the SSB64 decomp (US). Do not edit.",
           "// Render-side data layouts (models, materials, sprites) and the demo motions of the character",
           "// select and results screens. The sim never includes this header.",
           "#pragma once", "#include <stdint.h>", '#include "ssb64_be.h"', ""]
    nm = subprocess.run([f"{LLVM}/llvm-nm", ELF], capture_output=True, text=True, check=True).stdout
    syms = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] == "A":
            syms[parts[2]] = int(parts[0], 16)
    for name in sorted(syms):
        if any(re.match(p, name) for p in RENDER_SYMBOLS):
            out.append(f"#define {name} 0x{syms[name]:X}u")
    for t in DATA_TYPES_RENDER:
        if t not in recs:
            sys.exit(f"no layout for {t}")
        emit_type(t, *recs[t], out)
    out.append("")
    out.append(f"// Demo (submotion) descs 0..{DEMO_MOTIONS - 1} per nFTKind: {{ anim file id, FTAnimDesc word }}.")
    out.append("// Index 0 = nFTDemoStatusNull, 1..4 = Win1..Win4, 5 = Lose (ref: src/ft/ftdef.h nFTDemoStatus*).")
    out.append("typedef struct SSB64DemoMotion { uint32_t anim_file; uint32_t flags; } SSB64DemoMotion;")
    out.append(f"static const SSB64DemoMotion kSSB64DemoMotions[{len(DEMO_FIGHTERS)}][{DEMO_MOTIONS}] = {{")
    for name, descs in demo_motions(syms):
        body = ", ".join(f"{{ 0x{f:X}, 0x{fl:08X}u }}" for f, fl in descs)
        out.append(f"    {{ {body} }},   // {name}")
    out.append("};")
    print("\n".join(out))


if __name__ == "__main__":
    if "--render" in sys.argv[1:]:
        main_render()
    else:
        main()


def emit_field_tables(out):
    """Name/offset/kind tables of every scalar field, for dumping whole structs as parameters."""
    out.append("")
    out.append("#ifndef SM_FIELD_DESC_DEFINED")
    out.append("#define SM_FIELD_DESC_DEFINED")
    out.append("typedef enum { SM_FIELD_F32, SM_FIELD_S32, SM_FIELD_U32, SM_FIELD_S16, SM_FIELD_U16, SM_FIELD_S8, "
               "SM_FIELD_U8 } SmFieldKind;")
    out.append("typedef struct { const char *name; uint32_t offset; SmFieldKind kind; } SmFieldDesc;")
    out.append("#endif")
    for t, fields in FIELD_TABLES:
        out.append(f"static const SmFieldDesc k{t}Fields[{len(fields)}] = {{")
        for n, off, kind in fields:
            out.append(f'    {{ "{n}", 0x{off:X}, {kind} }},')
        out.append("};")
