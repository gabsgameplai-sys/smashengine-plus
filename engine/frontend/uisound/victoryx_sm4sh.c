// victoryx_sm4sh.c — Smash 4's collector (victoryx.h): the fighter's ACMD sound and game scripts (script/animcmd/body,
// keyed by the motion's name CRC: sm4sh_crc32_lower("win1")) for Win1/Win2/Win3 and the right-facing taunts; the sound
// calls sm4sh_sound.c handles (Sound_Effect*, Transient_Sound_Effect, PLAY_SE_NO_3D, PLAY_SE_REMAIN, Low_Voice_Clip,
// PLAY_FLY_VOICE, PLAY_DAMAGESTOP, PLAY_SEQUENCE_DAMAGESTOP), each id resolved through the adapter as the fighter in
// the asked costume hears it (a sequence: its choices; the costume's own banks: sm4sh_audio_costume_variant). The results screen's motions are bodyresult's animations; their scripts
// are body's like every motion's (sm4sh_match.c loads them the same way).
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "sm4sh_audio.h"
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_motion.h"
#include "sm4sh_script.h"
#include "sm_script.h"
#include "uisndx.h"
#include "victoryx.h"

// The sound commands by opcode (gen/sm4sh_acmd.h's names; sm4sh_sound.c's table)
enum {
    OP_SOUND_EFFECT = 0xE5751F0Au, OP_SOUND_EFFECT2 = 0xCDBF3106u, OP_SOUND_EFFECT3 = 0xE022FE8Au, OP_SOUND_EFFECT4 = 0xF7016A91u,
    OP_TRANSIENT_SE = 0xFB98EE28u, OP_PLAY_SE_NO_3D = 0x3A775D26u, OP_LOW_VOICE_CLIP = 0x3D2CFA86u, OP_PLAY_FLY_VOICE = 0x7F0F890Eu,
    OP_PLAY_SE_REMAIN = 0xB73EF69Cu, OP_PLAY_DAMAGESTOP = 0x3A1C50C4u, OP_PLAY_SEQUENCE_DAMAGESTOP = 0x40639C05u,
};

typedef struct S4Walk {
    VicList *out;
    const char *motion;
    Sm4shAudio *au;
    s32 kind, costume;
} S4Walk;

static void add_id(S4Walk *w, VicEv *e, u32 id)
{
    const char *tn = NULL, *bk = NULL;
    const AuPcm *pcm = id == 0xFFFFFFFFu ? NULL : sm4sh_audio_sound_for(w->au, id, w->kind, w->costume, &tn, &bk);
    if (id == 0xFFFFFFFFu || !tn || !tn[0]) return;
    for (u32 k = 0; k < e->nalt; k++)
        if (!strcmp(e->alt[k], tn)) return;
    if (e->nalt >= VIC_ALTS) return;
    e->sum[e->nalt] = pcm ? vic_sum_pcm(pcm->data, pcm->frames * pcm->channels) : 0;
    snprintf(e->alt[e->nalt++], VIC_NAME, "%s", tn);
    if (!e->bank[0] && bk) snprintf(e->bank, VIC_NAME, "%s", bk);
    if (bk && strstr(bk, "snd_vc_")) e->voice = 1;
}

