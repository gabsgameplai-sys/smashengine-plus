#!/usr/bin/env python3
"""Generate engine/games/brawl/gen/brawl_data.h: names and layouts for Brawl data, from the
community references (there is no matched Brawl decomp; everything here is tier 3, see
research/brawl/claims.toml):

  - fighter attributes (the moveset "data" section's attribute block, 185 words):
    names and int/float types from BrawlCrate's attribute table (BrawlLib/SSBB/ResourceNodes/
    Moveset/MoveDefNode.cs, AttributeArray), overridden by BrawlHeaders where it names a field
    (ft/ft_common_data_accesser.h ftParam). Unnamed words stay positional (x058).
  - the moveset "data" section header (brawllib_rs src/sakurai/fighter_data/mod.rs) and
    "dataCommon" header (src/sakurai/fighter_data_common.rs).
  - the event (PSA command) dictionary: every entry of BrawlCrate's EventDictionary and of the
    PSA-Compressor config (pm-hax "Better PSAC Config/Data/Events.txt"), keyed by the full event
    word (module << 24 | code << 16 | argc << 8), with default argument types.
  - requirement names (brawllib_rs src/script.rs, PSAC Requirements.txt).
  - IC-Basic labels (BrawlRE docs/Brawl/Variables/IC_Memory_Map.md).

    tools/brawl_gen.py > engine/games/brawl/gen/brawl_data.h
"""
import os
import re
import sys

REFS = os.path.expanduser(os.environ.get("BRAWL_REFS", "~/decomps/brawl_refs"))
BC_MOVEDEF = f"{REFS}/BrawlCrate/BrawlLib/SSBB/ResourceNodes/Moveset/MoveDefNode.cs"
PSAC = f"{REFS}/pm-hax/Better PSAC Config/Data"
BLR = f"{REFS}/brawllib_rs/src"
BRE_IC = f"{REFS}/BrawlRE.github.io/public/docs/Brawl/Variables/IC_Memory_Map.md"

# BrawlHeaders ft/ft_common_data_accesser.h: struct ftParam { u8 unk0[0xB4]; float modelScale;
# u8 unkB8[0x1E0]; float slopeAngleLimit; }
BH_ATTR = {0xB4: "model_scale", 0x298: "slope_angle_limit"}

# Corrections where the data contradicts BrawlCrate's table (checked over all 46 vanilla movesets by
# brawlimport's type check, and against the Dolphin probe; claims brawl.attr.*):
#  0x048 is the vertical air-jump multiplier: Marth 2.16 * 0.88 = 1.9008 and Fox 3.55 * 1.17 = 4.1535,
#        the double-jump speeds the probe logs (BrawlCrate "Air Jump Multiplier"; brawllib_rs calls
#        it air_jump_x_mult). 0x04C is then the horizontal one (PSA-Compressor "H Air Jump Multiplier").
#  0x09C/0x0A0/0x0A4 hold floats (30.0 for Meta Knight and Snake): brawllib_rs' ftilt2/ftilt3/fsmash2
#        windows, not BrawlCrate's int flags.
#  0x114 holds floats (0.3 Ivysaur, 0.35 Squirtle).
#  0x0F0 is a float: the game's parameter accessor (IC-Basic 3000+k / 23000+k, the k-th float or int
#        in order) puts it among the floats. Read live from the running game for Fox: IC 23007 is
#        0x154 (4) and IC 3073/3074 are 0x138/0x13C, which only holds with 0x0F0 a float.
ATTR_FIX = {0x048: ("air_jump_v_multiplier", None), 0x04C: ("air_jump_h_multiplier_q", None),
            0x09C: ("ftilt2_window", "f"), 0x0A0: ("ftilt3_window", "f"), 0x0A4: ("fsmash2_window", "f"),
            0x114: (None, "f"), 0x0F0: (None, "f")}

