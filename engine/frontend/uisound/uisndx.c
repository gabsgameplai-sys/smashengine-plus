// uisndx.c — see uisndx.h.
#include "uisndx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "au_game.h"
#include "au_wav.h"
#include "brawl_audio.h"
#include "brawl_sound.h"
#include "manifest.h"
#include "melee_audio.h"
#include "melee_sound.h"
#include "sm4sh_audio.h"
#include "sm4sh_sound.h"
#include "sm_cache.h"
#include "ssb64_audio.h"
#include "ssb64_sound.h"
#include "uisnd.h"
#include "ult_audio.h"

// --- the catalogue ---------------------------------------------------------------------------------------
// Per game and action, the game's own menu sounds, most likely first. A game that plays nothing for an action
// (SSB64's and Melee's character select on hover) lists nothing there.

#define C(g, a, n, s, w, r) { MGAME_##g, UISND_##a, n, s, w, r }
#define ULT_COMMON "sound/bank/common/se_common"
#define S4_JOUCYU "sound/se/snd_se_joucyu.nus3bank"
#define S4_DISPLAY "sound/se/snd_se_Display.nus3bank"
const UiSndClipDef kUiSndCatalog[] = {
    // SSB64: FGM ids (gm/gmsound.h, US); claims ssb64.ui.*
    C(SSB64, CSS_SELECT, "fgm_121", "", "puck placed (MarioDash), with the narrator's name", "ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSAnnounceFighter"),
    C(SSB64, CSS_SELECT, "fgm_127", "", "puck picked up (SamusDash)", "ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSSetCursorGrab"),
    C(SSB64, CSS_COSTUME, "fgm_164", "", "costume change (MenuScroll2)", "ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSUpdateCostume"),
    C(SSB64, CONFIRM, "fgm_618", "", "START on the ready screen (PublicCheer)", "ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSFuncRun"),
    C(SSB64, CONFIRM, "fgm_157", "", "HMN/CPU switch (TitlePressStart)", "ssb64 src/mn/mnplayers/mnplayersvs.c"),
    C(SSB64, STAGE_MOVE, "fgm_164", "", "stage cursor (MenuScroll2)", "ssb64 src/mn/mnmaps.c:mnMapsFuncRun"),
    C(SSB64, STAGE_SELECT, "fgm_159", "", "stage picked (StageSelect)", "ssb64 src/mn/mnmaps.c:mnMapsFuncRun"),
    C(SSB64, FORWARD, "fgm_158", "", "menu select (MenuSelect)", "ssb64 src/mn/mnmodeselect.c:mnModeSelectFuncRun"),
    C(SSB64, BACK, "fgm_164", "", "the CSS's on-screen Back (B itself is silent in every menu)", "ssb64 src/mn/mnplayers/mnplayersvs.c"),
    C(SSB64, BACK, "fgm_165", "", "denied (MenuDenied)", "ssb64 src/mn/mnplayers/mnplayersvs.c"),
    C(SSB64, CURSOR, "fgm_164", "", "vertical menu move (MenuScroll2)", "ssb64 src/mn/mnvsmode/mnvsoptions.c"),
    C(SSB64, CURSOR, "fgm_163", "", "value change left/right (MenuScroll1)", "ssb64 src/mn/mnvsmode/mnvsoptions.c"),
    C(SSB64, PAUSE, "fgm_278", "", "the match paused (GamePause; resuming is silent)", "ssb64 src/if/ifcommon.c:ifCommonBattlePauseInitInterface"),
    // Melee: sound ids (lbAudioAx_80024030's table lbl_803BC918, main.ssm); claims melee.ui.*
    C(MELEE, CSS_SELECT, "sfx_184", "", "coin dropped (with the narrator's name)", "melee src/melee/mn/mncharsel.c:mnCharSel_CursorThink"),
    C(MELEE, CSS_SELECT, "sfx_183", "", "coin picked up", "melee src/melee/mn/mncharsel.c"),
    C(MELEE, CSS_COSTUME, "sfx_174", "", "costume change (sfxMove)", "melee src/melee/mn/mncharsel.c:mnCharSel_CostumeChange"),
    C(MELEE, CONFIRM, "sfx_173", "", "START on the ready screen (sfxForward)", "melee src/melee/mn/mncharsel.c:mnCharSel_Scene_OnFrame"),
    C(MELEE, CONFIRM, "sfx_327", "", "the 4-player VS screen's START, with sfxForward (a crowd? unheard)", "melee src/melee/mn/mncharsel.c (lbAudioAx_8002411C(0x147))"),
    C(MELEE, STAGE_MOVE, "sfx_174", "", "stage cursor (sfxMove)", "melee src/melee/mn/mnstagesel.c:fn_80259D84"),
    C(MELEE, STAGE_SELECT, "sfx_173", "", "stage picked (sfxForward)", "melee src/melee/mn/mnstagesel.c:mnStageSel_80259C28"),
    C(MELEE, FORWARD, "sfx_173", "", "menu forward (sfxForward)", "melee src/melee/mn/inlines.h:sfxForward"),
    C(MELEE, BACK, "sfx_172", "", "menu back (sfxBack)", "melee src/melee/mn/inlines.h:sfxBack"),
    C(MELEE, BACK, "sfx_175", "", "denied", "melee src/melee/mn/mncharsel.c"),
    C(MELEE, CURSOR, "sfx_174", "", "menu move (sfxMove)", "melee src/melee/mn/inlines.h:sfxMove"),
    C(MELEE, PAUSE, "sfx_177", "", "the match paused (lbAudioAx_80024030(5): id 0xB1; resuming is silent)", "melee src/melee/gm/gmvs.c:gm_DoPauseChecksAndRoutine"),
    // Brawl: RSAR sound names; claims brawl.ui.*
    C(BRAWL, CSS_HOVER, "snd_se_system_cursor", "", "the held coin onto another fighter", "brawl sora_menu_sel_char moveCoin (0x80689784); brawl.ui.css-hover"),
    C(BRAWL, CSS_SELECT, "snd_se_system_Plate_Off", "", "coin placed (with the narrator's name)", "brawl buttonProcInFaceArea (0x8068ae54); brawl.ui.css-select"),
    C(BRAWL, CSS_SELECT, "snd_se_system_Plate_Catch", "", "coin picked up again", "brawl 0x8068aef8; brawl.ui.css-select"),
    C(BRAWL, CSS_COSTUME, "snd_se_system_cursor", "", "colour change", "brawl buttonProc (0x80689db4, after incCharColorNo); brawl.ui.css-select"),
    C(BRAWL, CSS_READY, "snd_se_select_r2f", "", "the Ready to Fight banner appears", "brawl readyProc (0x8068d1a4); brawl.ui.css-confirm"),
    C(BRAWL, CONFIRM, "snd_se_system_fixed", "", "the banner pressed (with the crowd)", "brawl readyProc (0x8068d27c); brawl.ui.css-confirm"),
    C(BRAWL, CONFIRM, "snd_se_audience_suddendeath", "", "the crowd's cheer after the banner and the stage pick", "brawl readyProc (0x8068d298); brawl.ui.css-confirm"),
    C(BRAWL, STAGE_MOVE, "snd_se_system_cursor", "", "the pointed stage changes", "brawl pointPointer (0x806b655c); brawl.ui.stage-move"),
    C(BRAWL, STAGE_MOVE, "snd_se_system_Page_Change", "", "page flip", "brawl.ui.stage-move"),
    C(BRAWL, STAGE_SELECT, "SND_SE_SYSTEM_FIXED_L", "", "stage picked", "brawl sora_menu_sel_stage buttonProc (0x806b5d04); brawl.ui.stage-select"),
    C(BRAWL, STAGE_SELECT, "snd_se_system_fixed", "", "stage picked (some paths)", "brawl.ui.stage-select"),
    C(BRAWL, FORWARD, "snd_se_system_fixed", "", "decide", "brawl muProcVs::proc (0x81179284); brawl.ui.menu-nav"),
    C(BRAWL, FORWARD, "SND_SE_SYSTEM_FIXED_L", "", "decide into a new scene", "brawl.ui.menu-nav"),
    C(BRAWL, FORWARD, "snd_se_system_2P_into", "", "a player joins the character select", "brawl.ui.css-select"),
    C(BRAWL, BACK, "snd_se_system_cancel", "", "cancel (also leaving the select screens)", "brawl 0x80689048; brawl.ui.menu-nav"),
    C(BRAWL, CURSOR, "snd_se_system_cursor", "", "list cursor", "brawl.ui.menu-nav"),
    C(BRAWL, CURSOR, "SND_SE_SYSTEM_CURSOR_L", "", "the main menu's big panels", "brawl playSE_CursorMove (0x81178e18); brawl.ui.menu-nav"),
    C(BRAWL, CURSOR, "snd_se_system_Counter", "", "a rule's +/-", "brawl.ui.css-select"),
    C(BRAWL, PAUSE, "snd_se_system_Pause", "", "the match paused (by its name; the caller not read)", "brawl.pause.sound"),
    // Smash 4: snd_se_menu / snd_se_system entries; claims sm4sh.ui.*
    C(SM4SH, CSS_HOVER, "snd_se_system_cursor", S4_JOUCYU, "the cursor (Brawl's hover; unread in Smash 4)", "sm4sh.ui.menu-nav"),
    C(SM4SH, CSS_SELECT, "snd_se_system_Plate_Off", S4_JOUCYU, "token placed (with the narrator's name)", "sm4sh cross_f.rpx 0x0204c9bc; sm4sh.ui.css-select"),
    C(SM4SH, CSS_SELECT, "snd_se_system_Plate_Catch", S4_JOUCYU, "token picked up", "sm4sh cross_f.rpx 0x0205281c; sm4sh.ui.css-select"),
    C(SM4SH, CSS_COSTUME, "snd_se_system_cursor", S4_JOUCYU, "the cursor (unread: Brawl's colour change)", "sm4sh.ui.menu-nav"),
    C(SM4SH, CONFIRM, "snd_se_system_fixed", S4_JOUCYU, "Ready to Fight pressed (with the crowd)", "sm4sh cross_f.rpx 0x02051a94; sm4sh.ui.css-confirm"),
    C(SM4SH, CONFIRM, "snd_se_audience_suddendeath", S4_JOUCYU, "the crowd's cheer", "sm4sh cross_f.rpx 0x02051ab0; sm4sh.ui.css-confirm"),
    C(SM4SH, CSS_READY, "snd_se_select_r2f", S4_DISPLAY, "the Ready to Fight banner", "sm4sh cross_f.rpx 0x028ae980; sm4sh.ui.css-confirm"),
    C(SM4SH, STAGE_MOVE, "snd_se_system_cursor", S4_JOUCYU, "the cursor", "sm4sh.ui.stage-select"),
    C(SM4SH, STAGE_MOVE, "snd_se_system_Page_Change", S4_JOUCYU, "page change", "sm4sh.ui.stage-select"),
    C(SM4SH, STAGE_SELECT, "snd_se_system_fixed", S4_JOUCYU, "stage picked (with the crowd)", "sm4sh cross_f.rpx 0x02246184; sm4sh.ui.stage-select"),
    C(SM4SH, STAGE_SELECT, "SND_SE_SYSTEM_FIXED_L", S4_JOUCYU, "decide (large; rare)", "sm4sh.ui.menu-nav"),
    C(SM4SH, FORWARD, "snd_se_system_fixed", S4_JOUCYU, "decide", "sm4sh.ui.menu-nav"),
    C(SM4SH, BACK, "snd_se_system_cancel", S4_JOUCYU, "cancel", "sm4sh.ui.menu-nav"),
    C(SM4SH, CURSOR, "snd_se_system_cursor", S4_JOUCYU, "the cursor", "sm4sh.ui.menu-nav"),
    C(SM4SH, CURSOR, "snd_se_system_cursor_slide", S4_JOUCYU, "a slider's cursor", "sm4sh.ui.menu-nav"),
    C(SM4SH, PAUSE, "snd_se_system_Pause", S4_JOUCYU, "the match paused (by its name; the caller not read)", "sm4sh.pause.sound"),
    // Ultimate: se_common's se_system_* entries (by their names only); claims ult.ui.*
    C(ULTIMATE, CSS_HOVER, "se_system_cursor", ULT_COMMON, "the cursor (a guess: no hover entry by name)", "ult.ui.css"),
    C(ULTIMATE, CSS_SELECT, "se_system_fixed", ULT_COMMON, "decide (with the narrator's name)", "ult.ui.css"),
    C(ULTIMATE, CSS_SELECT, "se_system_plate_catch", ULT_COMMON, "the player plate taken", "ult.ui.css"),
    C(ULTIMATE, CSS_SELECT, "se_system_plate_off", ULT_COMMON, "the player plate let go", "ult.ui.css"),
    C(ULTIMATE, CSS_COSTUME, "se_system_pallet_cursor", ULT_COMMON, "palette cursor", "ult.ui.css"),
    C(ULTIMATE, CSS_COSTUME, "se_system_switch", ULT_COMMON, "switch", "ult.ui.css"),
    C(ULTIMATE, CONFIRM, "se_system_r2f_fixed", ULT_COMMON, "Ready to Fight pressed", "ult.ui.ready-to-fight"),
    C(ULTIMATE, CSS_READY, "se_system_r2f", ULT_COMMON, "Ready to Fight banner", "ult.ui.ready-to-fight"),
    C(ULTIMATE, STAGE_MOVE, "se_system_cursor", ULT_COMMON, "the cursor", "ult.ui.cursor"),
    C(ULTIMATE, STAGE_MOVE, "se_system_page_change", ULT_COMMON, "page change", "ult.ui.cursor"),
    C(ULTIMATE, STAGE_SELECT, "se_system_fixed_m", ULT_COMMON, "decide (medium)", "ult.ui.forward-back"),
    C(ULTIMATE, STAGE_SELECT, "se_system_fixed_l", ULT_COMMON, "decide (large)", "ult.ui.forward-back"),
    C(ULTIMATE, STAGE_SELECT, "se_system_fixed_s", ULT_COMMON, "decide (small)", "ult.ui.forward-back"),
    C(ULTIMATE, FORWARD, "se_system_fixed", ULT_COMMON, "decide", "ult.ui.forward-back"),
    C(ULTIMATE, BACK, "se_system_cancel", ULT_COMMON, "cancel", "ult.ui.forward-back"),
    C(ULTIMATE, CURSOR, "se_system_cursor", ULT_COMMON, "the cursor", "ult.ui.cursor"),
    C(ULTIMATE, CURSOR, "se_system_cursor_l", ULT_COMMON, "the cursor (large)", "ult.ui.cursor"),
    C(ULTIMATE, PAUSE, "se_system_pause", ULT_COMMON, "the match paused (by its name; the caller not read)", "ult.pause.sound"),
};
#undef C
const u32 kUiSndCatalogCount = SM_ARRAY_COUNT(kUiSndCatalog);

