// brawl_motion_share — which skeleton each Brawl fighter's animations are drawn on (the 2026-12-28 playtest: Brawl Luigi's jumps
// showed Mario's nose). SKIPs (77) without the game folder.
//
//   brawl_motion_share [-v]
//
// - Every fighter's animations come from its own folder's motion file; the two that share one are the game's own sharers (Nana plays
//   Popo's, Wario-Man Wario's: brawl_fighters.h).
// - No subaction draws an animation made on another fighter's skeleton: a CHR0 whose bones under HipN hold another fighter's rest
//   translations (constant, off the fighter's own rest by more than 0.05, at the other's within 0.01: five bones or more, and most of
//   those off the own rest) once
//   animation flag 0x10 has kept those bones at their own rest (brawl_clip_rest_translation, as brawl_match.c loads the clips;
//   claim brawl.anim.fixed-bone-trans). The one the game has is listed: Luigi's LightThrowAirLw, Mario's animation without the
//   flag, his stretched nose in the air item throw down (two subactions play it), and Wolf's DownWaitD, whose arms and mouth hold
//   Fox's lengths (five bones; no flag either). Without the flag 91 of Luigi's CHR0s draw his NoseN at Mario's rest.
// - Luigi's JumpF (the playtest's jump) has the flag and draws his NoseN at his own rest.
// (counts are per subaction: a CHR0 two subactions play counts twice)
// -v lists every CHR0 keyed on another skeleton, with or without the flag.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "brawl_fighters.h"
#include "brawl_files.h"
#include "brawl_game.h"
#include "sm_data.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static f32 fabs32(f32 v) { return v < 0.0F ? -v : v; }

static bool under(const BrawlSkeleton *sk, u32 j, s32 hip)
{
    for (s32 a = sk->bone[j].parent; hip >= 0 && a >= 0 && (u32)a < sk->nbones; a = sk->bone[a].parent)
        if (a == hip) return true;
    return false;
}

// The constant translation of bone j in the clip, if every axis that has a track is one constant segment.
static bool const_trans(const Clip *cl, u32 j, const f32 rest[3], f32 out[3])
{
    bool any = false;
    for (int a = 0; a < 3; a++) {
        const AnimTrack *t = anim_find_track(cl, (u16)j, (u8)(SM_CH_TRA_X + a));
        if (t && t->nseg != 1) return false;
        out[a] = t ? anim_track_eval(t, 0.0F) : rest[a];
        any |= t != NULL;
    }
    return any;
}

static bool is_playable(const BrawlFighterFiles *ff) { return strncmp(ff->name, "zako_", 5) != 0; }

