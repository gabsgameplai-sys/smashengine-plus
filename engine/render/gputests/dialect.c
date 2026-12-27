// dialect.c — unit test of the GL-to-Vulkan GLSL rewrite (gfx_dialect.c). No GPU, no SDL.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_dialect.h"

static int g_fail;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);               \
            g_fail++;                                                         \
        }                                                                     \
    } while (0)

static const char *has(const char *s, const char *needle) { return strstr(s, needle); }

static void test_vertex_basic(void)
{
    const char *src =
        "#version 450\n"
        "uniform mat4 u_mvp;\n"
        "uniform highp vec4 u_col, u_tab[3];\n"
        "uniform sampler2D u_tex;\n"
        "uniform sampler2D u_tex2;\n"
        "in vec3 a_pos;\n"
        "in vec2 a_uv;\n"
        "out vec2 v_uv;\n"
        "out vec4 v_col;\n"
        "void main() {\n"
        "    v_uv = a_uv;\n"
        "    gl_Position = u_mvp * vec4(a_pos, 1.0);\n"
        "}\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, false, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    CHECK(has(o, "layout(std140, set = 1, binding = 0) uniform Params {"));
    CHECK(has(o, "    mat4 u_mvp;"));
    CHECK(has(o, "    vec4 u_col;"));     // (precision dropped)
    CHECK(has(o, "    vec4 u_tab[3];"));
    CHECK(has(o, "layout(set = 0, binding = 0) uniform sampler2D u_tex;"));
    CHECK(has(o, "layout(set = 0, binding = 1) uniform sampler2D u_tex2;"));
    CHECK(has(o, "layout(location = 0) in vec3 a_pos;"));
    CHECK(has(o, "layout(location = 1) in vec2 a_uv;"));
    CHECK(has(o, "layout(location = 0) out vec2 v_uv;"));
    CHECK(has(o, "layout(location = 1) out vec4 v_col;"));
    CHECK(!has(o, "uniform mat4 u_mvp;"));
    // the block is before main, after the #version line
    CHECK(has(o, "Params") < has(o, "void main"));
    CHECK(has(o, "#version") < has(o, "Params"));
    CHECK(vi.nsamplers == 2 && !strcmp(vi.sampler_name[1], "u_tex2") && vi.sampler_binding[1] == 1);
    CHECK(vi.nvaryings == 2 && !strcmp(vi.varying_name[1], "v_col") && vi.varying_location[1] == 1);
    CHECK(vi.nuniforms == 3);
    free(o);
}

static void test_fragment_matches_by_name(void)
{
    const char *vs = "#version 450\nin vec3 p;\nout vec2 v_uv;\nout vec4 v_col;\nvoid main() { gl_Position = vec4(p, 1.0); }\n";
    // the fragment stage declares only one of them, and in the other order
    const char *fs = "#version 450\nuniform sampler2D u_tex;\nuniform vec4 u_tint;\nin vec4 v_col;\nin vec2 v_uv;\nout vec4 o_col;\n"
                     "void main() { o_col = texture(u_tex, v_uv) * v_col * u_tint; }\n";
    GfxDialectInfo vi, fi;
    char *v = gfx_dialect_rewrite(vs, false, NULL, &vi);
    char *f = gfx_dialect_rewrite(fs, true, &vi, &fi);
    CHECK(v && f);
    if (!v || !f) return;
    CHECK(has(f, "layout(location = 1) in vec4 v_col;"));
    CHECK(has(f, "layout(location = 0) in vec2 v_uv;"));
    CHECK(has(f, "layout(location = 0) out vec4 o_col;"));
    CHECK(has(f, "layout(set = 2, binding = 0) uniform sampler2D u_tex;"));
    CHECK(has(f, "layout(std140, set = 3, binding = 0) uniform Params {"));
    CHECK(has(f, "    vec4 u_tint;"));
    // a fragment input the vertex stage doesn't write gets a free location
    const char *fs2 = "#version 450\nin vec4 v_col;\nin float v_extra;\nout vec4 o;\nvoid main() { o = v_col * v_extra; }\n";
    char *f2 = gfx_dialect_rewrite(fs2, true, &vi, &fi);
    CHECK(f2 && has(f2, "layout(location = 1) in vec4 v_col;") && has(f2, "layout(location = 2) in float v_extra;"));
    free(v), free(f), free(f2);
}

static void test_qualifiers_and_multi_names(void)
{
    const char *src = "#version 450\nflat out int v_id;\nsmooth out vec2 a, b;\nflat out ivec2 c;\nvoid main() {}\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, false, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    CHECK(has(o, "layout(location = 0) flat out int v_id;"));
    CHECK(has(o, "layout(location = 1) smooth out vec2 a;"));
    CHECK(has(o, "layout(location = 2) smooth out vec2 b;"));
    CHECK(has(o, "layout(location = 3) flat out ivec2 c;"));
    free(o);
}

static void test_explicit_locations_skipped(void)
{
    const char *src = "#version 450\nlayout(location = 0) in vec3 p;\nin vec2 uv;\nlayout(location = 2) in vec4 col;\nin vec3 nrm;\nvoid main() {}\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, false, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    CHECK(has(o, "layout(location = 0) in vec3 p;"));   // (untouched)
    CHECK(has(o, "layout(location = 1) in vec2 uv;"));
    CHECK(has(o, "layout(location = 3) in vec3 nrm;"));
    free(o);
}

static void test_multiline_and_arrays(void)
{
    const char *src = "#version 450\nuniform vec4 a,\n    b;\nuniform sampler2D t[2];\nuniform sampler2D u;\nvoid main() {}\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, true, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    CHECK(has(o, "    vec4 a;") && has(o, "    vec4 b;"));
    CHECK(has(o, "layout(set = 2, binding = 0) uniform sampler2D t[2];"));
    CHECK(has(o, "layout(set = 2, binding = 2) uniform sampler2D u;"));   // (the array took bindings 0 and 1)
    free(o);
}

static void test_function_params_untouched(void)
{
    const char *src = "#version 450\nvoid f(float a,\n       out float b) { b = a; }\nvoid g(in float a, out vec2 c);\nvoid main() { float x; f(1.0, x); }\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, true, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    CHECK(has(o, "out float b) { b = a; }"));
    CHECK(has(o, "void g(in float a, out vec2 c);"));
    CHECK(!has(o, "layout(location"));
    CHECK(vi.nvaryings == 0 && !has(o, "Params"));   // no uniforms: no (empty, illegal) block
    free(o);
}

