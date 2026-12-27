// audio_costume_banks — the costume's own voice banks (no speakers; SKIPs each game without its data):
//   1. Smash 4: Wii Fit Trainer's costume 0 hears snd_vc_Wiifit, costume 1 (the male costumes) its
//      snd_vc_Wiifit_c01 in its place, a different recording of the same tone; a Koopaling's bank has
//      its own id and still stands in; the adapter picks the owner's costume through AuSetup.who;
//   2. Ultimate: costume N plays vc_<name>_c<NN> (Wii Fit Trainer's c00 and c01 differ); Pyra and Mythra,
//      who have no vc_eflame / vc_elight, resolve their voices (vc_eflame_c00, vc_elight_c00) and each
//      form's banks come with the other's (the body's kind), sm4sh and ult alike picking the owner's
//      bank before any other; a layered entry (Link's se_link_landing02) plays one of its parts;
//   3. the clanks the game's code plays: Smash 4's snd_se_common_Sousatu, Ultimate's se_common_offset.
#include "sm_imagepath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_audio.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm_cache.h"
#include "ult_audio.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_sound.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static bool exists(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static u64 pcm_sum(const AuPcm *p)
{
    u64 h = 1469598103934665603ull;
    for (u32 i = 0; p && i < p->frames * p->channels; i++) h = (h ^ (u16)p->data[i]) * 1099511628211ull;
    return h;
}

static s32 kind_of(const char *const *names, s32 n, const char *name)
{
    for (s32 i = 0; i < n; i++)
        if (!strcmp(names[i], name)) return i;
    return -1;
}

// AuSetup.who for the tests: entity 0 is costume 0, entity 1 costume 1, both of s_who_kind
static s32 s_who_kind;
static bool who(void *u, s32 entity, s32 *kind, s32 *costume)
{
    (void)u;
    if (entity < 0 || entity > 1) return false;
    *kind = s_who_kind;
    *costume = entity;
    return true;
}

static void sm4sh_checks(void)
{
    const char *img = getenv("SM4SH_IMG");
    if (!img) img = SM_IMAGE_SM4SH();
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        printf("SKIP (Smash 4): %s\n", err);
        return;
    }
    s32 wiifit = kind_of(kSm4shKindNamesV117, SM4SH_NKINDS_V117, "wiifit"), jr = kind_of(kSm4shKindNamesV117, SM4SH_NKINDS_V117, "koopajr");
    CHECK(sm4sh_audio_costume_variant(wiifit, 0) == 0 && sm4sh_audio_costume_variant(wiifit, 1) == 1 && sm4sh_audio_costume_variant(wiifit, 2) == 0,
          "Wii Fit Trainer's costume banks alternate");
    CHECK(sm4sh_audio_costume_variant(jr, 3) == 3, "each Koopaling has its own bank");
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st = { false, -1, NULL, 4, { wiifit, wiifit, jr, jr, -1, -1, -1, -1 }, { 0, 1, 0, 3 }, who, NULL, NULL };
    s_who_kind = wiifit;
    Sm4shAudio *a = sm4sh_audio_create(&mix, &st);
    CHECK(a != NULL, "the adapter");
    if (!a) return;
    // a voice tone of her voice bank: the first id whose tone is in a snd_vc_Wiifit bank
    u32 id = 0xFFFFFFFFu;
    for (u32 slot = 0; slot < 0x400 && id == 0xFFFFFFFFu; slot++)
        for (u32 k = 0; k < 8 && id == 0xFFFFFFFFu; k++) {
            const char *nm = NULL, *bk = NULL;
            if (sm4sh_audio_sound_for(a, slot << 16 | k, wiifit, 0, &nm, &bk) && strstr(bk, "snd_vc_Wiifit.nus3bank")) id = slot << 16 | k;
        }
    CHECK(id != 0xFFFFFFFFu, "a voice id of Wii Fit Trainer's");
    const char *n0 = NULL, *n1 = NULL, *b0 = NULL, *b1 = NULL;
    const AuPcm *p0 = sm4sh_audio_sound_for(a, id, wiifit, 0, &n0, &b0), *p1 = sm4sh_audio_sound_for(a, id, wiifit, 1, &n1, &b1);
    printf("  sm4sh %08X: costume 0 %s (%s), costume 1 %s (%s)\n", id, n0, b0, n1, b1);
    CHECK(p0 && p1 && strstr(b0, "snd_vc_Wiifit.nus3bank") && strstr(b1, "snd_vc_Wiifit_c01.nus3bank"), "costume 1 hears the c01 bank");
    CHECK(p0 && p1 && pcm_sum(p0) != pcm_sum(p1), "a different recording");
    // Bowser Jr.'s costume 3: its bank (its own id) stands in for his
    u32 jid = 0xFFFFFFFFu;
    for (u32 slot = 0; slot < 0x1000 && jid == 0xFFFFFFFFu; slot++)
        for (u32 k = 0; k < 64 && jid == 0xFFFFFFFFu; k++) {
            const char *nm = NULL, *bk = NULL;
            if (sm4sh_audio_sound_for(a, slot << 16 | k, jr, 0, &nm, &bk) && strstr(bk, "snd_vc_KoopaJr.nus3bank")) jid = slot << 16 | k;
        }
    const char *jb = NULL;
    const AuPcm *j3 = jid != 0xFFFFFFFFu ? sm4sh_audio_sound_for(a, jid, jr, 3, NULL, &jb) : NULL;
    CHECK(j3 && jb && strstr(jb, "snd_vc_KoopaJr_c03.nus3bank"), "Bowser Jr.'s costume 3: %s", jb ? jb : "(none)");
    // through the adapter's own path: a voice event of entity 1 (costume 1) plays the c01 recording
    u32 started = mix.started;
    FxInst fi;
    memset(&fi, 0, sizeof fi);
    fi.alive = fi.confirmed = fi.final = 1;
    fi.tick = 10;
    fi.ev = (SimEvent){ 10, 1, 0, SM_GAME_SM4SH, S4_EV_SE, 4, { id, 0, 0, (u32)wiifit } };
    AuGame g = sm4sh_audio_game(a);
    g.spawn(g.self, &fi);
    CHECK(mix.started == started + 1, "the event plays");
    bool c01 = false;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) c01 |= mix.v[i].active && mix.v[i].pcm && pcm_sum(mix.v[i].pcm) == pcm_sum(p1);
    CHECK(c01, "entity 1's voice is the c01 recording");
    // the clank (S4_EV_COMMON_SE): the common bank's snd_se_common_Sousatu plays
    started = mix.started;
    fi.ev = (SimEvent){ 20, 0, 0, SM_GAME_SM4SH, S4_EV_COMMON_SE, 1, { S4_COMMON_CLANK } };
    fi.tick = 20;
    g.spawn(g.self, &fi);
    CHECK(mix.started == started + 1, "the clank plays");
    sm4sh_audio_destroy(a);
}

