// sm4sh_artmodel.c — a Smash 4 weapon's own animations (sm4sh_artmodel.h). Render-side.
#include "sm4sh_artmodel.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_motion.h"
#include "sm_be.h"

// The animation's name in "Fit<Fighter><Article>Main[<G><nn>]<Name>.omo" ("" when the entry has none).
static void entry_name(const char *entry, char *out, size_t n)
{
    out[0] = 0;
    const char *p = strstr(entry, "Main");
    size_t len = strlen(entry);
    if (!p || len < 4 || strcmp(entry + len - 4, ".omo")) return;
    p += 4;
    const char *end = entry + len - 4;
    if (end - p >= 3 && isupper((unsigned char)p[0]) && isdigit((unsigned char)p[1]) && isdigit((unsigned char)p[2])) p += 3;
    size_t k = (size_t)(end - p);
    if (k + 1 > n) k = n - 1;
    memcpy(out, p, k);
    out[k] = 0;
}

// Bayonetta's Wicked Weave limbs: a joint their animation lists without rotation keys turns by nothing, not by its rest rotation. Their base
// joint (ArmBaseJ / LegBaseJ, rest (-90, 0, 90) degrees) is keyed in the forward smash's AttackS4S and unkeyed in the up smash's AttackHi4 and
// the down smash's AttackLw4; on its rest turn the up smash's arm lay flat along the floor and the down smash's leg hung level in the air, where
// the game's arm rises straight up out of the floor in front of her and the leg stamps straight down (sidebyside gfx_s4fx_bayonetta_usmash /
// _dsmash 404 .. 424; RotN's turn alone points the joint chain's x up for the arm, down for the leg). Tier 3 from those frames; kept to these
// two articles: other articles (Dedede's hammers, Ike's sword, Corrin's water) and the fighters' own packs list such joints too and are
// unchecked against the rule (claim sm4sh.bayonetta.weave-draw).
static const char *const kUnkeyedRotIdentity[] = { "wickedweavearm", "wickedweaveleg" };

static const Clip *unkeyed_rot_identity(const Clip *c, const u8 *d, u32 size, const Sm4shSkeleton *sk)
{
    if (!c || size < 0x20 || memcmp(d, "OMO ", 4)) return c;
    const u32 nn = be_u16(d + 0x0E), o1 = be_u32(d + 0x14);
    if ((u64)o1 + 16ull * nn > size) return c;
    AnimTrack *t = malloc(sizeof *t * ((size_t)c->ntracks + nn));
    memcpy(t, c->tracks, sizeof *t * c->ntracks);
    u32 n = c->ntracks;
    for (u32 i = 0; i < nn; i++) {
        const u8 *nd = d + o1 + 16 * i;
        const s32 j = sm4sh_skeleton_find_id(sk, be_u32(nd + 4));
        if (j < 0 || (nd[0] & 2) || sk->rq[j][3] > 0.99999F) continue;
        f32 *q = malloc(sizeof *q * 4);
        q[0] = q[1] = q[2] = 0.0F, q[3] = 1.0F;
        t[n++] = (AnimTrack){ .joint = (u16)j, .channel = SM_CH_ROT_Q, .form = SM_TRACK_SAMPLED, .nseg = 1, .sample = q };
    }
    Clip *out = calloc(1, sizeof *out);
    *out = *c;
    out->ntracks = (u16)n;
    out->tracks = t;
    free((void *)c->tracks);
    free((void *)c);
    return out;
}

