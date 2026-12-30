// sm4sh_artmodel.c — a Smash 4 weapon's own animations (sm4sh_artmodel.h). Render-side.
#include "sm4sh_artmodel.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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
    snprintf(path, sizeof path, "fighter/%s/model/%s/c%02d/model.vbn", fighter, article, (int)sm4sh_costume_colour(fighter, costume));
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
            // (the felled tree: its motions 12 and 16 (one name's hash 0x4980BA5B, no name found for it) play TreeCutR, its 20 TreeCutDown (hash
            // 0xA50E7DB6): a "#hex" is the hash itself; TreeCutL, the other side's fall, has no motion of its own to key and is not drawn; claim sm4sh.murabito.tree-chop)
            { "tree", "TreeCutR", "#4980ba5b" }, { "tree", "TreeCutDown", "#a50e7db6" },
            { "leafshield", "SpecialLwStart", "Start" }, { "leafshield", "SpecialLwStartFlip", "StartReverse" },
            { "leafshield", "SpecialLwLoopFlipL", "Shield" }, { "leafshield", "SpecialLwLoopFlipL", "Fly" },
            { "leafshield", "SpecialLwLoopL", "ShieldReverse" }, { "leafshield", "SpecialLwLoopL", "FlyReverse" },
            // (Rush Coil's animations carry a Rush its motions do not, RushCoilSquat the motion CoilSquat: sm4sh_match.c's anim_prefix "Rush".
            // Without them every motion drew RushCoil, the spring up, the 2026-12-20 playtest's "the dog's animations are broken")
            { "rushcoil", "RushCoil", "Coil" }, { "rushcoil", "RushCoilAir", "CoilAir" }, { "rushcoil", "RushCoilAirSquat", "CoilAirSquat" },
            { "rushcoil", "RushCoilSquat", "CoilSquat" }, { "rushcoil", "RushExit", "Exit" }, { "rushcoil", "RushExitAir", "ExitAir" },
            { "rushcoil", "RushFall", "Fall" }, { "rushcoil", "RushLanding", "Landing" }, { "rushcoil", "RushWait", "Wait" },
            // (Fox's and Falco's blaster: its three animations are its motions 0 .. 2 (motion.mtable), which the owner's SpecialNStart, SpecialNLoop
            // and SpecialNEnd set with Set_Anchored_Article_Action(0, 0 / 1 / 2); drawn as a prop by the owner's motion (sm4sh_article_owner_motion),
            // these name the owner's motions, ground and air, that play each. Without them the gun never showed: the 2026-12-28 playtest's
            // "blaster is missing from neutral special")
            { "blaster", "BlasterOpen", "SpecialNStart" }, { "blaster", "BlasterOpen", "SpecialAirNStart" },
            { "blaster", "BlasterLoop", "SpecialNLoop" }, { "blaster", "BlasterLoop", "SpecialAirNLoop" },
            { "blaster", "BlasterClose", "SpecialNEnd" }, { "blaster", "BlasterClose", "SpecialAirNEnd" },
        };
        bool named = false;
        for (u32 k = 0; k < sizeof kAlias / sizeof kAlias[0]; k++) {
            if (strcmp(kAlias[k].article, article) || strcmp(kAlias[k].anim, nm)) continue;
            const u32 ah = kAlias[k].motion[0] == '#' ? (u32)strtoul(kAlias[k].motion + 1, NULL, 16) : sm4sh_crc32_lower(kAlias[k].motion);
            if (!named) out->hash[out->n] = ah, named = true;
            else if (out->nalias < SM4SH_ART_ALIASES)
                out->alias_hash[out->nalias] = ah, out->alias_clip[out->nalias++] = (s32)out->n;
        }
        // (a forward smash's animation is AttackS4S for the motion AttackS4, as the body's and as sm4sh_match.c's article_model reads it for the
        // boxes: claim sm4sh.motion.anim-alias. Bayonetta's Wicked Weave arm has FitBayonettaWickedweaveArmMainC03AttackS4S; without the alias
        // her forward smash drew the arm at rest, a column standing straight up from the floor behind her: the 2026-12-22 playtest's
        // "the fist still wrong")
        const size_t nl = strlen(nm);
        if (nl >= 3 && !strcmp(nm + nl - 3, "S4S") && out->nalias < SM4SH_ART_ALIASES) {
            char base[64];
            snprintf(base, sizeof base, "%.*s", (int)(nl - 1), nm);
            out->alias_hash[out->nalias] = sm4sh_crc32_lower(base), out->alias_clip[out->nalias++] = (s32)out->n;
        }
        // (an animation named after the article is its motion without the name: Zelda's Phantom plays FitZeldaPhantomMainPhantomAttackS for its
        // motion AttackS, as sm4sh_match.c's article_model reads it for the boxes. Without the alias it drew its model at rest, in the bind pose
        // through every attack while it slid: the 2026-12-28 playtest's "stuck in T pose and does not animate"; claim sm4sh.zelda.phantom-draw)
        const size_t al = strlen(article);
        if (al && nl > al && !strncasecmp(nm, article, al) && isupper((unsigned char)nm[al]) && out->nalias < SM4SH_ART_ALIASES)
            out->alias_hash[out->nalias] = sm4sh_crc32_lower(nm + al), out->alias_clip[out->nalias++] = (s32)out->n;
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

