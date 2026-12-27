#!/usr/bin/env python3
"""brawl_enemy_acc.py: read every Subspace enemy class's ParamAccesser from sora_enemy.rel (a lifted RAM image, research/brawl/subspace.md 2.1)
and print what it maps IC ids to, as a C table (engine/games/brawl/brawl_enemy_acc.h is its output).

    brawl_enemy_acc.py DUMP [--json]

An em<Name>ParamAccesser has three virtuals: +0x10 (getConstantFloat: IC 4000 + k -> a float at [data root word 8] + offset), +0x14 (getConstantInt: IC 24000 -> an int at
an offset) and +0x18 (getConstantIndefinite: IC 44000 + k -> a pointer to [data root word 8] + offset). Each is a short compare tree or a jump table, so it is run here with the
id in r5 (a tiny interpreter over the lifter's decoder) and the offset read off the load / add it ends in. Nothing but these numbers is kept (claim brawl.enemy.accessors).
"""
import importlib.util, os, re, struct, subprocess, sys, json

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("brawl_lift", os.path.join(HERE, "brawl_lift.py"))
L = importlib.util.module_from_spec(spec)
spec.loader.exec_module(L)

RES, BASE = "RES", "BASE"   # the resource module pointer, and [res + 0x2c] (the data root word 8's block)


def run(img, start, rid, ids_in_r5, steps=600):
    """Run the function at `start` with r5 = rid; return ('f', off) / ('p', off) / ('i', off) / None."""
    reg = {n: None for n in range(32)}
    reg[5] = rid
    cr = None
    a = start
    last_f = None
    for _ in range(steps):
        w = img.w32(a)
        i = L.decode(w, a)
        t = L.asm_text(i)
        p = t.replace(",", " ").split()
        mn = p[0]

        def val(x):
            if x.startswith("r"):
                return reg[int(x[1:])]
            return int(x, 0)
        nxt = a + 4
        if mn == "blr":
            return last_f, reg[3]
        elif mn == "bl":
            reg[3] = RES
        elif mn == "b":
            nxt = int(p[1], 16)
        elif mn in ("beq", "bne", "blt", "bge", "bgt", "ble"):
            tgt = int(p[-1], 16)
            x, y, signed = cr
            if not isinstance(x, int) or not isinstance(y, int):
                raise RuntimeError("symbolic compare at %x" % a)
            if not signed:
                x, y = x & 0xFFFFFFFF, y & 0xFFFFFFFF
            take = {"beq": x == y, "bne": x != y, "blt": x < y, "bge": x >= y, "bgt": x > y, "ble": x <= y}[mn]
            if take:
                nxt = tgt
        elif mn in ("cmpwi", "cmplwi"):
            cr = (val(p[2]), int(p[3]), mn == "cmpwi")
        elif mn in ("cmpw", "cmplw"):
            cr = (val(p[2]), val(p[3]), mn == "cmpw")
        elif mn == "li":
            reg[int(p[1][1:])] = int(p[2])
        elif mn == "lis":
            reg[int(p[1][1:])] = (int(p[2]) << 16) & 0xFFFFFFFF
        elif mn == "mr":
            reg[int(p[1][1:])] = val(p[2])
        elif mn == "addi":
            s = val(p[2])
            d = int(p[3])
            if isinstance(s, int):
                reg[int(p[1][1:])] = (s + d) & 0xFFFFFFFF
            elif s == BASE:
                reg[int(p[1][1:])] = (BASE, d)
            elif isinstance(s, tuple) and s[0] == BASE:
                reg[int(p[1][1:])] = (BASE, s[1] + d)
            else:
                reg[int(p[1][1:])] = None
        elif mn == "addis":
            s = val(p[2])
            reg[int(p[1][1:])] = (s + (int(p[3]) << 16)) & 0xFFFFFFFF if isinstance(s, int) else None
        elif mn == "slwi":
            s = val(p[2])
            reg[int(p[1][1:])] = (s << int(p[3])) & 0xFFFFFFFF if isinstance(s, int) else None
        elif mn == "add":
            x, y = val(p[2]), val(p[3])
            reg[int(p[1][1:])] = (x + y) & 0xFFFFFFFF if isinstance(x, int) and isinstance(y, int) else None
        elif mn == "mullw" or mn == "mulli":
            x, y = val(p[2]), val(p[3])
            reg[int(p[1][1:])] = (x * y) & 0xFFFFFFFF if isinstance(x, int) and isinstance(y, int) else None
        elif mn == "lwz" or mn == "lwzx":
            if mn == "lwzx":
                x, y = val(p[2]), val(p[3])
                addr = x + y if isinstance(x, int) and isinstance(y, int) else None
                reg[int(p[1][1:])] = img.w32(addr) if addr is not None else None
            else:
                m = re.match(r"(-?\d+)\((r\d+)\)", p[2])
                off, b = int(m.group(1)), val(m.group(2))
                if b == RES and off == 0x2C:
                    reg[int(p[1][1:])] = BASE
                elif b == BASE:
                    reg[int(p[1][1:])] = ("i", off)
                elif isinstance(b, int):
                    reg[int(p[1][1:])] = img.w32(b + off)
                else:
                    reg[int(p[1][1:])] = None
        elif mn == "lbz":   # a byte constant (the Killer's IC 24000: [block + 0x2ec].b): marked in the C table by bit 15 of its offset
            m = re.match(r"(-?\d+)\((r\d+)\)", p[2])
            off, b = int(m.group(1)), val(m.group(2))
            reg[int(p[1][1:])] = ("i", off | 0x8000) if b == BASE else None
        elif mn == "lfs":
            m = re.match(r"(-?\d+)\((r\d+)\)", p[2])
            off, b = int(m.group(1)), val(m.group(2))
            last_f = ("f", off) if b == BASE else ("g", None)
        elif mn == "mtctr":
            reg["ctr"] = val(p[1])
        elif mn == "bctr":
            nxt = reg["ctr"]
        elif mn == "bctrl":
            reg[3] = None
        elif mn in ("stwu", "mflr", "stw", "lwz", "mtlr", "nop", "stfs", "lfd", "stmw", "lmw", "clrlwi", "extsh", "extsb"):
            if mn in ("clrlwi", "extsh", "extsb"):
                s = val(p[2])
                reg[int(p[1][1:])] = s
        elif mn.startswith("b"):
            raise RuntimeError("unhandled %s at %x" % (t, a))
        a = nxt
    raise RuntimeError("no blr")