# brawllib_rs fighter_data/mod.rs arc_fighter_data: header words of the "data" section.
FT_DATA_HEADER = [
    "subaction_flags", "model_visibility", "attributes", "sse_attributes", "misc", "common_action_flags",
    "action_flags", "unknown0", "action_interrupts", "entry_actions", "exit_actions", "action_pre",
    "subaction_main", "subaction_gfx", "subaction_sfx", "subaction_other", "anchored_item_positions",
    "gooey_bomb_positions", "bone_ref1", "bone_ref2", "entry_action_overrides", "exit_action_overrides",
    "unknown1", "samus_arm_cannon_positions", "unknown2", "static_articles", "entry_articles",
    "unknown3", "unknown4", "flags1", "flags2",
]
# brawllib_rs fighter_data_common.rs arc_fighter_data_common
FT_DATA_COMMON_HEADER = [
    "global_ics", "global_ics_sse", "ics", "ics_sse", "entry_actions", "exit_actions", "flash_overlay_array",
    "unk1", "unk2", "unk3", "unk4", "unk5", "unk6", "unk7", "unk8", "unk9", "unk10", "unk11", "unk12",
    "flash_overlay_offset", "screen_tints", "leg_bones", "unk13", "unk14", "unk15", "unk16",
]


def snake(s):
    s = s.replace("&", " and ").replace("+", " plus ")
    s = re.sub(r"[^A-Za-z0-9]+", "_", s).strip("_").lower()
    s = re.sub(r"_+", "_", s)
    return s


def attributes():
    text = open(BC_MOVEDEF, encoding="utf-8", errors="replace").read()
    out = {}
    for m in re.finditer(r'AttributeArray\[(\d+)\]\s*=\s*new AttributeInfo\(\)\s*\{(.*?)\};', text, re.S):
        i = int(m.group(1))
        body = m.group(2)
        name = re.search(r'_name\s*=\s*"((?:[^"\\]|\\.)*)"', body).group(1)
        ty = int(re.search(r'_type\s*=\s*(\d+)', body).group(1))
        out[i] = (name, ty)
    if len(out) != 185:
        sys.exit(f"expected 185 BrawlCrate attributes, got {len(out)}")
    # brawllib_rs sakurai/fighter_data/mod.rs fighter_attributes: `name: data.f32_be(0x..)`
    blr = {}
    for n, off in re.findall(r"^\s*(\w+):\s*data\.\w+\((0x[0-9a-fA-F]+)\)", open(f"{BLR}/sakurai/fighter_data/mod.rs").read(), re.M):
        blr.setdefault(int(off, 16), n)
    blr[0x2DC] = "weight_dependent_throw_flags"   # brawllib_rs splits it into bits 0-3 (b/f/hi/lw)
    fields, seen = [], set()
    for i in range(185):
        name, ty = out[i]
        off = i * 4
        m = re.match(r"\*?0x([0-9A-Fa-f]+)\s*(.*)", name)
        if not m or int(m.group(1), 16) != off:
            sys.exit(f"attribute {i}: unexpected name {name!r}")
        label = m.group(2).strip()
        guess = "?" in label
        cname = BH_ATTR.get(off) or (snake(label.rstrip("?")) if label and not guess else "")
        if not cname and off in blr:
            cname, guess = blr[off], False      # brawllib_rs fills a word BrawlCrate leaves unnamed
            label = label or f"(brawllib_rs) {blr[off]}"
        if not cname and label:
            cname = snake(label.rstrip("?"))
        cname = cname or f"x{off:03X}"
        if not re.match(r"[a-z_]", cname):
            cname = "x" + cname
        if guess and off not in BH_ATTR and not cname.startswith("x"):
            cname += "_q"   # the source marks the name as a guess
        fix_name, fix_type = ATTR_FIX.get(off, (None, None))
        if fix_name:
            cname = fix_name
        if fix_type:
            ty = 1 if fix_type == "i" else 0
        if cname in seen:
            cname = f"{cname}_{off:03X}"
        seen.add(cname)
        fields.append((cname, off, "SM_FIELD_S32" if ty == 1 else "SM_FIELD_F32", label))
    return fields


def bc_events():
    text = open(BC_MOVEDEF, encoding="utf-8", errors="replace").read()
    out = {}
    for p in text.split("EventDictionary.Add(")[1:]:
        m = re.match(r'\s*(0x[0-9A-Fa-f]+),\s*new ActionEventInfo\(\s*(?:0x)?[0-9A-Fa-f]+,\s*"((?:[^"\\]|\\.)*)"', p)
        if not m:
            continue
        ev = int(m.group(1), 16)
        l = re.search(r'new long\[\]\s*\{([^}]*)\}', p)
        types = [int(x) for x in re.findall(r"-?\d+", l.group(1))] if l else []
        out[ev] = (m.group(2), types)
    return out


