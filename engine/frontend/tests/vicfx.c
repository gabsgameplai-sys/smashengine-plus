// frontend_vicfx — the victory motions' effects and objects (uisound/vicfxindex.h; app/vicfx.h; docs/ui/victory_fx.md).
//
//   frontend_vicfx
//
//   A. a row as written reads back the same (every column, the raw words);
//   B. the index: its header (another version or none: stale), a game's sets by fighter and motion with their events by
//      frame, a motion that shows nothing (a marker: its set empty), the lookup by the game's kind, a later read of a game
//      replacing its sets and leaving another game's;
//   C. with Melee's disc (else skipped): Melee's collector on its demo rows: Mario's win2 is the fire from the palm (0x411
//      on joint 33 every 6 frames from 24, with its dust), Falco's win2 hides the body from 10 to 52, Link's win1 switches
//      his sword trail on at 19, every fighter's motions are marked; nothing listed is a sound.
//   G. with Ultimate's extracted scripts (<cache>/ultimate/acmd, else skipped): Ultimate's collector (vicfxindex_ult.c): Mario's win2
//      is the fist's fire (an EFFECT_FOLLOW at 21, ended by EFFECT_OFF_KIND at 39) then eight placed puffs every 10 frames from 39,
//      his side taunt makes Cappy (an article) and lists no "null" effect, Link's win1 switches his sword trail on at 19 and off at
//      29, every effect row keeps its call and its place among that script's calls (raw: the backend's replay); Zelda's win3 makes her
//      Phantom and sets its demo motion, her win3_wait its demo_wait (the props models.c draws: claim ult.model.victory-props).
//   D. with Brawl's disc (else skipped): Brawl's collector (vicfxindex_brawl.c) on the demo subactions: Mario's win2 is the fire in
//      his hand (ef_common 25 placed at node 57 as an 11 00, every 14 frames from 20), Link's win1 the sparkle placed at his sword's tip
//      (ef_common 17 as an 11 00 on node 39, 8 up the blade, scale 0.8), Captain Falcon's win1 burst at node -2 goes round his
//      body points (distinct nodes, placed), the waits are marked.
//   E. SSB64's collector (its table from the decomp, no ROM needed): Samus's win1 sparkles on her cannon (joint 16, 60
//      along it) at 19, Link's select motion (Win1) the sword tip's at 5, 25, 60, Ness's win1 the landing dust at 27 and 57,
//      Fox's win1 hand part switched at 85, Mario's wait blinks, every fighter's seven motions found.
//   F. with Smash 4's archive (else skipped): Smash 4's collector: Ganondorf's win1 is his fist's dark fire (a follow request
//      on joint 25 every 5 frames from 0), Link's win1 his sword trail from 19 to 22; a row read back is the command the match
//      parses; the puppet (sm4sh_vfx_puppet on the bind pose) plays the fire about that joint.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "manifest.h"
#include "ult_fighters.h"
#include "vicfxindex.h"
#include <math.h>
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "sm4sh_vfx.h"
#include "vicfxindex_sm4sh.h"

static int fails;
#define CHECK(c, ...)                         \
    do {                                      \
        if (!(c)) {                           \
            printf("FAIL: " __VA_ARGS__);     \
            printf("\n");                     \
            fails++;                          \
        }                                     \
    } while (0)

