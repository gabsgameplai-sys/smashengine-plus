// The sounds' labels (au_label.h): the decision's order (override, hint, cause, name, loudness), a hit's strength (level, knockback,
// a smash, loudness), the voices by their fighter's state, the element axis and its physical / magic grouping, the override file,
// and that the label reaches the mixer's voice. Synthetic causes and PCM; no game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "au_label.h"
#include "au_mix.h"
#include "sm_sim.h"

static int failures;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++;                                                \
        }                                                              \
    } while (0)

static u8 group_of(s32 st) { return st == 1 ? AU_GRP_ATTACK : st == 2 ? AU_GRP_SMASH : st == 3 ? AU_GRP_DAMAGE : st == 4 ? AU_GRP_SPECIAL : AU_GRP_NONE; }
static u8 el_of(u32 el, u32 sound, u32 game) { (void)sound, (void)game; return el == 5 ? AU_EL_FIRE : AU_EL_PHYSICAL; }
static u8 hit_el(s32 t) { return t == 7 ? AU_EL_ELECTRIC : AU_EL_PHYSICAL; }
static const AuLabelMap kMap = { "test", 1, group_of, el_of, hit_el, -20.0F };

// What the test's "World" says about the next event
static AuCauseRaw s_raw;
static bool s_have;
static bool src(void *u, const SimEvent *ev, AuCauseRaw *out)
{
    (void)u, (void)ev;
    *out = s_raw;
    return s_have;
}

static void raw(u8 owner, s32 fstate, u32 frame)
{
    memset(&s_raw, 0, sizeof s_raw);
    s_raw.owner = owner, s_raw.state = s_raw.fstate = fstate, s_raw.frame = s_raw.fframe = frame;
    s_raw.contact = 0xFF, s_raw.kb = s_raw.dmg = -1.0F;
    s_have = true;
}

static s16 s_loud[4800], s_quiet[4800];

static u8 decide(u8 hint, s32 level, s32 type, const AuPcm *pcm, AuBus bus, const char *name, u8 *el, u8 *how)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    AuCause c;
    au_cause_take(&c, &kMap, &ev, hint, 42, level, level >= 0 ? 4 : 0, type);
    return au_label_decide(&c, pcm, 1.0F, bus, name, el, how, NULL);
}

