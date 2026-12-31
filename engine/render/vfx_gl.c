// vfx_gl.c — the visual effects' pass (see vfx_gl.h).
#include "vfx_gl.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_gl.h"
#include "vfx_glsl.h"

static struct {
    GLuint prog, vao, vbo;
    GLint u_mask, u_vp, u_tex, u_has_tex, u_cmp, u_ref, u_tex2, u_tex3, u_fbtex, u_fb, u_fbk, u_fbm, u_rect, u_eft, u_eftm, u_eftk, u_lin, u_tevon, u_tev01, u_tev23, u_tevs, u_depth, u_soft, u_box0, u_box1;
    GLuint fbcopy;     // the frame buffer copy a VFX_FB op samples
    GLsizei fbw, fbh;
    GLuint lincopy;    // the float copy a linear-light conversion reads (lin_convert)
    GLsizei linw, linh;
    GLuint dcopy;      // the depth copy a soft particle reads (VfxState.soft; unit 4)
    GLsizei dw, dh;
    bool target_float; // vfx_gl_target_float
    size_t cap;   // vertices the buffer holds
    bool ok;
} s_v;

bool vfx_gl_init(void)
{
    if (s_v.ok) return true;
    if (!gfx_gl_guard("vfx")) return false;
    s_v.prog = gfx_gl_program(vfx_glsl, "vfx");
    if (!s_v.prog) return false;
    s_v.u_vp = glGetUniformLocation(s_v.prog, "u_vp");
    s_v.u_tex = glGetUniformLocation(s_v.prog, "u_tex");
    s_v.u_has_tex = glGetUniformLocation(s_v.prog, "u_has_tex");
    s_v.u_cmp = glGetUniformLocation(s_v.prog, "u_cmp");
    s_v.u_ref = glGetUniformLocation(s_v.prog, "u_ref");
    s_v.u_tex2 = glGetUniformLocation(s_v.prog, "u_tex2");
    s_v.u_tex3 = glGetUniformLocation(s_v.prog, "u_tex3");
    s_v.u_fbtex = glGetUniformLocation(s_v.prog, "u_fbtex");
    s_v.u_fb = glGetUniformLocation(s_v.prog, "u_fb");
    s_v.u_mask = glGetUniformLocation(s_v.prog, "u_mask");
    s_v.u_fbk = glGetUniformLocation(s_v.prog, "u_fbk");
    s_v.u_fbm = glGetUniformLocation(s_v.prog, "u_fbm");
    s_v.u_rect = glGetUniformLocation(s_v.prog, "u_rect");
    s_v.u_eft = glGetUniformLocation(s_v.prog, "u_eft");
    s_v.u_eftm = glGetUniformLocation(s_v.prog, "u_eftm");
    s_v.u_eftk = glGetUniformLocation(s_v.prog, "u_eftk");
    s_v.u_lin = glGetUniformLocation(s_v.prog, "u_lin");
    s_v.u_tevon = glGetUniformLocation(s_v.prog, "u_tevon");
    s_v.u_tev01 = glGetUniformLocation(s_v.prog, "u_tev01");
    s_v.u_tev23 = glGetUniformLocation(s_v.prog, "u_tev23");
    s_v.u_tevs = glGetUniformLocation(s_v.prog, "u_tevs");
    s_v.u_depth = glGetUniformLocation(s_v.prog, "u_depth");
    s_v.u_soft = glGetUniformLocation(s_v.prog, "u_soft");
    s_v.u_box0 = glGetUniformLocation(s_v.prog, "u_box0");
    s_v.u_box1 = glGetUniformLocation(s_v.prog, "u_box1");
    glGenVertexArrays(1, &s_v.vao);
    glGenBuffers(1, &s_v.vbo);
    glBindVertexArray(s_v.vao);
    glBindBuffer(GL_ARRAY_BUFFER, s_v.vbo);
    s_v.cap = 6 * 1024;
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_v.cap * sizeof(VfxVert)), NULL, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(VfxVert), (const void *)offsetof(VfxVert, pos));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(VfxVert), (const void *)offsetof(VfxVert, uv));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(VfxVert), (const void *)offsetof(VfxVert, prim));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(VfxVert), (const void *)offsetof(VfxVert, env));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, sizeof(VfxVert), (const void *)offsetof(VfxVert, uv2));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, sizeof(VfxVert), (const void *)offsetof(VfxVert, uv3));
    glEnableVertexAttribArray(6);
    glVertexAttribPointer(6, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(VfxVert), (const void *)offsetof(VfxVert, prim2));
    glEnableVertexAttribArray(7);
    glVertexAttribPointer(7, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(VfxVert), (const void *)offsetof(VfxVert, env2));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    s_v.ok = true;
    return true;
}

