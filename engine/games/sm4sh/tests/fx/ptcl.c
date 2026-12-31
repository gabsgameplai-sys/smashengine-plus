// Smash 4's effect banks on the game's data (sm4sh_ptcl.h, sm4sh_efc.h, sm4sh_vfx.h): the common bank and Mario's open,
// the effect tables name the sets the scripts ask for, a hit spark and the Fireball play (particles appear, their counts
// and bounds stay in range, the effect ends), the textures decode, the draw list is built headless, and a replay from
// the same seed is the same state frame by frame. Exit 77 (skip) without the game image.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_efc.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_ptcl.h"
#include "sm4sh_vfx.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); s_fail++; } } while (0)

typedef struct Run { u32 frames, peak, total_frames_with; u64 hash; f32 lo[3], hi[3]; } Run;

static Run play(const S4Eft *b, u32 set, u32 seed, u32 cap, bool follow_forever)
{
    Run r;
    memset(&r, 0, sizeof r);
    for (u32 i = 0; i < 3; i++) r.lo[i] = 1e30F, r.hi[i] = -1e30F;
    S4Ptcl *p = s4ptcl_create();
    Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
    u32 h = s4ptcl_spawn(p, b, set, &m, seed);
    r.hash = 1469598103934665603ull;
    while (r.frames < cap && s4ptcl_alive(p, h)) {
        if (follow_forever && r.frames == cap / 2) s4ptcl_fade(p, h);   // a looping follow effect ends by its request's end
        s4ptcl_step(p);
        r.frames++;
        S4PtclStats s = s4ptcl_stats(p, 0);
        if (s.particles > r.peak) r.peak = s.particles;
        if (s.particles) {
            r.total_frames_with++;
            for (u32 i = 0; i < 3; i++) {
                if (s.lo[i] < r.lo[i]) r.lo[i] = s.lo[i];
                if (s.hi[i] > r.hi[i]) r.hi[i] = s.hi[i];
            }
        }
        r.hash = (r.hash ^ s4ptcl_hash(p)) * 1099511628211ull;
    }
    s4ptcl_destroy(p);
    return r;
}

static u32 count_tex(void *user, const S4Eft *bank, u32 set, u32 emitter, u32 slot, u32 slice)
{
    (void)bank, (void)set, (void)emitter, (void)slot, (void)slice;
    ++*(u32 *)user;
    return 0;
}

static u32 slot_tex(void *user, const S4Eft *bank, u32 set, u32 emitter, u32 slot, u32 slice)
{
    (void)user, (void)bank, (void)set, (void)emitter, (void)slice;
    return 100 + slot;   // the handle names the slot and its form (S4EFT_TEX_*)
}