const UiSndClipDef *uisndx_find(s32 game, const char *name)
{
    for (u32 i = 0; i < kUiSndCatalogCount; i++)
        if (kUiSndCatalog[i].game == game && !strcmp(kUiSndCatalog[i].name, name)) return &kUiSndCatalog[i];
    return NULL;
}

// --- rendering through an adapter ------------------------------------------------------------------------

#define RENDER_MAX (AU_RATE * 6)
#define CHUNK 512
#define LOOPED (RENDER_MAX - CHUNK)   // a render that never ended: the sound loops

void uisndx_prepare_mixer(AuMixer *m)
{
    au_mix_init(m);
    m->master = 1.0F;
    for (u32 b = 0; b < AU_BUS_COUNT; b++) m->bus_vol[b] = 1.0F;
    m->music_mute = true;
    f32 tmp[2 * 2048];
    au_mix_render(m, tmp, 2048);   // (the start-up fade out of the way)
}

static bool voices_active(const AuMixer *m)
{
    for (u32 i = 0; i < AU_MAX_VOICES; i++)
        if (m->v[i].active) return true;
    return false;
}

s16 *uisndx_render_event(AuMixer *m, const AuGame *g, const SimEvent *ev, s32 (*busy)(const void *self), u32 *frames)
{
    *frames = 0;
    if (!g->want || !g->want(g->self, ev)) return NULL;
    static u64 tick = 1000;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = 1;
    fi.tick = tick += 1000;   // (each its own key: the adapters remember causes)
    fi.ev = *ev;
    g->spawn((void *)g->self, &fi);
    if (g->final) g->final(g->self, &fi);
    f32 *buf = malloc(sizeof(f32) * 2 * RENDER_MAX);
    if (!buf) return NULL;
    u32 n = 0, last_loud = 0, quiet_since = 0;
    while (n < RENDER_MAX) {
        // (the last chunk is cut to the buffer: RENDER_MAX isn't a multiple of CHUNK, and a sound that never ends, a loop,
        // ran 256 frames past it, a heap overflow the next malloc tripped on)
        const u32 c = RENDER_MAX - n < CHUNK ? RENDER_MAX - n : CHUNK;
        au_mix_render(m, buf + 2 * n, c);
        for (u32 i = 0; i < c; i++)
            if (fabsf(buf[2 * (n + i)]) > 1e-4F || fabsf(buf[2 * (n + i) + 1]) > 1e-4F) last_loud = n + i + 1;
        n += c;
        if (!voices_active(m) && !(busy && busy(g->self) > 0)) {
            if (!quiet_since) quiet_since = n;
            if (n - quiet_since >= AU_RATE / 4) break;   // (a script may start its next sample a little later)
        } else {
            quiet_since = 0;
        }
    }
    if (g->cancel) g->cancel(g->self, &fi);   // whatever still runs (a loop) stops, as a cancel does
    f32 flush[2 * 4096];
    au_mix_render(m, flush, 4096);
    au_voice_kill_all(m);
    s16 *pcm = NULL;
    if (last_loud) {
        u32 keep = last_loud + AU_RATE / 50 < n ? last_loud + AU_RATE / 50 : n;
        pcm = malloc(sizeof(s16) * 2 * keep);
        for (u32 i = 0; pcm && i < 2 * keep; i++) {
            f32 v = buf[i] * 32767.0F;
            pcm[i] = (s16)(v > 32767.0F ? 32767.0F : v < -32768.0F ? -32768.0F : v);
        }
        *frames = pcm ? keep : 0;
    }
    free(buf);
    return pcm;
}