void vfx_gl_shutdown(void)
{
    if (s_v.vbo) glDeleteBuffers(1, &s_v.vbo);
    if (s_v.vao) glDeleteVertexArrays(1, &s_v.vao);
    if (s_v.prog) glDeleteProgram(s_v.prog);
    if (s_v.fbcopy) glDeleteTextures(1, &s_v.fbcopy);
    if (s_v.lincopy) glDeleteTextures(1, &s_v.lincopy);
    if (s_v.dcopy) glDeleteTextures(1, &s_v.dcopy);
    memset(&s_v, 0, sizeof s_v);
}

// --- VfxGpu ----------------------------------------------------------------------------------------

static u32 tex_create(void *user, const u8 *rgba, u16 w, u16 h, bool mips)
{
    (void)user, (void)mips;
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
    return (u32)t;
}

static void tex_destroy(void *user, u32 tex)
{
    (void)user;
    GLuint t = tex;
    if (t) glDeleteTextures(1, &t);
}

static void *model_create(void *user, const RmModel *rm)
{
    (void)user;
    return mesh_upload(rm);
}

static void model_destroy(void *user, void *model)
{
    (void)user;
    mesh_destroy(model);
}

static void model_warm(void *user, const RmModel *rm)
{
    (void)user;
    mesh_programs_want(rm);
}

static void model_part_material(void *user, void *model, u32 part, const RmDraw *tmpl)
{
    (void)user;
    mesh_set_part_material(model, part, tmpl);
}

VfxGpu vfx_gl_gpu(void)
{
    VfxGpu g = { NULL, tex_create, tex_destroy, model_create, model_destroy, model_warm, model_part_material };
    return g;
}

// --- drawing -------------------------------------------------------------------------------------------

