import re, sys
# glsl2c.py IN.glsl OUT.cpp : the decompiled (spirv-cross) vertex shader as a C++ function shader_main() over globals, for numeric evaluation
# with the constant buffers / attributes logged by Eden (research only; the output stays in scratch).
src = open(sys.argv[1]).read()
binds = {}
def blk(m):
    b, typ, inst = int(m.group(1)), m.group(2), m.group(3)
    cb = re.match(r'c(\d+)', inst)
    binds[inst] = (typ, int(cb.group(1)) if cb else 8 if b == 0 else None)
    return ''
src = re.sub(r'layout\(set = 0, binding = (\d+), scalar\) uniform \w+\s*\{\s*(\w+) data\[\d+\];\s*\}\s*(\w+);', blk, src)
src = re.sub(r'layout\(set = 0, binding = (\d+)\) uniform sampler2D (\w+);', r'', src)
src = re.sub(r'layout\(location = \d+\) (in|out) vec4 (\w+);', r'', src)
src = re.sub(r'#(version|extension).*', '', src)
src = re.sub(r'\bprecise\b', '', src)
src = src.replace('void main()', 'void shader_main()')
hdr = ['#include "glslrt.h"']
for inst, (typ, cb) in binds.items():
    ct = {'uint': 'uint32_t', 'float': 'float', 'uvec2': 'uvec2'}[typ]
    hdr.append('static struct { %s *data; } %s = { (%s *)CB[%d] };' % (ct, inst, ct, cb))
open(sys.argv[2], 'w').write('\n'.join(hdr) + '\n' + src)
