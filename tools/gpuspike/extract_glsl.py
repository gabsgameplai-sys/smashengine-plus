#!/usr/bin/env python3
"""Pulls the engine's embedded GLSL bodies (static const char *kXxxGLSL = "..." "..."; ) out of the .c files into
<outdir>/<file>_<name>.glsl so `chain srcs <outdir>` can push every one through the chain. Only literal concatenations
(with // comments between the pieces) are handled; anything with a non-literal token before the ';' is skipped.
Reads engine sources, writes only under <outdir>."""
import os
import re
import sys

root, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
head = re.compile(r'static\s+const\s+char\s*\*\s*(k\w*(?:GLSL|Shader|Src)\w*)\s*=\s*')
n = 0
for dp, _, fns in os.walk(root):
    for fn in sorted(fns):
        if not fn.endswith('.c'):
            continue
        s = open(os.path.join(dp, fn), errors='replace').read()
        for m in head.finditer(s):
            i, parts, ok = m.end(), [], True
            while i < len(s):
                c = s[i]
                if c in ' \t\r\n':
                    i += 1
                elif s.startswith('//', i):
                    i = s.index('\n', i)
                elif s.startswith('/*', i):
                    i = s.index('*/', i) + 2
                elif c == '"':
                    j = i + 1
                    while s[j] != '"':
                        j += 2 if s[j] == '\\' else 1
                    parts.append(s[i + 1:j])
                    i = j + 1
                elif c == ';':
                    break
                else:
                    ok = False
                    break
            if not ok or not parts:
                continue
            txt = ''.join(parts).encode().decode('unicode_escape')
            name = '%s_%s.glsl' % (fn[:-2], m.group(1))
            open(os.path.join(out, name), 'w').write(txt)
            n += 1
            print(name, len(txt))
print(n, 'sources')