static void set_state(const VfxState *st, GLint lin)
{
    glEnable(GL_BLEND);
    glBlendEquation(st->blend == VFX_BLEND_SUB || st->blend == VFX_BLEND_SUBA ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
    if (st->blend == VFX_BLEND_SUB) glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    else if (st->blend == VFX_BLEND_SUBA) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    else if (st->blend == VFX_BLEND_ADD) glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
    else glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    if (st->flags & VFX_ZTEST) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask((st->flags & VFX_ZWRITE) ? GL_TRUE : GL_FALSE);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, st->tex);
    if (st->tex) {
        GLint f = (st->flags & VFX_NEAREST) ? GL_NEAREST : GL_LINEAR;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        GLint ws = (st->flags & VFX_REPEAT) ? GL_REPEAT : (st->flags & VFX_MIRROR_S) ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
        GLint wt = (st->flags & VFX_REPEAT) ? GL_REPEAT : (st->flags & VFX_MIRROR_T) ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
        if (st->wrap0 & 16) {   // (the sampler's own wrap: VfxState.wrap0)
            static const GLint kW0[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
            ws = kW0[(st->wrap0 & 3) % 3], wt = kW0[((st->wrap0 >> 2) & 3) % 3];
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ws);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wt);
    }
    glUniform1i(s_v.u_has_tex, st->tex ? 1 : 0);
    const bool eft = st->prog == VFX_PROG_EFT;
    glUniform1i(s_v.u_fb, !eft && (st->flags & VFX_FB) ? 1 : 0);
    glUniform1i(s_v.u_mask, !eft && (st->flags & VFX_MASK) ? 1 : 0);
    glUniform1i(s_v.u_eft, eft ? 1 : 0);
    glUniform1i(s_v.u_eftm, st->eft | st->eft2 << 8 | (st->mixlin ? 1 << 16 : 0));   // (EFT_* bits, EFT2_* from bit 8, VfxState.mixlin bit 16)
    glUniform4fv(s_v.u_eftk, 1, st->eft_k);   // (a plain op reads the colour gain)
    glUniform1i(s_v.u_lin, lin);
    glUniform4f(s_v.u_soft, 0.0F, 0.0F, 0.0F, 0.0F);   // (vfx_gl_draw sets a soft op's after)
    glUniform4f(s_v.u_box0, st->box_c[0], st->box_c[1], st->box_c[2], st->box_w > 0.0F ? 1.0F / st->box_w : 0.0F);   // (VfxState.box_w)
    glUniform4f(s_v.u_box1, st->box_h[0], st->box_h[1], st->box_h[2], 0.0F);
    const bool tev = st->prog == VFX_PROG_TEV;
    glUniform1i(s_v.u_tevon, tev ? 1 : 0);
    if (tev) {   // the TEV program (vfx_draw.h): its stages, and tex2 on unit 1 wrapped by tev_wrap2
        GLint t01[4] = { (GLint)st->tev[0][0], (GLint)st->tev[0][1], (GLint)st->tev[1][0], (GLint)st->tev[1][1] };
        GLint t23[4] = { (GLint)st->tev[2][0], (GLint)st->tev[2][1], (GLint)st->tev[3][0], (GLint)st->tev[3][1] };
        GLint ts[4] = { (GLint)st->tev_src, st->tev_n, st->tex2 ? 1 : 0, 0 };
        glUniform4iv(s_v.u_tev01, 1, t01);
        glUniform4iv(s_v.u_tev23, 1, t23);
        glUniform4iv(s_v.u_tevs, 1, ts);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, st->tex2);
        if (st->tex2) {
            static const GLint kWrap[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kWrap[(st->tev_wrap2 & 3) % 3]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kWrap[((st->tev_wrap2 >> 2) & 3) % 3]);
        }
        glActiveTexture(GL_TEXTURE0);
    }
    if (!tev && ((st->flags & (VFX_FB | VFX_MASK)) || eft)) {
        for (int k = 0; k < 2; k++) {
            glActiveTexture(GL_TEXTURE1 + (GLenum)k);
            glBindTexture(GL_TEXTURE_2D, k ? st->tex3 : st->tex2);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            GLint wr = (st->flags & VFX_REPEAT) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
            GLint wrs = wr, wrt = wr;
            if ((st->flags & VFX_MASK) && !(st->flags & VFX_REPEAT)) {   // (a mask wraps as the colour texture does: Samus's Charge Shot ball is a mirrored quarter)
                if (st->flags & VFX_MIRROR_S) wrs = GL_MIRRORED_REPEAT;
                if (st->flags & VFX_MIRROR_T) wrt = GL_MIRRORED_REPEAT;
            }
            if (k && eft && (st->eft & EFT_T2_RED)) wrs = wrt = GL_CLAMP_TO_EDGE;   // (an effect's colour ramp is clamped)
            if (eft && (st->wrap23[k] & 16) && !(k && (st->eft & EFT_T2_RED))) {   // (the sampler's own wrap: VfxState.wrap23)
                static const GLint kW[3] = { GL_CLAMP_TO_EDGE, GL_REPEAT, GL_MIRRORED_REPEAT };
                wrs = kW[(st->wrap23[k] & 3) % 3], wrt = kW[((st->wrap23[k] >> 2) & 3) % 3];
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrs);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrt);
        }
        glActiveTexture(GL_TEXTURE0);
        glUniform1f(s_v.u_fbk, st->fb_k);
        glUniform4fv(s_v.u_fbm, 1, st->fb_m);
    }
    GLint cmp[4] = { st->cmp0, st->cmp1, st->op, 0 };
    glUniform4iv(s_v.u_cmp, 1, cmp);
    f32 ref[4] = { (f32)st->ref0 / 255.0F, (f32)st->ref1 / 255.0F, 0.0F, 0.0F };
    glUniform4fv(s_v.u_ref, 1, ref);
}

