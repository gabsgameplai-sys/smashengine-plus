// imgarray_glsl.h — the effects shader body of imgarray (VERTEX / FRAGMENT), shared by imgarray_gl.c and imgarray_gpu.c.
#pragma once

static const char *const kImgArrayGLSL =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_uv;\n"
    "out vec2 v_uv;\n"
    "void main() { gl_Position = vec4(a_pos, 0.0, 1.0); v_uv = a_uv; }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "precision highp sampler2DArray;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2DArray u_tex;\n"
    "uniform vec4 u_layers;\n" // layer a, layer b, mix, hue (radians)
    "uniform vec4 u_fx;\n"     // desaturation, glow radius (uv), -, -
    "uniform vec4 u_tint;\n"   // premultiplied multiply
    "uniform vec4 u_glow;\n"   // rgb, strength
    "uniform vec4 u_back;\n"   // premultiplied backdrop
    "out vec4 o_col;\n"
    "vec4 samp(vec2 uv) {\n"
    "    vec4 a = texture(u_tex, vec3(uv, u_layers.x));\n"
    "    vec4 b = texture(u_tex, vec3(uv, u_layers.y));\n"
    "    return mix(a, b, u_layers.z);\n"
    "}\n"
    "void main() {\n"
    "    vec4 c = samp(v_uv);\n"
    "    c.rgb = min(c.rgb, vec3(c.a));\n" // block compression can push colour past alpha
    "    if (u_layers.w != 0.0) {\n"       // rotate about the grey axis (Rodrigues)
    "        vec3 k = vec3(0.57735027);\n"
    "        float s = sin(u_layers.w), co = cos(u_layers.w);\n"
    "        c.rgb = clamp(c.rgb * co + cross(k, c.rgb) * s + k * dot(k, c.rgb) * (1.0 - co), 0.0, c.a);\n"
    "    }\n"
    "    float l = dot(c.rgb, vec3(0.299, 0.587, 0.114));\n"
    "    c.rgb = mix(c.rgb, vec3(l), u_fx.x);\n"
    "    c *= u_tint;\n"
    "    if (u_glow.a > 0.0) {\n"
    "        float r = u_fx.y, hi = 0.0, lo = 1.0;\n"
    "        for (int i = 0; i < 12; i++) {\n"
    "            float t = float(i) * 0.52359878;\n"
    "            float a = samp(v_uv + vec2(cos(t), sin(t)) * r).a;\n"
    "            hi = max(hi, a);\n"
    "            lo = min(lo, a);\n"
    "        }\n"
    "        float outer = hi * (1.0 - c.a), inner = c.a * (1.0 - lo);\n"
    "        float e = min(min(v_uv.x, 1.0 - v_uv.x), min(v_uv.y, 1.0 - v_uv.y));\n"
    "        float edge = 1.0 - smoothstep(0.0, 0.07, e);\n"
    "        float g = clamp(max(max(outer, inner * 0.8), edge * 0.7) * u_glow.a, 0.0, 1.0);\n"
    "        c = vec4(c.rgb * (1.0 - g) + u_glow.rgb * g, max(c.a, g));\n"
    "    }\n"
    "    o_col = c + u_back * (1.0 - c.a);\n"
    "}\n"
    "#endif\n";
