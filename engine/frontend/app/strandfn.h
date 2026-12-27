// strandfn.h: the flag's strand as GLSL text (flag.c strand / glow_emit2), shared by victoryfx.c's stage edges and scattered layer and
// nightscene.c's wire look (the framing lines). Include it in a fragment shader's source with VFX_STRAND_FN.
#pragma once

// The strand's body, shared by the stage's edges and the scattered layer (the flag's strand: flag.c strand / glow_emit2). u 0..1 along it,
// d -1..1 across, seed per strand, t the clock (seconds). Returns (brightness, how much of it is the hot core). A main strand that is
// thick at one end and a wisp at the other and eaten into pieces by noise, two shorter strands that peel off it and part, all waving.
#define VFX_STRAND_FN \
    "float h1(float s) { return fract(sin(s * 78.233 + 1.7) * 43758.5453); }\n" \
    "float vn(float x, float s) { float i = floor(x), f = x - i; f = f * f * (3.0 - 2.0 * f); return mix(h1(i * 1.37 + s), h1(i * 1.37 + 1.37 + s), f); }\n" \
    "vec2 strand(float u, float d, float seed, float t, float ws, float am) {\n" \
    "  float body = 0.0, core = 0.0;\n" \
    "  float s0 = seed * 13.7;\n" \
    "  float amp = am * (0.10 + 0.10 * h1(s0 + 0.2)), frq = 0.8 + 1.6 * h1(s0 + 0.3), ph = 6.283 * h1(s0 + 0.4), sp = 0.5 + 0.9 * h1(s0 + 0.5);\n" \
    "  float thick = h1(s0 + 0.6) < 0.5 ? u : 1.0 - u;\n" \
    "  for (int k = 0; k < 3; k++) {\n" \
    "    float sk = s0 + float(k) * 3.91;\n" \
    "    float r0 = h1(sk + 1.1), r1 = h1(sk + 1.2), r2 = h1(sk + 1.3);\n" \
    "    float u0 = k == 0 ? 0.0 : r0 * 0.55, u1 = k == 0 ? 1.0 : min(1.0, u0 + 0.30 + 0.5 * r1);\n" \
    "    float sl = clamp((u - u0) / (u1 - u0), 0.0, 1.0);\n" \
    "    float env = k == 0 ? 0.18 + 0.82 * pow(1.0 - thick, 1.25) : 0.7 * sin(3.14159 * sl) * step(u0, u) * step(u, u1);\n" \
    "    float gap = k == 0 ? 1.0 - 0.92 * smoothstep(0.60, 0.78, vn(u * 6.0 + 3.0 * seed, s0)) : 1.0;\n" \
    "    float wv = amp * (sin(6.283 * frq * u + ph + t * sp) + 0.5 * sin(6.283 * frq * 2.3 * u + 2.0 * ph - t * sp * 0.7));\n" \
    "    float peel = k == 0 ? 0.0 : (r2 < 0.5 ? -1.0 : 1.0) * 0.42 * min(am, 1.6) * smoothstep(0.0, 1.0, sl) * (0.5 + 0.5 * sin(t * 0.4 + sk));\n" \
    "    float dd = d - (wv + peel);\n" \
    "    float wc = ws * (k == 0 ? 0.13 : 0.09), wg = ws * (k == 0 ? 0.46 : 0.28);\n" \
    "    float c = exp(-3.2 * dd * dd / (wc * wc));\n" \
    "    float g = exp(-3.2 * dd * dd / (wg * wg)) * 0.42;\n" \
    "    float hz = k == 0 ? exp(-3.2 * dd * dd / (0.64 * ws * ws)) * 0.09 : 0.0;\n" \
    "    float e = env * gap;\n" \
    "    body += (c * 0.75 + g + hz) * e, core += c * e;\n" \
    "  }\n" \
    "  float edge = 1.0 - smoothstep(0.72, 1.0, abs(d));\n" \
    "  return vec2(body, core) * edge;\n" \
    "}\n"