int main(void)
{
    char err[256];
    if (sm4sh_open(SM_IMAGE_SM4SH(), err, sizeof err)) {
        fprintf(stderr, "sm4sh_fx_ptcl: no game image (%s): skipped\n", err);
        return 77;
    }
    struct Sm4shFs *fs = sm4sh_loader_fs();
    Sm4shFxReplay *common = sm4sh_fx_replay_open(fs, "effect/common/common.010d0000.ptcl", NULL);
    Sm4shFxReplay *mario = sm4sh_fx_replay_open(fs, "fighter/mario/effect/mario/mario.010d0000.ptcl", NULL);
    if (!common || !mario) {
        fprintf(stderr, "sm4sh_fx_ptcl: this image's banks have another name: skipped\n");
        return 77;
    }
    const S4Eft *cb = sm4sh_fx_replay_bank(common), *mb = sm4sh_fx_replay_bank(mario);
    CHECK(s4eft_nsets(cb) > 200 && s4eft_nsets(mb) >= 10, "sets: common %u, mario %u", s4eft_nsets(cb), s4eft_nsets(mb));

    // the effect tables: entry 0 of the common table is the normal hit's set, Mario's entry 0 his Fireball's (what his
    // fireball's script asks for, id 0x03030000)
    u32 n = 0;
    u8 *cefc = sm4sh_fs_read(fs, "effect/common/common.010d0000.efc", &n);
    Sm4shEfc ce, me;
    CHECK(cefc && sm4sh_efc_parse(cefc, n, &ce), "the common effect table");
    u8 *mefc = sm4sh_fs_read(fs, "fighter/mario/effect/mario/mario.010d0000.efc", &n);
    CHECK(mefc && sm4sh_efc_parse(mefc, n, &me), "Mario's effect table");
    s32 hit = cefc ? sm4sh_efc_entry(&ce, 0).set : -1, fire = mefc ? sm4sh_efc_entry(&me, 0).set : -1;
    CHECK(hit >= 0 && !strcmp(s4eft_set_name(cb, (u32)hit), "PtcCommonHitNormalA"), "common entry 0 = %s", hit >= 0 ? s4eft_set_name(cb, (u32)hit) : "none");
    CHECK(fire >= 0 && !strcmp(s4eft_set_name(mb, (u32)fire), "PtcMarioFireball"), "Mario's entry 0 = %s", fire >= 0 ? s4eft_set_name(mb, (u32)fire) : "none");
    CHECK(cefc && sm4sh_efc_entry(&ce, 9).model && !strcmp(sm4sh_efc_entry(&ce, 9).model, "EffCommonDashSmoke"), "the dash smoke's model");
    if (s_fail) return 1;

    // the hit spark: a burst that is over within a second, tens of particles, within a fighter's reach of its origin
    Run a = play(cb, (u32)hit, 7, 600, false), a2 = play(cb, (u32)hit, 7, 600, false), a3 = play(cb, (u32)hit, 8, 600, false);
    CHECK(a.frames >= 10 && a.frames <= 60, "hit spark: %u frames", a.frames);
    CHECK(a.peak >= 10 && a.peak <= 200, "hit spark: at most %u particles", a.peak);
    for (u32 i = 0; i < 3; i++) CHECK(a.lo[i] > -60.0F && a.hi[i] < 60.0F && a.hi[i] - a.lo[i] > 2.0F, "hit spark: axis %u spans %g..%g", i, (double)a.lo[i], (double)a.hi[i]);
    CHECK(a.hash == a2.hash && a.frames == a2.frames, "hit spark: the same seed replays the same");
    CHECK(a.hash != a3.hash, "hit spark: another seed is another burst");

    // the dash smoke: what the game's own draws show for it (research/sm4sh/effects.md): 12 + 9 + 8 + 2 particles emitted
    s32 dash = s4eft_find(cb, "PtcCommonDashSmoke");
    CHECK(dash >= 0, "the dash smoke's set");
    if (dash >= 0) {
        Run d = play(cb, (u32)dash, 3, 600, false);
        CHECK(d.peak == 31, "dash smoke: at most %u particles (31 in the game's draws)", d.peak);
        CHECK(d.frames >= 20 && d.frames <= 40, "dash smoke: %u frames", d.frames);
    }

    // the jump smoke's emitter is held (claim sm4sh.fx.emitter-hold): the set lives the same whatever its particles' random
    // lives (the game's slot: 43 ticks in every sample), its particles still end before it
    s32 jump = s4eft_find(cb, "PtcCommonJumpSmoke");
    CHECK(jump >= 0, "the jump smoke's set");
    if (jump >= 0) {
        Run j1 = play(cb, (u32)jump, 1, 600, false);
        for (u32 seed = 2; seed <= 6; seed++) {
            Run j = play(cb, (u32)jump, seed, 600, false);
            CHECK(j.frames == j1.frames && j.total_frames_with < j.frames, "jump smoke seed %u: %u frames (seed 1: %u), particles on %u", seed,
                  j.frames, j1.frames, j.total_frames_with);
        }
    }

    // the Fireball: a looping set that follows the weapon; it keeps emitting until it is asked to end, then ends
    Run f = play(mb, (u32)fire, 11, 240, true), f2 = play(mb, (u32)fire, 11, 240, true);
    CHECK(f.peak >= 5 && f.peak <= 400, "Fireball: at most %u particles", f.peak);
    CHECK(f.total_frames_with >= 100, "Fireball: particles on %u frames", f.total_frames_with);
    CHECK(f.frames < 240, "Fireball: still alive %u frames after its end was asked", f.frames - 120);
    for (u32 i = 0; i < 3; i++) CHECK(f.lo[i] > -40.0F && f.hi[i] < 40.0F, "Fireball: axis %u spans %g..%g", i, (double)f.lo[i], (double)f.hi[i]);
    CHECK(f.hash == f2.hash, "Fireball: the same seed replays the same");

    // textures: every emitter texture of the two sets decodes (the first slice of an array too)
    for (u32 pass = 0; pass < 2; pass++) {
        const S4Eft *b = pass ? mb : cb;
        u32 set = pass ? (u32)fire : (u32)hit;
        for (u32 e = 0; e < s4eft_set_nemitters(b, set); e++) {
            S4EftEmitterInfo info;
            CHECK(s4eft_emitter_info(b, set, e, &info), "emitter %u", e);
            for (u32 t = 0; t < 3; t++) {
                if (!info.tex_format[t]) continue;
                u16 w = 0, h = 0;
                u8 *px = s4eft_tex_rgba(b, set, e, t, 0, &w, &h, NULL);
                CHECK(px && w == info.tex_w[t] && h == info.tex_h[t], "%s emitter %u texture %u (format %u)", s4eft_set_name(b, set), e, t, info.tex_format[t]);
                free(px);
            }
        }
    }

    // the replay by frame (the asset browser's): a frame is the same however it was reached, and a draw list is built headless
    VfxDrawList dl;
    memset(&dl, 0, sizeof dl);
    VfxView view;
    memset(&view, 0, sizeof view);
    for (u32 i = 0; i < 3; i++) view.view[i][i] = view.inv_view[i][i] = 1.0F;
    view.eye = (Vec3){ 0, 0, 100 };
    u32 peak = 0, peak_frame = 0, len = sm4sh_fx_replay_length(common, (u32)hit, 600, &peak, &peak_frame);
    CHECK(len == a.frames || len + 1 == a.frames || len == a.frames + 1, "replay length %u against %u", len, a.frames);
    u32 n1 = sm4sh_fx_replay_draw(common, (u32)hit, peak_frame, NULL, &view, &dl), v1 = dl.nv;
    vfx_dl_reset(&dl);
    sm4sh_fx_replay_draw(common, (u32)hit, peak_frame + 5, NULL, &view, &dl);
    vfx_dl_reset(&dl);
    u32 n2 = sm4sh_fx_replay_draw(common, (u32)hit, peak_frame, NULL, &view, &dl), v2 = dl.nv;   // (scrubbed back)
    CHECK(n1 == peak && n1 == n2 && v1 == v2 && v1 >= 6, "replay: %u / %u particles, %u / %u vertices at the peak frame %u", n1, n2, v1, v2, peak_frame);
    vfx_dl_free(&dl);

    // the draw asks for each texture through the callback
    {
        S4Ptcl *p = s4ptcl_create();
        Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        s4ptcl_spawn(p, cb, (u32)hit, &m, 1);
        for (u32 i = 0; i < 6; i++) s4ptcl_step(p);
        u32 asked = 0;
        memset(&dl, 0, sizeof dl);
        s4ptcl_draw(p, 0, &view, &dl, count_tex, &asked);
        CHECK(asked > 0 && dl.nv > 0, "draw: %u texture requests, %u vertices", asked, dl.nv);
        vfx_dl_free(&dl);
        s4ptcl_destroy(p);
    }
    // PB-W-S4FX-RENDER: the fragment modes and the soft edge (claims sm4sh.fx.shader-mode, sm4sh.fx.soft-edge). The Fireball's
    // refraction emitters (mode 1) draw as VFX_FB on texture 0's offset map with texture 1 the mask; its fire (mode 2) warps texture 1
    // by texture 0's red at the shader parameter (0.3, 0.076); Fox's rapid-jab lines fade over 4 units against the scene's depth.
    {
        const S4Eft *mbk = sm4sh_fx_replay_bank(mario);
        S4Ptcl *p = s4ptcl_create();
        Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        s4ptcl_spawn(p, mbk, (u32)fire, &m, 3);
        for (u32 i = 0; i < 8; i++) s4ptcl_step(p);
        memset(&dl, 0, sizeof dl);
        s4ptcl_draw(p, 0, &view, &dl, slot_tex, NULL);
        u32 refr = 0, warp = 0;
        for (u32 o = 0; o < dl.nop; o++) {
            const VfxState *st = &dl.op[o].st;
            if ((st->flags & VFX_FB) && st->prog == VFX_PROG_PLAIN && st->tex3 == 100 + S4EFT_TEX_REFRACT && st->tex2 == 101 && st->fb_m[0] > 0.0F) refr++;
            if (st->prog == VFX_PROG_EFT && (st->eft & EFT_WARP_MASK) == 1 && st->tex == 100 + S4EFT_TEX_RED_ALPHA && st->eft_k[0] > 0.29F && st->eft_k[0] < 0.31F) warp++;
        }
        CHECK(refr > 0 && warp > 0, "Fireball: %u refraction ops, %u warped fire ops (of %u)", refr, warp, dl.nop);
        vfx_dl_free(&dl);
        s4ptcl_destroy(p);
        Sm4shFxReplay *fox = sm4sh_fx_replay_open(fs, "fighter/fox/effect/fox/fox.010d0000.ptcl", NULL);
        const S4Eft *fb = fox ? sm4sh_fx_replay_bank(fox) : NULL;
        s32 lines = fb ? s4eft_find(fb, "PtcFoxAttack100") : -1;
        CHECK(lines >= 0, "Fox's rapid-jab set");
        if (lines >= 0) {
            S4EftEmitterInfo info;
            CHECK(s4eft_emitter_info(fb, (u32)lines, 0, &info) && info.soft_edge && info.soft_dist == 4.0F && info.frag_key[1] == 0,
                  "PtcFoxAttack100 line01_alpha: soft edge %u over %g", info.soft_edge, (double)info.soft_dist);
            p = s4ptcl_create();
            s4ptcl_spawn(p, fb, (u32)lines, &m, 3);
            u32 soft = 0;
            for (u32 i = 0; i < 4 && !soft; i++) {
                s4ptcl_step(p);
                memset(&dl, 0, sizeof dl);
                s4ptcl_draw(p, 0, &view, &dl, slot_tex, NULL);
                for (u32 o = 0; o < dl.nop; o++) soft += dl.op[o].st.soft == 4.0F;
                vfx_dl_free(&dl);
            }
            CHECK(soft > 0, "PtcFoxAttack100: no soft op");
            s4ptcl_destroy(p);
        }
        if (fox) sm4sh_fx_replay_close(fox);
        // a primitive without texture coordinates still plays (Mega Man's buster shot, primitive 9 of his bank)
        Sm4shFxReplay *rock = sm4sh_fx_replay_open(fs, "fighter/rockman/effect/rockman/rockman.010d0000.ptcl", NULL);
        const S4Eft *rb = rock ? sm4sh_fx_replay_bank(rock) : NULL;
        s32 shot = rb ? s4eft_find(rb, "PtcRockmanRockbusterBullet") : -1;
        S4EftEmitterInfo ri;
        CHECK(shot >= 0 && s4eft_emitter_info(rb, (u32)shot, 0, &ri) && ri.mesh == 1 && ri.prim_ok, "the buster shot's primitive");
        // PB-W-S4FX-RENDER2: the shot is an outline, its back faces only (claim sm4sh.fx.display-side) with the fresnel alpha (sm4sh.fx.fresnel):
        // about half its triangles collapse, and the alpha falls toward its silhouette
        if (shot >= 0) {
            CHECK(ri.side == 2 && ri.fresnel == 2, "the buster shot: side %u, fresnel %u", ri.side, ri.fresnel);
            p = s4ptcl_create();
            s4ptcl_spawn(p, rb, (u32)shot, &m, 3);
            for (u32 i = 0; i < 3; i++) s4ptcl_step(p);
            memset(&dl, 0, sizeof dl);
            s4ptcl_draw(p, 0, &view, &dl, slot_tex, NULL);
            u32 tris = dl.nv / 3, gone = 0, amin = 255, amax = 0;
            for (u32 t = 0; t < tris; t++) {
                const VfxVert *v = &dl.v[t * 3];
                gone += !memcmp(v[0].pos, v[1].pos, sizeof v[0].pos) && !memcmp(v[0].pos, v[2].pos, sizeof v[0].pos);
                for (u32 k = 0; k < 3; k++) amin = v[k].prim[3] < amin ? v[k].prim[3] : amin, amax = v[k].prim[3] > amax ? v[k].prim[3] : amax;
            }
            CHECK(tris >= 700 && gone > tris / 4 && gone < tris * 3 / 4 && amin < amax / 4, "the buster shot: %u of %u triangles culled, alpha %u..%u", gone,
                  tris, amin, amax);
            vfx_dl_free(&dl);
            s4ptcl_destroy(p);
        }
        if (rock) sm4sh_fx_replay_close(rock);
        // the Fireball's fire steps through its pattern's cells on a period of 2 and holds the last (mode 4; claim sm4sh.fx.ptn-mode)
        S4EftEmitterInfo fi;
        CHECK(s4eft_emitter_info(mbk, (u32)fire, 7, &fi) && fi.tex_anim_mode[1] == 4 && fi.tex_ptn_period[1] == 2 && fi.tex_ptn_used[1] == 4,
              "PtcMarioFireball 7: pattern mode %u, period %d, used %d", fi.tex_anim_mode[1], fi.tex_ptn_period[1], fi.tex_ptn_used[1]);
        // PB-W-S4FX-RENDER3: the Fireball's grey smoke is lit by entry 0 of Mario's light table (ambient 0.25), the common fire's smoke
        // by entry 20 (0.15); the lit colour keeps the ambient where the particle's own colour has gone dark (claim sm4sh.fx.light)
        S4EftEmitterInfo si, ci;
        s32 dfire = s4eft_find(cb, "PtcCommonDamageFire");
        CHECK(s4eft_emitter_info(mbk, (u32)fire, 4, &si) && si.light == 0 && si.light_ambient > 0.24F && si.light_ambient < 0.26F,
              "PtcMarioFireball 4: light %d, ambient %g", si.light, si.light_ambient);
        CHECK(s4eft_emitter_info(mbk, (u32)fire, 5, &ci) && ci.light == -1, "PtcMarioFireball 5: unlit (%d)", ci.light);
        CHECK(dfire >= 0 && s4eft_emitter_info(cb, (u32)dfire, 1, &ci) && ci.light == 20, "PtcCommonDamageFire 1: light %d", ci.light);
    }
    // R7-S4-FXSHAPE (claims sm4sh.fx.uv-shift, sm4sh.fx.bc4-w): FlashRing (PtcCommonFlash 2: a quarter ring centred at u 1, v 0, uv scale
    // 2, scroll v 1, mirrored) maps each quad's centre to (1, 0), the ring's centre, so the whole ring draws; and a BC4 image's w is its
    // red (PK Flash's burst rays, alpha source 0, were opaque squares with w read as one).
    {
        s32 flash = s4eft_find(cb, "PtcCommonFlash");
        CHECK(flash >= 0, "the common flash's set");
        if (flash >= 0) {
            S4Ptcl *p = s4ptcl_create();
            Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
            s4ptcl_spawn(p, cb, (u32)flash, &m, 2);
            for (u32 i = 0; i < 3; i++) s4ptcl_step(p);
            memset(&dl, 0, sizeof dl);
            s4ptcl_draw(p, 0, &view, &dl, slot_tex, NULL);
            u32 rings = 0, centred = 0;
            for (u32 o = 0; o < dl.nop; o++)
                for (u32 q = dl.op[o].first; q + 6 <= dl.op[o].first + dl.op[o].count; q += 6) {
                    f32 cu = 0.5F * (dl.v[q].uv[0] + dl.v[q + 2].uv[0]), cv = 0.5F * (dl.v[q].uv[1] + dl.v[q + 2].uv[1]);
                    if (fabsf(cu - 1.0F) > 0.01F) continue;   // (the flares are uv scale 1: centre 0.5)
                    rings++;
                    if (fabsf(cv) < 0.01F) centred++;
                }
            CHECK(rings > 0 && centred == rings, "FlashRing: %u of %u quads centred on the ring's centre", centred, rings);
            vfx_dl_free(&dl);
            s4ptcl_destroy(p);
        }
        Sm4shFxReplay *ness = sm4sh_fx_replay_open(fs, "fighter/ness/effect/ness/ness.010d0000.ptcl", NULL);
        const S4Eft *nb = ness ? sm4sh_fx_replay_bank(ness) : NULL;
        s32 bomb = nb ? s4eft_find(nb, "PtcNessPKFlashBomb") : -1;
        CHECK(bomb >= 0, "PK Flash's burst set");
        if (bomb >= 0) {
            u16 w = 0, h = 0;
            u8 *px = s4eft_tex_rgba(nb, (u32)bomb, 3, 0, 0, &w, &h, NULL);   // (emitter 3: BC4, sel x x x w, alpha source 0)
            u32 differ = 0;
            for (u32 i = 0; px && i < (u32)w * h; i++) differ += px[i * 4 + 3] != px[i * 4];
            CHECK(px && w == 128 && differ == 0 && px[3] < 64, "PK Flash's rays: alpha = red (%u differ, corner alpha %u)", differ, px ? px[3] : 0);
            free(px);
        }
        if (ness) sm4sh_fx_replay_close(ness);
    }
    u32 asked_stripe = 0;
    // stripes: a simple one (Link's spin attack's trail: a ribbon of each particle's positions) and a complex one (the KO blast's
    // lightning: the emitter's particles joined) draw finite, non-degenerate triangles
    {
        Sm4shFxReplay *link = sm4sh_fx_replay_open(fs, "fighter/link/effect/link/link.010d0000.ptcl", NULL);
        const S4Eft *lb = link ? sm4sh_fx_replay_bank(link) : NULL;
        s32 spin = lb ? s4eft_find(lb, "PtcLinkKaitengiriSword") : -1, dead = s4eft_find(cb, "PtcCommonHitDead");
        CHECK(spin >= 0 && dead >= 0, "the stripe sets exist");
        for (u32 pass = 0; pass < 2 && spin >= 0 && dead >= 0; pass++) {
            const S4Eft *b = pass ? cb : lb;
            u32 set = (u32)(pass ? dead : spin), best = 0;
            S4Ptcl *p = s4ptcl_create();
            Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
            u32 h = s4ptcl_spawn(p, b, set, &m, 5);
            for (u32 fr = 0; fr < 40; fr++) {
                m.m[3][0] = (f32)fr * 2.0F;   // the set moves, so a trail has something to follow
                s4ptcl_set_matrix(p, h, &m);
                s4ptcl_step(p);
                memset(&dl, 0, sizeof dl);
                s4ptcl_draw(p, 0, &view, &dl, count_tex, &asked_stripe);
                for (u32 v = 0; v < dl.nv; v++)
                    for (u32 c = 0; c < 3; c++) CHECK(isfinite(dl.v[v].pos[c]), "stripe vertex finite");
                if (dl.nv > best) best = dl.nv;
                vfx_dl_free(&dl);
            }
            CHECK(best >= 12, "%s: a ribbon of %u vertices at most", s4eft_set_name(b, set), best);
            s4ptcl_destroy(p);
        }
        if (link) sm4sh_fx_replay_close(link);
    }
    sm4sh_fx_replay_close(common);
    sm4sh_fx_replay_close(mario);
    free(cefc), free(mefc);
    if (s_fail) return 1;
    printf("sm4sh_fx_ptcl: ok (hit spark %u frames / %u particles, Fireball %u particles)\n", a.frames, a.peak, f.peak);
    return 0;
}