// The scene so far, in the viewport's pixels, into the texture on unit 3 (what the game's "FB" particles read: its XFB copy); u_rect is the viewport.
static void fb_copy(void)
{
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0) return;
    glActiveTexture(GL_TEXTURE3);
    if (!s_v.fbcopy || s_v.fbw != vp[2] || s_v.fbh != vp[3]) {
        if (!s_v.fbcopy) glGenTextures(1, &s_v.fbcopy);
        glBindTexture(GL_TEXTURE_2D, s_v.fbcopy);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB8, vp[2], vp[3], 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_v.fbw = vp[2], s_v.fbh = vp[3];
    } else {
        glBindTexture(GL_TEXTURE_2D, s_v.fbcopy);
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    glUniform1i(s_v.u_fbtex, 3);
    glUniform4f(s_v.u_rect, (GLfloat)vp[0], (GLfloat)vp[1], (GLfloat)vp[2], (GLfloat)vp[3]);
    glActiveTexture(GL_TEXTURE0);
}

// The scene's depth so far, in the viewport's pixels, into the texture on unit 4 (a soft particle's: VfxState.soft); u_rect is the viewport.
// False when the bound frame buffer has no depth to copy (the soft ops then draw hard).
static bool depth_copy(void)
{
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0) return false;
    while (glGetError() != GL_NO_ERROR) {}
    glActiveTexture(GL_TEXTURE4);
    if (!s_v.dcopy || s_v.dw != vp[2] || s_v.dh != vp[3]) {
        if (!s_v.dcopy) glGenTextures(1, &s_v.dcopy);
        glBindTexture(GL_TEXTURE_2D, s_v.dcopy);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, vp[2], vp[3], 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        s_v.dw = vp[2], s_v.dh = vp[3];
    } else {
        glBindTexture(GL_TEXTURE_2D, s_v.dcopy);
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    const bool ok = glGetError() == GL_NO_ERROR;
    glUniform1i(s_v.u_depth, 4);
    glUniform4f(s_v.u_rect, (GLfloat)vp[0], (GLfloat)vp[1], (GLfloat)vp[2], (GLfloat)vp[3]);
    glActiveTexture(GL_TEXTURE0);
    return ok;
}

// A model op's MeshView: the neutral light, or its game's fighter lights (VFX_MODEL_FIGHTER_LIGHT), with the camera.
static void model_view(MeshView *m, const MeshView *const *fighter_lights, const VfxOp *o, const VfxView *v)
{
    const MeshView *light = fighter_lights && o && (o->mflags & VFX_MODEL_FIGHTER_LIGHT) && o->game < VFX_LIGHT_GAMES
                                ? fighter_lights[o->game]
                                : NULL;
    if (light) *m = *light;
    else {
        memset(m, 0, sizeof *m);
        m->light_dir = (Vec3){ 0.0F, 0.5F, 0.866F };
        m->light_col[0] = m->light_col[1] = m->light_col[2] = 0.7F;
        m->ambient[0] = m->ambient[1] = m->ambient[2] = 0.5F;
    }
    memcpy(m->view_proj, v->view_proj, sizeof m->view_proj);
    // mesh.h wants the view as a GL matrix: rows of v->view in column-major
    f32 view[16] = { v->view[0][0], v->view[1][0], v->view[2][0], 0, v->view[0][1], v->view[1][1], v->view[2][1], 0,
                     v->view[0][2], v->view[1][2], v->view[2][2], 0, v->view[0][3], v->view[1][3], v->view[2][3], 1 };
    memcpy(m->view, view, sizeof view);
    m->no_depth = m->xlu_only = m->opa_only = false;
}

