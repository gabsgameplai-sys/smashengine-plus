// challenger.c — see challenger.h.
//
// The game's screen (sora_menu_challenger.rel muChallengerApproachTask; research/brawl/challenger.md): MenChallenger0000_TopN (a black
// plate with a round hole over a red one, the orange letters, the white line: text as textures, no font) and the fighter's own
// MenChallenger00NN_TopN (two quads of one mask: black, and a dark red copy behind it), each with an animation in (CHR0 / VIS0 / CLR0
// "__0", 60 frames, held on its last) and one out ("__1", 62 frames), seen by the character select's camera.
#include "challenger.h"

#include "au_own.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "au_game.h"
#include "brawl_audio.h"
#include "brawl_brres.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_model.h"
#include "brawl_sound.h"
#include "challenger_art.h"
#include "mesh.h"
#include "sevent.h"
#include "uidl.h"
#include "ui_render.h"
#include "uisndx.h"

// The fighter's model whose picture becomes Tabuu's (SEVENT_CHALLENGER_PAC): Ganondorf's, the largest of the
// fourteen that covers the disc's whole right side (32 x 39 units), so the wings run to its edge.
#define DONOR_MODEL "MenChallenger0007_TopN"
#define DONOR_TEX "GmSimpleChr20"
#define DONOR_W 400
#define DONOR_H 488
#define MASK_SCALE 2   // ours, over the game's 4-bit texture size
#define COMMON_MODEL "MenChallenger0000_TopN"

enum { M_COMMON_IN, M_COMMON_OUT, M_FIGHTER_IN, M_FIGHTER_OUT, M_COUNT };
static const struct { s32 child; BrawlMenuModel m; } kModels[M_COUNT] = {
    { 0, { COMMON_MODEL, COMMON_MODEL "__0", COMMON_MODEL "__0", COMMON_MODEL "__0", NULL, NULL } },
    { 0, { COMMON_MODEL, COMMON_MODEL "__1", COMMON_MODEL "__1", COMMON_MODEL "__1", NULL, NULL } },
    { 1, { DONOR_MODEL, DONOR_MODEL "__0", NULL, DONOR_MODEL "__0", NULL, NULL } },
    { 1, { DONOR_MODEL, DONOR_MODEL "__1", NULL, DONOR_MODEL "__1", NULL, NULL } },
};
// ref: brawl muChallengerApproachTask::process: playSE 0x1EEB as the first animation starts, 0x13 on the button
enum { S_SIREN, S_PRESS, S_COUNT };
static const char *const kSounds[S_COUNT] = { "snd_se_Dispay_challenger_siren", "SND_SE_SYSTEM_FIXED_L" };

typedef struct Load {
    ImportTask t;   // first (importer.h)
    bool ok;
    char err[256];
    BrawlStageModel sm[M_COUNT];
    bool have[M_COUNT];
    BrawlSceneCamera cam;
    s16 *pcm[S_COUNT];
    u32 frames[S_COUNT];
} Load;

static struct {
    enum { C_NONE, C_LOADING, C_READY, C_CANT } state;
    Load *d;
    MeshGpu *gpu[M_COUNT];
    AuPcm pcm[S_COUNT];
    u32 voice[S_COUNT];
    bool on[S_COUNT];   // its part of the clock was on last frame
} C;

static void load_free(Load *l)
{
    if (!l) return;
    for (s32 i = 0; i < M_COUNT; i++)
        if (l->have[i]) brawl_stage_model_free(&l->sm[i]);
    for (s32 i = 0; i < S_COUNT; i++) free(l->pcm[i]);
    free(l);
}

// The scene camera, from its own file (a BRRES outside any archive).
static bool camera_load(Load *l)
{
    u32 size = 0, ss = 0;
    u8 *p = brawl_fs_read(brawl_fs(), SEVENT_CHALLENGER_CAMERA, &size);
    BrawlBres b;
    const u8 *scn = p && brawl_bres_open(&b, p, size) ? brawl_bres_file(&b, "AnmScn(NW4R)", 0, NULL, &ss) : NULL;
    const bool ok = scn && brawl_scn_camera(&b, scn, 0, 0.0F, &l->cam) && l->cam.fovy > 0.0F && l->cam.zfar > l->cam.znear;
    free(p);
    return ok;
}