// --- writing ---------------------------------------------------------------------------------------------

typedef struct Writer {
    s32 game;
    const char *dir;   // <root>/<game>/sysaudio
    FILE *index, *log;
    u32 written;
    const char *src;   // the bank or folder being exported (export_fn's filter)
    const char *only;  // a name export_fn takes alone (Brawl's prefix export), NULL any
    f32 gain;          // a raw export's level: what the game's adapter plays its sounds at (1: as the data has it)
} Writer;

static f32 peak_s16(const s16 *p, size_t n)
{
    s32 m = 0;
    for (size_t i = 0; i < n; i++) {
        s32 v = p[i] < 0 ? -(s32)p[i] : p[i];
        if (v > m) m = v;
    }
    return (f32)m / 32768.0F;
}

// Every catalogue entry of the game with this name (and source) gets the clip: ui/<action>/<name>.wav.
static void put(Writer *w, const char *name, const char *src, const AuPcm *pcm)
{
    for (u32 i = 0; i < kUiSndCatalogCount; i++) {
        const UiSndClipDef *d = &kUiSndCatalog[i];
        if (d->game != w->game || strcmp(d->name, name) || (src && strcmp(d->src, src))) continue;
        char dir[1200], path[1400];
        snprintf(dir, sizeof dir, "%s/ui/%s", w->dir, kUiSndActionNames[d->action]);
        sm_cache_mkdirs(dir);
        snprintf(path, sizeof path, "%s/%s.wav", dir, name);
        if (!au_wav_write_s16(path, pcm->data, pcm->frames, pcm->channels, pcm->rate)) {
            if (w->log) fprintf(w->log, "uisndx: can't write %s\n", path);
            continue;
        }
        fprintf(w->index, "%s\t%s\t%s/%s.wav\t%u\t%u\t%u\t%.3f\t%s\t%s\t%s\n", kUiSndActionNames[d->action], name, kUiSndActionNames[d->action],
                name, (unsigned)pcm->frames, (unsigned)pcm->rate, (unsigned)pcm->channels,
                (double)peak_s16(pcm->data, (size_t)pcm->frames * pcm->channels), d->src[0] ? d->src : "-", d->what, d->ref);
        w->written++;
    }
}