// An item's animations (item/<cat>/<name>/motion/body/main/*.omo, one file each), named Itm<Name><Motion>Mot.omo ("ItmBombheiWalkMot.omo" the
// motion "walk"; Mechakoopa's "ItmMechakoopaD03itemmechakoopamoveMot.omo" the motion "move"); the item's motion.mtable hash is CRC-32 of the
// lowercase motion name. A file with no motion in its name ("ItmBoomerangMot.omo") plays for every motion. Claim sm4sh.item.motions-draw.
typedef struct ItemOmos { char path[48][160]; u32 n; } ItemOmos;
static void item_omo(const char *path, u32 size, u32 flags, void *user)
{
    (void)size, (void)flags;
    ItemOmos *o = user;
    const size_t l = strlen(path);
    if (l > 4 && !strcmp(path + l - 4, ".omo") && o->n < 48 && l < sizeof o->path[0]) snprintf(o->path[o->n++], sizeof o->path[0], "%s", path);
}

bool sm4sh_item_motions_load(Sm4shFs *fs, const char *cat, const char *name, Sm4shArticleMotions *out)
{
    memset(out, 0, sizeof *out);
    char path[256], key[64], key2[80];
    snprintf(path, sizeof path, "item/%s/%s/model/body/c00/model.vbn", cat, name);
    u32 vn = 0;
    u8 *vb = sm4sh_fs_read(fs, path, &vn);
    if (!vb) return false;
    out->sk = calloc(1, sizeof *out->sk);
    if (!sm4sh_skeleton_load(vb, vn, out->sk)) {
        free(out->sk), free(vb);
        out->sk = NULL;
        return false;
    }
    free(vb);
    static ItemOmos o;   // (render-side loader, one at a time)
    o.n = 0;
    snprintf(path, sizeof path, "item/%s/%s/motion/body/main/", cat, name);
    sm4sh_fs_walk_prefix(fs, path, item_omo, &o);
    snprintf(key, sizeof key, "itm%s", name);
    snprintf(key2, sizeof key2, "d03item%s", name);
    for (char *q = key; *q; q++) *q = (char)tolower((unsigned char)*q);
    for (char *q = key2; *q; q++) *q = (char)tolower((unsigned char)*q);
    out->hash = calloc(o.n ? o.n : 1, sizeof *out->hash);
    out->clip = calloc(o.n ? o.n : 1, sizeof *out->clip);
    out->hash_air = calloc(o.n ? o.n : 1, sizeof *out->hash_air);
    out->dflt = -1;
    for (u32 i = 0; i < o.n; i++) {
        const char *base = strrchr(o.path[i], '/');
        base = base ? base + 1 : o.path[i];
        char low[128], nm[64];
        size_t k = 0;
        for (; base[k] && k + 1 < sizeof low; k++) low[k] = (char)tolower((unsigned char)base[k]);
        low[k] = 0;
        const size_t ll = strlen(low);
        if (ll < 7 || strcmp(low + ll - 7, "mot.omo") || strncmp(low, key, strlen(key))) continue;
        const char *p = low + strlen(key);
        if (!strncmp(p, key2, strlen(key2))) p += strlen(key2);
        const size_t nl = (size_t)(low + ll - 7 - p);
        if (nl + 1 > sizeof nm) continue;
        memcpy(nm, p, nl), nm[nl] = 0;
        u32 dn = 0;
        u8 *d = sm4sh_fs_read(fs, o.path[i], &dn);
        const Clip *c = d ? sm4sh_clip_load(d, dn, out->sk, nl ? nm : name, true, NULL) : NULL;
        free(d);
        if (!c) continue;
        out->hash[out->n] = nl ? sm4sh_crc32_lower(nm) : 0;
        if (!nl && out->dflt < 0) out->dflt = (s32)out->n;
        out->clip[out->n++] = c;
    }
    if (!out->n) {
        sm4sh_article_motions_free(out);
        return false;
    }
    return true;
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
    for (u32 i = 0; i < am->nalias; i++)   // (the blaster's air motions: kAlias)
        if (am->alias_hash[i] == owner_hash) return am->alias_clip[i];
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

// The game's draw log of sp_toonlink_r2 (R4-S4-TOONGW): the boomerang's root matrix is the same on every frame of each phase (thrown to the right: 326 ..
// 388 out, 389 .. back), and the bone its mesh and effects ride turns about the model's x, 20 degrees every tick out and back (326, 327, 329, 332: 20, 40,
// 80, 140 ...), counter-clockwise seen from the camera. Its x leans 22 degrees down from the camera's axis going out (its disc faces the camera) and stands
// nearly upright coming back (the disc near level). Thrown to the left: the frame mirrored in x and its x turned over (a rotation still), turning clockwise.
#define BOOMERANG_SPIN 0.34907F   // (20 degrees a tick, radians)
static const f32 kBoomerangFrame[2][3][3] = {
    { { 0.02F, -0.37F, 0.93F }, { -0.96F, -0.26F, -0.08F }, { 0.27F, -0.89F, -0.37F } },
    { { 0.06F, -0.88F, 0.47F }, { -0.97F, -0.16F, -0.19F }, { 0.24F, -0.44F, -0.86F } },
};

bool sm4sh_boomerang_frame(s32 status, f32 t, s32 lr, f32 out[3][3])
{
    if (status != 2 && status != 3) return false;
    const f32(*fr)[3] = kBoomerangFrame[status == 3];
    const f32 sl = lr < 0 ? -1.0F : 1.0F, ang = BOOMERANG_SPIN * t, cs = cosf(ang), sn = sinf(ang);
    for (int r = 0; r < 3; r++) {
        const f32 mr = r == 0 ? sl : 1.0F;   // (the world's x mirrored facing left; the model's x turned over with it)
        const f32 c1 = fr[1][r] * mr, c2 = fr[2][r] * mr;
        out[0][r] = fr[0][r] * mr * sl, out[1][r] = cs * c1 + sn * c2, out[2][r] = cs * c2 - sn * c1;
    }
    return true;
}
