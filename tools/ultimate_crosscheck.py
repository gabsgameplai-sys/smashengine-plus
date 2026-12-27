#!/usr/bin/env python3
"""Cross-check ultimateimport's output against independent community parsers of the same files.

  ultimate_crosscheck.py prc JSON XML [JSONPATH]
      Compare a param tree ultimateimport wrote (common.json "params", or a fighter's
      "fighter_param") with prc-rs's XML of the same file (ultx prc2xml), leaf by leaf in document
      order: types, numbers (as f32), bools, hash labels. JSONPATH picks the subtree: "params" or
      "fighter_param"; for fighter_param.xml the fighter's table entry is found by fighter_kind.
  ultimate_crosscheck.py mlist JSON YML
      Compare a fighter's "motions" with motion_lib's YAML dump of the same motion_list.bin
      (motion kind, game script, flags, blend frames, animations, scripts, extra).

Both references are the community's own parsers (prc-rs, motion_lib), so agreement shows the C
importer reads the files the way those tools do; it says nothing about what the game does with them.
Exit status 1 on any mismatch.
"""
import json
import struct
import sys
import xml.etree.ElementTree as ET

INT_TAGS = {"sbyte", "byte", "short", "ushort", "int", "uint"}


def f32(x):
    return struct.unpack("<f", struct.pack("<f", float(x)))[0]


def json_leaves(v, out):
    if isinstance(v, dict):
        for k in v.values():
            json_leaves(k, out)
    elif isinstance(v, list):
        for k in v:
            json_leaves(k, out)
    else:
        out.append(v)


def xml_leaves(e, out):
    if e.tag in ("struct", "list"):
        for c in e:
            xml_leaves(c, out)
    else:
        out.append((e.tag, e.text or ""))


def cmp_prc(jpath, xpath, sub):
    j = json.load(open(jpath))
    root = ET.parse(xpath).getroot()
    node = j[sub]
    if sub == "fighter_param":
        kind = node["fighter_kind"]
        table = root.find("list[@hash='fighter_param_table']")
        entry = [s for s in table if s.find("hash40[@hash='fighter_kind']").text == kind]
        if not entry:
            print(f"no fighter_param_table entry for {kind} in {xpath}")
            return 1
        root = entry[0]
    a, b = [], []
    json_leaves(node, a)
    xml_leaves(root, b)
    bad = 0
    if len(a) != len(b):
        print(f"leaf count differs: json {len(a)} xml {len(b)}")
        bad += 1
    for i, (va, (tag, txt)) in enumerate(zip(a, b)):
        ok = True
        if tag == "float":
            ok = isinstance(va, float) and f32(va) == f32(txt)
        elif tag in INT_TAGS:
            ok = isinstance(va, int) and not isinstance(va, bool) and va == int(txt, 0)
        elif tag == "bool":
            ok = va is (txt.strip() == "true")
        elif tag in ("hash40", "string"):
            ok = str(va).lower() == txt.lower()
        if not ok:
            bad += 1
            if bad <= 10:
                print(f"  leaf {i}: json {va!r} vs xml <{tag}> {txt!r}")
    print(f"{jpath} [{sub}] vs {xpath}: {min(len(a), len(b))} leaves compared, {bad} mismatches")
    return 1 if bad else 0


def parse_mlist_yml(path):
    """The subset motion_lib writes: nested maps by indentation, '- name:' list items."""
    motions, cur, key, sub = {}, None, None, None
    for raw in open(path):
        line = raw.rstrip("\n")
        if not line.strip() or line.startswith("---"):
            continue
        ind = len(line) - len(line.lstrip(" "))
        s = line.strip()
        if ind == 2 and s.endswith(":"):
            cur = motions.setdefault(s[:-1], {"flags": {}, "animations": [], "scripts": [], "extra": None})
        elif cur is None:
            continue
        elif ind == 4:
            k, _, v = s.partition(":")
            v = v.strip()
            key = k
            if k == "game_script":
                cur["game_script"] = v
            elif k == "blend_frames":
                cur["blend_frames"] = int(v)
            elif k == "extra":
                cur["extra"] = {} if v != "~" and v != "null" else None
        elif ind >= 6:
            if key == "flags":
                k, _, v = s.partition(":")
                cur["flags"][k] = v.strip() == "true"
            elif key == "animations":
                if s.startswith("- name:"):
                    cur["animations"].append(s.split(":", 1)[1].strip())
            elif key == "scripts":
                if s.startswith("- "):
                    cur["scripts"].append(s[2:].strip())
            elif key == "extra" and cur["extra"] is not None:
                k, _, v = s.partition(":")
                cur["extra"][k] = v.strip()
    return motions


FLAG_BITS = ["turn", "loop", "move", "fix_trans", "fix_rot", "fix_scale", "unk_40", "unk_80", "unk_100", "unk_200",
             "unk_400", "unk_800", "unk_1000", "unk_2000"]


def cmp_mlist(jpath, ypath):
    j = json.load(open(jpath))
    y = parse_mlist_yml(ypath)
    bad = 0
    names = [m["kind"] for m in j["motions"]]
    if names != list(y.keys()):
        common = [n for n in names if n in y]
        print(f"motion kinds: json {len(names)}, yml {len(y)}, in both {len(common)} (unlabeled hashes print differently)")
    compared = 0
    for m in j["motions"]:
        r = y.get(m["kind"])
        if r is None:
            continue
        compared += 1
        flags = sum(1 << i for i, f in enumerate(FLAG_BITS) if r["flags"].get(f))
        exp = {"game_script": r.get("game_script"), "flags": flags, "blend_frames": r.get("blend_frames"),
               "anims": r["animations"], "scripts": r["scripts"]}
        got = {"game_script": m["game_script"], "flags": m["flags"], "blend_frames": m["blend_frames"],
               "anims": m["anims"], "scripts": m["scripts"]}
        if r["extra"] is not None:
            e = r["extra"]
            exp["extra"] = [int(e["xlu_start"]), int(e["xlu_end"]), int(e["cancel_frame"]), e["no_stop_intp"] == "true"]
            got["extra"] = m.get("xlu", [None, None]) + [m.get("cancel_frame"), m.get("no_stop_intp")]
        for k in exp:
            a, b = got[k], exp[k]
            # A name either side couldn't resolve is printed as 0x<hash>: not a mismatch of values.
            if isinstance(a, list):
                pairs = list(zip(a, b)) if len(a) == len(b) else [(a, b)]
            else:
                pairs = [(a, b)]
            for pa, pb in pairs:
                if pa == pb or (isinstance(pa, str) and isinstance(pb, str) and (pa.startswith("0x") or pb.startswith("0x"))):
                    continue
                bad += 1
                if bad <= 10:
                    print(f"  {m['kind']}.{k}: json {a!r} vs yml {b!r}")
                break
    print(f"{jpath} motions vs {ypath}: {compared} motions compared, {bad} mismatches")
    return 1 if bad else 0


def main():
    if len(sys.argv) >= 4 and sys.argv[1] == "prc":
        return cmp_prc(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else "params")
    if len(sys.argv) == 4 and sys.argv[1] == "mlist":
        return cmp_mlist(sys.argv[2], sys.argv[3])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
