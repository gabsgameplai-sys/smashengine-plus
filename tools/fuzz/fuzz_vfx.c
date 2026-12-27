// fuzz_vfx.c — the match's visual effects run headless beside the fuzzer's match (fuzz_vfx.h).
//
// The same adapters the app builds (engine/frontend/app/effects.c build_match): each game's own effects (SSB64, Melee,
// Brawl, Ultimate) and the house effects for the rest, fed the sim's cosmetic events as the session's presentation
// hooks feed them, stepped and drawn every few ticks into a draw list with a fixed camera. The GPU is a stand-in that
// hands out handles and uploads nothing, so every adapter draws what it would draw on screen.
#include "fuzz_vfx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_vfx.h"
#include "melee_game.h"
#include "melee_vfx.h"
#undef ATTR
#include "ssb64_rom.h"
#include "ssb64_vfx.h"
#undef ATTR
#include "au_mix.h"
#include "ult_audio.h"
#include "ult_audit.h"
#include "ult_fighters.h"
#include "ult_sound.h"
#include "ult_vfx.h"
#include "vfx_house.h"

struct FuzzVfx {
    Vfx vfx;
    VfxGpu gpu;
    UltVfx *ult;
    BrawlVfx *brawl;
    VfxHouse *house;
    VfxView view;
    bool on;                    // events reach the adapters (off during the fuzzer's probes)
    u64 tick;
    // the missing-request audit (ult_audit.h): Ultimate's sound labels resolved through the game's own audio adapter (nothing plays)
    AuMixer mix;
    UltAudio *ult_audio;
};

// A played label: realised when a bank has it (a sequence: when one of its choices names a sound), else unresolved (sndaudit.c's test).
static void audit_sound(FuzzVfx *f, const SimEvent *ev)
{
    const World *w = f->vfx.world;
    if (!w || ev->entity < 0 || ev->entity >= w->nentities) return;
    u64 h = (u64)(ev->args[USE_LABEL_HI] & 0xFF) << 32 | ev->args[USE_LABEL];
    bool is_seq = false, ok = false;
    u64 l = ult_audio_seq_pick(f->ult_audio, h, 0, &is_seq);
    if (is_seq) {
        for (u32 r = 0; r < 64 && !ok; r++) {
            u64 c = ult_audio_seq_pick(f->ult_audio, h, r * 0x9E3779B9u, NULL);
            ok = c && ult_audio_label_for(f->ult_audio, c, -1, 0, NULL, NULL) != NULL;
        }
    } else {
        ok = ult_audio_label_for(f->ult_audio, l, -1, 0, NULL, NULL) != NULL;
    }
    const char *who;
    u64 ctx;
    ult_audit_who(w, &w->entities[ev->entity], false, &who, &ctx);
    const u32 fl = ev->args[USE_FLAGS];
    ult_audit_note(UA_SOUND, ok ? UA_REALISED : UA_UNRESOLVED, who, ctx, "", h, fl & USE_F_GAME ? "audio:game" : fl & USE_F_STATUS ? "audio:status" : "audio");
}

// --- a GPU that keeps nothing --------------------------------------------------------------------------------
static u32 s_tex;
static u32 g_tex_create(void *u, const u8 *rgba, u16 w, u16 h, bool mips) { (void)u, (void)rgba, (void)w, (void)h, (void)mips; return ++s_tex; }
static void g_tex_destroy(void *u, u32 t) { (void)u, (void)t; }
static char s_model;
static void *g_model_create(void *u, const RmModel *rm) { (void)u, (void)rm; return &s_model; }
static void g_model_destroy(void *u, void *m) { (void)u, (void)m; }

// --- the session's presentation hooks, as effects.c installs them ---------------------------------------------
static void on_event(void *u, const SimEvent *ev)
{
    FuzzVfx *f = u;
    if (f->on) vfx_event(&f->vfx, ev);
    if (f->on && f->ult_audio && g_ult_audit && ev->game == SM_GAME_ULTIMATE && ev->kind == ULT_EV_SE) audit_sound(f, ev);
}