static void a_rows(void)
{
    VicFxEv e;
    memset(&e, 0, sizeof e);
    snprintf(e.motion, sizeof e.motion, "win2");
    e.frame = 24.0F, e.kind = VICFX_EFFECT, e.follow = VICFX_FOLLOW_GAME, e.end = VICFX_END_CHANGE;
    e.id = 0x411, e.bone = 33, e.off[0] = 3.125F, e.off[1] = -0.5F, e.off[2] = 1.953125F, e.rot[1] = 1.5F, e.scale = 0.75F;
    e.a = 1, e.b = -2;
    snprintf(e.name, sizeof e.name, "fire");
    e.nraw = 3, e.raw[0] = 0x28840000u, e.raw[1] = 0x04110000u, e.raw[2] = 0xFFFF0064u;
    char row[1024], fid[48];
    vicfx_row_text("mario", 7, &e, row, sizeof row);
    VicFxEv r;
    s32 k = -1;
    CHECK(vicfx_row_parse(row, fid, sizeof fid, &k, &r), "a row reads back: %s", row);
    CHECK(!strcmp(fid, "mario") && k == 7 && !strcmp(r.motion, "win2") && r.frame == 24.0F && r.kind == VICFX_EFFECT, "its fighter, kind, motion, frame");
    CHECK(r.id == 0x411 && r.bone == 33 && r.off[0] == 3.125F && r.off[1] == -0.5F && r.rot[1] == 1.5F && r.scale == 0.75F, "its id, bone, offset");
    CHECK(r.follow == VICFX_FOLLOW_GAME && r.end == VICFX_END_CHANGE && r.a == 1 && r.b == -2 && !strcmp(r.name, "fire"), "its follow, end, a, b, name");
    CHECK(r.nraw == 3 && r.raw[0] == 0x28840000u && r.raw[2] == 0xFFFF0064u, "its raw words");
    CHECK(!vicfx_row_parse("# a comment", fid, sizeof fid, &k, &r) && !vicfx_row_parse("", fid, sizeof fid, &k, &r), "comments and blanks are no rows");
}

static void b_index(void)
{
    VicFxTable t;
    vicfx_table_init(&t);
    static const char kStale[] = "# smashengine victory fx index 0 melee\n";
    CHECK(vicfx_table_parse(&t, MGAME_MELEE, kStale, strlen(kStale)) < 0, "another version: stale");
    CHECK(vicfx_table_parse(&t, MGAME_MELEE, "mario\t0\n", 8) < 0, "no header: stale");
    char text[4096];
    int n = snprintf(text, sizeof text, "%s %d melee\n# fighter ...\n", VICFX_INDEX_MAGIC, VICFX_INDEX_VERSION);
    const char *rows[] = {
        "mario\t0\twin2\t30.000\teffect\t1041\t-\t33\t0\t0\t0\t0\t0\t0\t1\t2\t0\t0\t0\t28840000,04110000",
        "mario\t0\twin2\t24.000\teffect\t1041\t-\t33\t0\t0\t0\t0\t0\t0\t1\t2\t0\t0\t0\t28840000,04110000",
        "mario\t0\twin2\t24.000\tface\t-1\t-\t-1\t0\t0\t0\t0\t0\t0\t1\t0\t0\t0\t2\t-",
        "mario\t0\twin1\t0.000\tmarker\t-1\t-\t-1\t0\t0\t0\t0\t0\t0\t1\t0\t0\t0\t0\t-",
        "falco\t22\twin2\t10.000\tvis\t-1\t-\t-1\t0\t0\t0\t0\t0\t0\t1\t0\t0\t2\t1\t-",
    };
    for (u32 i = 0; i < sizeof rows / sizeof rows[0]; i++) n += snprintf(text + n, sizeof text - (size_t)n, "%s\n", rows[i]);
    CHECK(vicfx_table_parse(&t, MGAME_MELEE, text, (size_t)n) == 3, "three sets read");
    const VicFxSet *s = vicfx_table_find(&t, MGAME_MELEE, "mario", "win2");
    CHECK(s && s->n == 3 && s->kind == 0, "mario win2: three events");
    if (s && s->n == 3) {
        CHECK(t.ev[s->first].frame == 24.0F && t.ev[s->first + 1].frame == 24.0F && t.ev[s->first + 2].frame == 30.0F, "by frame");
        CHECK(t.ev[s->first].kind == VICFX_EFFECT && t.ev[s->first + 1].kind == VICFX_FACE, "the same frame's in the file's order");
    }
    s = vicfx_table_find(&t, MGAME_MELEE, "mario", "win1");
    CHECK(s && s->n == 0, "a marker: the motion is there and shows nothing");
    CHECK(vicfx_table_find_kind(&t, MGAME_MELEE, 22, "win2") && vicfx_table_find_kind(&t, MGAME_MELEE, 22, "win2")->n == 1, "by the game's kind");
    CHECK(!vicfx_table_find(&t, MGAME_BRAWL, "mario", "win2") && !vicfx_table_find(&t, MGAME_MELEE, "mario", "win3"), "none elsewhere");
    char brawl[256];
    int bn = snprintf(brawl, sizeof brawl, "%s %d brawl\nmario\t0\twin1\t5.000\teffect\t7\t-\t0\t0\t0\t0\t0\t0\t0\t1\t0\t0\t0\t0\t-\n", VICFX_INDEX_MAGIC,
                      VICFX_INDEX_VERSION);
    CHECK(vicfx_table_parse(&t, MGAME_BRAWL, brawl, (size_t)bn) == 1, "another game's index beside");
    int m = snprintf(text, sizeof text, "%s %d melee\n%s\n", VICFX_INDEX_MAGIC, VICFX_INDEX_VERSION, rows[4]);
    CHECK(vicfx_table_parse(&t, MGAME_MELEE, text, (size_t)m) == 1, "Melee read again");
    CHECK(!vicfx_table_find(&t, MGAME_MELEE, "mario", "win2") && vicfx_table_find(&t, MGAME_MELEE, "falco", "win2"), "... replaces its sets");
    CHECK(vicfx_table_find(&t, MGAME_BRAWL, "mario", "win1") != NULL, "... and keeps Brawl's");
    vicfx_table_free(&t);
}