void vfx_gl_target_float(bool is_float) { s_v.target_float = is_float; }

// The scene rewritten in linear light (mode 2) or back in its display encoding (3) through a float copy of itself, around a run of VfxState.lin ops
// (vfx_draw.h; claim ult.vfx.blend-linear). `first`: a clip-space quad in the vertex buffer. The program is bound.
static void lin_convert(GLint first, GLint mode, const f32 *view_proj)
{
    static const f32 ident[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0) return;
    VfxState st = vfx_state_default();
    st.flags = VFX_FB;
    set_state(&st, mode);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE3);
    if (!s_v.lincopy || s_v.linw != vp[2] || s_v.linh != vp[3]) {
        if (!s_v.lincopy) glGenTextures(1, &s_v.lincopy);
        glBindTexture(GL_TEXTURE_2D, s_v.lincopy);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, vp[2], vp[3], 0, GL_RGBA, GL_HALF_FLOAT, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_v.linw = vp[2], s_v.linh = vp[3];
    } else {
        glBindTexture(GL_TEXTURE_2D, s_v.lincopy);
    }
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, vp[0], vp[1], vp[2], vp[3]);
    glUniform1i(s_v.u_fbtex, 3);
    glUniform4f(s_v.u_rect, (GLfloat)vp[0], (GLfloat)vp[1], (GLfloat)vp[2], (GLfloat)vp[3]);
    glActiveTexture(GL_TEXTURE0);
    glUniformMatrix4fv(s_v.u_vp, 1, GL_FALSE, ident);
    glDrawArrays(GL_TRIANGLES, first, 6);
    glUniformMatrix4fv(s_v.u_vp, 1, GL_FALSE, view_proj);
    glEnable(GL_BLEND);
}