int main(int argc, char **argv)
{
    bool verbose = argc > 1 && !strcmp(argv[1], "-v");
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) {
        printf("SKIP: no Brawl game folder (%s)\n", err);
        return 77;
    }
    const BrawlFs *fs = brawl_fs();
    static BrawlSkeleton sk[BRAWL_NFIGHTERS];
    static bool have[BRAWL_NFIGHTERS];
    char path[256];
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (is_playable(&kBrawlFighters[i])) have[i] = brawl_fighter_skeleton(fs, &kBrawlFighters[i], &sk[i], path, sizeof path);

    // the motion files: each fighter's own folder, but the game's two sharers
    for (int i = 0; i < BRAWL_NFIGHTERS; i++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[i];
        if (!is_playable(ff)) continue;
        const char *dir = ff->motion_dir ? ff->motion_dir : ff->dir;
        const char *want = !strcmp(ff->name, "nana") ? "popo" : !strcmp(ff->name, "warioman") ? "wario" : ff->name;
        CHECK(!strcmp(dir, want), "%s: animations from fighter/%s, expected fighter/%s", ff->name, dir, want);
        BrawlMotionFile m;
        CHECK(brawl_motion_open(fs, ff, &m), "%s: no motion file (%s)", ff->name, m.path);
        brawl_motion_close(&m);
    }

    DataArena arena;
    data_arena_init(&arena, 512u << 20);
    int found = 0, unflagged = 0, luigi_nose_mario = 0;
    bool luigi_jumpf = false;
    for (int i = 0; i < BRAWL_NFIGHTERS; i++) {
        const BrawlFighterFiles *ff = &kBrawlFighters[i];
        if (!is_playable(ff) || !have[i] || !strcmp(ff->name, "nana")) continue;
        snprintf(path, sizeof path, "fighter/%s/Fit%s.pac", ff->dir, ff->pac);
        u32 n;
        u8 *pac = brawl_fs_read(fs, path, &n);
        BrawlFighterData f;
        bool ok = pac && brawl_fighter_load(&arena, pac, n, &f);
        free(pac);
        CHECK(ok, "%s: no moveset", ff->name);
        BrawlMotionFile m;
        if (!ok || !brawl_motion_open(fs, ff, &m)) continue;
        s32 hip = brawl_skeleton_find(&sk[i], "HipN"), nose = brawl_skeleton_find(&sk[i], "NoseN");
        for (u32 s = 0; s < f.nsubactions; s++) {
            const char *anim = brawl_subaction_anim(&arena, &f, s);
            DataAddr fl = brawl_subaction_flags(&arena, &f, s);
            u8 flags = fl ? data_ptr(&arena, fl)[1] : 0;
            u32 sz;
            const u8 *chr = anim[0] ? brawl_motion_chr0(&m, anim, &sz) : NULL;
            if (!chr) continue;
            const Clip *raw = brawl_clip_load(&m.bres, chr, sz, &sk[i], NULL);
            const Clip *cl = brawl_clip_load(&m.bres, chr, sz, &sk[i], NULL);
            if (flags & 0x10) brawl_clip_rest_translation(cl, &sk[i]);
            // the donor: the other fighter whose rest the most of this clip's (raw) constant bone translations hold
            int best = -1, bestn = 0, off = 0;   // (off: the clip's constant translations under HipN off the fighter's own rest)
            for (u32 j = 0; raw && j < sk[i].nbones; j++) {
                f32 v[3];
                const f32 *rest = &sk[i].bone[j].trans.x;
                if (under(&sk[i], j, hip) && const_trans(raw, j, rest, v) && fabs32(v[0] - rest[0]) + fabs32(v[1] - rest[1]) + fabs32(v[2] - rest[2]) > 0.05F) off++;
            }
            for (int d = 0; d < BRAWL_NFIGHTERS; d++) {
                if (d == i || !have[d] || !strcmp(kBrawlFighters[d].dir, ff->dir)) continue;
                int k = 0;
                for (u32 j = 0; raw && j < sk[i].nbones; j++) {
                    if (!under(&sk[i], j, hip)) continue;
                    s32 dj = brawl_skeleton_find(&sk[d], sk[i].bone[j].name);
                    f32 v[3];
                    const f32 *rest = &sk[i].bone[j].trans.x;
                    if (dj < 0 || !const_trans(raw, j, rest, v)) continue;
                    const f32 *dr = &sk[d].bone[dj].trans.x;
                    f32 own = fabs32(v[0] - rest[0]) + fabs32(v[1] - rest[1]) + fabs32(v[2] - rest[2]);
                    f32 other = fabs32(v[0] - dr[0]) + fabs32(v[1] - dr[1]) + fabs32(v[2] - dr[2]);
                    if (own > 0.05F && other < 0.01F) k++;
                }
                if (k > bestn) bestn = k, best = d;
            }
            if (bestn >= 5 && 2 * bestn > off) {   // (most of them the other's: Kirby's and Jigglypuff's similar rigs share a few lengths)
                found++;
                // drawn on the other skeleton: its bones under HipN still hold the other's rest after the flag
                int drawn = 0;
                for (u32 j = 0; j < sk[i].nbones; j++) {
                    f32 v[3];
                    const f32 *rest = &sk[i].bone[j].trans.x;
                    if (under(&sk[i], j, hip) && const_trans(cl, j, rest, v) && fabs32(v[0] - rest[0]) + fabs32(v[1] - rest[1]) + fabs32(v[2] - rest[2]) > 0.05F) drawn++;
                }
                if (verbose) printf("  %s %s (sub 0x%03X): %d bones keyed on %s, flag 0x10 %s, %d drawn off rest\n", ff->name, anim, s, bestn,
                                    kBrawlFighters[best].name, flags & 0x10 ? "yes" : "no", drawn);
                if (drawn) {
                    unflagged++;
                    bool expected = (!strcmp(ff->name, "luigi") && !strcmp(anim, "LightThrowAirLw") && !strcmp(kBrawlFighters[best].name, "mario")) ||
                                    (!strcmp(ff->name, "wolf") && !strcmp(anim, "DownWaitD") && !strcmp(kBrawlFighters[best].name, "fox"));
                    CHECK(expected, "%s %s (sub 0x%03X): drawn on %s's skeleton (%d bones)", ff->name, anim, s, kBrawlFighters[best].name, drawn);
                }
            }
            if (!strcmp(ff->name, "luigi") && nose >= 0) {
                f32 v[3], r[3] = { sk[i].bone[nose].trans.x, sk[i].bone[nose].trans.y, sk[i].bone[nose].trans.z };
                if (const_trans(raw, (u32)nose, r, v) && fabs32(v[0] - r[0]) + fabs32(v[1] - r[1]) + fabs32(v[2] - r[2]) > 0.05F) luigi_nose_mario++;
                if (!strcmp(anim, "JumpF")) {
                    luigi_jumpf = true;
                    CHECK(flags & 0x10, "luigi JumpF (sub 0x%03X): no flag 0x10", s);
                    CHECK(!const_trans(cl, (u32)nose, r, v), "luigi JumpF (sub 0x%03X): NoseN still has a translation track", s);
                }
            }
            brawl_clip_free(raw);
            brawl_clip_free(cl);
        }
        brawl_motion_close(&m);
        brawl_fighter_free(&f);
    }
    CHECK(luigi_jumpf, "luigi: no JumpF subaction");
    CHECK(luigi_nose_mario > 50, "luigi: only %d subactions key his NoseN off his rest", luigi_nose_mario);
    CHECK(unflagged == 3, "%d subactions drawn on another fighter's skeleton, expected 3 (Luigi's LightThrowAirLw twice, Wolf's DownWaitD)", unflagged);
    printf("%d subactions play a CHR0 keyed on another fighter's skeleton, %d drawn so (%d of Luigi's key his NoseN off his rest before the flag)\n", found, unflagged,
           luigi_nose_mario);
    for (int i = 0; i < BRAWL_NFIGHTERS; i++)
        if (have[i]) brawl_skeleton_free(&sk[i]);
    data_arena_free(&arena);
    printf("%s\n", s_fail ? "FAIL" : "PASS");
    return s_fail ? 1 : 0;
}