// A camera looking at the stage's centre from the front (GL matrices, column-major).
static void make_view(FuzzVfx *f, f32 cx, f32 cy, f32 dist)
{
    f32 view[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -cx, -cy, -dist, 1 };
    const f32 n = dist * 0.01F, fr = dist * 20.0F, t = 0.2679F;   // tan(15 deg): a 30-degree field of view
    const f32 a = 16.0F / 9.0F;
    f32 proj[16] = { 1.0F / (t * a), 0, 0, 0, 0, 1.0F / t, 0, 0, 0, 0, -(fr + n) / (fr - n), -1, 0, 0, -2.0F * fr * n / (fr - n), 0 };
    vfx_view_from_gl(&f->view, view, proj, 1280, 720);
}

FuzzVfx *fuzz_vfx_create(Sim *s, const s32 *games, const s32 *kinds_all, s32 nall, f32 cx, f32 cy, f32 dist)
{
    FuzzVfx *f = calloc(1, sizeof *f);
    vfx_init(&f->vfx);
    f->gpu = (VfxGpu){ f, g_tex_create, g_tex_destroy, g_model_create, g_model_destroy, NULL, NULL };
    u32 house = 0;
    // each game of the match's fighters, with its fighters' kinds (a mixed match builds several, as effects.c does)
    for (s32 gi = 0; gi < nall; gi++) {
        GameId game = (GameId)games[gi];
        bool seen = false;
        for (s32 j = 0; j < gi; j++) seen |= games[j] == games[gi];
        if (seen) continue;
        s32 kinds[8], n = 0;
        for (s32 j = 0; j < nall && n < 8; j++)
            if (games[j] == games[gi]) kinds[n++] = kinds_all[j];
    switch (game) {
    case SM_GAME_SSB64: {
        Ssb64VfxSetup st;
        memset(&st, 0, sizeof st);
        for (s32 i = 0; i < 8; i++) st.fighter_kinds[i] = i < n ? kinds[i] : -1;
        st.nfighters = n;
        st.gkind = -1;   // (no stage effects: they would stand still far from the fighters by design)
        Ssb64Vfx *m = ssb64_rom_source() ? ssb64_vfx_create(&st, &f->gpu) : NULL;
        if (m) {
            VfxGame g = ssb64_vfx_game(m);
            vfx_set_game(&f->vfx, SM_GAME_SSB64, &g);
        }
        house |= 1u << SM_GAME_SSB64;
        break;
    }
    case SM_GAME_MELEE: {
        MeleeVfxSetup st;
        memset(&st, 0, sizeof st);
        for (s32 i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
        for (s32 i = 0; i < n && st.nfighters < 8; i++) {
            st.fighter_kinds[st.nfighters++] = kinds[i];
            // the players' other bodies bring their banks (effects.c build_match)
            if (kinds[i] == 10 && st.nfighters < 8) st.fighter_kinds[st.nfighters++] = 11;
            else if ((kinds[i] == 19 || kinds[i] == 7) && st.nfighters < 8) st.fighter_kinds[st.nfighters++] = kinds[i] == 19 ? 7 : 19;
        }
        MeleeVfx *m = melee_is_open() ? melee_vfx_create(&st, &f->gpu) : NULL;
        if (m) {
            VfxGame g = melee_vfx_game(m);
            vfx_set_game(&f->vfx, SM_GAME_MELEE, &g);
        }
        break;
    }
    case SM_GAME_BRAWL: {
        BrawlVfxSetup st;
        memset(&st, 0, sizeof st);
        for (s32 i = 0; i < n && i < 8; i++) st.fighter_kinds[st.nfighters++] = kinds[i];
        BrawlVfx *m = brawl_vfx_create(&st, &f->gpu);
        f->brawl = m;
        if (m) {
            VfxGame g = brawl_vfx_game(m);
            vfx_set_game(&f->vfx, SM_GAME_BRAWL, &g);
        }
        house |= 1u << SM_GAME_BRAWL;
        break;
    }
    case SM_GAME_ULTIMATE: {
        UltVfxSetup st;
        memset(&st, 0, sizeof st);
        for (s32 i = 0; i < n && i < 8; i++)
            if (kinds[i] >= 0 && kinds[i] < ULT_NKINDS) st.fighters[st.nfighters++] = kUltKindNames[kinds[i]];
        f->ult = ult_vfx_create(&st, &f->gpu);
        if (g_ult_audit && !f->ult_audio) {   // (the audit's sound check: the adapter loads the fighters' banks; it is never rendered)
            AuSetup as;
            memset(&as, 0, sizeof as);
            as.stage = -1;
            for (s32 i = 0; i < n && i < AU_SETUP_FIGHTERS; i++) as.fighter_kinds[as.nfighters++] = kinds[i];
            au_mix_init(&f->mix);
            f->ult_audio = ult_audio_create(&f->mix, &as);
        }
        if (f->ult) {
            VfxGame g = ult_vfx_game(f->ult);
            vfx_set_game(&f->vfx, SM_GAME_ULTIMATE, &g);
        }
        house |= 1u << SM_GAME_ULTIMATE;
        break;
    }
    default: house |= 1u << game; break;
    }
    }
    if (house) {
        VfxHouseSetup hs;
        memset(&hs, 0, sizeof hs);
        hs.games = house;
        if (f->vfx.game[SM_GAME_SSB64].self) hs.own[SM_GAME_SSB64] = ssb64_vfx_house_covered();
        if (f->vfx.game[SM_GAME_BRAWL].self) hs.own[SM_GAME_BRAWL] |= VFXH_OWN(VFXH_EV_HIT) | VFXH_OWN_BUBBLE;
        if (f->ult) ult_vfx_house_setup(&hs);
        f->house = vfx_house_create(&hs, &f->gpu);
        if (f->house) {
            VfxGame g = vfx_house_game(f->house);
            vfx_set_game(&f->vfx, VFX_HOUSE_GAME, &g);
        }
    }
    vfx_bind_world(&f->vfx, &s->world);
    s->events = (SimEventSink){ on_event, f };
    f->on = true;
    make_view(f, cx, cy, dist);
    return f;
}

void fuzz_vfx_free(FuzzVfx *f, Sim *s)
{
    if (!f) return;
    if (s && s->events.user == f) memset(&s->events, 0, sizeof s->events);
    if (f->ult_audio) ult_audio_destroy(f->ult_audio);
    vfx_free(&f->vfx);
    free(f);
}

void fuzz_vfx_enable(FuzzVfx *f, bool on)
{
    if (f) f->on = on;
}

void fuzz_vfx_step_begin(FuzzVfx *f, u64 tick)
{
    if (f) vfx_step_begin(&f->vfx, tick);
}

void fuzz_vfx_step_end(FuzzVfx *f, const World *w, u64 tick)
{
    if (!f) return;
    if (f->house) vfx_house_derive(f->house, &f->vfx, w, tick);
    if (f->ult) ult_vfx_derive(f->ult, &f->vfx, w, tick);
    vfx_step_end(&f->vfx, tick);
    vfx_frame(&f->vfx, tick + 1, tick + 1, w);
    f->tick = tick;
}

const VfxDrawList *fuzz_vfx_draw(FuzzVfx *f, const World *w)
{
    return f ? vfx_draw(&f->vfx, w, &f->view) : NULL;
}

u32 fuzz_vfx_live(const FuzzVfx *f)
{
    return f ? vfx_stats(&f->vfx).live : 0;
}

// --- the instances (Brawl's trace rows, Ultimate's instance table) -------------------------------------------
typedef struct InstSink { FuzzFxInst *out; u32 n, max; } InstSink;
static char s_names[256][48];

static void put_inst(InstSink *k, const char *name, s32 ent, u32 age, bool follow)
{
    if (k->n >= k->max) return;
    u32 i = k->n++;
    snprintf(s_names[i & 255], sizeof s_names[0], "%s", name);
    k->out[i] = (FuzzFxInst){ s_names[i & 255], ent, age, follow };
}

static void brawl_row(void *user, const BrawlVfxTraceRow *r)
{
    if (strcmp(r->what, "alive")) return;
    char nm[32];
    snprintf(nm, sizeof nm, "gid %u", r->gid);
    put_inst(user, nm, r->ent, r->age, r->follow);
}

static void ult_row(void *user, const char *name, s32 ent, u32 age, u32 end, bool follow)
{
    (void)end;
    put_inst(user, name, ent, age, follow);
}

u32 fuzz_vfx_instances(FuzzVfx *f, FuzzFxInst *out, u32 max)
{
    InstSink k = { out, 0, max < 256 ? max : 256 };
    if (!f) return 0;
    if (f->brawl) {
        brawl_vfx_set_trace(f->brawl, brawl_row, &k);
        brawl_vfx_trace_live(f->brawl);
        brawl_vfx_set_trace(f->brawl, NULL, NULL);
    }
    if (f->ult) ult_vfx_each_live(f->ult, ult_row, &k);
    return k.n;
}