void vfx_gl_draw(const VfxDrawList *dl, const VfxView *v, const MeshView *const *fighter_lights)
{
    if (!s_v.ok || !dl || !dl->nop) return;
    // linear-light runs (VfxState.lin): only on a float target, with a clip-space quad after the frame's triangles for the conversions
    bool have_q = false, lin_now = false;
    if (s_v.target_float && dl->nv && !getenv("SM_FX_NOLIN"))
        for (u32 i = 0; i < dl->nop && !have_q; i++) have_q = dl->op[i].kind == VFX_OP_TRIS && dl->op[i].st.lin && dl->op[i].count;
    // one upload for the frame's triangles
    if (dl->nv) {
        glBindBuffer(GL_ARRAY_BUFFER, s_v.vbo);
        if (dl->nv + 6 > s_v.cap) {
            while (s_v.cap < dl->nv + 6) s_v.cap *= 2;
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_v.cap * sizeof(VfxVert)), NULL, GL_DYNAMIC_DRAW);
        } else {
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_v.cap * sizeof(VfxVert)), NULL, GL_DYNAMIC_DRAW);
        }
        glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(dl->nv * sizeof(VfxVert)), dl->v);
        if (have_q) {
            VfxVert q[6];
            static const f32 kC[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
            memset(q, 0, sizeof q);
            for (int k = 0; k < 6; k++) q[k].pos[0] = kC[k][0], q[k].pos[1] = kC[k][1], memset(q[k].prim, 255, 4);
            glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(dl->nv * sizeof(VfxVert)), (GLsizeiptr)sizeof q, q);
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }
    bool prog_bound = false, depth_done = false, depth_ok = false;
    static int soft_off = -1;   // ($SM_VFX_NOSOFT=1: soft particles drawn hard, as before)
    if (soft_off < 0) soft_off = getenv("SM_VFX_NOSOFT") != NULL;
    for (u32 i = 0; i < dl->nop; i++) {
        const VfxOp *o = &dl->op[i];
        if (o->kind == VFX_OP_TRIS && !o->count) continue;
        const bool want_lin = have_q && o->kind == VFX_OP_TRIS && o->st.lin;
        if (want_lin != lin_now) {
            if (!prog_bound) {
                glUseProgram(s_v.prog);
                glUniform1i(s_v.u_tex, 0);
                glUniform1i(s_v.u_tex2, 1);
                glUniform1i(s_v.u_tex3, 2);
                glBindVertexArray(s_v.vao);
            }
            lin_convert((GLint)dl->nv, want_lin ? 2 : 3, v->view_proj);
            lin_now = want_lin;
            if (!prog_bound) glBindVertexArray(0), glUseProgram(0);
        }
        if (o->kind == VFX_OP_MODEL) {
            prog_bound = false;
            MeshView m;
            model_view(&m, fighter_lights, o, v);
            memcpy(m.tint, o->tint, sizeof m.tint);
            if (v->model_zbias != 0.0F && !(o->mflags & VFX_MODEL_NO_ZBIAS)) {
                // view_proj x a world translation along the eye's +z axis (toward the viewer)
                f32 zb = v->model_zbias * (o->units > 0.0F ? o->units : 1.0F);
                f32 t[3] = { v->inv_view[0][2] * zb, v->inv_view[1][2] * zb, v->inv_view[2][2] * zb };
                for (int r = 0; r < 4; r++)
                    m.view_proj[12 + r] = v->view_proj[12 + r] + v->view_proj[r] * t[0] + v->view_proj[4 + r] * t[1] + v->view_proj[8 + r] * t[2];
            }
            mesh_draw(o->model, &dl->parts[o->first], o->count, &dl->pal[o->pal_first], o->npal, &m);
            continue;
        }
        if (!prog_bound) {
            glUseProgram(s_v.prog);
            glUniformMatrix4fv(s_v.u_vp, 1, GL_FALSE, v->view_proj);
            glUniform1i(s_v.u_tex, 0);
            glUniform1i(s_v.u_tex2, 1);
            glUniform1i(s_v.u_tex3, 2);
            glUniform1i(s_v.u_fbtex, 3);
            glBindVertexArray(s_v.vao);
            prog_bound = true;
        }
        if (o->st.flags & VFX_FB) fb_copy();
        const bool want_soft = o->st.soft > 0.0F && v->proj[0] == 0.0F && !soft_off;   // a soft particle: one copy of the depth a draw, at the first
        if (want_soft && !depth_done) depth_done = true, depth_ok = depth_copy();
        set_state(&o->st, lin_now ? 1 : 0);
        if (want_soft && depth_ok) glUniform4f(s_v.u_soft, 1.0F / o->st.soft, 0.0F, v->proj[5], v->proj[6]);
        glDrawArrays(GL_TRIANGLES, (GLint)o->first, (GLsizei)o->count);
    }
    if (lin_now) {
        if (!prog_bound) {
            glUseProgram(s_v.prog);
            glUniform1i(s_v.u_tex, 0);
            glUniform1i(s_v.u_tex2, 1);
            glUniform1i(s_v.u_tex3, 2);
            glBindVertexArray(s_v.vao);
        }
        lin_convert((GLint)dl->nv, 3, v->view_proj);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    for (int k = 4; k >= 0; k--) {
        glActiveTexture(GL_TEXTURE0 + (GLenum)k);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glDepthMask(GL_TRUE);
    glBlendEquation(GL_FUNC_ADD);
    glDisable(GL_BLEND);
}