static void test_block_after_structs(void)
{
    const char *src = "#version 450\nstruct Light { vec3 dir; vec3 col; };\nconst ivec4 tab[2] = ivec4[2](ivec4(1), ivec4(2));\n"
                      "uniform Light u_light;\nuniform float u_k;\nfloat f(float x) { return x * u_k; }\nvoid main() {}\n";
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite(src, true, NULL, &vi);
    CHECK(o != NULL);
    if (!o) return;
    const char *st = has(o, "struct Light"), *blk = has(o, "Params"), *fn = has(o, "float f(float x)"), *tab = has(o, "const ivec4 tab");
    CHECK(st && blk && fn && tab);
    CHECK(st < blk && tab < blk && blk < fn);   // after the struct and the constant table, before the first function
    CHECK(has(o, "    Light u_light;") && has(o, "    float u_k;"));
    free(o);
}

static void test_errors(void)
{
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite("#version 450\nuniform float k = 1.0;\nvoid main() {}\n", false, NULL, &vi);
    CHECK(o == NULL && vi.error[0]);
    free(o);
}

static void test_duplicates(void)
{
    // a uniform declared twice (once per #ifdef branch that both survived) is one member
    GfxDialectInfo vi;
    char *o = gfx_dialect_rewrite("#version 450\nuniform float k;\nuniform float k;\nvoid main() {}\n", false, NULL, &vi);
    CHECK(o != NULL && vi.nuniforms == 1);
    free(o);
}

int main(void)
{
    test_vertex_basic();
    test_fragment_matches_by_name();
    test_qualifiers_and_multi_names();
    test_explicit_locations_skipped();
    test_multiline_and_arrays();
    test_function_params_untouched();
    test_block_after_structs();
    test_errors();
    test_duplicates();
    if (g_fail) {
        printf("gfx_dialect: %d check(s) failed\n", g_fail);
        return 1;
    }
    printf("gfx_dialect: ok\n");
    return 0;
}
