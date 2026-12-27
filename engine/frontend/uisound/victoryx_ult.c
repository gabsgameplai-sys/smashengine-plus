// victoryx_ult.c — Ultimate's collector (victoryx.h): the fighter's sound_<motion> and game_<motion> scripts
// (sound_win1, sound_win2, sound_win3, sound_appealhir/sr/lwr: the lua2cpp module's, extracted by `ultx acmd` into
// <cache>/ultimate/acmd/<fighter>.acmd, keyed by hash40), the sound calls ult_sound.c handles (PLAY_SE, PLAY_SE_NO_3D*,
// PLAY_SEQUENCE*, PLAY_STATUS, PLAY_SE_REMAIN, PLAY_FLY_VOICE, PLAY_DAMAGESTOP), each label resolved through the adapter
// as the fighter in the asked costume hears it (a sequence: its choices; the costume's own banks, vc_<name>_c<NN>).
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "sm_script.h"
#include "uisndx.h"
#include "ult_acmd.h"
#include "ult_audio.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "victoryx.h"

enum {
    C_PLAY_SE = 0x0A206A44u, C_PLAY_SE_NO_3D = 0x607A3188u, C_PLAY_SE_NO_3D_AUTO = 0x0C83DB82u, C_PLAY_SEQUENCE = 0x67219628u,
    C_PLAY_SEQUENCE_STOP = 0x1D1AE1ECu, C_PLAY_STATUS = 0x25103D65u, C_PLAY_SE_REMAIN = 0x860A751Fu,
    C_PLAY_FLY_VOICE = 0x4E3B0A8Du, C_PLAY_DAMAGESTOP = 0x4E9CB6DDu,
};   // (ult_sound.c's: the CRC-32 of "macros::NAME")

typedef struct UWalk {
    VicList *out;
    const char *motion;
    UltAudio *au;
    s32 kind, costume;
} UWalk;

static void add_label(UWalk *w, VicEv *e, u64 h)
{
    const char *nm = NULL, *bk = NULL;
    const AuPcm *pcm = h ? ult_audio_label_for(w->au, h, w->kind, w->costume, &nm, &bk) : NULL;
    if (!h || !nm || !nm[0]) return;
    for (u32 k = 0; k < e->nalt; k++)
        if (!strcmp(e->alt[k], nm)) return;
    if (e->nalt >= VIC_ALTS) return;
    e->sum[e->nalt] = pcm ? vic_sum_pcm(pcm->data, pcm->frames * pcm->channels) : 0;
    snprintf(e->alt[e->nalt++], VIC_NAME, "%s", nm);
    if (!e->bank[0] && bk) snprintf(e->bank, VIC_NAME, "%s", bk);
    if (bk && strstr(bk, "fighter_voice/")) e->voice = 1;
}

static u32 uop(void *user, f32 frame, const u32 *a, u32 n)
{
    UWalk *w = user;
    if (n < 2 || (a[0] != ULT_SOP_COSMETIC && a[0] != ULT_SOP_OTHER)) return SM_SOP_NEXT;
    const u32 c = a[1];
    if (c != C_PLAY_SE && c != C_PLAY_SE_NO_3D && c != C_PLAY_SE_NO_3D_AUTO && c != C_PLAY_SEQUENCE && c != C_PLAY_SEQUENCE_STOP &&
        c != C_PLAY_STATUS && c != C_PLAY_SE_REMAIN && c != C_PLAY_FLY_VOICE && c != C_PLAY_DAMAGESTOP)
        return SM_SOP_NEXT;
    // the first hash40 argument (ult_sound.c hash_arg: (tag, value) pairs after the call's CRC and two words)
    const u32 *p = a + 1;
    const u32 np = n - 1, npairs = np > 3 ? (np - 3) / 2 : 0;
    u64 h = 0;
    for (u32 k = 0; k < npairs && !h; k++)
        if ((p[3 + 2 * k] >> 24) == ULT_ARG_HASH40) h = (u64)(p[3 + 2 * k] & 0xFF) << 32 | p[3 + 2 * k + 1];
    if (!h) return SM_SOP_NEXT;
    VicEv *e = vic_list_add(w->out, w->motion, frame);
    if (!e) return SM_SOP_NEXT;
    bool seq = false;
    u64 l = ult_audio_seq_pick(w->au, h, 0, &seq);
    if (seq) {
        for (u32 r = 0; r < 64; r++) add_label(w, e, ult_audio_seq_pick(w->au, h, r * 0x9E3779B9u, NULL));
        e->voice = 1;
    } else add_label(w, e, l ? l : h);
    if (c == C_PLAY_FLY_VOICE) e->voice = 1;
    if (!e->nalt) w->out->n--;
    return SM_SOP_NEXT;
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = n >= 0 ? malloc((size_t)n + 1) : NULL;
    size_t got = t ? fread(t, 1, (size_t)n, f) : 0;
    if (t) t[got] = 0;
    fclose(f);
    return t;
}