static const VicFxEv *find_ev(const VicFxList *l, const char *motion, u8 kind, f32 frame)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->ev[i].motion, motion) && l->ev[i].kind == kind && l->ev[i].frame == frame) return &l->ev[i];
    return NULL;
}

static void c_melee(void)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    if (!(gamedata_open(&gp, 1u << MGAME_MELEE) & (1u << MGAME_MELEE))) {
        printf("SKIP: C (no Melee disc)\n");
        return;
    }
    VicFxList l;
    memset(&l, 0, sizeof l);
    s32 found = vicfx_collect_melee(0, "mario", &l, stderr);   // (kMeleeFighters: 0 Mario, 22 Falco, 6 Link)
    CHECK(found == 9, "Mario: nine demo motions (%d)", (int)found);
    u32 fire = 0;
    for (u32 i = 0; i < l.n; i++) fire += !strcmp(l.ev[i].motion, "win2") && l.ev[i].kind == VICFX_EFFECT && l.ev[i].id == 0x411;
    const VicFxEv *e = find_ev(&l, "win2", VICFX_EFFECT, 24.0F);
    CHECK(fire == 11 && e && e->id == 0x411 && e->bone == 33 && e->nraw >= 5 && (e->raw[0] >> 26) == 0x0A, "Mario win2: the palm's fire, 11 from frame 24");
    CHECK(find_ev(&l, "win2", VICFX_EFFECT, 84.0F) != NULL && find_ev(&l, "win3", VICFX_EFFECT, 95.0F) != NULL, "... to 84; win3's landing dust at 95");
    CHECK(find_ev(&l, "selected", VICFX_MARKER, 0.0F) != NULL && find_ev(&l, "wait", VICFX_MARKER, 0.0F) != NULL, "the select rows show nothing");
    vicfx_list_free(&l);
    found = vicfx_collect_melee(22, "falco", &l, stderr);
    const VicFxEv *h = find_ev(&l, "win2", VICFX_VIS, 10.0F), *u = find_ev(&l, "win2", VICFX_VIS, 52.0F);
    CHECK(found > 0 && h && h->a == 2 && h->b == 1 && u && u->a == 2 && u->b == 0, "Falco win2: the body hidden from 10 to 52");
    vicfx_list_free(&l);
    found = vicfx_collect_melee(6, "link", &l, stderr);
    e = find_ev(&l, "win1", VICFX_TRAIL, 19.0F);
    CHECK(found > 0 && e && e->nraw == 1 && (e->raw[0] >> 26) == 0x31, "Link win1: the sword trail from 19");
    vicfx_list_free(&l);
}

