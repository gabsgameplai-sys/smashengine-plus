#!/usr/bin/env python3
"""Generate engine/games/ssb64/gen/ssb64_efx_table.h from the SSB64 decomp: the effect manager's model
effects (every `EFDesc d...` initializer in src/ef/efmanager.c: flags, display link, effect file, matrix
kinds, update and display functions, and the file offsets of the DObjDesc, MObjSubs, AnimJoint and
MatAnimJoint), the ll* offsets and file ids resolved from the ELF of a matching build, and the EFCOMMON_*
constants the effect functions use (src/ef/efdef.h). Data only: the effects' code is ssb64_vfx.c, written
from the decomp's functions.

    tools/ssb64_efx_gen.py > engine/games/ssb64/gen/ssb64_efx_table.h
"""
import os
import re
import subprocess
import sys

DECOMP = os.path.expanduser(os.environ.get("SSB64_DECOMP", "~/decomps/ssb64"))
ELF = os.path.expanduser(os.environ.get("SSB64_ELF", "~/ssb-decomp-re/build/smashbrothers.us.elf"))
NM = "/opt/homebrew/opt/llvm/bin/llvm-nm"


def symbols():
    out = subprocess.run([NM, ELF], capture_output=True, text=True).stdout
    s = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3:
            s[p[2]] = int(p[0], 16)
    return s


def strip_comments(t):
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


def matrix_kinds():
    km = {}
    for root, _, files in os.walk(os.path.join(DECOMP, "src/sys")):
        for f in files:
            if not f.endswith(".h"):
                continue
            t = strip_comments(open(os.path.join(root, f)).read())
            for m in re.finditer(r"enum\s+\w*\s*\{([^{}]*nGCMatrixKindNull[^{}]*)\}", t, re.S):
                v = 0
                for e in m.group(1).split(","):
                    e = e.strip()
                    if not e:
                        continue
                    if "=" in e:
                        k, val = [x.strip() for x in e.split("=")]
                        v = int(val, 0)
                    else:
                        k = e
                    km[k] = v
                    v += 1
    return km


def file_id(head, sym):
    """The file a desc's file_head pointer holds (FTData lists its file pointers in the order of its file ids,
    src/ft/ftdata.c: gFTData<Name><Part> / gFT<Name>File<Part> <- ll<Name><Part>FileID; the managers' common
    files)."""
    m = re.match(r"gEFManagerFiles\[(\d)\]$", head)
    if m:
        return sym[f"llEFCommonEffects{int(m.group(1)) + 1}FileID"]
    fixed = {"gFTManagerCommonFile": "llFTManagerCommonFileID", "gITManagerCommonData": "llITCommonDataFileID"}
    if head in fixed:
        return sym[fixed[head]]
    m = re.match(r"gFT(?:Data)?(\w+?)(?:File)?(Special\d|Model|Main)$", head)
    if not m:
        sys.exit(f"unknown file head {head}")
    return sym[f"ll{m.group(1)}{m.group(2)}FileID"]


# Descs whose file_head is set at run time to a pointer into the item models' file (efManagerMBallThrownMakeEffect:
# *llITCommonDataMBallThrownFileHead, efManagerCaptureKirbyStarMakeEffect / efManagerLoseKirbyStarMakeEffect:
# *llITCommonDataStarRodWeaponAttributes: the attributes' data pointers, which point into ITCommonObject, file 86).
RUNTIME_FILE = {name: ("gITManagerCommonObject", "ll_86_FileID") for name in
                ("dEFManagerMBallThrownEffectDesc", "dEFManagerCaptureKirbyStarEffectDesc", "dEFManagerLoseKirbyStarEffectDesc")}


