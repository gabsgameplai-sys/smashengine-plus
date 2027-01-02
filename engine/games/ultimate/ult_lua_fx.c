// ult_lua_fx.c — the status code's effect and sound requests (EffectModule, SoundModule) as cosmetic events. PB-MISS-AUDIT.
//
// These natives were bound to no-ops, so every effect and sound a fighter's own status code asks for (rather than its motion's
// scripts) never reached the screen or the speakers: the missing-request audit's first causes on every fighter (ult_audit.h,
// docs/FUZZ.md §9). They now emit what was asked (ult_fxreq.h ULT_EV_FX, ult_sound.h ULT_EV_SE / ULT_EV_SE_STOP) and nothing
// else: no state is written, no RNG drawn. A request returns a handle the status code keeps in its work and gives back to
// kill / set_rgb ...: the low word of the effect's (or label's) hash40, never 0, so the presentation finds the instances by
// name (claim ult.lua.fx-requests). The table is consulted before the others (ult_lua.c find_native), the weapons' included.
//
// Argument registers (AArch64 PCS; the mangled names give the types): x0 the module accessor, then the integers / pointers in
// x1.., the floats in s0.. (vm->v[k].f[0]); a const Vector3f& is a pointer to three floats.
#include "ult_fxreq.h"
#include "ult_lua_int.h"
#include "ult_sound.h"
#include "ult_fighters.h"
#include "ult_math.h"
#include <stdio.h>
#include <stdlib.h>

static Entity *who(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    return c ? (c->e ? c->e : c->art) : NULL;
}

static u32 fbits(f32 f)
{
    u32 b;
    memcpy(&b, &f, sizeof b);
    return b;
}

static void vec(UltVm *vm, u64 addr, f32 out[3])
{
    out[0] = out[1] = out[2] = 0.0F;
    if (addr) (void)a64_rd(vm, addr, out, 3 * sizeof(f32));
}

static u32 handle_of(u64 h40)
{
    u32 h = (u32)h40;
    return h ? h : 1u;
}

// An effect request's handle: the low 31 bits of the hash (never 0). The game's handles are small positive numbers, and the status code
// keeps one in a work int and tests `0 <= handle` before it kills it: Ness's PSI Magnet hold / hit end (lua2cpp_ness, WorkModule int
// 0x11000008) skips EffectModule::kill for a negative one and parks -1. NESS_PSIMAGNET's low word 0x8e1a6dae read as an int is negative,
// so the magnet's loop was never killed and stood its emitters' life (about 1 s) after the status ended (the game's log: kill at the
// end status's first frame, fxsweep ness sp_lw). The presentation matches a handle op on the low 31 bits (ult_vfx.c fxreq_key_is).
// Claim ult.lua.fx-handle-positive.
static u32 fx_handle_of(u64 h40)
{
    u32 h = (u32)h40 & 0x7FFFFFFFu;
    return h ? h : 1u;
}

void ult_fxreq_emit(World *w, const Entity *e, u32 op, u32 flags, u64 eff, u64 joint, const f32 off[3], const f32 rot[3], f32 scale)
{
    if (!w || !e) return;
    u32 a[UFX_NARGS];
    memset(a, 0, sizeof a);
    a[0] = op | flags << 8;
    a[1] = (u32)eff, a[2] = (u32)(eff >> 32) & 0xFF;
    a[3] = (u32)joint, a[4] = (u32)(joint >> 32) & 0xFF;
    for (int k = 0; k < 3; k++) a[5 + k] = fbits(off ? off[k] : 0.0F), a[8 + k] = fbits(rot ? rot[k] : 0.0F);
    a[11] = fbits(scale);
    sim_emit(w, e, ULT_EV_FX, a, UFX_NARGS);
}

static void emit_fx(UltVm *vm, u32 op, u32 flags, u64 eff, u64 joint, const f32 off[3], const f32 rot[3], f32 scale)
{
    Entity *e = who(vm);
    if (!e) return;
    u32 a[UFX_NARGS];
    memset(a, 0, sizeof a);
    a[0] = op | flags << 8;
    a[1] = (u32)eff, a[2] = (u32)(eff >> 32) & 0xFF;
    a[3] = (u32)joint, a[4] = (u32)(joint >> 32) & 0xFF;
    for (int k = 0; k < 3; k++) a[5 + k] = fbits(off ? off[k] : 0.0F), a[8 + k] = fbits(rot ? rot[k] : 0.0F);
    a[11] = fbits(scale);
    sim_emit(W(vm), e, ULT_EV_FX, a, UFX_NARGS);
    if (op == UFX_REQ) CX(vm)->last_fxh = fx_handle_of(eff);   // (n_w_set_int: a handle kept in instance work)
}

// ref: EffectModule::req_follow(boma, Hash40 effect, Hash40 joint, const Vector3f& pos, const Vector3f& rot, f32 size, bool, u32, i32, i32, i32, i32, bool, bool) -> u32:
// the effect on the joint, following it (the effect scripts' EFFECT_FOLLOW)
static int n_fx_req_follow(UltVm *vm)
{
    f32 p[3], r[3];
    vec(vm, vm->x[3], p), vec(vm, vm->x[4], r);
    const u64 eff = vm->x[1] & 0xFFFFFFFFFFull;
    emit_fx(vm, UFX_REQ, UFX_F_FOLLOW, eff, vm->x[2] & 0xFFFFFFFFFFull, p, r, vm->v[0].f[0]);
    vm->x[0] = fx_handle_of(eff);
    return 0;
}