static void export_fn(void *user, const char *group, const char *name, const AuPcm *pcm)
{
    (void)group;
    Writer *w = user;
    if (w->only && strcmp(name, w->only)) return;
    if (w->gain == 1.0F) {
        put(w, name, w->src, pcm);
        return;
    }
    size_t n = (size_t)pcm->frames * pcm->channels;
    s16 *d = malloc(n * sizeof(s16));
    if (!d) return;
    for (size_t i = 0; i < n; i++) d[i] = (s16)((f32)pcm->data[i] * w->gain);
    AuPcm p = *pcm;
    p.data = d;
    put(w, name, w->src, &p);
    free(d);
}

// The game's distinct sources (banks, folders) in catalogue order.
static u32 sources(s32 game, const char **out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < kUiSndCatalogCount && n < max; i++) {
        if (kUiSndCatalog[i].game != game) continue;
        bool dup = false;
        for (u32 j = 0; j < n; j++) dup |= !strcmp(out[j], kUiSndCatalog[i].src);
        if (!dup) out[n++] = kUiSndCatalog[i].src;
    }
    return n;
}

// The game's distinct clip names (each rendered once).
static u32 names(s32 game, const char **out, u32 max)
{
    u32 n = 0;
    for (u32 i = 0; i < kUiSndCatalogCount && n < max; i++) {
        if (kUiSndCatalog[i].game != game) continue;
        bool dup = false;
        for (u32 j = 0; j < n; j++) dup |= !strcmp(out[j], kUiSndCatalog[i].name);
        if (!dup) out[n++] = kUiSndCatalog[i].name;
    }
    return n;
}