def psac_events():
    lines = open(f"{PSAC}/Events.txt", encoding="utf-8-sig", errors="replace").read().split("\n")
    out, i = {}, 0
    while i < len(lines):
        if re.fullmatch(r"[0-9A-Fa-f]{8}", lines[i].strip()):
            ev = int(lines[i].strip(), 16)
            name = lines[i + 1].strip() if i + 1 < len(lines) else ""
            types = lines[i + 3].strip() if i + 3 < len(lines) else ""
            out[ev] = (name, [int(c) for c in types if c.isdigit()])
            i += 4
        else:
            i += 1
    return out


def requirements():
    names = {}
    for i, line in enumerate(open(f"{PSAC}/Requirements.txt", encoding="utf-8-sig", errors="replace")):
        line = line.strip()
        if line and not re.fullmatch(r"[0-9A-Fa-f]{2}", line):
            names[i] = line
    # brawllib_rs script.rs Argument::new (includes the 0x27xx range)
    src = open(f"{BLR}/script.rs").read()
    for v, n in re.findall(r"(0x[0-9A-Fa-f]{4}) => Requirement::(\w+)", src):
        names.setdefault(int(v, 16), re.sub(r"(?<!^)([A-Z])", r" \1", n))
    return names


def ic_labels():
    out, kind = {}, "float"
    for line in open(BRE_IC, encoding="utf-8"):
        if line.startswith("## "):
            kind = "int" if "Int" in line else "float"
        m = re.match(r"\s*(0x[0-9A-Fa-f]+)\s*\|\s*0x[0-9A-Fa-f]+\s*\|\s*(\d+)\s*\|\s*([^|]*?)\s*(?:\|\s*(.*?))?\s*$", line)
        if m:
            label = (m.group(4) or "").replace('"', "'").replace("\\", "/")
            label = re.sub(r"rowspan=\d+\|\s*", "", label)
            out[int(m.group(2))] = (int(m.group(1), 16), kind, m.group(3).strip(), label.strip())
    return out


