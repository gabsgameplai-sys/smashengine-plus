#!/usr/bin/env python3
"""Generate engine/games/melee/gen/melee_efx_table.h: what each Melee effect id spawns.

The spec is the decomp's three effect dispatchers (~/decomps/melee/src/melee/ef): efAsync_Dispatch
(efasync.c, the common effects 0x3E8-0x477), efAlt_Spawn (efalt.c, 0x479-0x4B9) and efSync_Spawn's own
switch (efsync.c, 0x4BB-0x512). Each case is a short sequence of calls to the efLib helpers (a model
effect at a position or on a joint, a particle generator at a position, on a joint, or in its own SRT)
followed by adjustments (a facing turn, a Z rotation, a scale, an update callback, a lifetime) that
read the caller's arguments in order. This script reads those sequences into rows of data; the
presentation (melee_vfx.c) implements the helpers once and plays the rows. Cases whose code does
something else are listed as unhandled (the effect is then skipped, with a note).

    tools/melee_efx_gen.py [--decomp ~/decomps/melee] [--out engine/games/melee/gen/melee_efx_table.h] [-v]
"""
import argparse
import os
import re
import sys

OPS = {
    "efLib_Create_Attach_Pos": ("MODEL", "POS", ""),
    "efLib_Create_Attach": ("MODEL", "JOINT", ""),
    "efLib_Create_AttachChild": ("MODEL", "JOINT", "CHILD"),
    "efLib_Create_Attach_Scale": ("MODEL", "JOINT", "OWNER_SCALE"),
    "efLib_Create_AttachChild_Scale": ("MODEL", "JOINT", "CHILD|OWNER_SCALE"),
    "efLib_Create_Attach_Scale_FacingDir": ("MODEL", "JOINT", "OWNER_SCALE|FACE_OWNER"),
    "efLib_Create": ("MODEL", "NONE", ""),
    "efLib_CreateGenerator": ("GEN", "POS", ""),
    "efLib_CreateGenerator_Attach": ("GEN", "JOINT", "NOTURN"),
    "efLib_CreateGenerator_Attach_AddAppSRT": ("GEN", "JOINT", "SRT_FOLLOW"),
    "efLib_CreateGenerator_Attach_Scale": ("GEN", "JOINT", "SRT_FOLLOW|OWNER_SCALE"),
    "efLib_CreateGenerator_AppSRT_SetScale": ("GEN", "JOINT", "SRT_FOLLOW|SCALE_ARG"),
    "efLib_CreateGenerator_AppSRT_SetFacingDir": ("GEN", "JOINT", "SRT_FOLLOW|FACING_ARG"),
    "efLib_CreateGenerator_AppSRT_SetFacingDirScale": ("GEN", "JOINT", "SRT_FOLLOW|FACING_ARG|SCALE_ARG"),
    "efLib_CreateGenerator_Translate_FacingDir": ("GEN", "POS", "SRT|FACING_ARG"),
    "efLib_CreateGenerator_AddAppSRT": ("GEN", "NONE", "SRT"),
    "hsd_8039EFAC": ("GEN", "JOINT", ""),
    "hsd_8039F6CC": ("GEN", "JOINT", "ONCE"),
    "efLib_CreateGenerator_AppSRT_SetPos": ("GEN", "JOINT", "SETPOS"),
}
CALL_RE = re.compile(r"\b(" + "|".join(sorted(OPS, key=len, reverse=True)) + r")\s*\(")
UPDATES = [
    "efLib_Cb_SetOffsetY_FromParamY", "efLib_Cb_SetScale_FromParamX", "efLib_Cb_SetRotYAndTransition",
    "efLib_Cb_SetJObjOffsetZ", "efLib_Cb_SetRotY_FromFighterDir", "efLib_Cb_SetRotYZ_FromFighter",
    "efLib_Cb_Fall_FromParamY", "efLib_Cb_SetOffset_FromParams", "efLib_Cb_LifetimeEndSpawn",
    "efLib_Cb_SetScaleRotY_FromFighter", "efLib_Cb_SetRotYZ_FromParamZ_FighterDir", "efLib_Cb_ftMr_SpecialLw",
    "efLib_Cb_ftLg_SpecialLw", "efLib_Cb_ftKp_SpecialHi", "efLib_Cb_ftCo_Bury", "efLib_Cb_ApplyStoredAlpha",
    "efLib_Cb_AccumOffset_FromParams",
]