static void ult_checks(void)
{
    const char *arc = getenv("ULT_ARC");
    if (!arc) arc = SM_IMAGE_ULT();
    char err[256];
    if (ult_open(exists(arc) ? arc : NULL, NULL, NULL, err, sizeof err)) {
        printf("SKIP (Ultimate): %s\n", err);
        return;
    }
    s32 wiifit = kind_of(kUltKindNames, ULT_NKINDS, "wiifit"), eflame = kind_of(kUltKindNames, ULT_NKINDS, "eflame"),
        elight = kind_of(kUltKindNames, ULT_NKINDS, "elight"), link = kind_of(kUltKindNames, ULT_NKINDS, "link");
    static AuMixer mix;
    au_mix_init(&mix);
    AuSetup st = { false, -1, NULL, 5, { wiifit, wiifit, eflame, elight, link, -1, -1, -1 }, { 0, 1, 0, 0, 0 }, NULL, NULL, NULL };
    UltAudio *a = ult_audio_create(&mix, &st);
    CHECK(a != NULL, "the adapter");
    if (!a) return;
    u64 h = ult_hash40("vc_wiifit_attack01");
    const char *b0 = NULL, *b1 = NULL;
    const AuPcm *p0 = ult_audio_label_for(a, h, wiifit, 0, NULL, &b0), *p1 = ult_audio_label_for(a, h, wiifit, 1, NULL, &b1);
    printf("  ultimate vc_wiifit_attack01: costume 0 %s, costume 1 %s\n", b0, b1);
    CHECK(p0 && p1 && !strcmp(b0, "sound/bank/fighter_voice/vc_wiifit_c00") && !strcmp(b1, "sound/bank/fighter_voice/vc_wiifit_c01"),
          "Wii Fit Trainer's costumes hear their own banks");
    CHECK(p0 && p1 && pcm_sum(p0) != pcm_sum(p1), "a different recording");
    const char *nm = NULL, *bk = NULL;
    CHECK(ult_audio_label_for(a, ult_hash40("vc_eflame_attack01"), eflame, 0, &nm, &bk) != NULL, "Pyra's voice resolves (%s)", bk ? bk : "none");
    CHECK(ult_audio_label_for(a, ult_hash40("vc_elight_appeal01"), elight, 0, &nm, &bk) != NULL, "Mythra's voice resolves (%s)", bk ? bk : "none");
    CHECK(ult_audio_label_for(a, ult_hash40("se_eflame_appeal_s01"), eflame, 0, &nm, &bk) != NULL, "Pyra's effects resolve (%s)", bk ? bk : "none");
    CHECK(ult_audio_label_for(a, ult_hash40("se_link_landing02"), link, 0, &nm, &bk) != NULL && !strncmp(nm, "se_link_landing02_", 18),
          "Link's layered landing plays a part (%s)", nm ? nm : "none");
    CHECK(ult_audio_label(a, 0x10377BD77Aull, &nm) && !strcmp(nm, "se_common_offset"), "the clank (ult_sound_status's label)");
    ult_audio_destroy(a);
}

int main(void)
{
    sm4sh_checks();
    ult_checks();
    if (s_fail) {
        printf("audio_costume_banks: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("audio_costume_banks: ok\n");
    return 0;
}