def main():
    sym = symbols()
    km = matrix_kinds()
    src = strip_comments(open(os.path.join(DECOMP, "src/ef/efmanager.c")).read())
    heads = {f"gEFManagerFiles[{i}]": i for i in range(3)}
    descs = []
    for m in re.finditer(r"EFDesc\s+(\w+)\s*=\s*\{(.*?)\};", src, re.S):
        name, body = m.group(1), m.group(2)
        toks = [t.strip() for t in re.split(r"[,{}]", body) if t.strip()]
        if len(toks) != 15:
            sys.exit(f"{name}: {len(toks)} fields")
        fl = 0
        for f in toks[0].split("|"):
            f = f.strip()
            fl |= {"EFFECT_FLAG_USERDATA": 0x2, "EFFECT_FLAG_SPECIALLINK": 0x8}[f] if f.startswith("EFFECT") else int(f, 0)

        def offv(t):
            t = t.lstrip("&").strip()
            return 0 if t in ("0x0", "0", "NULL") else sym[t]

        def tkv(t):
            return km[t] if t in km else int(t, 0)

        head = toks[2].lstrip("&")
        fid = file_id(head, sym)
        if name in RUNTIME_FILE:   # the maker replaces the desc's file_head: the effect's data is in another file
            head, fid = RUNTIME_FILE[name][0], sym[RUNTIME_FILE[name][1]]
        descs.append(dict(name=name, flags=fl, link=int(toks[1], 0), head=head, file=heads.get(head, 0xFF),
                          fid=fid,
                          tk=[tkv(t) for t in toks[3:9]], upd=toks[9], disp=toks[10],
                          off=[offv(t) for t in toks[11:15]]))
    # The container smash (itBoxContainerSmashMakeEffect: a barrel's or crate's pieces; not an EFDesc, the item code builds
    # its DObjs by hand): a single DObj of TraRotRpyR whose list is the box item's effect display list in ITCommonObject
    # (file 86: *llITCommonDataBoxItemAttributes' data pointer - llITCommonDataBoxDataStart + llITCommonDataBoxEffectDisplayList).
    descs.append(dict(name="dEFManagerBoxSmashEffectDesc", flags=0x2, link=11, head="gITManagerCommonObject", file=0xFF,
                      fid=sym["ll_86_FileID"], tk=[km["nGCMatrixKindTraRotRpyR"], 0, 0, 0, 0, 0],
                      upd="itBoxContainerSmashUpdateEffect", disp="gcDrawDObjTreeForGObj",
                      off=[sym["llITCommonDataBoxEffectDisplayList"], 0, 0, 0]))
    # file heads that aren't the three common effect files: their file ids (gFTData*... -> ll*FileID)
    other = sorted({d["head"] for d in descs if d["file"] == 0xFF})
    defs = strip_comments(open(os.path.join(DECOMP, "src/ef/efvars.h")).read())
    consts = re.findall(r"#define\s+(EFCOMMON_\w+)\s+(.+)", defs)

    o = []
    o.append("// gen/ssb64_efx_table.h — generated by tools/ssb64_efx_gen.py from the SSB64 decomp (src/ef/efmanager.c")
    o.append("// EFDesc initializers, src/ef/efvars.h constants) and the ELF of a matching build. Do not edit.")
    o.append("#pragma once")
    o.append("#include <stdint.h>")
    o.append("")
    for i in range(3):
        n = f"llEFCommonEffects{i + 1}FileID"
        o.append(f"#define SSB64_{n} 0x{sym[n]:X}u")
    o.append("")
    o.append("// EFCOMMON_* (src/ef/efvars.h)")
    for k, v in consts:
        v = re.sub(r"\bEFCOMMON_", "SSB64_EFCOMMON_", v.strip())
        v = re.sub(r"F_CLC_DTOR32\(([^()]*)\)", r"((\1) * 0.017453292F)", v)
        o.append(f"#define SSB64_{k} ({v})")
    o.append("")
    # The colour animations (src/gm/gmcolscripts.c dGMColScriptsDescs: { script, priority, is_unlocked }) live in
    # overlay 2's data: read from the ROM at address - ovl2_VRAM + ovl2_ROM_START (their pointers too).
    cs = strip_comments(open(os.path.join(DECOMP, "src/gm/gmcolscripts.c")).read())
    m = re.search(r"GMColDesc\s+dGMColScriptsDescs\s*\[[^\]]*\]\s*=\s*\{(.*?)\};", cs, re.S)
    ncol = len(re.findall(r"\{[^{}]*\}", m.group(1)))
    o.append("// the colour animations' table (dGMColScriptsDescs, 8 bytes an entry) in overlay 2's data")
    o.append(f"#define SSB64_OVL2_VRAM 0x{sym['ovl2_VRAM']:X}u")
    o.append(f"#define SSB64_OVL2_ROM 0x{sym['ovl2_ROM_START']:X}u")
    o.append(f"#define SSB64_OVL2_ROM_END 0x{sym['ovl2_ROM_END']:X}u")
    o.append(f"#define SSB64_COLSCRIPTS_DESCS 0x{sym['dGMColScriptsDescs']:X}u")
    o.append(f"#define SSB64_COLSCRIPTS_COUNT {ncol}")
    o.append("")
    o.append("// the other file heads the descs name (resolved by ssb64_vfx.c): " + ", ".join(other))
    o.append("typedef struct Ssb64EfxDesc {")
    o.append("    const char *name;")
    o.append("    uint8_t flags, dl_link;   // EFDesc.flags (0x1 own root DObj, 0x2 user data, 0x4 a tree, 0x8 special link)")
    o.append("    uint8_t file;             // gEFManagerFiles index (0..2), 0xFF: file_head names another file")
    o.append("    uint8_t tk[6];            // transform_types1 (3), transform_types2 (3): nGCMatrixKind*")
    o.append("    uint32_t file_id;         // the relocatable file the offsets are in")
    o.append("    const char *file_head, *proc_update, *proc_display;")
    o.append("    uint32_t o_dobjsetup, o_mobjsub, o_anim_joint, o_matanim_joint;")
    o.append("} Ssb64EfxDesc;")
    o.append("")
    o.append("enum {")
    for i, d in enumerate(descs):
        o.append(f"    SSB64_EFD_{d['name'][len('dEFManager'):].replace('EffectDesc', '')} = {i},")
    o.append(f"    SSB64_EFD_COUNT = {len(descs)}")
    o.append("};")
    o.append("")
    o.append("static const Ssb64EfxDesc kSsb64EfxDescs[SSB64_EFD_COUNT] = {")
    for d in descs:
        tk = ", ".join(str(x) for x in d["tk"])
        of = ", ".join(f"0x{x:X}" for x in d["off"])
        o.append(f'    {{ "{d["name"]}", 0x{d["flags"]:X}, {d["link"]}, {d["file"]}, {{ {tk} }}, 0x{d["fid"]:X}, "{d["head"]}", '
                 f'"{d["upd"]}", "{d["disp"]}", {of} }},')
    o.append("};")
    print("\n".join(o))


main()