static void render_ids(Writer *w, AuMixer *m, const AuGame *g, s32 (*busy)(const void *))
{
    const char *nm[64];
    u32 n = names(w->game, nm, 64);
    for (u32 i = 0; i < n; i++) {
        SimEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.entity = -1;
        u32 id = (u32)strtoul(strchr(nm[i], '_') + 1, NULL, 10);
        if (w->game == MGAME_SSB64) {
            ev.game = SM_GAME_SSB64;
            ev.kind = SSB64_EV_SFX;
            ev.nargs = SSB64_SFX_NARGS;
            ev.args[SSB64_SFX_ID] = id;
            ev.args[SSB64_SFX_SLOT] = SSB64_SLOT_NONE;
            ev.args[SSB64_SFX_BALANCE] = SSB64_BALANCE_NONE;
        } else {
            ev.game = SM_GAME_MELEE;
            ev.kind = MELEE_EV_SFX;
            ev.nargs = MSFX_NARGS;
            ev.args[MSFX_ID] = id;
            ev.args[MSFX_VOL] = 127;
            ev.args[MSFX_PAN] = 64;
        }
        u32 frames = 0;
        s16 *pcm = uisndx_render_event(m, g, &ev, busy, &frames);
        if (!pcm) {
            if (w->log) fprintf(w->log, "uisndx: %s %s: silent\n", kManifestGameKeys[w->game], nm[i]);
            continue;
        }
        AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
        put(w, nm[i], NULL, &p);
        free(pcm);
    }
}