static void d_ult(void)
{
    VicFxList l;
    memset(&l, 0, sizeof l);
    s32 found = vicfx_collect_ult(0, "mario", &l, NULL);   // (kUltKindNames: 0 mario, 2 link)
    if (found < 0) {
        printf("SKIP: G (no Ultimate scripts: ultx acmd)\n");
        return;
    }
    CHECK(found >= 5, "Mario: his motions with scripts (%d)", (int)found);
    const VicFxEv *e = find_ev(&l, "win2", VICFX_EFFECT, 21.0F), *off = find_ev(&l, "win2", VICFX_EFFECT_STOP, 39.0F);
    CHECK(e && e->follow == VICFX_FOLLOW && e->scale > 0.59F && e->scale < 0.61F && e->nraw == 2 && e->raw[1] == 0, "Mario win2: the fist's fire follows from 21");
    CHECK(off && e && off->id == e->id, "... ended by its EFFECT_OFF_KIND at 39");
    u32 puffs = 0;
    for (u32 i = 0; i < l.n; i++) puffs += !strcmp(l.ev[i].motion, "win2") && l.ev[i].kind == VICFX_EFFECT && l.ev[i].follow == VICFX_PLACED && l.ev[i].frame >= 39.0F && l.ev[i].frame <= 109.0F;
    CHECK(puffs == 8 && find_ev(&l, "win2", VICFX_EFFECT, 109.0F) && find_ev(&l, "win2", VICFX_EFFECT, 109.0F)->raw[1] == 7, "... eight puffs 39..109, the 8th call of theirs");
    const VicFxEv *cappy = find_ev(&l, "appeal_s", VICFX_PROP, 0.0F);
    CHECK(cappy && !strcmp(cappy->name, "cappy"), "the side taunt makes Cappy (%s)", cappy ? cappy->name : "none");
    bool null_fx = false;
    for (u32 i = 0; i < l.n; i++) null_fx |= l.ev[i].kind == VICFX_EFFECT && l.ev[i].id == 0x25cbfc4f;
    CHECK(!null_fx, "no \"null\" placeholder listed");
    vicfx_list_free(&l);
    found = vicfx_collect_ult(2, "link", &l, NULL);
    const VicFxEv *on = find_ev(&l, "win1", VICFX_TRAIL, 19.0F), *of = find_ev(&l, "win1", VICFX_TRAIL, 29.0F);
    CHECK(found > 0 && on && on->b == 1 && of && of->b == 0, "Link win1: the sword trail 19..29");
    vicfx_list_free(&l);
    s32 zk = -1;
    for (s32 k = 0; k < ULT_NKINDS && zk < 0; k++)
        if (!strcmp(kUltKindNames[k], "zelda")) zk = k;
    found = vicfx_collect_ult(zk, "zelda", &l, NULL);
    bool made = false, demo = false, wait = false;
    for (u32 i = 0; i < l.n; i++) {
        const VicFxEv *p = &l.ev[i];
        if (p->kind != VICFX_PROP) continue;
        made |= !strcmp(p->motion, "win3") && !strcmp(p->name, "phantom") && p->a == 0;
        demo |= !strcmp(p->motion, "win3") && !strcmp(p->name, "phantom:0x04d642dfa0");        // (hash40 "demo")
        wait |= !strcmp(p->motion, "win3_wait") && !strcmp(p->name, "phantom:0x098aa7fe90");   // ("demo_wait")
    }
    CHECK(found > 0 && made && demo && wait, "Zelda win3: her Phantom, its demo, then demo_wait");
    vicfx_list_free(&l);
}