s32 vic_collect_ult_costumes(s32 kind, const char *fid, const s32 *costumes, u32 nc, VicList *outs, FILE *log)
{
    (void)fid;
    if (kind < 0 || kind >= ULT_NKINDS || !ult_acmd_dir() || !nc) return -1;
    const char *name = kUltKindNames[kind];
    char path[1200];
    snprintf(path, sizeof path, "%s/%s.acmd", ult_acmd_dir(), name);
    char *text = read_text(path);
    if (!text) {
        if (log) fprintf(log, "victory: ultimate %s: no %s (ultx acmd)\n", name, path);
        return -1;
    }
    snprintf(path, sizeof path, "%s/common.acmd", ult_acmd_dir());
    char *common = read_text(path);
    UltAcmdFile f;
    UltAcmdDiag d;
    memset(&f, 0, sizeof f);
    memset(&d, 0, sizeof d);
    s32 found = -1;
    AuMixer *mix = malloc(sizeof *mix);
    if (mix && ult_acmd_translate_ext(text, common, NULL, &f, &d)) {
        static const struct { const char *script, *motion; } kWant[] = {
            { "win1", "win1" }, { "win2", "win2" }, { "win3", "win3" },
            { "appealhir", "appeal_hi" }, { "appealsr", "appeal_s" }, { "appeallwr", "appeal_lw" },
        };
        const u64 agent = ult_hash40(name);
        // (one adapter for up to AU_SETUP_FIGHTERS costumes: the common banks read once; each costume's labels from its own
        // banks, find_label_for's owner pass)
        for (u32 b0 = 0; b0 < nc; b0 += AU_SETUP_FIGHTERS) {
            const u32 m = nc - b0 < AU_SETUP_FIGHTERS ? nc - b0 : AU_SETUP_FIGHTERS;
            uisndx_prepare_mixer(mix);
            AuSetup st;
            memset(&st, 0, sizeof st);
            st.stage = -1;
            for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
            for (u32 i = 0; i < m; i++) st.fighter_kinds[i] = kind, st.fighter_costumes[i] = costumes[b0 + i];
            st.nfighters = (s32)m;
            UltAudio *au = ult_audio_create(mix, &st);
            for (u32 ci = b0; ci < b0 + m; ci++) {
                s32 got = au ? 0 : -1;
                for (u32 k = 0; au && k < sizeof kWant / sizeof kWant[0]; k++) {
                    char sn[48], gn[48];
                    snprintf(sn, sizeof sn, "sound_%s", kWant[k].script);
                    snprintf(gn, sizeof gn, "game_%s", kWant[k].script);
                    const u64 hs = ult_hash40(sn), hg = ult_hash40(gn);
                    UWalk w = { &outs[ci], kWant[k].motion, au, kind, costumes[ci] };
                    bool any = false;
                    for (u32 i = 0; i < f.n; i++) {
                        const UltAcmdScript *sc = &f.s[i];
                        if (sc->category != ULT_CAT_SOUND && sc->category != ULT_CAT_GAME) continue;
                        if (strcmp(sc->agent, name) && !(!strncmp(sc->agent, "0x", 2) && strtoull(sc->agent, NULL, 16) == agent)) continue;
                        const u64 h = !strncmp(sc->name, "0x", 2) ? strtoull(sc->name, NULL, 16) : ult_hash40(sc->name);
                        if (h != (sc->category == ULT_CAT_SOUND ? hs : hg)) continue;
                        any = true;
                        vic_walk(sc->script, 900.0F, uop, &w);
                    }
                    if (any) {
                        vic_list_mark(&outs[ci], kWant[k].motion);
                        got++;
                    }
                }
                if (ci == 0) found = got;
            }
            ult_audio_destroy(au);
        }
    } else if (log) fprintf(log, "victory: ultimate %s: its scripts don't translate\n", name);
    ult_acmd_file_free(&f);
    free(mix);
    free(text);
    free(common);
    return found;
}

void vic_prefetch_ult(s32 kind, const s32 *costumes, u32 nc)
{
    if (kind < 0 || kind >= ULT_NKINDS) return;
    for (u32 b0 = 0; b0 < nc; b0 += AU_SETUP_FIGHTERS) {   // (vic_collect_ult_costumes's adapters, batch for batch)
        const u32 m = nc - b0 < AU_SETUP_FIGHTERS ? nc - b0 : AU_SETUP_FIGHTERS;
        AuSetup st;
        memset(&st, 0, sizeof st);
        st.stage = -1;
        for (s32 i = 0; i < AU_SETUP_FIGHTERS; i++) st.fighter_kinds[i] = -1;
        for (u32 i = 0; i < m; i++) st.fighter_kinds[i] = kind, st.fighter_costumes[i] = costumes[b0 + i];
        st.nfighters = (s32)m;
        ult_audio_prefetch(&st);
    }
}

s32 vic_collect_ult(s32 kind, const char *fid, VicList *out, FILE *log)
{
    const s32 c0 = 0;
    return vic_collect_ult_costumes(kind, fid, &c0, 1, out, log);
}
