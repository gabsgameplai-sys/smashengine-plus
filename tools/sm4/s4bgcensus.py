#!/usr/bin/env python3
"""Census of the Smash 4 Omega forms' background data (PB-S4-BGSURVEY).

Reads a listing (`sm4shtool IMG ls stage/end`) and the small files extracted next to it
(`.mta`, `.omo`, `.xmb`, `animation/*.bin`, `effect/*`) and prints, per form, its model sets with their
animation files (skeletal `.omo`: nodes and frames; material `.mta`: frames, animated material properties,
visibility tracks), the stage's effect files and the animation / render / param extras. Game data may live
inside or outside the repo: the listing and the extracted files usually live in a scratch folder.

  s4bgcensus.py LISTING DATA_DIR [--json OUT]    (DATA_DIR/<Form>/model/<set>/model.mta ... as extracted)

Rows are tier 3 facts read from the user's own files; nothing here is copied back into the repo.
"""
import json
import os
import re
import struct
import sys


def cstr(b, o):
    if o >= len(b):
        return ""
    e = b.find(b"\0", o)
    return b[o:e].decode("latin1") if e >= 0 else ""


def mta_info(b):
    """Loop length, material property tracks, texture patterns, visibility tracks of a model.mta.

    The header's frame count (+8) is not a length (flag sets hold 58 beside 2900, a grass set 51847200): `frames`
    is the longest of the tracks' own lengths (a property track's value count - 1, a pattern's last frame + 1, a
    visibility track's last frame + 1), `header_frames` the field as stored. `props` maps a property name to
    [tracks, longest], `vis` lists the visibility tracks as (mesh, keys, loop), `pats` the texture patterns as
    (material hash, keys, loop). Offsets as sm4sh_nud.h "MTA" documents them (tier 3)."""
    if b[:4] != b"MTA4" or len(b) < 0x28:
        return None
    header = struct.unpack(">I", b[8:12])[0]
    nm, mo = struct.unpack(">II", b[0x18:0x20])
    props, pats, loops = {}, [], [1]
    for i in range(min(nm, 4096)):
        e = struct.unpack(">I", b[mo + 4 * i:mo + 4 * i + 4])[0]
        h, np_, pt = struct.unpack(">3I", b[e + 4:e + 16])
        for k in range(min(np_, 64)):
            po = struct.unpack(">I", b[pt + 4 * k:pt + 4 * k + 4])[0]
            name = cstr(b, struct.unpack(">I", b[po:po + 4])[0])
            nfr = struct.unpack(">I", b[po + 12:po + 16])[0]
            props.setdefault(name, [0, 0])
            props[name][0] += 1
            props[name][1] = max(props[name][1], nfr)
            loops.append(max(nfr - 1, 1))
        if b[e + 16]:   # a texture pattern: {first texture, key count, key offset, last frame}
            rp = struct.unpack(">I", b[struct.unpack(">I", b[e + 20:e + 24])[0]:][:4])[0]
            nk, last = struct.unpack(">I", b[rp + 4:rp + 8])[0], struct.unpack(">I", b[rp + 12:rp + 16])[0]
            pats.append((h, nk, last + 1))
            loops.append(last + 1)
    nv, vo = struct.unpack(">II", b[0x20:0x28])
    vis = []
    for i in range(min(nv, 4096)):
        e = struct.unpack(">I", b[vo + 4 * i:vo + 4 * i + 4])[0]
        d = struct.unpack(">I", b[e + 8:e + 12])[0]
        last, _, nk = struct.unpack(">IHH", b[d:d + 8])
        vis.append((cstr(b, struct.unpack(">I", b[e:e + 4])[0]), nk, last + 1))
        loops.append(last + 1)
    return {"frames": max(loops), "header_frames": header, "nmat": nm, "props": props, "pats": pats, "vis": vis}


def omo_info(b):
    if b[:4] != b"OMO ":
        return None
    nodes, frames = struct.unpack(">HH", b[0x0E:0x12])
    return {"nodes": nodes, "frames": frames}


def xmb_strings(b):
    """The value strings of an XMB (the last string table)."""
    if b[:4] != b"XMB ":
        return []
    off = struct.unpack(">12I", b[:48])
    p, out = off[10], []
    while p < len(b):
        e = b.find(b"\0", p)
        if e < 0:
            break
        out.append(b[p:e].decode("latin1"))
        p = e + 1
    return [s for s in out if s]


def load(listing, data):
    forms = {}
    for line in open(listing):
        f = line.split(None, 2)
        if len(f) < 3:
            continue
        size, path = int(f[0]), f[2].strip()
        m = re.match(r"stage/end/([^/]+)/(.*)", path)
        if not m or path.endswith("/"):
            continue
        forms.setdefault(m.group(1), {})[m.group(2)] = size
    res = {}
    for form, files in sorted(forms.items()):
        sets = {}
        extra = {"anim_bin": [], "render": [], "param": [], "effect": []}
        for rel, size in files.items():
            mm = re.match(r"model/([^/]+)/(.*)", rel)
            if mm:
                sets.setdefault(mm.group(1), {"files": {}})["files"][mm.group(2)] = size
                continue
            mm = re.match(r"animation/([^/]+)/([^/]+\.omo)$", rel)
            if mm:
                s = sets.setdefault(mm.group(1), {"files": {}})
                p = os.path.join(data, form, rel)
                if os.path.exists(p):
                    s["omo"] = omo_info(open(p, "rb").read())
                continue
            for key, pre in (("anim_bin", "animation/"), ("render", "render/"), ("param", "param/"), ("effect", "effect/")):
                if rel.startswith(pre):
                    extra[key].append(rel[len(pre):])
        for name, s in sets.items():
            p = os.path.join(data, form, "model", name, "model.mta")
            if os.path.exists(p):
                s["mta"] = mta_info(open(p, "rb").read())
            p = os.path.join(data, form, "model", name, "model.xmb")
            if os.path.exists(p):
                s["xmb"] = xmb_strings(open(p, "rb").read())
        res[form] = {"sets": sets, **extra}
    return res


def main():
    listing, data = sys.argv[1], sys.argv[2]
    res = load(listing, data)
    if "--json" in sys.argv:
        json.dump(res, open(sys.argv[sys.argv.index("--json") + 1], "w"), indent=1)
    for form, r in res.items():
        sets = r["sets"]
        n_omo = sum(1 for s in sets.values() if s.get("omo") and s["omo"]["frames"] > 1)
        n_mta = sum(1 for s in sets.values() if s.get("mta"))
        n_uv = sum(1 for s in sets.values() if s.get("mta") and "NU_colorSamplerUV" in s["mta"]["props"])
        n_vis = sum(1 for s in sets.values() if s.get("mta") and s["mta"]["vis"])
        n_gain = sum(1 for s in sets.values() if s.get("mta") and any("ColorGain" in k for k in s["mta"]["props"]))
        n_pat = sum(1 for s in sets.values() if s.get("mta") and s["mta"]["pats"])
        print("%-16s sets %2d  omo>1f %2d  mta %2d (uv %2d gain %2d pattern %2d vis %2d)  anim .bin %2d  effect %s" %
              (form, len(sets), n_omo, n_mta, n_uv, n_gain, n_pat, n_vis, len(r["anim_bin"]), "yes" if r["effect"] else "-"))


if __name__ == "__main__":
    main()