u32 uisndx_extract_game(s32 game, const char *sysaudio_dir, FILE *log)
{
    Writer w = { game, sysaudio_dir, NULL, log, 0, NULL, NULL, 1.0F };
    char p[1100];
    snprintf(p, sizeof p, "%s/ui", sysaudio_dir);
    if (!sm_cache_mkdirs(p)) return 0;
    snprintf(p, sizeof p, "%s/ui/index.tsv.part", sysaudio_dir);
    w.index = fopen(p, "w");
    if (!w.index) return 0;
    fprintf(w.index, "action\tname\tfile\tframes\trate\tchannels\tpeak\tsource\twhat\tref\n");
    static AuMixer mix;   // (large: one at a time)
    uisndx_prepare_mixer(&mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    const char *src[16];
    u32 nsrc = sources(game, src, 16);
    switch (game) {
    case MGAME_SSB64: {
        Ssb64Audio *a = ssb64_audio_create(&mix, &st);
        if (a) {
            AuGame g = ssb64_audio_game(a);
            render_ids(&w, &mix, &g, (s32(*)(const void *))ssb64_audio_players);
        }
        ssb64_audio_destroy(a);
        break;
    }
    case MGAME_MELEE: {
        MeleeAudioSetup ms;
        memset(&ms, 0, sizeof ms);
        for (s32 i = 0; i < 8; i++) ms.fighter_kinds[i] = -1;
        MeleeAudio *a = melee_audio_create(&mix, &ms);
        if (a) {
            AuGame g = melee_audio_game(a);
            render_ids(&w, &mix, &g, (s32(*)(const void *))melee_audio_active);
        }
        melee_audio_destroy(a);
        break;
    }
    case MGAME_BRAWL: {   // through the adapter (the RSAR's volume, the wave's pan), else the wave as the data has it
        BrawlAudio *a = brawl_audio_create(&mix, &st);
        AuGame g = a ? brawl_audio_game(a) : (AuGame){ 0 };
        const char *nm[64];
        u32 n = names(game, nm, 64);
        for (u32 i = 0; a && i < n; i++) {
            s32 id = brawl_audio_find_sound(a, nm[i]);
            u32 frames = 0;
            s16 *pcm = NULL;
            if (id >= 0) {
                SimEvent ev;
                memset(&ev, 0, sizeof ev);
                ev.entity = -1;
                ev.game = SM_GAME_BRAWL;
                ev.kind = BRAWL_EV_SFX;
                ev.nargs = BSFX_NARGS;
                ev.args[BSFX_ID] = (u32)id;
                ev.args[BSFX_KIND] = (u32)-1;
                pcm = uisndx_render_event(&mix, &g, &ev, (s32(*)(const void *))brawl_audio_active, &frames);
                if (pcm && frames >= LOOPED) free(pcm), pcm = NULL;   // (a looping sound: its one pass, raw, below)
            }
            if (pcm) {
                AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
                put(&w, nm[i], NULL, &p);
                free(pcm);
                continue;
            }
            w.src = NULL;
            w.only = nm[i];   // (a prefix: the exact name is the filter)
            brawl_audio_export_prefix(a, nm[i], "ui", export_fn, &w);
        }
        brawl_audio_destroy(a);
        break;
    }
    case MGAME_SM4SH: {
        // the resident bank's tones (snd_se_joucyu: sound id = its tone) through the adapter (their TONE volume),
        // the others' as the bank has them at the adapter's level
        Sm4shAudio *a = sm4sh_audio_create(&mix, &st);
        AuGame g = a ? sm4sh_audio_game(a) : (AuGame){ 0 };
        const char *nm[64];
        u32 n = names(game, nm, 64);
        bool done[64] = { false };
        for (u32 id = 0; a && id < 1024; id++) {
            const char *tn = NULL;
            if (!sm4sh_audio_sound(a, id, &tn) || !tn) continue;
            for (u32 i = 0; i < n; i++) {
                if (done[i] || strcmp(tn, nm[i])) continue;
                SimEvent ev;
                memset(&ev, 0, sizeof ev);
                ev.entity = -1;
                ev.game = SM_GAME_SM4SH;
                ev.kind = S4_EV_SE;
                ev.nargs = 4;
                ev.args[0] = id;
                ev.args[1] = S4SE_F_NO3D;
                ev.args[3] = (u32)-1;
                u32 frames = 0;
                s16 *pcm = uisndx_render_event(&mix, &g, &ev, (s32(*)(const void *))sm4sh_audio_active, &frames);
                if (pcm && frames >= LOOPED) free(pcm), pcm = NULL;   // (a looping tone: its one pass, raw, below)
                if (!pcm) continue;
                AuPcm p = { pcm, frames, AU_RATE, 2, 0, 0 };
                put(&w, nm[i], NULL, &p);
                free(pcm);
                done[i] = true;
            }
        }
        w.gain = 0.8F;   // (sm4sh_audio.c LEVEL, under a tone's own volume, unknown here)
        for (u32 i = 0; a && i < n; i++) {
            if (done[i]) continue;
            const UiSndClipDef *d = uisndx_find(game, nm[i]);
            w.src = d->src;
            w.only = nm[i];
            if (!sm4sh_audio_export_bank(a, d->src, export_fn, &w) && log) fprintf(log, "uisndx: Smash 4: no %s\n", d->src);
        }
        sm4sh_audio_destroy(a);
        break;
    }
    case MGAME_ULTIMATE: {
        w.gain = 0.5F;   // (ult_audio.c LEVEL_SE: the banks' own volumes aren't read)
        UltAudio *a = ult_audio_create(&mix, &st);
        for (u32 i = 0; a && i < nsrc; i++) {
            w.src = src[i];
            if (!ult_audio_export_bank(a, src[i], export_fn, &w) && log) fprintf(log, "uisndx: Ultimate: no %s\n", src[i]);
        }
        ult_audio_destroy(a);
        break;
    }
    default: break;
    }
    fclose(w.index);
    char fin[1100];
    snprintf(fin, sizeof fin, "%s/ui/index.tsv", sysaudio_dir);
    if (sm_cache_rename(p, fin)) remove(p);
    return w.written;
}