static u32 s4op(void *user, f32 frame, const u32 *a, u32 n)
{
    S4Walk *w = user;
    if (n < 2) return SM_SOP_NEXT;
    if (a[0] == SM4SH_SOP_IF) return n >= 3 ? a[2] : SM_SOP_NEXT;   // (the sound thread's tests read false: sm4sh_sound.h)
    if (a[0] != SM4SH_SOP_COSMETIC && a[0] != SM4SH_SOP_OTHER) return SM_SOP_NEXT;
    const u32 op = a[1];
    const bool play = op == OP_SOUND_EFFECT || op == OP_SOUND_EFFECT2 || op == OP_SOUND_EFFECT3 || op == OP_SOUND_EFFECT4 ||
                      op == OP_TRANSIENT_SE || op == OP_PLAY_SE_NO_3D || op == OP_PLAY_SE_REMAIN || op == OP_LOW_VOICE_CLIP ||
                      op == OP_PLAY_FLY_VOICE || op == OP_PLAY_DAMAGESTOP || op == OP_PLAY_SEQUENCE_DAMAGESTOP;
    if (!play || n < 4) return SM_SOP_NEXT;
    const u32 id = a[3];   // the first parameter (after the opcode and the branch target)
    VicEv *e = vic_list_add(w->out, w->motion, frame);
    if (!e) return SM_SOP_NEXT;
    if (id >> 31) {   // a sequence: every choice the roll can make (silence is one of them: not listed)
        for (u32 r = 0; r < 64; r++) add_id(w, e, sm4sh_audio_seq_pick(w->au, w->kind, id, r * 0x9E3779B9u));
        e->voice = 1;
    } else add_id(w, e, id);
    if (op == OP_LOW_VOICE_CLIP || op == OP_PLAY_FLY_VOICE) e->voice = 1;
    if (!e->nalt) w->out->n--;
    return SM_SOP_NEXT;
}

s32 vic_collect_sm4sh_costumes(s32 kind, const char *fid, const s32 *costumes, u32 n, VicList *outs, FILE *log)
{
    (void)fid;
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs || kind < 0 || kind >= SM4SH_NKINDS_V117 || !n) return -1;
    const char *name = kSm4shKindNamesV117[kind];
    Sm4shFighter *f = calloc(1, sizeof *f);
    AuMixer *mix = malloc(sizeof *mix);
    if (!f || !mix) {
        free(f), free(mix);
        return -1;
    }
    s32 found = -1;
    if (sm4sh_fighter_load(fs, name, f)) {
        static const struct { const char *hash, *motion; } kWant[] = {
            { "win1", "win1" }, { "win2", "win2" }, { "win3", "win3" },
            { "appealhir", "appeal_hi" }, { "appealsr", "appeal_s" }, { "appeallwr", "appeal_lw" },
        };
        enum { NW = sizeof kWant / sizeof kWant[0] };
        static const int kCats[2] = { SM4SH_ACMD_SOUND, SM4SH_ACMD_GAME };
        const Script *sc[NW][2];
        for (u32 k = 0; k < NW; k++)
            for (int c = 0; c < 2; c++) sc[k][c] = sm4sh_fighter_script(f, kCats[c], sm4sh_crc32_lower(kWant[k].hash), kWant[k].motion, NULL);
        for (u32 ci = 0; ci < n; ci++) {
            uisndx_prepare_mixer(mix);
            AuSetup st;
            memset(&st, 0, sizeof st);
            st.stage = -1;
            for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
            st.nfighters = 1, st.fighter_kinds[0] = kind, st.fighter_costumes[0] = costumes[ci];
            Sm4shAudio *au = sm4sh_audio_create(mix, &st);
            s32 got = au ? 0 : -1;
            for (u32 k = 0; au && k < NW; k++) {
                S4Walk w = { &outs[ci], kWant[k].motion, au, kind, costumes[ci] };
                if (!sc[k][0] && !sc[k][1]) continue;
                for (int c = 0; c < 2; c++) vic_walk(sc[k][c], 900.0F, s4op, &w);
                // (a motion with no script at all: the fighter may still have it; the clip says so: Win2/Win3 of the
                // results screen. Marked only when a script names it)
                vic_list_mark(&outs[ci], kWant[k].motion);
                got++;
            }
            sm4sh_audio_destroy(au);
            if (ci == 0) found = got;
        }
        for (u32 k = 0; k < NW; k++)
            for (int c = 0; c < 2; c++)
                if (sc[k][c]) sm4sh_script_free(sc[k][c]);
    } else if (log) fprintf(log, "victory: sm4sh %s: %s\n", name, f->err);
    sm4sh_fighter_free(f);
    free(f);
    free(mix);
    return found;
}

s32 vic_collect_sm4sh(s32 kind, const char *fid, VicList *out, FILE *log)
{
    const s32 c0 = 0;
    return vic_collect_sm4sh_costumes(kind, fid, &c0, 1, out, log);
}