int main(void)
{
    for (u32 i = 0; i < 4800; i++) {
        s_loud[i] = (s16)((i & 8) ? 20000 : -20000);   // about -4 dBFS RMS
        s_quiet[i] = (s16)((i & 8) ? 300 : -300);      // about -40 dBFS
    }
    AuPcm loud = { s_loud, 4800, 32000, 1, 0, 0 }, quiet = { s_quiet, 4800, 32000, 1, 0, 0 }, loop = quiet;
    loop.loop = 1;
    f32 pk;
    CHECK(fabsf(au_label_measure(&loud, &pk) - 20.0F * log10f(20000.0F / 32768.0F)) < 0.2F && pk > 0.6F);
    au_label_load(NULL);   // (no overrides)
    au_label_set_source(src, NULL);
    u8 el, how;

    // hits: the level first, then the knockback, then a smash, then the loudness
    raw(AU_OWNER_FIGHTER, 1, 5);
    CHECK(decide(AU_HINT_HIT, 0, 1, &loud, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_SMALL && how == AU_HOW_HINT && el == AU_EL_PHYSICAL);
    CHECK(decide(AU_HINT_HIT, 3, 7, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_BIG && el == AU_EL_ELECTRIC);
    s_raw.kb = 95.0F;
    CHECK(decide(AU_HINT_HIT, 0, 1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_BIG && how == AU_HOW_CAUSE);
    raw(AU_OWNER_FIGHTER, 2, 5);   // a smash's hit at M
    CHECK(decide(AU_HINT_HIT, 1, 1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_BIG);
    s_have = false;   // nothing known but the sound: the loudness
    CHECK(decide(AU_HINT_HIT, -1, -1, &loud, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_BIG && how == AU_HOW_LOUDNESS);
    CHECK(decide(AU_HINT_HIT, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_SMALL);
    raw(AU_OWNER_FIGHTER, 1, 5);
    s_raw.contact = SM_HEV_SHIELD;
    CHECK(decide(AU_HINT_HIT, 0, 1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_SHIELD_HIT);

    // voices by their fighter's state
    raw(AU_OWNER_FIGHTER, 3, 0);
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_VOICE, "vc_x_damage01", &el, &how) == AU_LABEL_VOICE_HURT && el == AU_EL_NONE);
    raw(AU_OWNER_FIGHTER, 1, 0);
    CHECK(decide(AU_LABEL_VOICE, -1, -1, &quiet, AU_BUS_VOICE, NULL, &el, &how) == AU_LABEL_VOICE_ATTACK);
    CHECK(decide(AU_LABEL_NARRATOR, -1, -1, &quiet, AU_BUS_VOICE, NULL, &el, &how) == AU_LABEL_NARRATOR && how == AU_HOW_HINT);

    // what started it: a swing (its hitbox's element), a charge loop, a shot, a projectile
    raw(AU_OWNER_FIGHTER, 1, 2);
    s_raw.has_el = 1, s_raw.el = 5, s_raw.el_gid = 1;
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_SWING && how == AU_HOW_CAUSE && el == AU_EL_FIRE);
    CHECK(au_element_is_magic(el) && !au_element_is_magic(AU_EL_SLASH));
    s_raw.el_gid = 2;   // another game's hitbox: not read with these tables
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_SWING);
    raw(AU_OWNER_FIGHTER, 4, 30);
    CHECK(decide(0, -1, -1, &loop, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_CHARGE);
    s_raw.young = 1;
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_FIRE);
    raw(AU_OWNER_ARTICLE, 4, 0);
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_FIRE);
    s_raw.frame = 20;
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_PROJECTILE);
    // a footstep's name wins over the state it plays in; no cause: the name; nothing: OTHER
    raw(AU_OWNER_FIGHTER, 1, 2);
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, "se_x_step_left", &el, &how) == AU_LABEL_STEP && how == AU_HOW_NAME);
    s_have = false;
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, "se_x_bomb_s", &el, &how) == AU_LABEL_EXPLOSION && el == AU_EL_EXPLOSIVE);
    CHECK(decide(0, -1, -1, &loud, AU_BUS_SFX, "se_x_kick_hit_l", &el, &how) == AU_LABEL_HIT_BIG && how == AU_HOW_LOUDNESS);
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, "se_x_007", &el, &how) == AU_LABEL_OTHER && how == AU_HOW_OTHER);

    // the overrides: by id and by name, with an element
    char path[256];
    snprintf(path, sizeof path, "%s/au_label_test_%d.toml", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (f) {
        fputs("# test\n[other]\n42 = \"ui\"\n[test]\n\"0x2a\" = \"hit_big, fire\"   # the id\n\"se_y\" = 'crowd'\n\"bad\" = \"nope\"\n", f);
        fclose(f);
    }
    CHECK(au_label_load(path) == 3);
    CHECK(decide(0, -1, -1, &quiet, AU_BUS_SFX, NULL, &el, &how) == AU_LABEL_HIT_BIG && how == AU_HOW_OVERRIDE && el == AU_EL_FIRE);
    remove(path);
    au_label_load(NULL);

    // the label reaches the voice
    AuMixer *m = calloc(1, sizeof *m);
    au_mix_init(m);
    AuVoiceDesc d = { &quiet, 0.5F, 0.5F, 1.0F, AU_BUS_SFX, 1, -1, 0.0F, 1, 0, 0 };
    AuCause c;
    au_cause_hint(&c, &kMap, AU_LABEL_STAGE, 7);
    CHECK(au_label_apply(&d, &c, NULL) == AU_LABEL_STAGE && d.label == AU_LABEL_STAGE);
    AuVoice *v = au_voice_get(m, au_voice_start(m, &d));
    CHECK(v && v->label == AU_LABEL_STAGE && v->element == AU_EL_NONE);
    u32 bl[AU_LABEL_COUNT], bh[AU_HOW_COUNT], be[AU_EL_COUNT];
    au_label_counts(bl, bh, be);
    CHECK(bl[AU_LABEL_STAGE] == 1 && bh[AU_HOW_HINT] == 1);
    CHECK(au_label_parse("big") == AU_LABEL_HIT_BIG && au_label_parse("voice_ko") == AU_LABEL_VOICE_KO && au_label_parse("x") < 0);
    CHECK(au_element_parse("psi") == AU_EL_MAGIC && au_element_parse("flower") == AU_EL_GRASS);
    free(m);
    au_label_set_source(NULL, NULL);
    if (failures) {
        fprintf(stderr, "audio_label: %d failures\n", failures);
        return 1;
    }
    printf("audio_label: ok\n");
    return 0;
}