def main():
    dump = sys.argv[1]
    img = L.Image(dump)
    out = subprocess.run([sys.executable, os.path.join(HERE, "brawl_lift.py"), dump, "funcs", "m41"], capture_output=True, text=True).stdout
    fns = {}
    for line in out.splitlines():
        m = re.match(r"\s*m41:\w+\s+([0-9a-f]{8})\s+\w+\s+vt (em(\w+)ParamAccesser)\+0x(10|14|18)\b", line)
        if m:
            fns.setdefault(m.group(3), {})[int(m.group(4), 16)] = int(m.group(1), 16)
    res = {}
    for cls, f in sorted(fns.items()):
        if 0x10 not in f or 0x14 not in f or 0x18 not in f or cls == "Extend":
            continue
        d = {"floats": {}, "ints": {}, "ptrs": {}}
        for k in range(0, 40):
            try:
                _, r3 = run(img, f[0x10], 4000 + k, True)
                lf = _
            except Exception as e:
                lf = None
            if lf and lf[0] == "f":
                d["floats"][k] = lf[1]
        for k in range(0, 24):
            try:
                lf, r3 = run(img, f[0x14], 24000 + k, True)
            except Exception:
                continue
            if isinstance(r3, tuple) and r3[0] == "i":
                d["ints"][k] = r3[1]
        for k in range(0, 80):
            try:
                lf, r3 = run(img, f[0x18], 44000 + k, True)
            except Exception:
                continue
            if r3 == BASE:
                d["ptrs"][k] = 0
            elif isinstance(r3, tuple) and r3[0] == BASE:
                d["ptrs"][k] = r3[1]
        res[cls] = d
    if "--c" in sys.argv:
        kinds = {"Prim": 23}
        for line in open(sys.argv[sys.argv.index("--c") + 1]):
            n, k = line.split()[:2]
            kinds[n[3:]] = int(float(k))
        print("// Generated by tools/brawl_enemy_acc.py from sora_enemy.rel's em<Name>ParamAccesser virtuals (claim brawl.enemy.accessors): do not edit by hand.")
        print("// Offsets are bytes into the enemy archive's data root word 8 block; float / int ids are IC 4000 + k / 24000 + k, pointer ids IC 44000 + k (the table at block + off).")
        print("// An int offset with bit 15 set is a byte (the accessor's lbz: the Killer's IC 24000, [block + 0x2ec].b).")
        print('#include "brawl_enemy.h"')
        for cls, d in res.items():
            if cls not in kinds:
                continue
            for nm, key in (("f", "floats"), ("i", "ints"), ("p", "ptrs")):
                body = ", ".join("{%d, 0x%x}" % (k, o) for k, o in sorted(d[key].items())) if d[key] else "{0, 0}"
                print("static const u16 kAcc_%s_%s[][2] = { %s };" % (cls, nm, body))
        print("static const BrawlEnemyAcc kEnemyAcc[] = {")
        for cls, d in sorted(res.items(), key=lambda t: kinds.get(t[0], 99)):
            if cls not in kinds:
                continue
            print('    { %d, "%s", %d, kAcc_%s_f, %d, kAcc_%s_i, %d, kAcc_%s_p },' % (kinds[cls], cls, len(d["floats"]), cls, len(d["ints"]), cls, len(d["ptrs"]), cls))
        print("};")
        print("")
        print("// The class of a kind: the Primid's variants (Metal 28, Big 31, Boom 32, Fire 33, Scope 34, Sword 35) share the Primid's accessor.")
        print("const BrawlEnemyAcc *brawl_enemy_acc(s32 kind)")
        print("{")
        print("    if (kind == 28 || (kind >= 31 && kind <= 35)) kind = 23;")
        print("    for (u32 i = 0; i < sizeof kEnemyAcc / sizeof kEnemyAcc[0]; i++)")
        print("        if (kEnemyAcc[i].kind == kind) return &kEnemyAcc[i];")
        print("    return NULL;")
        print("}")
        return
    if "--json" in sys.argv:
        print(json.dumps(res))
        return
    for cls, d in res.items():
        print("%s: floats %d, ints %d, ptrs %d" % (cls, len(d["floats"]), len(d["ints"]), len(d["ptrs"])))


if __name__ == "__main__":
    main()