bool sm4sh_article_motions_load(Sm4shFs *fs, const char *fighter, const char *article, s32 costume, Sm4shArticleMotions *out)
{
    memset(out, 0, sizeof *out);
    char path[256];
    u32 vn = 0, pn = 0;
    snprintf(path, sizeof path, "fighter/%s/model/%s/c%02d/model.vbn", fighter, article, (int)costume);
    u8 *vb = sm4sh_fs_read(fs, path, &vn);
    // (Olimar's Pikmin: every colour's model r / b / w / v is animated by the yellow one's pack, whose names carry a Y; claim sm4sh.pikmin.party)
    const char *pack = !strcmp(fighter, "pikmin") && (!strcmp(article, "r") || !strcmp(article, "b") || !strcmp(article, "w") || !strcmp(article, "v")) ? "y" : article;
    snprintf(path, sizeof path, "fighter/%s/motion/%s/main.pac", fighter, pack);
    u8 *pb = vb ? sm4sh_fs_read(fs, path, &pn) : NULL;
    Sm4shPack pk;
    bool ok = false;
    if (!vb || !pb || !sm4sh_pack_parse(pb, pn, &pk)) goto done;
    out->sk = calloc(1, sizeof *out->sk);
    if (!sm4sh_skeleton_load(vb, vn, out->sk)) {
        free(out->sk);
        out->sk = NULL;
        sm4sh_pack_free(&pk);
        goto done;
    }
    out->hash = calloc(pk.n ? pk.n : 1, sizeof *out->hash);
    out->clip = calloc(pk.n ? pk.n : 1, sizeof *out->clip);
    out->hash_air = calloc(pk.n ? pk.n : 1, sizeof *out->hash_air);
    for (u32 i = 0; i < pk.n; i++) {
        char nm[64];
        entry_name(pk.e[i].name, nm, sizeof nm);
        const Clip *c = sm4sh_clip_load(pk.e[i].data, pk.e[i].size, out->sk, nm[0] ? nm : article, true, NULL);
        if (!c) continue;
        for (u32 k = 0; k < sizeof kUnkeyedRotIdentity / sizeof kUnkeyedRotIdentity[0]; k++)
            if (!strcmp(article, kUnkeyedRotIdentity[k])) c = unkeyed_rot_identity(c, pk.e[i].data, pk.e[i].size, out->sk);
        out->hash[out->n] = nm[0] ? sm4sh_crc32_lower(nm) : 0;
        // (animations named for what they show, not the article's motion: Timber's tree, TreeGrow its motion 0 Appear and TreeDamage its 8 Damage,
        // as sm4sh_match.c's article_model; claim sm4sh.murabito.timber-water)
        // (Mega Man's Leaf Shield: its motions Start, Shield and Fly and their Reverse play SpecialLwStart, SpecialLwLoopFlipL and their
        // Flip, as sm4sh_match.c's kArtAnimAlias for its boxes; claim sm4sh.rockman.leaf-motions. Without them it drew its leaves at rest,
        // stacked on his chest: the 2026-12-20 playtest's note)
        static const struct { const char *article, *anim, *motion; } kAlias[] = {
            { "tree", "TreeGrow", "Appear" }, { "tree", "TreeDamage", "Damage" },
            { "leafshield", "SpecialLwStart", "Start" }, { "leafshield", "SpecialLwStartFlip", "StartReverse" },
            { "leafshield", "SpecialLwLoopFlipL", "Shield" }, { "leafshield", "SpecialLwLoopFlipL", "Fly" },
            { "leafshield", "SpecialLwLoopL", "ShieldReverse" }, { "leafshield", "SpecialLwLoopL", "FlyReverse" },
            // (Rush Coil's animations carry a Rush its motions do not, RushCoilSquat the motion CoilSquat: sm4sh_match.c's anim_prefix "Rush".
            // Without them every motion drew RushCoil, the spring up, the 2026-12-20 playtest's "the dog's animations are broken")
            { "rushcoil", "RushCoil", "Coil" }, { "rushcoil", "RushCoilAir", "CoilAir" }, { "rushcoil", "RushCoilAirSquat", "CoilAirSquat" },
            { "rushcoil", "RushCoilSquat", "CoilSquat" }, { "rushcoil", "RushExit", "Exit" }, { "rushcoil", "RushExitAir", "ExitAir" },
            { "rushcoil", "RushFall", "Fall" }, { "rushcoil", "RushLanding", "Landing" }, { "rushcoil", "RushWait", "Wait" },
        };
        bool named = false;
        for (u32 k = 0; k < sizeof kAlias / sizeof kAlias[0]; k++) {
            if (strcmp(kAlias[k].article, article) || strcmp(kAlias[k].anim, nm)) continue;
            if (!named) out->hash[out->n] = sm4sh_crc32_lower(kAlias[k].motion), named = true;
            else if (out->nalias < sizeof out->alias_hash / sizeof out->alias_hash[0])
                out->alias_hash[out->nalias] = sm4sh_crc32_lower(kAlias[k].motion), out->alias_clip[out->nalias++] = (s32)out->n;
        }
        // (a forward smash's animation is AttackS4S for the motion AttackS4, as the body's and as sm4sh_match.c's article_model reads it for the
        // boxes: claim sm4sh.motion.anim-alias. Bayonetta's Wicked Weave arm has FitBayonettaWickedweaveArmMainC03AttackS4S; without the alias
        // her forward smash drew the arm at rest, a column standing straight up from the floor behind her: the 2026-12-22 playtest's
        // "the fist still wrong")
        const size_t nl = strlen(nm);
        if (nl >= 3 && !strcmp(nm + nl - 3, "S4S") && out->nalias < sizeof out->alias_hash / sizeof out->alias_hash[0]) {
            char base[64];
            snprintf(base, sizeof base, "%.*s", (int)(nl - 1), nm);
            out->alias_hash[out->nalias] = sm4sh_crc32_lower(base), out->alias_clip[out->nalias++] = (s32)out->n;
        }
        if (!strncmp(nm, "Special", 7) && strncmp(nm, "SpecialAir", 10)) {
            char air[80];
            snprintf(air, sizeof air, "SpecialAir%s", nm + 7);
            out->hash_air[out->n] = sm4sh_crc32_lower(air);
        }
        out->clip[out->n++] = c;
    }
    // the default: the unnamed animation, else the one named as the article ("FitSamusMissileMainMissile.omo")
    out->dflt = -1;
    u32 self = sm4sh_crc32_lower(article);
    for (u32 i = 0; i < out->n && out->dflt < 0; i++)
        if (!out->hash[i]) out->dflt = (s32)i;
    for (u32 i = 0; i < out->n && out->dflt < 0; i++)
        if (out->hash[i] == self) out->dflt = (s32)i;
    sm4sh_pack_free(&pk);
    ok = out->n > 0;
done:
    free(vb);
    free(pb);
    if (!ok) sm4sh_article_motions_free(out);
    return ok;
}

