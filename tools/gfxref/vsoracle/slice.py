import sys, re
# slice.py GLSL VAR [VAR...]: the statements the variables depend on (backward slice over the SSA-ish decompiled code), in program order
src = open(sys.argv[1]).read().splitlines()
defs = {}
for i, l in enumerate(src):
    m = re.match(r'\s*(?:precise\s+)?(?:float|uint|int|bool|vec4|uvec2)?\s*(_\d+)\s*=\s*(.*);', l)
    if m: defs.setdefault(m.group(1), []).append(i)
need, seen = list(sys.argv[2:]), set()
lines = set()
while need:
    v = need.pop()
    if v in seen: continue
    seen.add(v)
    for i in defs.get(v, []):
        lines.add(i)
        for u in re.findall(r'_\d+', src[i].split('=', 1)[1]):
            need.append(u)
for i in sorted(lines): print('%5d %s' % (i + 1, src[i].strip()))