def body_of(src, fname):
    i = src.index(fname + "(")
    i = src.index("{", i)
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j]
    raise ValueError(fname)


def split_cases(body):
    """[(ids, text)]: consecutive case labels share the text up to the next case's labels (goto'd
    shared blocks are appended by the caller)."""
    out = []
    pos = [(m.start(), int(m.group(1), 16)) for m in re.finditer(r"\bcase\s+(0x[0-9A-Fa-f]+|\d+)\s*:", body)]
    k = 0
    while k < len(pos):
        ids = [pos[k][1]]
        start = pos[k][0]
        while k + 1 < len(pos) and not body[body.index(":", pos[k][0]) + 1:pos[k + 1][0]].strip():
            k += 1
            ids.append(pos[k][1])
        end = pos[k + 1][0] if k + 1 < len(pos) else len(body)
        text = body[body.index(":", pos[k][0]) + 1:end]
        out.append((ids, text))
        k += 1
    return out


def num(s):
    s = s.strip().rstrip("U").rstrip("u")
    return int(s, 16) if s.lower().startswith("0x") else int(s)


def parse_case(gfx, text, blocks):
    # a goto into a shared block: the value the case sets, then the block
    m = re.search(r"goto\s+(\w+)\s*;", text)
    shared_val = None
    if m and m.group(1) in blocks:
        mv = re.search(r"(\w+)\s*=\s*([0-9.]+f?|0x[0-9A-Fa-f]+)\s*;", text)
        shared_val = mv.group(2) if mv else None
        text = text[:m.start()] + blocks[m.group(1)]
    elif re.search(r"\w+:\s*\{", text):
        pass
    rows = []
    kval = 0.0
    calls = list(CALL_RE.finditer(text))
    if not calls:
        return rows, "no call"
    for ci, c in enumerate(calls):
        fn = c.group(1)
        # the arguments of the call
        depth, j = 0, c.end() - 1
        for j in range(c.end() - 1, len(text)):
            if text[j] == "(":
                depth += 1
            elif text[j] == ")":
                depth -= 1
                if depth == 0:
                    break
        args = [a.strip() for a in re.split(r",(?![^()]*\))", text[c.end():j])]
        seg_end = calls[ci + 1].start() if ci + 1 < len(calls) else len(text)
        after = text[j:seg_end]
        kind, first, flags = OPS[fn]
        flags = [f for f in flags.split("|") if f]
        if fn in ("hsd_8039EFAC", "hsd_8039F6CC"):
            target = args[2]
        else:
            target = args[0]
        try:
            tid = num(target)
        except ValueError:
            mt = re.search(r"\b%s\s*=\s*(0x[0-9A-Fa-f]+|\d+)\s*;" % re.escape(target), text)
            if mt:
                tid = num(mt.group(1))
            elif shared_val is not None:
                tid = num(shared_val)
            else:
                return rows, "target %s" % target
        # the first va_arg: a Vec3 position or a joint
        joint_arg = None
        if first == "JOINT":
            a = args[3] if fn in ("hsd_8039EFAC", "hsd_8039F6CC") else (args[2] if len(args) > 2 else args[1])
            if fn.startswith("efLib_CreateGenerator_A") and "vlist" in " ".join(args):
                joint_arg = "VA"
            elif fn == "efLib_CreateGenerator_Attach_AddAppSRT" or fn == "efLib_CreateGenerator_Attach":
                joint_arg = "VA" if "va_arg" in a or "VA_ARG" in a else "LAST"
            elif fn == "efLib_CreateGenerator_AppSRT_SetPos":
                joint_arg = "VA"
            elif "va_arg" in a or "VA_ARG" in a:
                joint_arg = "VA"
            elif "parts[1]" in a:
                joint_arg = "PART1"
            elif "GET_JOBJ(effect->gobj)" in a:
                joint_arg = "SELF"
            else:
                joint_arg = "LAST"   # a joint read earlier (jobj_1, jobj_2 ...): the case's first va_arg
        if first == "POS" and fn == "efLib_CreateGenerator_Translate_FacingDir":
            # (id, &translate, f32_1) with f32_1 from the case: `= -*va_arg` flips
            mneg = re.search(r"if\s*\(\s*gfx_id\s*==\s*(0x[0-9A-Fa-f]+)\s*\)\s*\{\s*f32_1\s*=\s*\*va_arg", text)
            if mneg:
                if num(mneg.group(1)) != gfx:
                    flags.append("NEGDIR")
            elif re.search(r"f32_1\s*=\s*-\s*\*\s*va_arg", text):
                flags.append("NEGDIR")
            if "lb_8000B1CC(va_arg" in text or "lb_8000B1CC(EFALT_VA_ARG" in text:
                first = "JOINTPOS"
        if first == "NONE" and fn == "efLib_CreateGenerator_AddAppSRT":
            if re.search(r"->translate\s*=\s*\*va_vec3", after) or re.search(r"translate\s*=\s*\*va_arg", after) \
                    or re.search(r"->translate\s*=\s*translate\s*;", after):
                first = "POS"
            elif "lb_8000B1CC(va_arg" in after or "lb_8000B1CC(EFALT_VA_ARG" in after:
                first = "JOINTPOS"
            elif re.search(r"lb_8000B1CC\(\s*jobj\s*,", after):
                first = "JOINTPOS"
            if re.search(r"rot\.z\s*=\s*f32_1", after):
                flags.append("ROTZ_ARG")
            mconst = re.search(r"\bf32_2\s*=\s*([0-9.]+)f\s*;", text)
            if re.search(r"scale\.z\s*=\s*f32_2", after) and mconst:
                flags.append("SCALE_CONST")
                life = 0
                kval = float(mconst.group(1))
            elif re.search(r"scale\.z\s*=\s*f32_[12]", after) or re.search(r"scale\.z\s*=\s*\*va_arg", after):
                flags.append("SCALE_ARG")
            if re.search(r"scale\.z\s*=\s*scale\.y", after):
                flags.append("OWNER_SCALE")
            if re.search(r"rot\.y\s*=\s*M_PI_2", after):
                flags.append("ROTY90")
            if re.search(r"rot\.y\s*=\s*rot_y", after):
                flags.append("ICE_ROTY")
        # adjustments after a model's creation
        if kind == "MODEL":
            if re.search(r"SetEffectFacingDir\(ret_obj,\s*\*va_arg", after) or re.search(r"\*va_arg\(vlist, f32\*\)\s*<\s*0\.0f", after) \
                    or re.search(r"\*value_ptr\s*<\s*0\.0f", after) or re.search(r"\*EFALT_VA_ARG\(f32\*\)\s*<\s*0\.0f", after):
                flags.append("FACING_ARG")
            if re.search(r"SetRotationY\([^;]*M_PI_2\s*\)", after) and "FACING_ARG" not in flags:
                flags.append("ROTY90")
            if "SetEffectRotationZFromPtr" in after or re.search(r"SetRotationZ\([^;]*\*(va_arg|EFALT_VA_ARG)", after) \
                    or re.search(r"f32_2\s*=\s*\*va_arg[^;]*;\s*HSD_JObjSetRotationZ", after):
                flags.append("ROTZ_ARG")
            if "SetEffectRandomRotationZ" in after:
                flags.append("RANDROTZ")
            if re.search(r"scale\.z\s*=\s*f32_[12]", after) or "SetEffectScaleXYZ" in after or \
                    re.search(r"SetScale\(setter_jobj", after):
                flags.append("SCALE_ARG")
            if "0.04f * (*va_arg" in after:
                flags.append("DMG_SCALE")
            if "SetTevKonstColor" in after and ("va_arg(vlist, u32)" in after):
                flags.append("KONST_ARG")
            if re.search(r"HSD_JObjGetScale\(\s*\(?jobj_2\s*=\s*GET_JOBJ\(gobj\)|HSD_JObjGetScale\(jobj_1, &scale\);\s*HSD_JObjSetScale\(GET_JOBJ", after):
                flags.append("OWNER_SCALE")
        upd = "NONE"
        for u in UPDATES:
            if u in after:
                upd = u.replace("efLib_Cb_", "")
        life = 0
        ml = re.search(r"->lifetime\s*=\s*(0x[0-9A-Fa-f]+|\d+)U?\s*;", after)
        if ml:
            life = num(ml.group(1))
        rows.append([gfx, kind, first, joint_arg or "", sorted(set(flags)), tid, upd, life, kval])
    # the hit spark's Randi(8): the first model one time in eight, else the second, both adjusted alike
    if "HSD_Randi(8)" in text and len(rows) == 2:
        rows[0][4] = sorted(set(rows[1][4]) | {"RAND8"})
        rows[1][4] = sorted(set(rows[1][4]) | {"ELSE"})
    # a second joint argument: the case's second va_arg joint
    nva = 0
    for r in rows:
        if r[3] == "LAST":
            r[3] = "VA"
        if r[3] == "VA":
            nva += 1
            if nva == 2 and len(re.findall(r"va_arg\([^)]*HSD_JObj\s*\*\s*\)|EFALT_VA_ARG\(HSD_JObj\s*\*\)|va_arg\(vlist,\s*void\s*\*\)", text)) >= 2:
                r[3] = "VA2"
    if re.search(r"for\s*\(\s*i\s*=\s*0;\s*i\s*<\s*(\d+)", text) or "goto loop_" in text or "parts[FtPart_" in text \
            or "efLib_Create(0x32C9" in text:
        for r in rows:
            r[4] = sorted(set(r[4]) | {"SPECIAL"})
    return rows, None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument("--decomp", default=os.path.expanduser("~/decomps/melee"))
    ap.add_argument("--out", default=os.path.join(here, "..", "engine", "games", "melee", "gen", "melee_efx_table.h"))
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    ef = os.path.join(a.decomp, "src", "melee", "ef")
    srcs = [("efasync.c", "efAsync_Dispatch"), ("efalt.c", "efAlt_Spawn"), ("efsync.c", "efSync_Spawn")]
    allrows, skipped = [], []
    for fn, func in srcs:
        src = open(os.path.join(ef, fn)).read()
        body = body_of(src, "\n" + func) if ("\n" + func) in src else body_of(src, func)
        # shared goto blocks: `block_N: {...}` or `block_N:` up to the next case
        blocks = {}
        for m in re.finditer(r"\b(block_\w+)\s*:", body):
            rest = body[m.end():]
            nxt = re.search(r"\bcase\s+0x", rest)
            blocks[m.group(1)] = rest[:nxt.start() if nxt else len(rest)]
        for ids, text in split_cases(body):
            for gfx in ids:
                rows, why = parse_case(gfx, text, blocks)
                if why or not rows:
                    skipped.append((gfx, fn, why or "no rows"))
                    continue
                allrows.extend(rows)
    allrows.sort(key=lambda r: r[0])
    out = []
    out.append("// melee_efx_table.h — generated by tools/melee_efx_gen.py from the decomp's effect dispatchers")
    out.append("// (ef/efasync.c efAsync_Dispatch, ef/efalt.c efAlt_Spawn, ef/efsync.c efSync_Spawn). Do not edit.")
    out.append("// One row per helper call an effect id makes, in order; melee_vfx.c plays them.")
    out.append("#pragma once")
    out.append("")
    out.append("static const MvfxRow kMvfxRows[] = {")
    for gfx, kind, first, ja, flags, tid, upd, life, kval in allrows:
        fl = " | ".join("MVF_" + f for f in flags) or "0"
        out.append("    { 0x%03X, MVK_%s, MVA_%s, MVJ_%s, %s, 0x%X, MVU_%s, %d, %sF }," % (
            gfx, kind, first, ja or "NONE", fl, tid, upd.upper(), life, repr(float(kval))))
    out.append("};")
    out.append("// Effect ids the generator could not read (their code does something else): skipped at run time.")
    out.append("static const u16 kMvfxSkipped[] = {")
    for gfx, fn, why in sorted(skipped):
        out.append("    0x%03X,   // %s: %s" % (gfx, fn, why))
    out.append("};")
    open(a.out, "w").write("\n".join(out) + "\n")
    print("%d rows, %d ids skipped -> %s" % (len(allrows), len(skipped), a.out))
    if a.v:
        for s in skipped:
            print("skipped 0x%03X %s: %s" % s)


if __name__ == "__main__":
    main()