static void d_brawl(void)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    if (!(gamedata_open(&gp, 1u << MGAME_BRAWL) & (1u << MGAME_BRAWL))) {
        printf("SKIP: D (no Brawl disc)\n");
        return;
    }
    VicFxList l;
    memset(&l, 0, sizeof l);
    s32 found = vicfx_collect_brawl(0x00, "mario", &l, stderr);   // (ftKinds: 0 Mario, 2 Link, 9 Captain Falcon)
    CHECK(found >= 8, "Mario: the demo motions found (%d)", (int)found);
    u32 fire = 0;
    for (u32 i = 0; i < l.n; i++) fire += !strcmp(l.ev[i].motion, "win2") && l.ev[i].kind == VICFX_EFFECT && l.ev[i].id == 25;
    const VicFxEv *e = find_ev(&l, "win2", VICFX_EFFECT, 20.0F);
    CHECK(fire == 6 && e && e->id == 25 && e->bone == 57 && e->a == 0x1100 && e->follow == VICFX_PLACED && find_ev(&l, "win2", VICFX_EFFECT, 90.0F),
          "Mario win2: the fire in his hand, 6 from frame 20 to 90 (%u)", (unsigned)fire);
    CHECK(find_ev(&l, "wait", VICFX_MARKER, 0.0F) != NULL && find_ev(&l, "win2_wait", VICFX_MARKER, 0.0F) != NULL, "the waits show nothing");
    for (u32 i = 0; i < l.n; i++) CHECK(l.ev[i].kind != VICFX_EFFECT || (l.ev[i].raw[0] >> 24) == 0x11, "Mario: an effect row is a module 11 command");
    vicfx_list_free(&l);
    found = vicfx_collect_brawl(0x02, "link", &l, stderr);
    e = find_ev(&l, "win1", VICFX_EFFECT, 18.0F);
    CHECK(found > 0 && e && e->id == 17 && e->bone == 39 && e->a == 0x1100 && e->follow == VICFX_PLACED && e->off[1] == 8.0F && e->scale > 0.79F && e->scale < 0.81F && e->nraw == 7,
          "Link win1: the sparkle at the sword's tip at 18");
    vicfx_list_free(&l);
    found = vicfx_collect_brawl(0x09, "captain_falcon", &l, stderr);
    s32 nodes[16], nn = 0, burst = 0;
    for (u32 i = 0; i < l.n; i++) {
        const VicFxEv *b = &l.ev[i];
        if (strcmp(b->motion, "win1") || b->kind != VICFX_EFFECT || b->frame != 26.0F || b->id != 0xA000A) continue;
        burst++;
        CHECK(b->bone >= 0 && b->a == 0x1100, "Falcon win1: a body point request is placed on a node (%d)", (int)b->bone);
        bool seen = false;
        for (s32 k = 0; k < nn; k++) seen = seen || nodes[k] == b->bone;
        if (!seen && nn < 16) nodes[nn++] = b->bone;
    }
    CHECK(found > 0 && burst == 10 && nn >= 5, "Falcon win1: 10 requests at node -2 over his body points (%d, %d nodes)", (int)burst, (int)nn);
    vicfx_list_free(&l);
}

