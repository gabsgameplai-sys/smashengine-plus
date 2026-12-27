#!/usr/bin/env python3
"""Find constant array / vector indexes that are out of range once a shader's constants are folded.

Some drivers (NVIDIA's GLSL compiler: "error C1068: array index out of bounds") fold a specialised
program's constants through its inlined functions and reject an out-of-range constant index even
in a branch that is never taken. glslang alone doesn't see these (the index is a function
parameter until inlining), so this compiles each file to SPIR-V, inlines it and folds its
constants WITHOUT removing dead branches (spirv-opt), then checks every access chain and
component extract whose index became a constant.

Usage: glsl_index_check.py FILE.frag|FILE.vert|DIR ...   (a DIR: its *.frag and *.vert)
The dumps come from the app with $SM_MESH_DUMP=<folder> (engine/render/mesh_gl.c prog_dump).
Needs glslangValidator, spirv-opt and spirv-dis (Homebrew's glslang and spirv-tools).
Exit 0: nothing found; 1: an out-of-range index (listed); 2: a file didn't compile; 77: a tool is missing.
"""
import os
import re
import subprocess
import sys
import tempfile

_FOLD = [   # locals to SSA values and constants folded, three rounds; no pass that removes a dead branch
    "--convert-local-access-chains", "--scalar-replacement", "--eliminate-local-single-block",
    "--eliminate-local-single-store", "--eliminate-local-multi-store", "--copy-propagate-arrays",
    "--simplify-instructions",
]
OPT_PASSES = ["--merge-return", "--inline-entry-points-exhaustive"] + _FOLD * 3


def tool(name):
    for d in os.environ.get("PATH", "").split(os.pathsep) + ["/opt/homebrew/bin", "/usr/local/bin"]:
        p = os.path.join(d, name)
        if os.path.isfile(p) and os.access(p, os.X_OK):
            return p
    print(f"glsl_index_check: {name} not found (install glslang and spirv-tools): skipped")
    sys.exit(77)


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def check_spirv(text):
    """Out-of-range constant indexes in disassembled SPIR-V: a list of (what, index, size)."""
    consts, types, ptr, rtype, names = {}, {}, {}, {}, {}
    out = []
    for line in text.splitlines():
        m = re.match(r'\s*OpName (%\S+) "([^"]*)"', line)
        if m:
            names[m.group(1)] = m.group(2)
            continue
        m = re.match(r"\s*(%\S+) = (Op\w+)\s*(.*)$", line)
        if not m:
            continue
        rid, op, args = m.group(1), m.group(2), m.group(3).split()
        if args and not op.startswith("OpType"):
            rtype[rid] = args[0]   # (most instructions: their result type first)
        if op == "OpConstant" and len(args) == 2 and re.fullmatch(r"-?\d+", args[1]):
            consts[rid] = int(args[1])
        elif op == "OpTypeArray":
            types[rid] = ("array", args[0], args[1])
        elif op == "OpTypeVector":
            types[rid] = ("vector", args[0], int(args[1]))
        elif op == "OpTypeMatrix":
            types[rid] = ("vector", args[0], int(args[1]))   # (columns: indexed the same way)
        elif op == "OpTypeStruct":
            types[rid] = ("struct", args)
        elif op == "OpTypePointer":
            ptr[rid] = args[1]
        elif op in ("OpAccessChain", "OpInBoundsAccessChain"):
            base = args[1]
            t = ptr.get(rtype.get(base, ""), None)
            for idx in args[2:]:
                ty = types.get(t)
                if ty is None:
                    break
                if ty[0] == "struct":
                    t = ty[1][consts.get(idx, 0)] if idx in consts else None
                    continue
                size = consts.get(ty[2], None) if ty[0] == "array" else ty[2]
                if idx in consts and size is not None and not 0 <= consts[idx] < size:
                    out.append((names.get(base, base), consts[idx], size))
                t = ty[1]
        elif op == "OpVectorExtractDynamic" and len(args) >= 3:
            ty = types.get(rtype.get(args[1], ""))
            if args[2] in consts and ty and ty[0] == "vector" and not 0 <= consts[args[2]] < ty[2]:
                out.append((names.get(args[1], args[1]), consts[args[2]], ty[2]))
    return out


def check_file(path, glslang, opt, dis, tmp):
    stage = "frag" if path.endswith(".frag") else "vert"
    spv, spv2 = os.path.join(tmp, "a.spv"), os.path.join(tmp, "b.spv")
    rc, log = run([glslang, "-V", "-R", "--amb", "--aml", "-S", stage, "-o", spv, path])
    if rc != 0:
        return None, log
    rc, log = run([opt] + OPT_PASSES + [spv, "-o", spv2])
    if rc != 0:
        return None, log
    rc, text = run([dis, spv2])
    if rc != 0:
        return None, text
    return check_spirv(text), ""


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    files = []
    for a in argv[1:]:
        if os.path.isdir(a):
            files += sorted(os.path.join(a, f) for f in os.listdir(a) if f.endswith((".frag", ".vert")))
        else:
            files.append(a)
    glslang, opt, dis = tool("glslangValidator"), tool("spirv-opt"), tool("spirv-dis")
    bad = failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for f in files:
            found, log = check_file(f, glslang, opt, dis, tmp)
            if found is None:
                failed += 1
                print(f"{f}: didn't compile:\n{log.strip()}")
                continue
            if found:
                bad += 1
                uniq = sorted(set(found))
                print(f"{f}: {len(found)} out-of-range constant indexes: " +
                      ", ".join(f"{n}[{i}] (size {s})" for n, i, s in uniq))
    print(f"{len(files)} files: {bad} with out-of-range constant indexes, {failed} didn't compile")
    return 2 if failed else 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