// The two sounds through the game's adapter, as the menus' sounds are extracted (uisndx.c). A missing one: no screen (load_run), straight to the match.
static void sounds_load(Load *l)
{
    AuMixer *mix = calloc(1, sizeof *mix);
    if (!mix) return;
    uisndx_prepare_mixer(mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    BrawlAudio *a = brawl_audio_create(mix, &st);
    for (s32 i = 0; a && i < S_COUNT; i++) {
        const AuGame g = brawl_audio_game(a);
        const s32 id = brawl_audio_find_sound(a, kSounds[i]);
        if (id < 0) continue;
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        ev.game = SM_GAME_BRAWL;
        ev.kind = BRAWL_EV_SFX;
        ev.nargs = BSFX_NARGS;
        ev.args[BSFX_ID] = (u32)id;
        ev.args[BSFX_KIND] = (u32)-1;
        l->pcm[i] = uisndx_render_event(mix, &g, &ev, (s32(*)(const void *))brawl_audio_active, &l->frames[i]);
    }
    if (a) brawl_audio_destroy(a);
    free(mix);
    for (s32 i = 0; i < S_COUNT; i++)
        if (!l->pcm[i]) l->ok = false, snprintf(l->err, sizeof l->err, "Brawl's sound %s isn't there or didn't decode", kSounds[i]);
}

static void load_run(ImportTask *t)
{
    Load *l = (Load *)t;
    if (!brawl_fs()) {
        snprintf(l->err, sizeof l->err, "Brawl's files aren't open");
        return;
    }
    if (!camera_load(l)) {
        snprintf(l->err, sizeof l->err, "%s: no scene camera", SEVENT_CHALLENGER_CAMERA);
        return;
    }
    RmImage mask;
    if (!challenger_silhouette(&kChallengerTabuu, DONOR_W * MASK_SCALE, DONOR_H * MASK_SCALE, &mask)) {
        snprintf(l->err, sizeof l->err, "%s: no silhouette", SEVENT_TABUU_TROPHY);
        return;
    }
    l->ok = true;
    for (s32 i = 0; i < M_COUNT && l->ok; i++) {
        l->have[i] = brawl_menu_scene_load(&l->sm[i], SEVENT_CHALLENGER_PAC, BRAWL_MENU_MODELDATA | kModels[i].child, &kModels[i].m, 1, -1, l->err, sizeof l->err);
        l->ok = l->have[i];
        if (l->ok && kModels[i].child && !brawl_stage_model_set_texture(&l->sm[i], DONOR_TEX, &mask)) {
            snprintf(l->err, sizeof l->err, "%s: no texture %s", SEVENT_CHALLENGER_PAC, DONOR_TEX);
            l->ok = false;
        }
    }
    rm_image_free(&mask);
    if (l->ok) sounds_load(l);
}

static void load_done(ImportTask *t)
{
    AU_OWN();   // (its sounds' PCM, which a playing voice reads)
    Load *l = (Load *)t;
    C.state = C_CANT;
    if (!l->ok) {
        SDL_Log("special event: its screen can't be shown: %s", l->err);
        load_free(l);
        return;
    }
    for (s32 i = 0; i < M_COUNT; i++) {
        C.gpu[i] = mesh_upload(&l->sm[i].rm);
        if (C.gpu[i]) brawl_stage_model_drop_rm(&l->sm[i]);
        else l->ok = false;
    }
    if (!l->ok) {
        SDL_Log("special event: its screen can't be shown: %s: upload failed", SEVENT_CHALLENGER_PAC);
        for (s32 i = 0; i < M_COUNT; i++)
            if (C.gpu[i]) mesh_destroy(C.gpu[i]), C.gpu[i] = NULL;
        load_free(l);
        return;
    }
    for (s32 i = 0; i < S_COUNT; i++) C.pcm[i] = (AuPcm){ l->pcm[i], l->frames[i], AU_RATE, 2, 0, 0 };
    C.d = l;
    C.state = C_READY;
    SDL_Log("special event: the screen is loaded (%s, sounds %.1f s and %.1f s)", SEVENT_CHALLENGER_PAC, (double)l->frames[S_SIREN] / AU_RATE,
            (double)l->frames[S_PRESS] / AU_RATE);
}

static void load_drop(ImportTask *t)   // (dropped before it ran: asked for again while the event is still wanted)
{
    free(t);
    C.state = C_NONE;
}

static bool wanted(const FSession *s)
{
    return s && s->st.party.event == SEVENT_TABUU && (s->st.phase == SESSION_STAGE || s->st.phase == SESSION_EVENT);
}

void challenger_frame(Importer *imp, const FSession *s)
{
    if (!wanted(s)) {
        if (C.state == C_CANT && (!s || !s->st.party.event)) C.state = C_NONE;   // (the next event tries again: the files may be back)
        return;
    }
    static const u64 kKey = 0x5345564E54414255ull;
    if (C.state == C_LOADING) {
        if (imp) importer_touch(imp, kKey, 0, true);
        return;
    }
    if (C.state != C_NONE) return;
    Load *l = calloc(1, sizeof *l);
    if (!l) return;
    l->t.run = load_run, l->t.done = load_done, l->t.drop = load_drop;
    l->t.key = kKey, l->t.domain = SM_GAME_BRAWL;
    C.state = C_LOADING;
    if (!imp) {   // (the tools: on the spot)
        load_run(&l->t);
        load_done(&l->t);
    } else if (!importer_submit(imp, &l->t, 0, true)) {
        free(l);
        C.state = C_NONE;
    }
}

bool challenger_ready(Importer *imp, const FSession *s)
{
    challenger_frame(imp, s);
    return C.state == C_READY || C.state == C_CANT || (s && s->st.party.event != SEVENT_TABUU);
}

bool challenger_cant(void) { return C.state == C_CANT; }

void challenger_draw(const FSession *s, u32 w, u32 h)
{
    if (!w || !h) return;
    ui_render_draw(&s->dl, w, h);   // (sevent_step's black)
    const SeventClock k = sevent_clock(&s->st);
    if (C.state != C_READY || !k.on || k.in < 0) return;
    // The game's picture, 4:3 or 16:9 wide at the same height: nothing but black lies past either, so the viewport shows the height it has
    // and whatever width that gives, down to the 4:3 one.
    const BrawlSceneCamera *c = &C.d->cam;
    const f32 a = (f32)w / (f32)h, screen = 4.0F / 3.0F;
    const f32 t = tanf(c->fovy * 0.5F * 3.14159265F / 180.0F), ty = a < screen ? t * screen / a : t;
    f32 proj[16], view[16];
    mesh_mat_perspective(proj, 2.0F * atanf(ty) * 180.0F / 3.14159265F, (c->aspect > 0.0F ? c->aspect : screen) * a / screen, c->znear, c->zfar);
    mesh_mat_lookat(view, c->pos, c->target, (Vec3){ 0.0F, 1.0F, 0.0F });
    MeshView v;
    memset(&v, 0, sizeof v);
    mesh_mat_mul(v.view_proj, proj, view);
    memcpy(v.view, view, sizeof v.view);
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;   // (unlit materials)
    v.nlights = 1;
    v.lights[0].pos = (Vec3){ 0.0F, 0.0F, 1.0F };
    v.light_dir = (Vec3){ 0.0F, 0.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(0, 0, (s32)w, (s32)h, true);
    for (s32 m = 0; m < 2; m++) {   // the shared model, then the fighter's over it
        const s32 i = m * 2 + (k.out >= 0 ? 1 : 0);
        const BrawlStageFrame *f = brawl_stage_eval(&C.d->sm[i], (f32)(k.out >= 0 ? k.out : k.in));
        if (!f) continue;
        for (u32 j = 0; j < f->nmat; j++) mesh_set_part_material(C.gpu[i], f->mat_part[j], &f->mat[j]);
        mesh_draw(C.gpu[i], f->all, f->nall, f->pal, f->npal, &v);
    }
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

void challenger_audio(AuMixer *mix, const FSession *s)
{
    AU_OWN();
    if (C.state != C_READY || !mix) return;
    const SeventClock k = s ? sevent_clock(&s->st) : (SeventClock){ 0 };
    const bool ev = k.on && s->st.party.event == SEVENT_TABUU;
    // the scene may end a few ticks after the press's sound: it is let ring out; the siren is cut where the game cuts it
    const bool want[S_COUNT] = { ev && k.siren, ev && k.pressed };
    for (s32 i = 0; i < S_COUNT; i++) {
        if (want[i] && !C.on[i] && C.pcm[i].data) {
            const AuVoiceDesc d = { &C.pcm[i], 1.0F, 0.5F, 1.0F, AU_BUS_SFX, 255, -1, 0.0F, 0, 0, 0, 1 };   // (keep: the frontend's own clip)
            C.voice[i] = au_voice_start(mix, &d);
        } else if (!want[i] && C.on[i] && (i == S_SIREN || ev)) {
            au_voice_release(mix, C.voice[i], i == S_SIREN && k.out >= 0 ? AU_RATE / 60 : AU_CANCEL_FRAMES);
            C.voice[i] = 0;
        }
        C.on[i] = want[i];
    }
}

void challenger_shutdown(void)
{
    AU_OWN();
    for (s32 i = 0; i < M_COUNT; i++)
        if (C.gpu[i]) mesh_destroy(C.gpu[i]);
    load_free(C.d);
    memset(&C, 0, sizeof C);
}