static void d_ssb64(void)
{
    VicFxList l;
    memset(&l, 0, sizeof l);
    s32 found = vicfx_collect_ssb64(3, "samus", &l, stderr);   // (nFTKind: 3 Samus, 5 Link, 11 Ness, 1 Fox, 0 Mario)
    const VicFxEv *e = find_ev(&l, "win1", VICFX_EFFECT, 19.0F);
    CHECK(found == 7 && e && e->id == 31 && e->bone == 16 && e->off[0] == 60.0F && e->nraw == 4 && (e->raw[0] >> 26) == 38,
          "Samus win1: SparkleWhiteScale on joint 16 at 19 (%d)", (int)found);
    CHECK(find_ev(&l, "selected", VICFX_MARKER, 0.0F) != NULL, "Samus's select motion (Win4) shows nothing");
    vicfx_list_free(&l);
    found = vicfx_collect_ssb64(5, "link", &l, stderr);
    u32 tip = 0;
    for (u32 i = 0; i < l.n; i++) tip += !strcmp(l.ev[i].motion, "selected") && l.ev[i].kind == VICFX_EFFECT && l.ev[i].id == 31 && l.ev[i].bone == 11;
    e = find_ev(&l, "selected", VICFX_EFFECT, 60.0F);
    CHECK(tip == 3 && e && e->off[2] == 180.0F && find_ev(&l, "win1", VICFX_EFFECT, 5.0F), "Link selected (Win1): the sword tip's sparkle at 5, 25, 60");
    vicfx_list_free(&l);
    found = vicfx_collect_ssb64(11, "ness", &l, stderr);
    e = find_ev(&l, "win1", VICFX_EFFECT, 27.0F);
    CHECK(e && e->id == 11 && e->bone == 0 && find_ev(&l, "win1", VICFX_EFFECT, 57.0F), "Ness win1: DustLight at 27 and 57");
    vicfx_list_free(&l);
    found = vicfx_collect_ssb64(1, "fox", &l, stderr);
    e = find_ev(&l, "win1", VICFX_PART, 85.0F);
    CHECK(e && e->a == 17 && e->b == -1, "Fox win1: joint 17's part hidden at 85");
    vicfx_list_free(&l);
    found = vicfx_collect_ssb64(0, "mario", &l, stderr);
    u32 blinks = 0, effects = 0;
    for (u32 i = 0; i < l.n; i++) blinks += !strcmp(l.ev[i].motion, "wait") && l.ev[i].kind == VICFX_FACE, effects += l.ev[i].kind == VICFX_EFFECT;
    CHECK(blinks >= 8 && effects == 0 && find_ev(&l, "selected", VICFX_MARKER, 0.0F), "Mario: the wait's blinks, no effects (%u)", blinks);
    vicfx_list_free(&l);
    CHECK(vicfx_collect_ssb64(12, "x", &l, NULL) < 0, "no demo motions past the twelve");
    vicfx_list_free(&l);
}