// ref: EffectModule::req_on_joint(boma, Hash40 effect, Hash40 joint, const Vector3f& pos, const Vector3f& rot, f32 size, const Vector3f&, const Vector3f&, bool, u32, i32, i32) -> u32:
// placed once at the joint (the scripts' EFFECT); the two vectors after the size (random ranges) are not read
static int n_fx_req_on_joint(UltVm *vm)
{
    f32 p[3], r[3];
    vec(vm, vm->x[3], p), vec(vm, vm->x[4], r);
    const u64 eff = vm->x[1] & 0xFFFFFFFFFFull;
    emit_fx(vm, UFX_REQ, 0, eff, vm->x[2] & 0xFFFFFFFFFFull, p, r, vm->v[0].f[0]);
    vm->x[0] = fx_handle_of(eff);
    return 0;
}

// ref: EffectModule::req(boma, Hash40 effect, const Vector3f& pos, const Vector3f& rot, f32 size, u32, i32, bool, i32) -> u32: at a world position. Its rotation is in
// radians (the game's logs: req's rotations are 0.5007, -1.5707964 ..., req_follow's / req_on_joint's 90, 180 ...; the KO blast turned 0.5 rad by eye), the event's in
// degrees (claim ult.dead.area-out)
static int n_fx_req(UltVm *vm)
{
    f32 p[3], r[3];
    vec(vm, vm->x[2], p), vec(vm, vm->x[3], r);
    for (int k = 0; k < 3; k++) r[k] *= 180.0F / ULT_PI;
    const u64 eff = vm->x[1] & 0xFFFFFFFFFFull;
    emit_fx(vm, UFX_REQ, UFX_F_WORLD, eff, 0, p, r, vm->v[0].f[0]);
    vm->x[0] = fx_handle_of(eff);
    return 0;
}

// ref: EffectModule::req_time(boma, Hash40 effect, i32 frames, const Vector3f& pos, const Vector3f& rot, f32 size, u32, bool, bool) -> u32: at a world position (its own
// life in frames is not applied: the effect runs its emitters' life)
static int n_fx_req_time(UltVm *vm)
{
    f32 p[3], r[3];
    vec(vm, vm->x[3], p), vec(vm, vm->x[4], r);
    const u64 eff = vm->x[1] & 0xFFFFFFFFFFull;
    emit_fx(vm, UFX_REQ, UFX_F_WORLD, eff, 0, p, r, vm->v[0].f[0]);
    vm->x[0] = fx_handle_of(eff);
    return 0;
}

// ref: EffectModule::get_dead_effect_rot_z(boma, const Vector3f& pos, f32, bool air) -> f32 (radians) / get_dead_effect_scale(...) -> f32: the KO blast's turn and size
// at the blast point (the Dead status's init, sub_dead_uniq_process_init). The game turns the blast toward the camera (the same point gave -0.42, -0.46 and -0.50 with
// the other fighter elsewhere); the sim has no camera, so the aim is a fit over the game's 47 logged KOs: a point at y 40 and three quarters of the way from the blast
// point's x to the other fighters' mean x (rms 0.064 rad, the worst 0.19; the old fixed aim 107 over the stage centre: rms 0.135). The size is exact over the 47:
// 1 + 0.2 sin(2 d), d the turn's departure from the blast line's normal, at most 45 degrees (claim ult.dead.blast-turn).
static f32 dead_aim_rot(UltVm *vm, const f32 p[3])
{
    const World *w = W(vm);
    const Entity *me = who(vm);
    f32 sx = 0.0F;
    int n = 0;
    for (s32 i = 0; w && i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == me || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || !ult_cext(o)->in_play) continue;
        sx += o->posture.pos.x, n++;
    }
    const f32 ox = n ? sx / (f32)n : 0.0F;
    const f32 ax = 0.75F * ox + 0.25F * p[0], ay = 40.0F;
    return ult_atan2(p[0] - ax, ay - p[1]);
}
static f32 dead_line_normal(UltVm *vm, const f32 p[3])
{
    const Stage *st = world_stage(W(vm));
    if (!st) return 0.0F;
    if (p[1] > st->blast.top) return ULT_PI;
    if (p[1] < st->blast.bottom) return 0.0F;
    return p[0] < st->blast.left ? -ULT_PI / 2.0F : p[0] > st->blast.right ? ULT_PI / 2.0F : 0.0F;
}
static int n_fx_dead_rot_z(UltVm *vm)
{
    f32 p[3];
    vec(vm, vm->x[1], p);
    a64_retf(vm, dead_aim_rot(vm, p));
    return 0;
}
static int n_fx_dead_scale(UltVm *vm)
{
    f32 p[3];
    vec(vm, vm->x[1], p);
    f32 d = dead_aim_rot(vm, p) - dead_line_normal(vm, p);
    while (d > ULT_PI) d -= 2.0F * ULT_PI;
    while (d < -ULT_PI) d += 2.0F * ULT_PI;
    d = sm_absf(d);
    if (d > ULT_PI / 4.0F) d = ULT_PI / 4.0F;
    f32 s, c;
    ult_sincos(2.0F * d, &s, &c);
    a64_retf(vm, 1.0F + 0.2F * s);
    return 0;
}