void sm4sh_article_motions_free(Sm4shArticleMotions *am)
{
    for (u32 i = 0; i < am->n; i++) sm4sh_clip_free(am->clip[i]);
    free(am->clip);
    free(am->hash);
    free(am->hash_air);
    if (am->sk) sm4sh_skeleton_free(am->sk);
    free(am->sk);
    memset(am, 0, sizeof *am);
}

s32 sm4sh_article_motion(const Sm4shArticleMotions *am, u32 motion_hash)
{
    if (!am || !am->n) return -1;
    for (u32 i = 0; motion_hash && i < am->n; i++)
        if (am->hash[i] == motion_hash) return (s32)i;
    for (u32 i = 0; motion_hash && i < am->nalias; i++)
        if (am->alias_hash[i] == motion_hash) return am->alias_clip[i];
    return am->dflt;
}

s32 sm4sh_article_owner_motion(const Sm4shArticleMotions *am, u32 owner_hash)
{
    if (!am || !am->n || !owner_hash) return -1;
    for (u32 i = 0; i < am->n; i++)
        if (am->hash[i] == owner_hash) return (s32)i;
    for (u32 i = 0; am->hash_air && i < am->n; i++)
        if (am->hash_air[i] == owner_hash) return (s32)i;
    return -1;
}

s32 sm4sh_article_entry_motion(const Sm4shArticleMotions *am, bool left)
{
    if (!am || !am->n) return -1;
    u32 want[2] = { sm4sh_crc32_lower(left ? "EntryL" : "EntryR"), sm4sh_crc32_lower("Entry") };
    for (u32 k = 0; k < 2; k++)
        for (u32 i = 0; i < am->n; i++)
            if (am->hash[i] == want[k]) return (s32)i;
    return -1;
}

bool sm4sh_article_pose_root(const Sm4shFighterModel *m, const Sm4shArticleMotions *am, s32 k, f32 frame, RmMtx34 *world)
{
    if (!am || !am->sk) return false;
    Sm4shSkeleton sk = *am->sk;   // (a shallow copy: no TransN, so the pose keeps its translation)
    sk.trans_n = -1;
    Sm4shArticleMotions a = *am;
    a.sk = &sk;
    return sm4sh_article_pose(m, &a, k, frame, world);
}

bool sm4sh_article_pose(const Sm4shFighterModel *m, const Sm4shArticleMotions *am, s32 k, f32 frame, RmMtx34 *world)
{
    if (!am || !am->sk || k < 0 || (u32)k >= am->n) return false;
    const Clip *c = am->clip[k];
    f32 len = c->length;
    if (len > 0.0F && frame > len) frame -= len * (f32)(s32)(frame / len);   // a weapon's animation loops
    if (frame < 0.0F) frame = 0.0F;
    // the demo pose's evaluation (sm4sh_demo_pose) on the article's skeleton and this clip
    Sm4shDemoClips d;
    memset(&d, 0, sizeof d);
    d.sk = am->sk;
    d.clip[0] = c;
    d.len[0] = len;
    return sm4sh_demo_pose(m, &d, 0, frame, world);
}