static void d_sm4sh(void)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    if (!(gamedata_open(&gp, 1u << MGAME_SM4SH) & (1u << MGAME_SM4SH)) || !sm4sh_loader_fs()) {
        printf("SKIP: D (no Smash 4 archive)\n");
        return;
    }
    VicFxList l;
    memset(&l, 0, sizeof l);
    s32 found = vicfx_collect_sm4sh(20, "ganondorf", &l, stderr);   // (kSm4shKindNamesV117: 20 ganon, 5 link)
    u32 fire = 0;
    for (u32 i = 0; i < l.n; i++) fire += !strcmp(l.ev[i].motion, "win1") && l.ev[i].kind == VICFX_EFFECT && l.ev[i].bone == 25;
    const VicFxEv *e = find_ev(&l, "win1", VICFX_EFFECT, 0.0F), *e5 = find_ev(&l, "win1", VICFX_EFFECT, 5.0F);
    CHECK(found >= 3 && fire >= 11 && e && e5 && e->follow == VICFX_FOLLOW && e->id == e5->id, "Ganondorf win1: the fist's fire every 5 frames from 0 (%d motions, %u)",
          (int)found, fire);
    Sm4shVfxCmd c;
    CHECK(e && vicfx_sm4sh_cmd(e, &c) && c.verb == S4VFX_VERB_FOLLOW && c.joint == 25 && c.id == (u32)e->id && fabsf(c.pos[1] - e->off[1]) < 1e-4F,
          "a row reads back as the match's command");
    // the puppet: the bind pose, the fire fired at frame 0 and stepped, drawn about the joint
    Sm4shFighterModel *fm = calloc(1, sizeof *fm);
    char err[160] = "";
    if (e && fm && sm4sh_fighter_model_import(sm4sh_loader_fs(), "ganon", 0, fm, err, sizeof err)) {
        Sm4shVfxSetup st;
        memset(&st, 0, sizeof st);
        Sm4shVfx *v = sm4sh_vfx_create(&st, NULL);
        Mat43 *bone = calloc(fm->nbones, sizeof *bone);
        for (u32 b = 0; b < fm->nbones; b++)
            for (int k = 0; k < 4; k++)
                for (int r = 0; r < 3; r++) bone[b].m[k][r] = fm->bind[b].m[r][k];
        Sm4shVfxPuppet pp = { "ganon", bone, (const char (*)[64])fm->bone_name, fm->nbones };
        sm4sh_vfx_puppet(v, &pp);
        f32 j[3];
        const bool have = sm4sh_vfx_puppet_joint(v, 25, j);
        sm4sh_vfx_puppet_cmd(v, &c);
        for (int k = 0; k < 3; k++) sm4sh_vfx_puppet_step(v);
        Sm4shVfxStats s = sm4sh_vfx_stats(v);
        CHECK(have && s.started == 1 && s.live == 1, "the puppet starts the fire on joint 25 (%d, %u started, %u live)", (int)have, s.started, s.live);
        VfxView view;
        const f32 id[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        vfx_view_from_gl(&view, id, id, 512, 512);
        VfxDrawList dl;
        memset(&dl, 0, sizeof dl);
        sm4sh_vfx_puppet_draw(v, &view, &dl);
        f32 mn[3] = { 1e30F, 1e30F, 1e30F }, mx[3] = { -1e30F, -1e30F, -1e30F };
        for (u32 i = 0; i < dl.nv; i++)
            for (int k = 0; k < 3; k++) mn[k] = fminf(mn[k], dl.v[i].pos[k]), mx[k] = fmaxf(mx[k], dl.v[i].pos[k]);
        const bool near = dl.nv && mn[0] < j[0] + 12.0F && mx[0] > j[0] - 12.0F && mn[1] < j[1] + 12.0F && mx[1] > j[1] - 12.0F;
        CHECK(near, "the fire is drawn about the joint (%u vertices, joint %.1f %.1f %.1f, [%.1f %.1f] .. [%.1f %.1f])", (unsigned)dl.nv, (double)j[0],
              (double)j[1], (double)j[2], (double)mn[0], (double)mn[1], (double)mx[0], (double)mx[1]);
        sm4sh_vfx_puppet_reset(v);
        CHECK(sm4sh_vfx_stats(v).live == 0, "a reset ends it");
        vfx_dl_free(&dl);
        free(bone);
        sm4sh_vfx_game(v).destroy(v);
        sm4sh_fighter_model_free(fm);
    } else CHECK(0, "Ganondorf's model: %s", err);
    free(fm);
    vicfx_list_free(&l);
    found = vicfx_collect_sm4sh(5, "link", &l, stderr);
    e = find_ev(&l, "win1", VICFX_TRAIL, 19.0F);
    const VicFxEv *off = find_ev(&l, "win1", VICFX_TRAIL, 22.0F);
    CHECK(found > 0 && e && e->b == 1 && off && off->b == 0 && vicfx_sm4sh_cmd(e, &c) && c.verb == S4VFX_VERB_TRAIL && c.len > 0,
          "Link win1: the sword trail from 19 to 22");
    vicfx_list_free(&l);
}

int main(void)
{
    a_rows();
    b_index();
    c_melee();
    d_ult();
    d_brawl();
    d_ssb64();
    d_sm4sh();
    if (fails) printf("frontend_vicfx: %d failed\n", fails);
    else printf("frontend_vicfx: ok\n");
    return fails ? 1 : 0;
}
