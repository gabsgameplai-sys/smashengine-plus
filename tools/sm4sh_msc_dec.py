#!/usr/bin/env python3
"""Pseudo-decompile Smash 4 MSC scripts (.mscsb) with a symbolic stack (on tools/sm4sh_msc.py's decoder).

    tools/sm4sh_msc_dec.py FILE.mscsb N [A-B ...]      scripts N and A..B
    tools/sm4sh_msc_dec.py FILE.mscsb --status         the status tables (sys 3 selector 1 calls)
    tools/sm4sh_msc_dec.py FILE.mscsb --reach N ...    the scripts reachable from N ... (calls,
                                                       script addresses pushed as values)

A research aid (claim sm4sh.msc.format): statements are one per line, `Ln` a local, `Gn` a global,
`sysX(sel, ...)` a native call (sys id X in hex, the first argument usually the method selector),
`call f(args)` an MSC call (f a script or a variable holding one). Short-circuit && / || compile to
branches that push 0/1 at a join; the stack model shows those joins as `if !0` / `if 0` lines, so
read the branches, not the pushed constant. The engine's interpreter (engine/games/sm4sh/sm4sh_msc.c)
runs the bytecode itself; this is only for reading it.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sm4sh_msc as M  # noqa: E402

BIN = {"addi": "+", "subi": "-", "multi": "*", "divi": "/", "modi": "%", "bitAnd": "&", "bitOr": "|", "bitXor": "^",
       "leftShift": "<<", "rightShift": ">>", "equals": "==", "notEquals": "!=", "lessThan": "<", "lessOrEqual": "<=",
       "greater": ">", "greaterOrEqual": ">=", "addf": "+f", "subf": "-f", "multf": "*f", "divf": "/f",
       "floatEquals": "==f", "floatNotEqual": "!=f", "floatLess": "<f", "floatLessOrEqual": "<=f", "floatGreater": ">f",
       "floatGreaterOrEqual": ">=f"}
ASSIGN = {"i+=": "+=", "i-=": "-=", "i*=": "*=", "i/=": "/=", "i%=": "%=", "i&=": "&=", "i|=": "|=", "i^=": "^=",
          "f+=": "+=f", "f-=": "-=f", "f*=": "*=f", "f/=": "/=f"}


def var(a):
    return ("L%d" % a[1]) if a[0] == 0 else ("G%d" % a[1])


def lit(v, offs_set):
    if v in offs_set and v > 16:
        return "script_%d" % offs_set[v]
    if 0x3C000000 <= v <= 0x47FFFFFF or 0xBC000000 <= v <= 0xC7FFFFFF:
        return "%gf" % M.f32(v)
    return "0x%x" % v if v > 9 else str(v)


def script_range(d, offs, code_end, idx):
    ends = sorted(set(offs) | {code_end - 0x30})
    start = offs[idx]
    return start, next(o for o in ends if o > start)


def dec(d, offs, code_end, idx, out):
    start, nxt = script_range(d, offs, code_end, idx)
    offs_set = {o: i for i, o in enumerate(offs)}
    ins = list(M.decode(d, start, 0x30 + nxt))
    st = []
    out.write("script_%d:\n" % idx)

    def em(s, pc):
        out.write("  %05x  %s\n" % (pc, s))

    def pop():
        return st.pop() if st else "?"

    targets = {a[0] for _, _, _, n, a in ins if n in M.BRANCH and n != "try"}
    for pc, op, push, name, args in ins:
        if pc in targets:
            out.write(" loc_%x:\n" % pc)
        r = None
        if name == "begin":
            em("begin args=%d locals=%d" % args, pc)
        elif name in ("pushInt", "pushShort"):
            r = lit(args[0], offs_set)
        elif name == "pushVar":
            r = var(args)
        elif name in BIN:
            b = pop()
            a = pop()
            r = "(%s %s %s)" % (a, BIN[name], b)
        elif name == "not":
            r = "!%s" % pop()
        elif name in ("negi", "negf"):
            r = "-%s" % pop()
        elif name == "bitNot":
            r = "~%s" % pop()
        elif name in ("i++", "i--", "f++", "f--"):
            em("%s%s" % (var(args), name[1:]), pc)
            if push:
                r = var(args)
        elif name in ("setVar", "floatVarSet"):
            em("%s = %s" % (var(args), pop()), pc)
            if push:
                r = var(args)
        elif name in ASSIGN:
            em("%s %s %s" % (var(args), ASSIGN[name], pop()), pc)
            if push:
                r = var(args)
        elif name == "sys":
            n, sid = args
            a = [pop() for _ in range(n)][::-1]
            call = "sys%x(%s)" % (sid, ", ".join(a))
            if push:
                r = call
            else:
                em(call, pc)
        elif name in ("callFunc", "callFunc2", "callFunc3"):
            f = pop()
            a = [pop() for _ in range(args[0])][::-1]
            em("call %s(%s)" % (f, ", ".join(a)), pc)
            st.append("ret<%s>" % f)
        elif name == "intToFloat":
            k = args[0]
            if len(st) > k:
                st[-1 - k] = "float(%s)" % st[-1 - k]
        elif name == "floatToInt":
            k = args[0]
            if len(st) > k:
                st[-1 - k] = "int(%s)" % st[-1 - k]
        elif name == "if":
            em("if !%s goto loc_%x" % (pop(), args[0]), pc)
        elif name == "ifNot":
            em("if %s goto loc_%x" % (pop(), args[0]), pc)
        elif name in ("else", "jump", "jump5"):
            em("goto loc_%x" % args[0], pc)
        elif name in ("return_6", "return_8"):
            em("return %s" % pop(), pc)
        elif name in ("return_7", "return_9"):
            em("return", pc)
        elif name == "push":
            r = st[-1] if st else "?"
        elif name == "pop":
            em("drop %s" % pop(), pc)
        elif name == "printf":
            a = [pop() for _ in range(args[0])][::-1]
            em("printf(%s)" % ", ".join(a), pc)
        elif name in ("end", "try", "nop"):
            if name == "end":
                em("end", pc)
        else:
            em("%s %s" % (name, args), pc)
        if r is not None and push:
            st.append(r)


def status_tables(d, offs, code_end):
    """(line, status, script) for every `sys 3` registration (1, line, status, fn) pushed as constants."""
    offs_set = {o: i for i, o in enumerate(offs)}
    out = []
    for i in range(len(offs)):
        s, e = script_range(d, offs, code_end, i)
        ins = list(M.decode(d, s, 0x30 + e))
        for k, (pc, op, push, name, args) in enumerate(ins):
            if name == "sys" and args == (4, 3) and k >= 4:
                vals = [ins[k - 4 + j] for j in range(4)]
                if all(v[3] in ("pushInt", "pushShort") for v in vals):
                    a = [v[4][0] for v in vals]
                    if a[0] == 1 and a[3] in offs_set:
                        out.append((a[1], a[2], offs_set[a[3]]))
    return out


def reach(d, offs, code_end, roots):
    """Scripts reachable from roots: every pushed value that is a script's offset counts as a use."""
    offs_set = {o: i for i, o in enumerate(offs)}
    seen, todo = set(), list(roots)
    while todo:
        i = todo.pop()
        if i in seen:
            continue
        seen.add(i)
        s, e = script_range(d, offs, code_end, i)
        for pc, op, push, name, args in M.decode(d, s, 0x30 + e):
            if name in ("pushInt", "pushShort") and args[0] in offs_set:
                todo.append(offs_set[args[0]])
    return sorted(seen)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    d, offs, strings, code_end = M.load(sys.argv[1])
    if sys.argv[2] == "--status":
        for line, st, sc in sorted(status_tables(d, offs, code_end), key=lambda t: (t[1], t[0])):
            print("status 0x%x line %d script_%d" % (st, line, sc))
        return
    if sys.argv[2] == "--reach":
        print(" ".join(str(i) for i in reach(d, offs, code_end, [int(a) for a in sys.argv[3:]])))
        return
    for a in sys.argv[2:]:
        ids = range(int(a.split("-")[0]), int(a.split("-")[1]) + 1) if "-" in a else [int(a)]
        for i in ids:
            dec(d, offs, code_end, i, sys.stdout)


if __name__ == "__main__":
    main()