// ref: EffectModule::req_common(boma, Hash40 kind, f32) / remove_common(boma, Hash40 kind): a common effect kind (fighter/common/param/effect.prc: an effect script run on
// the fighter until removed; Lucario's stored full Aura Sphere, charge_max; claim ult.vfx.req-common)
static int n_fx_req_common(UltVm *vm) { emit_fx(vm, UFX_REQ_COMMON, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
// PT1230b ULT-SEPH (claim ult.vfx.screen-fill): EffectModule::req_screen(boma, kind, bool, bool, bool) / remove_screen(boma, kind, frames): a screen kind's script
// (effect.prc common_effect_screen_data) fills the stage's and the fighters' models with a colour; remove_screen fades its fills out (Sephiroth's special_n end:
// edge_fire3_screen1 over 14 frames, param_special_n screen_effect_fade_frame). Cosmetic events only (the parry's just_shield_screen after a GuardOff too).
static int n_fx_req_screen(UltVm *vm) { emit_fx(vm, UFX_REQ_SCREEN, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_remove_screen(UltVm *vm)
{
    const f32 fr[3] = { (f32)(s32)(u32)vm->x[2], 0.0F, 0.0F };
    emit_fx(vm, UFX_REMOVE_SCREEN, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, fr, NULL, 0.0F);
    return 0;
}
static int n_fx_remove_common(UltVm *vm) { emit_fx(vm, UFX_REMOVE_COMMON, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
// ref: EffectModule::kill_kind(boma, Hash40, bool, bool) / end_kind(boma, Hash40, i32) / detach_kind(boma, Hash40, i32): the requester's effects of that name
static int n_fx_kill_kind(UltVm *vm) { emit_fx(vm, UFX_KILL_KIND, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_end_kind(UltVm *vm) { emit_fx(vm, UFX_KILL_KIND, UFX_F_SOFT, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_detach_kind(UltVm *vm) { emit_fx(vm, UFX_DETACH_KIND, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
// ref: EffectModule::kill(boma, u32 handle, bool, bool) / remove(boma, u32 handle, u32) / detach(boma, u32 handle, i32): by the handle a request returned
static int n_fx_kill(UltVm *vm) { emit_fx(vm, UFX_KILL_HANDLE, 0, (u32)vm->x[1], 0, NULL, NULL, 0.0F); return 0; }
// ref: EffectModule::is_exist_effect(boma, u32 handle) -> bool (PB-E6-INK, claim ult.lua.fx-is-exist): a handle a request returned (never 0 here) stands; the null
// handle (EFFECT_HANDLE_NULL 0) and -1 do not. It read 0 for every handle, so the 40 calls in 14 modules took the "gone" branch: Inkling's charge re-asked
// INKLING_GAUGE_MARKER / _MAX every frame (178 / 80 requests where the game makes 2 / 1), Peach's / Daisy's, Bowser's, Marth's and Chrom's removals and the
// set_scale / set_pos of kept handles never ran. Whether the effect has played out is the presentation's (its life is not sim state): a handle stands until its
// work is cleared, an accepted difference for a one-shot effect asked again only once it ends (divergence ult.lua.fx-is-exist).
static int n_fx_is_exist(UltVm *vm)
{
    const u32 h = (u32)vm->x[1];   // (the status code also parks -1 in a handle work: Inkling's CHARGE_INK init, its MAX branch)
    vm->x[0] = h != 0 && h != 0xFFFFFFFFu;
    return 0;
}
static int n_fx_detach(UltVm *vm) { emit_fx(vm, UFX_DETACH_HANDLE, 0, (u32)vm->x[1], 0, NULL, NULL, 0.0F); return 0; }
// ref: EffectModule::set_rgb(boma, u32 handle, f32 r, f32 g, f32 b) / set_rgb_partial_last(boma, f32, f32, f32)
static int n_fx_set_rgb(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], vm->v[1].f[0], vm->v[2].f[0] };
    emit_fx(vm, UFX_SET_RGB, 0, (u32)vm->x[1], 0, c, NULL, 0.0F);
    return 0;
}
static int n_fx_set_rgb_last(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], vm->v[1].f[0], vm->v[2].f[0] };
    emit_fx(vm, UFX_SET_RGB, UFX_F_LAST, 0, 0, c, NULL, 0.0F);
    return 0;
}
// ref: EffectModule::set_alpha(boma, u32 handle, f32) / set_rate(boma, u32 handle, f32) / set_rate_last(boma, f32) / set_scale(boma, u32 handle, const Vector3f&)
static int n_fx_set_alpha(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], 0.0F, 0.0F };
    emit_fx(vm, UFX_SET_ALPHA, 0, (u32)vm->x[1], 0, c, NULL, 0.0F);
    return 0;
}
static int n_fx_set_rate(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], 0.0F, 0.0F };
    emit_fx(vm, UFX_SET_RATE, 0, (u32)vm->x[1], 0, c, NULL, 0.0F);
    return 0;
}
static int n_fx_set_rate_last(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], 0.0F, 0.0F };
    emit_fx(vm, UFX_SET_RATE, UFX_F_LAST, 0, 0, c, NULL, 0.0F);
    return 0;
}
static int n_fx_set_scale(UltVm *vm)
{
    f32 s[3];
    vec(vm, vm->x[2], s);
    emit_fx(vm, UFX_SET_SCALE, 0, (u32)vm->x[1], 0, s, NULL, 0.0F);
    return 0;
}
// R10-U-INKLING2 (claim ult.r10.ink-gauge-uv): set_custom_uv_offset(boma, u32 handle, const Vector2f&, int) slides a kept effect's first texture: Inkling's CHARGE_INK
// gauge shows her tank by it (fn_14910: INKLING_GAUGE_UV at (0, ink / ink_max - 0.5), the Splat Bomb's marker at (0, sub_ink_special_lw / ink_max - 0.5)). It was a no-op:
// the gauge stood half full and the marker in its middle whatever the ink.
static int n_fx_set_uv(UltVm *vm)
{
    f32 v[3] = { 0.0F, 0.0F, 0.0F };
    if (vm->x[2]) (void)a64_rd(vm, vm->x[2], v, 2 * sizeof(f32));
    emit_fx(vm, UFX_SET_UV, 0, (u32)vm->x[1], 0, v, NULL, 0.0F);
    return 0;
}
// PB-E2-GR (claim ult.lua.fx-handle-ops): set_pos(boma, u32 handle, const Vector3f&) / set_rot(boma, u32 handle, const Vector3f&) move and turn an effect the status code
// keeps by its handle: the direction arrow sys_direction2 of Greninja's Hydro Pump, Pikachu's and Pichu's Quick Attack, Sephiroth's and Sora's warps is requested at a
// world place with no rotation and then turned to the stick every frame (lua2cpp_gekkouga fn_28690); set_visible_kind(boma, Hash40, bool) / set_visible(boma, u32
// handle, bool) show or hide it. They were no-ops: the arrow always pointed the default way.
static int n_fx_set_pos(UltVm *vm)
{
    f32 v[3];
    vec(vm, vm->x[2], v);
    emit_fx(vm, UFX_SET_POS, 0, (u32)vm->x[1], 0, v, NULL, 0.0F);
    return 0;
}
static int n_fx_set_rot(UltVm *vm)
{
    f32 v[3];
    vec(vm, vm->x[2], v);
    emit_fx(vm, UFX_SET_ROT, 0, (u32)vm->x[1], 0, v, NULL, 0.0F);
    return 0;
}
static int n_fx_set_visible_kind(UltVm *vm)
{
    const f32 v[3] = { (vm->x[2] & 1u) ? 1.0F : 0.0F, 0.0F, 0.0F };
    emit_fx(vm, UFX_SET_VIS_KIND, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, v, NULL, 0.0F);
    return 0;
}
static int n_fx_set_visible(UltVm *vm)
{
    const f32 v[3] = { (vm->x[2] & 1u) ? 1.0F : 0.0F, 0.0F, 0.0F };
    emit_fx(vm, UFX_SET_VIS_KIND, 0, (u32)vm->x[1], 0, v, NULL, 0.0F);   // (by handle: the handle is the name's low word, the key both match on)
    return 0;
}

// PB-U-FXNAT (claim ult.lua.fx-last-ops; cosmetic events as the natives above, nothing read back). The status code's calls that adjust the effect it asked last
// (enable_sync_init_pos_last, set_disable_render_offset_last), preset the particle lifetime of the next ones (preset_lifetime_rate_partial: the game passes 0 in every
// call seen, 724 over five fighters), end one by name (remove_time) and start / stop the screen's post-effect lines (request_post_effect_line_circle: the line's name,
// the joint and a Vector2f size packed in d0, the rest not read; remove_post_effect_line(frames, bool): the fade in frames).
// ref: EffectModule::enable_sync_init_pos_last(boma) / set_disable_render_offset_last(boma) / preset_lifetime_rate_partial(boma, f32) / remove_time(boma, Hash40) /
// request_post_effect_line_circle(boma, Hash40 name, Hash40 joint, Vector2f, Vector3f, bool, f32, f32) / remove_post_effect_line(boma, i32 frames, bool)
static int n_fx_sync_init(UltVm *vm) { emit_fx(vm, UFX_SYNC_INIT, UFX_F_LAST, 0, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_no_roff(UltVm *vm) { emit_fx(vm, UFX_NO_ROFF, UFX_F_LAST, 0, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_life_rate(UltVm *vm)
{
    const f32 c[3] = { vm->v[0].f[0], 0.0F, 0.0F };
    emit_fx(vm, UFX_LIFE_RATE, 0, 0, 0, c, NULL, 0.0F);
    return 0;
}
static int n_fx_remove_time(UltVm *vm) { emit_fx(vm, UFX_REMOVE_TIME, 0, vm->x[1] & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); return 0; }
static int n_fx_post_line(UltVm *vm)
{
    const f32 sz[3] = { vm->v[0].f[0], vm->v[0].f[1], 0.0F }, v3[3] = { 0.0F, 0.0F, 0.0F };   // (the Vector2f is packed in d0; the rest is not read)
    emit_fx(vm, UFX_POST_LINE, 0, vm->x[1] & 0xFFFFFFFFFFull, vm->x[2] & 0xFFFFFFFFFFull, sz, v3, 0.0F);
    return 0;
}
static int n_fx_post_line_off(UltVm *vm)
{
    const f32 f[3] = { (vm->x[2] & 1u) ? 1.0F : 0.0F, 0.0F, 0.0F };
    emit_fx(vm, UFX_POST_LINE_OFF, 0, (u32)vm->x[1], 0, f, NULL, 0.0F);
    return 0;
}

// --- SoundModule -------------------------------------------------------------------------------------------------------------------------

static void emit_se(UltVm *vm, u64 label, u32 flags)
{
    Entity *e = who(vm);
    if (!e || !label) return;
    LuaCtx *c = CX(vm);
    if (c && c->asked_playing == label) flags |= USE_F_UNLESS_PLAYING, c->asked_playing = 0;
    u32 a[USE_NARGS] = { (u32)label, (u32)(label >> 32) & 0xFF, flags | USE_F_LUA, 0, 0 };
    sim_emit(W(vm), e, ULT_EV_SE, a, USE_NARGS);
}

static void emit_stop(UltVm *vm, u64 label, u32 flags)
{
    Entity *e = who(vm);
    if (!e) return;
    u32 a[3] = { (u32)label, (u32)(label >> 32) & 0xFF, flags };
    sim_emit(W(vm), e, ULT_EV_SE_STOP, a, 3);
}

// ref: SoundModule::play_se(boma, Hash40 label, bool, bool, bool, bool, enSEType) -> u32 handle / play_se_no3d(boma, Hash40, bool, bool) / play_status_se(boma, Hash40, bool, bool, bool)
// (ends with the status, as PLAY_STATUS) / play_landing_se(boma, Hash40)
static int n_se_play(UltVm *vm)
{
    const u64 l = vm->x[1] & 0xFFFFFFFFFFull;
    emit_se(vm, l, 0);
    vm->x[0] = handle_of(l);
    return 0;
}
// ref: SoundModule::get_common_sound_label(boma, u32 FIGHTER_COMMONSND_*) -> Hash40: the fighter's own label for a common sound. DEAD (0) is vc_<fighter>_missfoot01
// and DEAD_RARE (1) _missfoot02, the KO's cry (the game's logs: Fox 0x1104077a31 / 0x119d0e2b8b, Simon 0x138dc42225 after the rare draw; claim ult.audio.ko-se);
// HOSHIKIE (2, the star KO's cry) is vc_<fighter>_damage_twinkle (the game's log: Fox 0x15118b89cb on the star KO's first record, ko_up_star; claim
// ult.dead.up-modes); OUEN_L (the cheer) is not reached: 0, nothing played
static int n_se_common_label(UltVm *vm)
{
    const Entity *e = who(vm);
    const u32 kind = (u32)vm->x[1];
    const char *fn = e && e->kind == SM_KIND_FIGHTER ? ult_kind_name(ult_char(W(vm), e)->base.kind) : NULL;
    vm->x[0] = 0;
    if (fn && kind <= 2) {
        char vc[64];
        if (kind == 2) snprintf(vc, sizeof vc, "vc_%s_damage_twinkle", fn);
        else snprintf(vc, sizeof vc, "vc_%s_missfoot0%u", fn, kind + 1);
        vm->x[0] = ult_h40(vc);
    }
    return 0;
}
static int n_se_play_no3d(UltVm *vm)
{
    const u64 l = vm->x[1] & 0xFFFFFFFFFFull;
    emit_se(vm, l, USE_F_NO3D);
    vm->x[0] = handle_of(l);
    return 0;
}
static int n_se_play_status(UltVm *vm)
{
    const u64 l = vm->x[1] & 0xFFFFFFFFFFull;
    emit_se(vm, l, USE_F_STATUS);
    vm->x[0] = handle_of(l);
    return 0;
}
static int n_se_play_landing(UltVm *vm)
{
    const u64 l = vm->x[1] & 0xFFFFFFFFFFull;
    emit_se(vm, l, USE_F_LANDING);
    vm->x[0] = handle_of(l);
    return 0;
}
// ref: SoundModule::is_playing(boma, Hash40) / is_playing_status(boma, Hash40) -> bool. The sim answers no: whether a sound still plays is the presentation's
// (the tone's length, a stop's release), which the sim never reads. The status code asks it to start a loop once: Kirby's Hammer Flip at full charge runs
// `if !is_playing_status(se_kirby_special_s05) { stop_se(s04); play_status_se(s05) }` every frame (lua2cpp_kirby, SPECIAL_S hold's exec; the call trace of a
// 240-tick hold), so answered no the loop was started 60 times a second and stacked to the voice cap. The play that follows the question for its label is
// marked USE_F_UNLESS_PLAYING and the presentation drops it while the owner's earlier one plays (ult_audio.c spawn_se): the game's answer, where it is heard.
// Claim ult.audio.is-playing.
static int n_se_is_playing(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    if (c) c->asked_playing = vm->x[1] & 0xFFFFFFFFFFull;
    vm->x[0] = 0;
    return 0;
}

// ref: SoundModule::stop_se(boma, Hash40, u32) / stop_status_se(boma) / stop_se_handle(boma, i32 handle, u32)
static int n_se_stop(UltVm *vm) { if (vm->x[1] & 0xFFFFFFFFFFull) emit_stop(vm, vm->x[1] & 0xFFFFFFFFFFull, 0); return 0; }   // (label 0 would be the stop of every sound: ult_sound.h)
static int n_se_stop_status(UltVm *vm) { emit_stop(vm, 0, USTOP_STATUS); return 0; }
static int n_se_stop_handle(UltVm *vm) { emit_stop(vm, (u32)vm->x[1], USTOP_LOW32); return 0; }

// ref: sv_module_access::effect(L): effect!(MA_MSC_EFFECT_*, ...), EffectModule driven through the lua stack (lua_const MA_MSC_EFFECT_*: REMOVE 1,
// REQUEST_FOLLOW 2, SET_POS 3, SET_ROT 4, SET_SCALE 5, SET_VISIBLE 6, REMOVE_COMMON 7, GET_LAST_HANDLE 0xB). It was a no-op, so every effect a status
// asks this way never showed: Ryu's / Ken's Tatsumaki wind (RYU_TATSUMAKI_WIND_L / _R, lua2cpp_ryu +0x2fa10: effect!(2, kind, joint, x, y, z, rx, ry, rz,
// size, follow, ...), the handle popped into a work int). REQUEST_FOLLOW returns the handle as req_follow does (the low word of the hash); the other
// commands take the handle the status kept. Claim ult.lua.sv-effect (PB-E5-RYU).
static int n_sv_effect(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, "sv_module_access::effect");
    const s64 cmd = as_int(sv_arg(c, 1));
    f32 v3[3] = { 0.0F, 0.0F, 0.0F };
    switch (cmd) {
    case 2: {   // REQUEST_FOLLOW(kind, joint, pos x y z, rot x y z, size, ...)
        const u64 eff = (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, joint = (u64)as_int(sv_arg(c, 3)) & 0xFFFFFFFFFFull;
        const f32 p[3] = { as_num(sv_arg(c, 4)), as_num(sv_arg(c, 5)), as_num(sv_arg(c, 6)) }, r[3] = { as_num(sv_arg(c, 7)), as_num(sv_arg(c, 8)), as_num(sv_arg(c, 9)) };
        const f32 size = c->nls >= 10 ? as_num(sv_arg(c, 10)) : 1.0F;
        emit_fx(vm, UFX_REQ, UFX_F_FOLLOW, eff, joint, p, r, size);
        sv_ret(c, (UltLuaVal){ L2C_INT, 0, (u64)fx_handle_of(eff) });
        vm->x[0] = 1;
        return 0;
    }
    // REMOVE(handle, frames): PB-U-LAUNCHFX2 (claim ult.vfx.flyroll-remove), frames > 0 is a soft end, its emitters stop and their particles run out (the tumble's aura
    // removed with 18 when the flight slows, sub_update_damage_fly_effect: the game's trails stay round the fighter for frames after the remove, hits_smash_050 424 .. 436)
    case 1: {
        const s64 fr = c->nls >= 3 ? as_int(sv_arg(c, 3)) : 0;
        const f32 fo[3] = { fr > 0 ? (f32)fr : 0.0F, 0.0F, 0.0F };   // (the frames ride in the offset's x)
        emit_fx(vm, UFX_KILL_HANDLE, fr > 0 ? UFX_F_SOFT : 0, (u32)as_int(sv_arg(c, 2)), 0, fo, NULL, 0.0F);
        break;
    }
    case 3: case 4: case 5:   // SET_POS / SET_ROT / SET_SCALE(handle, x, y, z)
        for (int k = 0; k < 3; k++) v3[k] = as_num(sv_arg(c, 3 + k));
        emit_fx(vm, cmd == 3 ? UFX_SET_POS : cmd == 4 ? UFX_SET_ROT : UFX_SET_SCALE, 0, (u32)as_int(sv_arg(c, 2)), 0, v3, NULL, 0.0F);
        break;
    case 6:   // SET_VISIBLE(handle, shown)
        v3[0] = truthy(sv_arg(c, 3)) ? 1.0F : 0.0F;
        emit_fx(vm, UFX_SET_VIS_KIND, 0, (u32)as_int(sv_arg(c, 2)), 0, v3, NULL, 0.0F);
        break;
    case 7: emit_fx(vm, UFX_REMOVE_COMMON, 0, (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); break;   // REMOVE_COMMON(kind)
    // SET_DISABLE_LANDING_EFFECT(bool) (0xA, PB-W-UFX-ENDS, claim ult.vfx.no-landing-effect): LANDING_DAMAGE_LIGHT's init (sub_landing_uniq_process_init_main_param) turns the
    // landing motion's LANDING_EFFECT off: the game logs no SYS_LANDING_SMOKE where a damage fall lands (fx sweep 2026-12-09, the dummy's landings in 19 moves)
    case 10: emit_fx(vm, UFX_NO_LANDING, 0, 0, 0, NULL, NULL, truthy(sv_arg(c, 2)) ? 1.0F : 0.0F); break;
    // SET_FRAME(handle, frame) (0xC, PT-U-UI, claim ult.cloud.limit-gauge-fx): the effect model's frame. Cloud's SPECIAL_LW_CHARGE main asks cloud_limitgauge, sets its
    // frame to the Limit Gauge (0 .. 100: the model's 101 frames are the bar's fill) and its rate to 1e-5, so it holds there
    case 12:
        v3[0] = as_num(sv_arg(c, 3));
        emit_fx(vm, UFX_SET_FRAME, 0, (u32)as_int(sv_arg(c, 2)), 0, v3, NULL, 0.0F);
        break;
    // PB-W-UFX-MISSING (claim ult.lua.msc-cmd-effect): the effect scripts' commands called from status code, effect(MA_MSC_CMD_EFFECT_*, ...) (lua_const 0x2710..),
    // with the macros' own argument lists. None was read, so every kill / start the status code makes this way was lost: Falco's reflector set ended each frame
    // from frame 33 of SPECIAL_LW (its SUB_STATUS2), the weapons' vanish smoke (sys_erace_smoke from Villager's, Isabelle's, Pac-Man's, Simon's articles), the
    // Charge Shot's, Spin Dash's, Ike's Eruption's ends. The bools after OFF_KIND's name are not read (the effect scripts' EFFECT_OFF_KIND is read the same way).
    case 0x2710:   // EFFECT(kind, joint, x y z, rx ry rz, size, 6 random ranges, frame flag): placed once on the joint
    case 0x2711:   // FOOT_EFFECT, LANDING_EFFECT: the same list, the smoke at the feet (placed on the joint they name, "top")
    case 0x2713:
    case 0x2712:   // EFFECT_FOLLOW(kind, joint, x y z, rx ry rz, size, flag)
    case 0x271F: { // EFFECT_FOLLOW_ALPHA(kind, joint, x y z, rx ry rz, size, flag, alpha)
        const u64 eff = (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, joint = (u64)as_int(sv_arg(c, 3)) & 0xFFFFFFFFFFull;
        const f32 p[3] = { as_num(sv_arg(c, 4)), as_num(sv_arg(c, 5)), as_num(sv_arg(c, 6)) }, r[3] = { as_num(sv_arg(c, 7)), as_num(sv_arg(c, 8)), as_num(sv_arg(c, 9)) };
        const f32 size = c->nls >= 10 ? as_num(sv_arg(c, 10)) : 1.0F;
        emit_fx(vm, UFX_REQ, cmd == 0x2712 || cmd == 0x271F ? UFX_F_FOLLOW : 0, eff, joint, p, r, size);
        break;
    }
    case 0x2719: emit_fx(vm, UFX_KILL_KIND, 0, (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); break;   // EFFECT_OFF_KIND(kind, bool, bool)
    case 0x271A: emit_fx(vm, UFX_KILL_HANDLE, 0, (u32)as_int(sv_arg(c, 2)), 0, NULL, NULL, 0.0F); break;                   // EFFECT_OFF_HANDLE(handle)
    case 0x271C: emit_fx(vm, UFX_REQ_COMMON, 0, (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); break;   // EFFECT_COMMON(kind)
    case 0x271D: emit_fx(vm, UFX_REMOVE_COMMON, 0, (u64)as_int(sv_arg(c, 2)) & 0xFFFFFFFFFFull, 0, NULL, NULL, 0.0F); break;   // EFFECT_REMOVE_COMMON(kind)
    default: break;
    }
    c->nls = 0;
    vm->x[0] = 0;
    return 0;
}

// ref: CameraModule::req_quake(boma, i32 kind) / req_quake_pos(boma, i32 kind, const Vector3f&): the camera's shake of a CAMERA_QUAKE_KIND_* (S 3, M 5, L 7 ...).
// PT1230b (claim ult.vfx.status-quake): these were no-ops, so a shake the status code asks (the common Dead status' sub_get_dead_quake_kind(L) and its star / screen
// KOs' LARGE / XL, Lucas's and Wario's status code) never reached the camera. Now a cosmetic event only, drawn as the expression scripts' QUAKE (ult_vfx.c
// UC_QUAKE: kinds S and L); the place is not read. No sim state changes.
static int n_cam_quake(UltVm *vm)
{
    emit_fx(vm, UFX_QUAKE, 0, (u32)vm->x[1], 0, NULL, NULL, 0.0F);
    vm->x[0] = 0;
    return 0;
}

#define LB(n, s) "_ZN3app8lua_bind" #n s
static const UltLuaNative kFx[] = {
    { LB(28, "CameraModule__req_quake_implEPNS_26BattleObjectModuleAccessorEi"), n_cam_quake },
    { LB(32, "CameraModule__req_quake_pos_implEPNS_26BattleObjectModuleAccessorEiRKN3phx8Vector3fE"), n_cam_quake },
    { LB(29, "EffectModule__req_follow_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_RKNS3_8Vector3fES7_fbjiiiibb"), n_fx_req_follow },
    { LB(31, "EffectModule__req_on_joint_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_RKNS3_8Vector3fES7_fS7_S7_bjii"), n_fx_req_on_joint },
    { LB(22, "EffectModule__req_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ERKNS3_8Vector3fES7_fjibi"), n_fx_req },
    { LB(27, "EffectModule__req_time_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EiRKNS3_8Vector3fES7_fjbb"), n_fx_req_time },
    { LB(28, "EffectModule__kill_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebb"), n_fx_kill_kind },
    { LB(27, "EffectModule__end_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei"), n_fx_end_kind },
    { LB(30, "EffectModule__detach_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei"), n_fx_detach_kind },
    { LB(23, "EffectModule__kill_implEPNS_26BattleObjectModuleAccessorEjbb"), n_fx_kill },
    { LB(25, "EffectModule__remove_implEPNS_26BattleObjectModuleAccessorEjj"), n_fx_kill },
    { LB(34, "EffectModule__is_exist_effect_implEPNS_26BattleObjectModuleAccessorEj"), n_fx_is_exist },
    { LB(25, "EffectModule__detach_implEPNS_26BattleObjectModuleAccessorEji"), n_fx_detach },
    { LB(29, "EffectModule__req_common_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ef"), n_fx_req_common },
    { LB(32, "EffectModule__remove_common_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E"), n_fx_remove_common },
    { LB(29, "EffectModule__req_screen_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebbb"), n_fx_req_screen },
    { LB(32, "EffectModule__remove_screen_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ei"), n_fx_remove_screen },
    { LB(26, "EffectModule__set_rgb_implEPNS_26BattleObjectModuleAccessorEjfff"), n_fx_set_rgb },
    { LB(39, "EffectModule__set_rgb_partial_last_implEPNS_26BattleObjectModuleAccessorEfff"), n_fx_set_rgb_last },
    { LB(28, "EffectModule__set_alpha_implEPNS_26BattleObjectModuleAccessorEjf"), n_fx_set_alpha },
    { LB(27, "EffectModule__set_rate_implEPNS_26BattleObjectModuleAccessorEjf"), n_fx_set_rate },
    { LB(32, "EffectModule__set_rate_last_implEPNS_26BattleObjectModuleAccessorEf"), n_fx_set_rate_last },
    { LB(28, "EffectModule__set_scale_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE"), n_fx_set_scale },
    { LB(39, "EffectModule__set_custom_uv_offset_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector2fEi"), n_fx_set_uv },
    { LB(26, "EffectModule__set_pos_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE"), n_fx_set_pos },
    { LB(26, "EffectModule__set_rot_implEPNS_26BattleObjectModuleAccessorEjRKN3phx8Vector3fE"), n_fx_set_rot },
    { LB(35, "EffectModule__set_visible_kind_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Eb"), n_fx_set_visible_kind },
    { LB(30, "EffectModule__set_visible_implEPNS_26BattleObjectModuleAccessorEjb"), n_fx_set_visible },
    { LB(44, "EffectModule__enable_sync_init_pos_last_implEPNS_26BattleObjectModuleAccessorE"), n_fx_sync_init },
    { LB(49, "EffectModule__set_disable_render_offset_last_implEPNS_26BattleObjectModuleAccessorE"), n_fx_no_roff },
    { LB(47, "EffectModule__preset_lifetime_rate_partial_implEPNS_26BattleObjectModuleAccessorEf"), n_fx_life_rate },
    { LB(30, "EffectModule__remove_time_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E"), n_fx_remove_time },
    { LB(50, "EffectModule__request_post_effect_line_circle_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40ES4_NS3_8Vector2fENS3_8Vector3fEbff"), n_fx_post_line },
    { LB(42, "EffectModule__remove_post_effect_line_implEPNS_26BattleObjectModuleAccessorEib"), n_fx_post_line_off },
    { "_ZN3app16sv_module_access6effectEP9lua_State", n_sv_effect },
    { LB(25, "SoundModule__play_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40EbbbbNS_11SoundModule8enSETypeE"), n_se_play },
    { LB(40, "SoundModule__get_common_sound_label_implEPNS_26BattleObjectModuleAccessorEj"), n_se_common_label },
    { LB(40, "EffectModule__get_dead_effect_rot_z_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEfb"), n_fx_dead_rot_z },
    { LB(40, "EffectModule__get_dead_effect_scale_implEPNS_26BattleObjectModuleAccessorERKN3phx8Vector3fEfb"), n_fx_dead_scale },
    { LB(30, "SoundModule__play_se_no3d_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebb"), n_se_play_no3d },
    { LB(32, "SoundModule__play_status_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ebbb"), n_se_play_status },
    { LB(33, "SoundModule__play_landing_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E"), n_se_play_landing },
    { LB(25, "SoundModule__stop_se_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Ej"), n_se_stop },
    { LB(32, "SoundModule__stop_status_se_implEPNS_26BattleObjectModuleAccessorE"), n_se_stop_status },
    { LB(32, "SoundModule__stop_se_handle_implEPNS_26BattleObjectModuleAccessorEij"), n_se_stop_handle },
    { LB(28, "SoundModule__is_playing_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E"), n_se_is_playing },
    { LB(35, "SoundModule__is_playing_status_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E"), n_se_is_playing },
};

const UltLuaNative *ult_lua_fx_table(size_t *n)
{
    *n = sizeof kFx / sizeof kFx[0];
    return kFx;
}