def cstr(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    attrs = attributes()
    bc, ps = bc_events(), psac_events()
    reqs = requirements()
    ics = ic_labels()
    o = ["// Generated by tools/brawl_gen.py from BrawlCrate, BrawlHeaders, brawllib_rs, PSA-Compressor",
         "// (pm-hax) and BrawlRE docs. Tier-3 community data (research/brawl/claims.toml). Do not edit.",
         "#pragma once", "#include <stdint.h>", '#include "sm_be.h"', "",
         "#ifndef SM_FIELD_DESC_DEFINED", "#define SM_FIELD_DESC_DEFINED",
         "typedef enum { SM_FIELD_F32, SM_FIELD_S32, SM_FIELD_U32, SM_FIELD_S16, SM_FIELD_U16, SM_FIELD_S8, SM_FIELD_U8 } SmFieldKind;",
         "typedef struct { const char *name; uint32_t offset; SmFieldKind kind; } SmFieldDesc;",
         "#endif", ""]
    o.append(f"// Fighter attributes: {len(attrs)} words (moveset data section, header word 'attributes').")
    o.append(f"#define BRAWL_ATTR_SIZE 0x{len(attrs) * 4:X}")
    for name, off, kind, label in attrs:
        ty, rd = ("float", "be_f32") if kind == "SM_FIELD_F32" else ("int32_t", "be_s32")
        o.append(f"static inline {ty} BrawlAttr_{name}(const uint8_t *p) {{ return {rd}(p + 0x{off:X}); }}")
    o.append(f"static const SmFieldDesc kBrawlAttrFields[{len(attrs)}] = {{")
    o += [f"    {{ {cstr(n)}, 0x{off:X}, {k} }}," for n, off, k, _ in attrs]
    o.append("};")
    o.append(f"// BrawlCrate's label for each attribute word (\"\" when it has none).")
    o.append(f"static const char *const kBrawlAttrLabels[{len(attrs)}] = {{")
    o += [f"    {cstr(label)}," for _, _, _, label in attrs]
    o.append("};\n")

    o.append("// Moveset 'data' section header: word i is an offset into the archive's data.")
    for i, n in enumerate(FT_DATA_HEADER):
        o.append(f"#define BRAWL_FTDATA_{n.upper()} 0x{4 * i:X}")
    o.append(f"static const char *const kBrawlFtDataHeader[{len(FT_DATA_HEADER)}] = {{ " +
             ", ".join(cstr(n) for n in FT_DATA_HEADER) + " };")
    o.append("// Fighter.pac 'dataCommon' section header.")
    for i, n in enumerate(FT_DATA_COMMON_HEADER):
        o.append(f"#define BRAWL_FTCOMMON_{n.upper()} 0x{4 * i:X}")
    o.append(f"static const char *const kBrawlFtCommonHeader[{len(FT_DATA_COMMON_HEADER)}] = {{ " +
             ", ".join(cstr(n) for n in FT_DATA_COMMON_HEADER) + " };\n")

    ids = sorted(set(bc) | set(ps))
    o.append("// Event dictionary. id = module << 24 | code << 16 | argc << 8 (low byte 0).")
    o.append("// types: default argument types, one digit each (0 value, 1 scalar, 2 pointer, 3 bool, 4 file,")
    o.append("// 5 variable, 6 requirement); src: 1 BrawlCrate, 2 PSA-Compressor, 3 both.")
    o.append("typedef struct { uint32_t id; const char *name; const char *types; uint8_t src; } BrawlEventInfo;")
    o.append(f"#define BRAWL_NEVENTS {len(ids)}")
    o.append(f"static const BrawlEventInfo kBrawlEvents[{len(ids)}] = {{")
    for ev in ids:
        name, types = bc.get(ev) or ps.get(ev)
        if ev in ps and (not types) and ps[ev][1]:
            types = ps[ev][1]
        src = (1 if ev in bc else 0) | (2 if ev in ps else 0)
        o.append(f"    {{ 0x{ev:08X}u, {cstr(name)}, \"{''.join(str(t) for t in types)}\", {src} }},")
    o.append("};\n")

    o.append("// Requirement names by id (the low 16 bits of a requirement argument).")
    o.append("typedef struct { uint32_t id; const char *name; } BrawlReqInfo;")
    o.append(f"static const BrawlReqInfo kBrawlRequirements[{len(reqs)}] = {{")
    o += [f"    {{ 0x{k:X}, {cstr(v)} }}," for k, v in sorted(reqs.items())]
    o.append("};\n")

    lay = dict(l.split() for l in open(os.path.join(os.path.dirname(__file__), "brawl_ic_layout.txt"))
               if l.strip() and not l.startswith("#"))
    o.append("// Per-word class of dataCommon's soCommonParam (words 0/1) and ftCommonParam (2/3) structs, from")
    o.append("// tools/brawl_ic_layout.txt (derived from live memory by tools/brawl_ic_layout.py): f float,")
    o.append("// n float the game negates at load, i int, p pointer, - not in an IC array. The k-th f/n word is")
    o.append("// IC-Basic BRAWL_IC_SO_FLOAT0 + k (so) or BRAWL_IC_FT_FLOAT0 + k (ft); the k-th i word is")
    o.append("// BRAWL_IC_SO_INT0 + k or BRAWL_IC_FT_INT0 + k (numbering: BrawlRE IC memory map).")
    o.append(f'static const char kBrawlSoParamLayout[] = "{lay["so"]}";')
    o.append(f'static const char kBrawlFtParamLayout[] = "{lay["ft"]}";')
    o.append("#define BRAWL_IC_SO_FLOAT0 2002")
    o.append("#define BRAWL_IC_SO_INT0 22001")
    o.append("#define BRAWL_IC_FT_FLOAT0 3117")
    o.append("#define BRAWL_IC_FT_INT0 23030\n")
    o.append("// IC-Basic labels from the BrawlRE IC memory map (its default values are game data and stay out")
    o.append("// of the repo; tools/brawl_ic_check.py compares them with cache/brawl/common.json).")
    o.append("typedef struct { int32_t ic; const char *label; } BrawlIcInfo;")
    o.append(f"static const BrawlIcInfo kBrawlIcLabels[{len(ics)}] = {{")
    o += [f"    {{ {k}, {cstr(l)} }}," for k, (a, t, d, l) in sorted(ics.items())]
    o.append("};")
    print("\n".join(o))


if __name__ == "__main__":
    main()
