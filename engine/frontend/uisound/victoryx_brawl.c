// victoryx_brawl.c — Brawl's collector (victoryx.h): the fighter's Win1/Win2/Win3 and taunt subactions in
// Fit<Name>.pac, their sfx, main and other threads (each on the subaction's frame 0), the sound events 0A 00/01/02/05/07/09/0A
// (a brsar sound id) and the voice events (0C 19/0B/1D/1E/1F: a random entry of the fighter's voice list).
// ref: brawl_sound.c (what the sim emits for them), brawl_model.c (the demo subactions by animation name; the taunts
// by the common numbering 0x1BC/0x1BE/0x1C0).
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "brawl_audio.h"
#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "brawl_script.h"
#include "brawl_sound.h"
#include "sm_script.h"
#include "uisndx.h"
#include "victoryx.h"

static AuMixer *s_mix;
static BrawlAudio *s_audio;   // (the names: made once, released by vic_release_brawl)

void vic_release_brawl(void);
void vic_release_brawl(void)
{
    brawl_audio_destroy(s_audio);
    s_audio = NULL;
    free(s_mix);
    s_mix = NULL;
}

static BrawlAudio *audio(void)
{
    if (s_audio) return s_audio;
    if (!s_mix && !(s_mix = malloc(sizeof *s_mix))) return NULL;
    uisndx_prepare_mixer(s_mix);
    AuSetup st;
    memset(&st, 0, sizeof st);
    st.stage = -1;
    for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
    s_audio = brawl_audio_create(s_mix, &st);
    return s_audio;
}

typedef struct BWalk {
    VicList *out;
    const char *motion;
    s32 kind;
} BWalk;

static void add_name(VicEv *e, const char *nm)
{
    for (u32 k = 0; k < e->nalt; k++)
        if (!strcmp(e->alt[k], nm)) return;
    if (e->nalt < VIC_ALTS) snprintf(e->alt[e->nalt++], VIC_NAME, "%s", nm);
}

static u32 bop(void *user, f32 frame, const u32 *a, u32 n)
{
    BWalk *w = user;
    if (n < 2 || (a[0] != BRAWL_SOP_COSMETIC && a[0] != BRAWL_SOP_FIGHTER)) return SM_SOP_NEXT;
    const u32 code = a[1] >> 16;
    BrawlAudio *au = audio();
    if (!au) return SM_SOP_NEXT;
    const s32 list = brawl_voice_list(code);
    VicEv *e = NULL;
    if (list >= 0) {   // a voice: one of the list's entries at random (the sim's roll)
        e = vic_list_add(w->out, w->motion, frame);
        if (!e) return SM_SOP_NEXT;
        e->voice = 1;
        for (u32 r = 0; r < 32; r++) {
            s32 id = brawl_audio_voice_id(au, w->kind, (u32)list, r);
            const char *nm = id >= 0 ? brawl_audio_sound_name(au, id) : NULL;
            if (nm && nm[0]) add_name(e, nm);
        }
    } else if (a[0] == BRAWL_SOP_COSMETIC && (code == 0x0A00 || code == 0x0A01 || code == 0x0A02 || code == 0x0A05 || code == 0x0A07 ||
                                               code == 0x0A09 || code == 0x0A0A) && n >= 5) {
        const s32 id = (s32)a[4];   // (type, value) pairs after the raw word and the branch target: the first's value
        const char *nm = id >= 0 ? brawl_audio_sound_name(au, id) : NULL;
        if (!nm || !nm[0]) return SM_SOP_NEXT;
        e = vic_list_add(w->out, w->motion, frame);
        if (!e) return SM_SOP_NEXT;
        add_name(e, nm);
        e->voice = !strncmp(nm, "snd_vc_", 7);
    }
    if (e && !e->nalt) w->out->n--;
    return SM_SOP_NEXT;
}

s32 vic_collect_brawl(s32 kind, const char *fid, VicList *out, FILE *log)
{
    (void)fid;
    const BrawlFighterFiles *ff = NULL;
    for (int i = 0; i < BRAWL_NFIGHTERS && !ff; i++)
        if (kBrawlFighters[i].kind == kind) ff = &kBrawlFighters[i];
    const BrawlFs *fs = brawl_fs();
    if (!ff || !fs) return -1;
    char path[160];
    snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
    u32 size = 0;
    u8 *pac = brawl_fs_read(fs, path, &size);
    if (!pac) return -1;
    DataArena ar;
    data_arena_init(&ar, size * 2 + (1u << 20));
    BrawlFighterData fd;
    s32 found = -1;
    if (brawl_fighter_load(&ar, pac, size, &fd)) {
        found = 0;
        static const struct { const char *anim, *motion; u32 sub; } kWant[] = {
            { "Win1", "win1", 0 }, { "Win2", "win2", 0 }, { "Win3", "win3", 0 },
            { NULL, "appeal_hi", 0x1BC }, { NULL, "appeal_s", 0x1BE }, { NULL, "appeal_lw", 0x1C0 },
        };
        BrawlScriptCtx ctx = { &ar, &fd.ms, NULL, NULL, "", 0 };
        for (u32 k = 0; k < sizeof kWant / sizeof kWant[0]; k++) {
            s32 sub = -1;
            for (u32 i = 0; i < fd.nsubactions && sub < 0; i++) {
                const char *an = brawl_subaction_anim(&ar, &fd, i);
                if (kWant[k].anim ? (an && !strcmp(an, kWant[k].anim)) : (i == kWant[k].sub && an && an[0])) sub = (s32)i;
            }
            if (sub < 0) continue;
            BWalk w = { out, kWant[k].motion, kind };
            static const int kThreads[3] = { 2, 0, 3 };   // sfx, main, other
            for (int t = 0; t < 3; t++) {
                DataAddr entry = brawl_subaction_script(&ar, &fd, (u32)sub, kThreads[t]);
                BrawlScriptDiag diag;
                memset(&diag, 0, sizeof diag);
                const Script *sc = entry ? brawl_script_translate(&ctx, entry, kWant[k].motion, &diag) : NULL;
                vic_walk(sc, 900.0F, bop, &w);
                if (sc) brawl_script_free(sc);
            }
            vic_list_mark(out, kWant[k].motion);
            found++;
        }
        brawl_fighter_free(&fd);
    } else if (log) fprintf(log, "victory: brawl %s: not a moveset\n", path);
    data_arena_free(&ar);
    free(pac);
    return found;
}
