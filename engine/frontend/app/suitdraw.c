// suitdraw.c — the suits and the sunglasses in a match (suitdraw.h). Presentation only.
#include "suitdraw.h"
#include "partner.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "decalbox.h"
#include "eyeline.h"
#include "importer.h"
#include "skinlabel.h"
#include "sm_cache.h"
#include "studio.h"
#include "brawl_fighters.h"
#include "manifest.h"
#include "melee_skin.h"
#include "models.h"
#include "ssb64_skin.h"
#include "suit.h"
#include "theme.h"
#include "brawl_model.h"
#include "melee_model.h"
#include "ssb64_model.h"
#include "sm_wide.h"
#ifdef SM_HAVE_SM4SH
#include "sm4sh_model.h"
#endif
#include "ult_model.h"
#include "weebart.h"

#define SD_MAX 48            // fighter costumes kept
#define SD_ENTS 64           // entities with a skirt
#define SD_OVERSIZE 1.5F     // the shirt's default push, a multiple of the suit's
#define SD_DECAL_SHADE 0.45F // the decal tee's share of the body's shading (suit_mask_build's shade)
#define SD_DECAL_BULGE 0.30F // the decal tee's bulge: the picture magnified where the body comes toward the viewer (x its depth / height)
// The decal tee's picture: its face box's centre at the chest (SD_DECAL_CHEST down the tee's front frame at the reference pose), carried by
// the fighter's root joint; its height a fixed share of the fighter's rest-pose height H: the face SD_DECAL_FACE x H tall, the whole
// picture kept between SD_DECAL_MIN and SD_DECAL_MAX x H (a close-up's face smaller, a full-length picture's larger); a picture with
// no face found SD_DECAL_NOFACE x H tall, its centre at the chest. Either way at least SD_DECAL_WIDTH x the chest's width wide (a round
// body: one picture across it, not its mirror images side by side).
#define SD_DECAL_CHEST 0.40F
#define SD_DECAL_FACE 0.30F
#define SD_DECAL_MIN 0.80F
#define SD_DECAL_MAX 2.00F
#define SD_DECAL_NOFACE 1.00F
#define SD_DECAL_WIDTH 1.00F
#define SD_DECAL_FADE 0.06F  // the picture's frame faded out over this share of its width / height (it no longer mirrors: no hard edge on the body)
#define SD_SKIRT_PAL ((SUIT_SKIRT_CHAINS + 1) * (SUIT_SKIRT_SEGS + 1))

enum { SD_QUEUED, SD_BUILDING, SD_BUILT, SD_READY, SD_NONE };

struct SuitDrawn {
    const StudioBackend *be;
    char fighter[32];
    int slot;
    u32 gen;                 // the props' generation it was built for
    int st;
    char shirt[512];         // the shirt's picture (weebart: this fighter's, in this game), "" none
    f32 face[4];             // its face box (weebart.h WeebArt.face: x, y, w, h of the picture; w 0: none, the centre)
    char cut[512];           // the decal tee's cut-out of that picture (weebart.h WeebArt.cut: the character's matte), "" none (drawn whole)
    u32 used;                // the frame it was last asked for
    // the worker's results (CPU), then the GPU's
    RmModel shell_rm, skirt_rm, glasses_rm;
    bool have_shell, have_skirt, have_glasses;
    MeshGpu *shell, *skirt;
    u8 *dhide;               // [nd] hidden while suited
    u32 nd;
    u8 *shide;               // [nshide] the palette slots collapsed while suited (the cloth in the body's own draws)
    u32 nshide;
    bool any_hidden;
    f32 (*scen)[3];          // [nshide] the slots' centres (suit_slot_centres: where a collapsed slot goes)
    u32 *slead;              // [nshide] each collapsed slot's piece's lead slot (suit_slot_leads: whose centre it goes to)
    RmModel shoes_rm;        // the shoes of a hidden dress (suit_shoes_build)
    bool have_shoes;
    MeshGpu *shoes;
    SuitSkirtDesc skirt_d;
    RmMtx34 *ref_world;      // the reference pose's joints (the skirt's rest frame)
    u32 nref;
    s32 glasses_slot;
    Mat43 glasses_local;
    s32 head_joint;          // a root-slot anchor carried into this joint (the head's, by name): -1 none
    Mat43 head_local;        // the glasses' frame in that joint's space at the wait pose
    SuitDecalFrame print;    // the tee's picture's frame at the reference pose (suitdraw_print_frame: the shirt sheets' close-up)
    // the decal tee (mode = "decal"): the mask with the picture, the points its extent is measured on each frame, the picture's
    // width / height
    RmModel mask_rm;
    bool have_mask;
    MeshGpu *mask;
    SuitMaskInfo *mi;
    f32 aspect;
    s32 root;                // the joint the picture rides with (the skeleton's root: the fighter's position and facing), -1 none
    f32 chest[3];            // the chest in that joint's space at the reference pose (the face box's centre goes there)
    f32 chest_w[3];          // the old rule's chest in world at the reference pose (the placement's vertical)
    Mat43 root_ref;          // the root joint's matrix at the reference pose
    f32 root_scale;          // that joint's scale at the reference pose (the fighter drawn bigger or smaller: the picture with it)
    f32 body_h;              // the fighter's height at the reference pose (the bake's: the picture's size)
    f32 body_w;              // its chest's width there (the tee's front frame's; 0 none): the picture at least as wide
    f32 pic_h;               // the placement rule's picture height at the reference pose (0: the old rule, $SM_SHIRT_DECAL_OLDPLACE)
    f32 pic_w;               // its width there (a decal box's fit can stretch the picture: suit_decal_fit); 0: pic_h x the picture's aspect
    f32 pic_uv[2];           // the picture's point at the chest (the face box's centre)
    f32 region[3];           // the shirt region at the reference pose: its top, bottom (world y) and width (the log)
    // the decal boxes (data/suits/decal_boxes.toml): the box's side ('f' front, 'b' back, '2' both, 0 none), and with both the back's
    // own mask and place (the front's are the fields above)
    char box_side;
    RmModel mask2_rm;
    bool have_mask2;
    MeshGpu *mask2;
    f32 chest2[3], pic_h2, pic_w2, pic_uv2[2];
    f32 cloth[3];            // the clothes' mean colour under the mask (suit_cloth_colour)
    f32 waist_y, hem_y;
    SuitDecalFrame frames[SUIT_DECALS];   // the suit's detail frames at the reference pose (suitdraw_suit_frames: the prop studio's handles)
    f32 ref_floor, ref_height;            // the reference pose's floor and height (the bake's)
    // the box's fit inputs (suitdraw_decal_refit: a new face box placed again without a build): each side's box centre at the reference
    // pose, its box, the fit's mode; k0 the first mask's side (-1: no box, the rule's place)
    f32 bc[2][3], bbox[2][4];
    s32 fit, k0;
    // the projection's joints (sd_decal_keep; the prop studio lists them): names, classes (SUIT_DJ_*), whether the picture goes on them,
    // the override that decided it (0 the class, 1 keep, 2 cut), their vertices
    s32 dj_n;
    char (*dj_name)[32];
    u8 *dj_cls, *dj_in, *dj_ov;
    u32 *dj_vc;
    char log[320];
};

typedef struct SdSkirt {
    const SuitDrawn *owner;
    SuitSkirt *s;
    u32 tick;
    bool live;
} SdSkirt;

static struct {
    bool suit, glasses;
    u8 glasses_style;        // eyeline.h EYE_GLASSES_*: kind = "sunglasses" (style default "shades") or kind = "glasses" (default "round")
    bool shirt;              // kind = "shirt": the oversized t-shirt with the fighter's art (weebart.h), only for fighters that have art
    bool decal;              // its mode = "decal": no shell, the picture as a billboard inside the chest's mask (suit.h suit_mask_build)
    u8 decal_mask;           // its mask: SD_MASK_UPPER "upper" (the default: from the crotch up, the sleeves to the elbows), SD_MASK_BODY "body" (the
                             // whole body but the head, hands, feet), SD_MASK_CHEST "chest" (the chest's box only)
    u8 finish;               // its finish (suit.h SUIT_FIN_*: the theme's finish = "...", $SM_SHIRT_FINISH over it; default "print")
    f32 oversize;            // the shirt's push over the suit's (a multiple of the default offset)
    char shirt_dir[512];     // the art's folder (weebart_set_dir)
    char pics_dir[640];      // the folder weebart reads: the shirt's, else the partner's (partner.h), else none
    char set[32];
    u32 gen;
    Importer *imp;
    char suits_dir[700], anchors_dir[700];
    SuitDrawn *e[SD_MAX];
    int ne;
    SdSkirt ent[SD_ENTS];
    u32 frame;
    SDL_Thread *thr;
    SDL_AtomicInt busy;      // the worker holds a job
    SuitDrawn *job;
    MeshGpu *glasses_gpu[EYE_GLASSES_STYLES];
    const MeshGpu *skip_g;
} SD;

static void sd_free(SuitDrawn *s);

static void sd_drop_all(void)
{
    for (int i = 0; i < SD.ne; i++)
        if (SD.e[i] != SD.job) sd_free(SD.e[i]), SD.e[i] = NULL;
    int k = 0;
    for (int i = 0; i < SD.ne; i++)
        if (SD.e[i]) SD.e[k++] = SD.e[i];
    SD.ne = k;
    for (int i = 0; i < SD_ENTS; i++) suit_skirt_free(SD.ent[i].s), memset(&SD.ent[i], 0, sizeof SD.ent[i]);
}

enum { SD_MASK_UPPER, SD_MASK_BODY, SD_MASK_CHEST };

// $SM_SHIRT_DECAL_MIRROR=1: the decal tee as before the cut-outs (the whole picture, mirrored past its edges), for comparing.
static bool sd_decal_mirror(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("SM_SHIRT_DECAL_MIRROR");
        on = e && e[0] == '1';
    }
    return on != 0;
}

static void sd_set(bool suit, const char *set, bool glasses, bool shirt, f32 oversize, const char *art_dir, bool decal, u8 mask, u8 finish)
{
    // (the glasses' style: suitdraw_set_glasses_style, set before this by suitdraw_set_props; only the mesh drawn changes, nothing to rebuild)
    if (!set || !set[0]) set = shirt && !suit ? "tee" : "plain";
    if (!shirt) art_dir = "", oversize = 0.0F, decal = false;
    if (!decal) mask = SD_MASK_UPPER, finish = SUIT_FIN_PRINT;
    // the pictures (weebart.h: the select's box, the cards, the partner) come from the shirt's folder, else the partner's
    const char *pics = shirt ? art_dir : partner_art_dir();
    if (strcmp(pics, SD.pics_dir)) {
        snprintf(SD.pics_dir, sizeof SD.pics_dir, "%s", pics);
        weebart_set_dir(pics);
    }
    if (suit == SD.suit && glasses == SD.glasses && shirt == SD.shirt && oversize == SD.oversize && decal == SD.decal && mask == SD.decal_mask &&
        finish == SD.finish &&
        !strcmp(set, SD.set) &&
        !strcmp(art_dir, SD.shirt_dir))
        return;
    SD.suit = suit, SD.glasses = glasses, SD.shirt = shirt, SD.oversize = oversize, SD.decal = decal, SD.decal_mask = mask, SD.finish = finish;
    snprintf(SD.set, sizeof SD.set, "%s", set);
    snprintf(SD.shirt_dir, sizeof SD.shirt_dir, "%s", art_dir);
    SD.gen++;
    sd_drop_all();
    SDL_Log("suitdraw: suit %s%s%s, glasses %s, shirt %s%s%s", suit ? "on (set " : "off", suit ? SD.set : "", suit ? ")" : "",
            glasses ? SD.glasses_style == EYE_GLASSES_ROUND ? "on (round)" : "on" : "off",
            shirt ? decal ? mask == SD_MASK_CHEST ? "on (decal, chest)" : mask == SD_MASK_BODY ? "on (decal, body)" : "on (decal, upper)" : "on" : "off",
            shirt && decal ? ", finish " : "", shirt && decal ? kSuitFinishName[finish] : "");
}

void suitdraw_set(bool suit, const char *set, bool glasses) { sd_set(suit, set, glasses, false, 0.0F, "", false, SD_MASK_UPPER, SUIT_FIN_PRINT); }

void suitdraw_set_glasses_style(int style)
{
    const u8 st = (u8)(style == EYE_GLASSES_ROUND ? EYE_GLASSES_ROUND : EYE_GLASSES_SHADES);
    if (st == SD.glasses_style) return;
    SD.glasses_style = st;
    SDL_Log("suitdraw: glasses style %s", eye_glasses_style_name(st));
}

void suitdraw_set_props(const ThemeProp *props, int n, const char *theme_dir)
{
    partner_set_props(props, n, theme_dir);   // (kind = "partner": the WEEB TRASH partner, partner.h; its pictures' folder read below)
    bool suit = false, glasses = false, shirt = false;
    int gstyle = EYE_GLASSES_SHADES;
    const char *set = NULL, *art = "media", *mode = NULL, *mask = NULL, *finish = NULL;
    f32 oversize = SD_OVERSIZE;
    for (int i = 0; props && i < n; i++) {
        const char *kind = NULL, *s = NULL, *a = NULL, *o = NULL, *md = NULL, *mk = NULL, *fn = NULL, *sty = NULL;
        for (int k = 0; k < props[i].n; k++) {
            if (!strcmp(props[i].kv[k].key, "kind")) kind = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "set")) s = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "art")) a = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "oversize")) o = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "mode")) md = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "mask")) mk = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "finish")) fn = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "style")) sty = props[i].kv[k].value;
        }
        if (kind && !strcmp(kind, "suit")) suit = true, set = s;
        // the glasses: kind = "sunglasses" (style "shades" unless given) or kind = "glasses" (style "round" unless given); an unknown style is the kind's
        if (kind && (!strcmp(kind, "sunglasses") || !strcmp(kind, "glasses"))) {
            const int ps = eye_glasses_style_parse(sty);
            glasses = true, gstyle = ps >= 0 ? ps : !strcmp(kind, "glasses") ? EYE_GLASSES_ROUND : EYE_GLASSES_SHADES;
        }
        if (kind && !strcmp(kind, "shirt")) {
            shirt = true;
            if (s) set = s;
            if (a && a[0] && a[0] != '/' && !strstr(a, "..")) art = a;   // (a folder inside the theme's)
            if (o && atof(o) > 0.0) oversize = (f32)atof(o);
            mode = md, mask = mk, finish = fn;
        }
    }
    char dir[640] = "";
    if (shirt && theme_dir && theme_dir[0]) snprintf(dir, sizeof dir, "%s/%s", theme_dir, art);
    // the mode: "tee" (the shell, the default) or "decal", and the decal's mask: "upper" (the default), "body" or "chest"; $SM_SHIRT_MODE and
    // $SM_SHIRT_MASK override the theme's (comparisons, the sheets)
    const char *env = getenv("SM_SHIRT_MODE");
    if (env && env[0]) mode = env;
    env = getenv("SM_SHIRT_MASK");
    if (env && env[0]) mask = env;
    env = getenv("SM_SHIRT_FINISH");   // (the decal's finish: suit.h kSuitFinishName; unknown names: "print")
    if (env && env[0]) finish = env;
    const s32 fin = suit_finish_parse(finish);
    if (glasses) suitdraw_set_glasses_style(gstyle);
    sd_set(suit, set, glasses, shirt, oversize, dir, mode && !strcmp(mode, "decal"),
           !mask ? SD_MASK_UPPER : !strcmp(mask, "chest") ? SD_MASK_CHEST : !strcmp(mask, "body") ? SD_MASK_BODY : SD_MASK_UPPER, (u8)(fin < 0 ? SUIT_FIN_PRINT : fin));
}

static u8 s_wide;
void suitdraw_set_wide(u8 wide)
{
    wide = wide >= SM_WIDE_MIN && wide <= SM_WIDE_MAX ? wide : 0;
    s_wide = wide;
    ssb64_model_set_wide(sm_wide_k_of(wide));
    melee_model_set_wide(sm_wide_k_of(wide));
    brawl_model_set_wide(sm_wide_k_of(wide));
#ifdef SM_HAVE_SM4SH
    sm4sh_model_set_wide(sm_wide_k_of(wide));
#endif
    ult_model_set_wide(sm_wide_k_of(wide));
}

u8 suitdraw_wide(void) { return s_wide; }
bool suitdraw_decal_unstretched(void) { return SD.shirt && SD.decal; }
static bool s_decal_hidden;
void suitdraw_hide_decal(bool on) { s_decal_hidden = on; }

bool suitdraw_on(void) { return SD.suit || SD.glasses || SD.shirt; }

static u32 s_drawn;
u32 suitdraw_drawn_count(void) { return s_drawn; }

void suitdraw_set_importer(Importer *imp) { SD.imp = imp; }

void suitdraw_set_dirs(const char *suits_dir, const char *anchors_dir)
{
    snprintf(SD.suits_dir, sizeof SD.suits_dir, "%s", suits_dir ? suits_dir : "");
    snprintf(SD.anchors_dir, sizeof SD.anchors_dir, "%s", anchors_dir ? anchors_dir : "");
}

// A folder beside the skins folder (data/skins -> data/<name>).
static void sd_sibling(char *out, size_t n, const char *name)
{
    snprintf(out, n, "%s", sk_skins_dir());
    size_t l = strlen(out);
    while (l && out[l - 1] == '/') out[--l] = 0;
    char *sl = strrchr(out, '/');
    if (sl) snprintf(sl + 1, n - (size_t)(sl + 1 - out), "%s", name);
    else snprintf(out, n, "%s", name);
}

static const char *sd_suits_dir(char *buf, size_t n)
{
    if (SD.suits_dir[0]) snprintf(buf, n, "%s", SD.suits_dir);
    else sd_sibling(buf, n, "suits");
    return buf;
}

static const char *sd_anchors_dir(char *buf, size_t n)
{
    if (SD.anchors_dir[0]) snprintf(buf, n, "%s", SD.anchors_dir);
    else sd_sibling(buf, n, "anchors");
    return buf;
}

// What a portrait's props are made of: the props on, the set, and the files the suit and the glasses are built from (a game's suit and
// anchor files, the sets, the detail pictures' folder listing is left out: the pictures are re-baked with --rebuild).
u64 suitdraw_variant_hash(int game)
{
    static const char *const kGames[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    u64 h = sm_cache_mix(0x50524F50ull, (u64)SD.suit << 1 | (u64)SD.glasses);
    if (SD.glasses && SD.glasses_style != EYE_GLASSES_SHADES) h = sm_cache_mix(h, 0x524F554E44ull + SD.glasses_style);   // (the shades: the hash as before)
    h = sm_cache_mix(h, (u64)SD.shirt);
    if (s_wide) h = sm_cache_mix(h, 0x57494445ull << 8 | s_wide);   // (the wide rule: the portraits are drawn stretched)
    if (SD.shirt) h = sm_cache_mix(h, (u64)(SD.oversize * 100.0F));
    if (SD.decal) h = sm_cache_mix(sm_cache_mix(h, 0x444543414Cull + SD.decal_mask), sd_decal_mirror() ? 1 : 2);   // (2: the cut-outs, clamped)
    if (SD.decal && SD.finish != SUIT_FIN_PRINT) h = sm_cache_mix(h, 0x46494E00ull + SD.finish);   // (the finish; print as before, same hash)
    if (SD.decal) h = sm_cache_mix(h, 0x504C3300ull);   // (the 2026-12-21 placement: the face inside the shirt region)
    if (SD.decal && s_wide) h = sm_cache_mix(h, 0x5753545245ull);   // (the decal fitted unstretched, then stretched with the body: 2026-12-21)
    if (SD.decal) {   // (the decal boxes, when there are any)
        char bd[800], bp[900];
        snprintf(bp, sizeof bp, "%s/decal_boxes.toml", sd_suits_dir(bd, sizeof bd));
        struct stat sb;
        if (stat(bp, &sb) == 0) h = sm_cache_mix(h, sm_cache_fingerprint_file(bp));
    }
    if (SD.suit || SD.shirt) h = sm_cache_mix_str(h, SD.set);
    char dir[800], path[900];
    if (game < 0 || game > 4) return h;
    if (SD.shirt && game >= 0 && game < MGAME_COUNT) h = sm_cache_mix(h, weebart_hash((ManifestGame)game));
    if (SD.suit || SD.shirt) {
        snprintf(path, sizeof path, "%s/sets.toml", sd_suits_dir(dir, sizeof dir));
        h = sm_cache_mix(h, sm_cache_fingerprint_file(path));
        snprintf(path, sizeof path, "%s/%s.toml", sd_suits_dir(dir, sizeof dir), kGames[game]);
        h = sm_cache_mix(h, sm_cache_fingerprint_file(path));
    }
    snprintf(path, sizeof path, "%s/%s.toml", sd_anchors_dir(dir, sizeof dir), kGames[game]);
    return sm_cache_mix(h, sm_cache_fingerprint_file(path));
}

bool suitdraw_bake_path(char *out, size_t n, const char *game, const char *fighter, int slot, bool mkdirs)
{
    const char *root = sm_cache_enabled() ? sm_cache_root() : NULL;
    if (!root || !root[0]) return false;
    if (mkdirs) {
        char d[900];
        snprintf(d, sizeof d, "%s/suits", root);
        mkdir(d, 0755);
        snprintf(d, sizeof d, "%s/suits/%s", root, game);
        mkdir(d, 0755);
    }
    snprintf(out, n, "%s/suits/%s/%s.s%d.bin", root, game, fighter, slot);
    return true;
}

static void sd_free(SuitDrawn *s)
{
    if (!s) return;
    mesh_destroy(s->shell), mesh_destroy(s->skirt);
    if (s->have_shell) rm_free(&s->shell_rm);
    if (s->have_skirt) rm_free(&s->skirt_rm);
    if (s->have_shoes) rm_free(&s->shoes_rm);
    mesh_destroy(s->shoes), mesh_destroy(s->mask), mesh_destroy(s->mask2);
    if (s->have_mask) rm_free(&s->mask_rm);
    if (s->have_mask2) rm_free(&s->mask2_rm);
    free(s->mi);
    free(s->dj_name), free(s->dj_cls), free(s->dj_in), free(s->dj_ov), free(s->dj_vc);
    free(s->dhide), free(s->shide), free(s->scen), free(s->slead), free(s->ref_world);
    for (int i = 0; i < SD_ENTS; i++)
        if (SD.ent[i].owner == s) suit_skirt_free(SD.ent[i].s), memset(&SD.ent[i], 0, sizeof SD.ent[i]);
    free(s);
}

// --- the worker ----------------------------------------------------------------------------------------------------------

// The head's joint among a skeleton's names: "head" itself, else the first name that starts with it and is not a part of it (a top, an end, hair, an ear, an eye, a jaw).
static s32 sd_head_joint(const char (*name)[32], s32 nj)
{
    static const char *const kNot[] = { "top", "end", "hair", "ear", "eye", "jaw", "tail", "brow", "lip", "tongue", "tooth", "mouth", "nose", "cheek", "horn", "hat" };
    s32 best = -1;
    for (s32 i = 0; i < nj; i++) {
        char l[32];
        size_t n = 0;
        for (; n < 31 && name[i][n]; n++) l[n] = (char)((name[i][n] >= 'A' && name[i][n] <= 'Z') ? name[i][n] + 32 : name[i][n]);
        l[n] = 0;
        if (!strcmp(l, "head")) return i;
        if (best >= 0 || strncmp(l, "head", 4)) continue;
        bool bad = false;
        for (size_t k = 0; k < sizeof kNot / sizeof *kNot; k++) bad |= strstr(l + 4, kNot[k]) != NULL;
        if (!bad) best = i;
    }
    return best;
}

static f32 sd_len3(const f32 *v) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

static void sd_m43(Mat43 *o, const RmMtx34 *w)
{
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 3; r++) o->m[c][r] = w->m[r][c];
}

// A root-slot anchor (its frame pinned to the wait pose's eye height, not following the head) carried into the head's joint: its place at the wait pose, in that joint's
// space. The skeleton's names (the games that have them: Smash 4, Brawl, Ultimate) say which joint; none found: the anchor stays as it is.
static void sd_head_carry(SuitDrawn *s, const StudioBackend *be, const StudioCostume *c)
{
    if (!be->bones || !be->pose_joints || !be->pose) return;
    StudioModel sm;
    char err[256] = "";
    if (SD.imp) importer_lock(SD.imp, be->lock_domain);
    bool ok = be->load(s->fighter, c, &sm, err, sizeof err);
    static Mat43 pal[RM_MAX_BONES];
    static u32 parts[4096];
    u32 npal = 0, nparts = 0, nworld = 0;
    Mat43 H = { 0 };
    s32 h = -1;
    if (ok) {
        if (sm.wait_motion >= 0 && be->motion_ready && !be->motion_ready(&sm, sm.wait_motion) && be->motion_warm) be->motion_warm(&sm, sm.wait_motion);
        ok = be->pose(&sm, sm.wait_motion, 0.0F, pal, RM_MAX_BONES, &npal, parts, &nparts);
        const RmMtx34 *world = ok ? be->pose_joints(&sm, &nworld) : NULL;
        const s32 nj = ok && world ? be->bones(&sm, NULL, NULL, 0) : 0;
        if (nj > 0 && (u32)nj <= nworld && (u32)s->glasses_slot < npal) {
            char(*name)[32] = calloc((size_t)nj, 32);
            be->bones(&sm, name, NULL, nj);
            h = sd_head_joint(name, nj);
            free(name);
            if (h >= 0) sd_m43(&H, &world[h]);
        }
    }
    if (SD.imp) importer_unlock(SD.imp, be->lock_domain);
    if (h >= 0) {
        Mat43 E, Hi;
        mat43_mul(&E, &pal[s->glasses_slot], &s->glasses_local);   // (the eyes' frame in the posed model's space)
        if (mat43_invert(&Hi, &H)) {
            mat43_mul(&s->head_local, &Hi, &E);
            s->head_joint = h;
        }
    }
    if (ok || sm.rm) be->unload(&sm);
}

// The build: the model through the studio's backend at its wait pose (frame 0), the bake's regions, the file's entry and the set.
// The decal tee's placement (data/suits/README.md "The decal tee", 2026-12-21): the whole face box inside the shirt region, with a
// margin. The region is the mask's corners at the reference pose that are mostly in it (weight a half or more): its top and bottom
// along the vertical through the chest (a column a third of its width across: the collar, not the shoulders' tops), its width the
// tee's front frame's (else the corners' spread at mid height). The face is at most SD_FIT_H of the region's height tall and
// SD_FIT_W of its width wide (and no taller than the old rule's SD_DECAL_FACE x H), its top SD_FIT_MARGIN of the region's height
// below the region's top, centred across it; the picture at most SD_DECAL_MAX x H tall. A picture with no face found is placed as
// if its face were SD_NOFACE_BOX (a portrait's head: upper middle). The fighter's decal_place = [x, y, scale] moves (in region
// heights, y up) and scales the face over the rule. A round body (`body = "band"`: Kirby, Jigglypuff, Pac-Man, Meta Knight), whose
// face is its body, keeps the old rule (the face box at the chest, the picture across the body), which already reads whole there.
#define SD_FIT_H 0.50F
#define SD_FIT_W 0.62F
#define SD_FIT_MARGIN 0.08F
static const f32 SD_NOFACE_BOX[4] = { 0.20F, 0.10F, 0.60F, 0.50F };
static f32 sd_env(const char *name, f32 def);
static void sd_decal_place(SuitDrawn *s, const SuitShellIn *in, const SuitDecalFrame *f, const SuitEntry *e)
{
    s->pic_h = 0.0F;
    if (getenv("SM_SHIRT_DECAL_OLDPLACE") || s->root < 0 || !s->mask_rm.nv) return;
    if (e && !strcmp(e->body, "band")) return;   // (a round body, its face its body: Kirby, Jigglypuff, Pac-Man keep the old rule, the picture across it)
    // the chest in world (the reference pose's root), the vertical through it
    const RmModel *mm = &s->mask_rm;
    const f32 *C = s->chest_w;
    f32 X[3] = { 1, 0, 0 };
    bool plane = f->on && !f->cyl && f->w > 1e-6F;
    if (plane) {
        const f32 l = sqrtf(f->x[0] * f->x[0] + f->x[2] * f->x[2]);
        if (l > 1e-6F) X[0] = f->x[0] / l, X[1] = 0.0F, X[2] = f->x[2] / l;
        else plane = false;
    }
    // pass 1: every mostly-in corner's height range
    f32 lo = 1e30F, hi = -1e30F;
    for (u32 i = 0; i < mm->nv; i++) {
        const RmVertex *v = &mm->v[i];
        if (v->color[3] < 128 || v->bone >= in->npal) continue;
        const Mat43 *m = &in->pal[v->bone];
        const f32 y = m->m[0][1] * v->pos[0] + m->m[1][1] * v->pos[1] + m->m[2][1] * v->pos[2] + m->m[3][1];
        lo = y < lo ? y : lo, hi = y > hi ? y : hi;
    }
    if (hi <= lo) return;
    // the width: the frame's, else twice the corners' farthest reach from the vertical at mid height (the middle half)
    f32 W = plane ? f->w : 0.0F;
    if (!plane) {
        for (u32 i = 0; i < mm->nv; i++) {
            const RmVertex *v = &mm->v[i];
            if (v->color[3] < 128 || v->bone >= in->npal) continue;
            const Mat43 *m = &in->pal[v->bone];
            f32 p[3];
            for (int j = 0; j < 3; j++) p[j] = m->m[0][j] * v->pos[0] + m->m[1][j] * v->pos[1] + m->m[2][j] * v->pos[2] + m->m[3][j];
            if (p[1] < lo + 0.25F * (hi - lo) || p[1] > hi - 0.25F * (hi - lo)) continue;
            const f32 r = sqrtf((p[0] - C[0]) * (p[0] - C[0]) + (p[2] - C[2]) * (p[2] - C[2]));
            if (2.0F * r > W) W = 2.0F * r;
        }
    }
    if (W < 1e-6F) W = 0.5F * (hi - lo);
    // pass 2: the column through the chest (a third of the width across): its longest unbroken run of heights (a face on the body,
    // Kirby's, is a hole in the mask: the run below it), in SD_FIT_BINS bins of the whole range, a one-bin gap bridged
    enum { SD_FIT_BINS = 40 };
    u8 occ[SD_FIT_BINS] = { 0 };
    f32 top = -1e30F, bot = 1e30F;
    const f32 rc = W / 6.0F;
    for (u32 t = 0; t + 2 < mm->nv; t += 3) {   // (each triangle crossing the column marks its heights: a coarse mesh's corners are sparse)
        f32 amin = 1e30F, amax = -1e30F, ymin = 1e30F, ymax = -1e30F, wsum = 0.0F;
        bool bad = false;
        for (u32 k = 0; k < 3; k++) {
            const RmVertex *v = &mm->v[t + k];
            if (v->bone >= in->npal) {
                bad = true;
                break;
            }
            const Mat43 *m = &in->pal[v->bone];
            f32 p[3];
            for (int j = 0; j < 3; j++) p[j] = m->m[0][j] * v->pos[0] + m->m[1][j] * v->pos[1] + m->m[2][j] * v->pos[2] + m->m[3][j];
            const f32 dx = p[0] - C[0], dz = p[2] - C[2];
            const f32 a = plane ? dx * X[0] + dz * X[2] : sqrtf(dx * dx + dz * dz);
            amin = a < amin ? a : amin, amax = a > amax ? a : amax, ymin = p[1] < ymin ? p[1] : ymin, ymax = p[1] > ymax ? p[1] : ymax;
            wsum += (f32)v->color[3] / 255.0F;
        }
        if (bad || wsum < 1.5F || amin > rc || (plane && amax < -rc)) continue;
        s32 b0 = (s32)((ymin - lo) / (hi - lo) * (f32)SD_FIT_BINS), b1 = (s32)((ymax - lo) / (hi - lo) * (f32)SD_FIT_BINS);
        b0 = b0 < 0 ? 0 : b0 >= SD_FIT_BINS ? SD_FIT_BINS - 1 : b0, b1 = b1 < 0 ? 0 : b1 >= SD_FIT_BINS ? SD_FIT_BINS - 1 : b1;
        for (s32 b = b0; b <= b1; b++) occ[b] = 1;
    }
    s32 best0 = -1, best1 = -1;
    for (s32 i = 0; i < SD_FIT_BINS;) {
        if (!occ[i]) {
            i++;
            continue;
        }
        s32 j = i;
        while (j + 1 < SD_FIT_BINS && (occ[j + 1] || (j + 2 < SD_FIT_BINS && occ[j + 2]))) j++;
        if (j - i > best1 - best0) best0 = i, best1 = j;
        i = j + 1;
    }
    if (best0 >= 0) bot = lo + (hi - lo) * (f32)best0 / SD_FIT_BINS, top = lo + (hi - lo) * (f32)(best1 + 1) / SD_FIT_BINS;
    if (top <= bot) top = hi, bot = lo;
    const f32 Hr = top - bot;
    s->region[0] = top, s->region[1] = bot, s->region[2] = W;
    // the face's size and place
    const bool face = s->face[2] > 0.0F && s->face[3] > 0.0F;
    const f32 *fb = face ? s->face : SD_NOFACE_BOX;
    const f32 ia = s->aspect > 1e-3F ? s->aspect : 1.0F;
    static f32 kh = -1.0F, kw, mg, kface, kmax;
    if (kh < 0.0F) {
        kh = sd_env("SM_SHIRT_DECAL_FIT_H", SD_FIT_H), kw = sd_env("SM_SHIRT_DECAL_FIT_W", SD_FIT_W), mg = sd_env("SM_SHIRT_DECAL_MARGIN", SD_FIT_MARGIN);
        kface = sd_env("SM_SHIRT_DECAL_FACE", SD_DECAL_FACE), kmax = sd_env("SM_SHIRT_DECAL_MAX", SD_DECAL_MAX);
    }
    f32 fh = kh * Hr;
    const f32 fwh = fb[2] * ia / fb[3];   // (the face's width over its height, in the world)
    if (fh * fwh > kw * W) fh = kw * W / fwh;
    if (fh > kface * s->body_h) fh = kface * s->body_h;
    if (e && e->decal_place[2] > 0.0F) fh *= e->decal_place[2];
    f32 PH = fh / fb[3];
    if (PH > kmax * s->body_h) PH = kmax * s->body_h, fh = PH * fb[3];
    f32 c[3] = { C[0], top - mg * Hr - 0.5F * fh, C[2] };
    if (e && e->decal_place[2] > 0.0F) {
        c[1] += e->decal_place[1] * Hr;
        for (int j = 0; j < 3; j += 2) c[j] += e->decal_place[0] * Hr * X[j];
    }
    // into the root's space (as the old chest)
    Mat43 Ri;
    if (!mat43_invert(&Ri, &s->root_ref)) return;
    for (int j = 0; j < 3; j++) s->chest[j] = Ri.m[0][j] * c[0] + Ri.m[1][j] * c[1] + Ri.m[2][j] * c[2] + Ri.m[3][j];
    s->pic_h = PH;
    s->pic_uv[0] = fb[0] + 0.5F * fb[2], s->pic_uv[1] = fb[1] + 0.5F * fb[3];
}

// --- the decal boxes (data/suits/README.md "Decal boxes") ---------------------------------------------------------------------
// data/suits/decal_boxes.toml (tools/themes/decal_boxes_import.py writes it from the decal boxes page): per fighter ([game.fighter])
// the box the picture's face is fitted into, drawn on its bind pose seen from the front and from the back (model units from the
// anchor joint, the skeleton's root, at the bind pose: x along the model's +x, y up), which of them the decal goes on, and "no decal".
// The prop studio's box being edited (suitdraw_edit_box): used for its fighter in place of the file's block.
static struct {
    bool on;
    char key[96];
    DecalBox b;
} SD_EDIT;

void suitdraw_edit_box(const char *game, const char *fighter, const DecalBox *b)
{
    SD_EDIT.on = b != NULL;
    if (!b) return;
    snprintf(SD_EDIT.key, sizeof SD_EDIT.key, "%s.%s", game, fighter);
    SD_EDIT.b = *b;
}

// The prop studio's suit being edited (suitdraw_edit_suit): its entry, regions bake, set and knobs in place of the files'.
static struct {
    bool on, colorize, have_set, have_tuning;
    char game[16], fighter[64], bake[900];
    int slot;
    SuitEntry e;
    SuitSet set;
    SuitTuning tuning;
} SD_SUIT;

void suitdraw_edit_suit(const char *game, const char *fighter, int slot, const SuitEntry *e, const char *bake, const SuitSet *set, const SuitTuning *t,
                        bool colorize)
{
    SD_SUIT.on = game && fighter && e;
    if (!SD_SUIT.on) return;
    snprintf(SD_SUIT.game, sizeof SD_SUIT.game, "%s", game);
    snprintf(SD_SUIT.fighter, sizeof SD_SUIT.fighter, "%s", fighter);
    snprintf(SD_SUIT.bake, sizeof SD_SUIT.bake, "%s", bake ? bake : "");
    SD_SUIT.slot = slot, SD_SUIT.e = *e, SD_SUIT.colorize = colorize;
    SD_SUIT.have_set = set != NULL, SD_SUIT.have_tuning = t != NULL;
    if (set) SD_SUIT.set = *set;
    if (t) SD_SUIT.tuning = *t;
}

bool suitdraw_suit_frames(const SuitDrawn *s, SuitDecalFrame frames[SUIT_DECALS], f32 *floor_y, f32 *height)
{
    if (!s || s->ref_height <= 0.0F) return false;
    memcpy(frames, s->frames, sizeof s->frames);
    if (floor_y) *floor_y = s->ref_floor;
    if (height) *height = s->ref_height;
    return true;
}

static bool sd_box_find(const char *game, const char *fighter, DecalBox *b)
{
    char k[96];
    snprintf(k, sizeof k, "%s.%s", game, fighter);
    bool found;
    if (SD_EDIT.on && !strcmp(SD_EDIT.key, k)) {
        *b = SD_EDIT.b;
        found = true;
    } else {
        char dir[800], path[900];
        snprintf(path, sizeof path, "%s/decal_boxes.toml", sd_suits_dir(dir, sizeof dir));
        DecalBoxFile *f = decalbox_load(path);
        found = decalbox_get(f, game, fighter, b);
        decalbox_free(f);
    }
    if (!found) return false;
    const char sd = decalbox_side(b);   // (a side without its box: the other's)
    if (sd) b->side = sd;
    return b->skip || b->has[0] || b->has[1] || b->ncut || b->nkeep;
}

// A box's place at the reference pose: the corners of the parts shown that stand inside its rectangle at the bind pose, on its side (the
// front-most, or back-most, 40% of their depth), moved by their mean move from the bind pose to the reference pose (a wait that stoops
// takes the box down with the chest; keep: only the corners the projection keeps, sd_decal_keep, so an arm hanging in front of the box
// doesn't move it). *zmid: the middle of their depth at the bind pose (the mask's cut between the front and the back).
static bool sd_box_measure(const SuitShellIn *in, const Mat43 *rpal, const f32 anchor[3], const f32 box[4], int side, const u8 *keep, f32 c[3], f32 *zmid)
{
    const RmModel *rm = in->rm;
    f32 zlo = 1e30F, zhi = -1e30F;
    for (int pass = 0; pass < 2; pass++) {
        const f32 zcut = side > 0 ? zhi - 0.4F * (zhi - zlo) : zlo + 0.4F * (zhi - zlo);
        f64 sb[3] = { 0, 0, 0 }, sr[3] = { 0, 0, 0 };
        u32 n = 0;
        for (u32 pi = 0; pi < in->nparts; pi++) {
            const u32 part = in->parts[pi];
            if (part >= rm->np || (in->part_shown && !in->part_shown[part])) continue;
            const RmPart *pt = &rm->p[part];
            for (u32 di = 0; di < pt->ndraws; di++) {
                const u32 dn = pt->first_draw + di;
                if (in->draw_hidden && in->draw_hidden[dn]) continue;
                const RmDraw *d = &rm->d[dn];
                for (u32 i = 0; i < d->count; i++) {
                    const RmVertex *v = &rm->v[d->first + i];
                    if (v->bone >= in->npal) continue;
                    const Mat43 *m = &rpal[v->bone];
                    f32 b[3];
                    for (int j = 0; j < 3; j++) b[j] = m->m[0][j] * v->pos[0] + m->m[1][j] * v->pos[1] + m->m[2][j] * v->pos[2] + m->m[3][j];
                    const f32 x = b[0] - anchor[0], y = b[1] - anchor[1];
                    if (x < box[0] || x > box[2] || y < box[1] || y > box[3]) continue;
                    if (!pass) {
                        zlo = b[2] < zlo ? b[2] : zlo, zhi = b[2] > zhi ? b[2] : zhi;
                        continue;
                    }
                    if ((f32)side * (b[2] - zcut) < 0.0F || (keep && keep[d->first + i] < 128)) continue;
                    const Mat43 *r = &in->pal[v->bone];
                    for (int j = 0; j < 3; j++) sb[j] += b[j], sr[j] += r->m[0][j] * v->pos[0] + r->m[1][j] * v->pos[1] + r->m[2][j] * v->pos[2] + r->m[3][j];
                    n++;
                }
            }
        }
        if (!pass) {
            if (zhi < zlo) return false;
            *zmid = 0.5F * (zlo + zhi);
            continue;
        }
        if (!n) return false;
        if (getenv("SM_DECAL_BOX_BIND")) memcpy(sr, sb, sizeof sr);   // (checking: the box placed as drawn, without the move to the reference pose)
        c[0] = anchor[0] + 0.5F * (box[0] + box[2]) + (f32)((sr[0] - sb[0]) / n);
        c[1] = anchor[1] + 0.5F * (box[1] + box[3]) + (f32)((sr[1] - sb[1]) / n);
        c[2] = (f32)(sr[2] / n);
    }
    return true;
}

// The picture placed by a box (suit.h suit_decal_fit: a tall box the face's square at its top, a long one the face stretched to fill it;
// Mr. Game & Watch's, cover, the whole picture over his body), c the box's centre in world at the reference pose; into the root's space
// as sd_decal_place's.
static void sd_box_place(const SuitDrawn *s, const f32 c[3], const f32 box[4], s32 mode, f32 chest[3], f32 *pic_h, f32 *pic_w, f32 pic_uv[2])
{
    SuitDecalFit f;
    suit_decal_fit(s->face[2] > 0.0F && s->face[3] > 0.0F ? s->face : NULL, s->aspect, box[2] - box[0], box[3] - box[1], mode, &f);
    Mat43 Ri;
    if (f.pic_h <= 0.0F || !mat43_invert(&Ri, &s->root_ref)) return;
    const f32 p[3] = { c[0], c[1] + f.dy, c[2] };
    for (int j = 0; j < 3; j++) chest[j] = Ri.m[0][j] * p[0] + Ri.m[1][j] * p[1] + Ri.m[2][j] * p[2] + Ri.m[3][j];
    *pic_h = f.pic_h, *pic_w = f.pic_w;
    pic_uv[0] = f.uv[0], pic_uv[1] = f.uv[1];
    if (getenv("SUIT_DECAL_DBG"))
        fprintf(stderr, "decaldbg %s: box %.2f x %.2f at (%.2f %.2f %.2f) (%s): picture %.2f x %.2f, uv (%.3f %.3f) %.2f over the box's centre\n", s->fighter, (double)(box[2] - box[0]),
                (double)(box[3] - box[1]), (double)c[0], (double)c[1], (double)c[2], mode == SUIT_FIT_COVER ? "cover" : f.tall ? "tall" : "long", (double)f.pic_w, (double)f.pic_h, (double)f.uv[0], (double)f.uv[1], (double)f.dy);
}

// Mr. Game & Watch (every game: "gamewatch"): flat, the picture stencilled over his whole body (the player's note on melee.gamewatch).
static bool sd_is_gamewatch(const char *fighter) { return !strcmp(fighter, "gamewatch"); }

// The decal boxes' projection (data/suits/README.md "Decal boxes", "The projection"): the skeleton's joints classed (suit.h
// suit_decal_joints: the names, Melee's parts table's, else the shape at the bind pose), and each vertex's share of skin weight on the
// joints the picture may go on: the torso and its cloth; a round body's head when it carries the body (Kirby, Jigglypuff, Meta Knight);
// the legs of a fighter in its own skirt or dress (the suits file's skirt: Peach, Zelda), its box on the skirt; a skeleton classed by its
// shape (SSB64's), the head part's corners well under the neck (a rigid head part with the chest on it). NULL: no skeleton.
static u8 *sd_decal_keep(SuitDrawn *s, const StudioBackend *be, StudioModel *sm, const RmModel *rm, s32 nj, const s16 *jparent,
                         const f32 (*rpos)[3], const Mat43 *rpal, u32 npal, const SuitEntry *e, const DecalBox *ov)
{
    if (nj <= 0 || !jparent || !rpos || !be->slot_joints) return NULL;
    char (*nm)[32] = calloc((size_t)nj, 32);
    u8 *cls = malloc((size_t)nj);
    const bool tables = be->part_names != NULL;
    if (tables) be->part_names(sm, nm, nj);
    else be->bones(sm, nm, NULL, nj);
    SuitDecalSkel k = { nj, (const char (*)[32])nm, jparent, rpos, 0.0F, 0.0F, NULL, !strcmp(e->body, "band") };
    f32 lo = 1e30F, hi = -1e30F;
    for (u32 i = 0; i < rm->nv; i++) {
        const RmVertex *v = &rm->v[i];
        if (v->bone >= npal) continue;
        const Mat43 *m = &rpal[v->bone];
        const f32 y = m->m[0][1] * v->pos[0] + m->m[1][1] * v->pos[1] + m->m[2][1] * v->pos[2] + m->m[3][1];
        lo = y < lo ? y : lo, hi = y > hi ? y : hi;
    }
    k.floor_y = lo, k.height = hi > lo ? hi - lo : 1.0F;
    // each slot's joints (cached: a slot's vertices share them), each joint's vertices
    u16 (*sj)[4] = malloc(sizeof *sj * npal);
    f32 (*sw)[4] = malloc(sizeof *sw * npal);
    s8 *sn = malloc(npal);
    memset(sn, -1, npal);
    u32 *vc = calloc((size_t)nj, sizeof *vc);
    for (u32 i = 0; i < rm->nv; i++) {
        const u32 b = rm->v[i].bone;
        if (b < npal && sn[b] < 0) sn[b] = (s8)be->slot_joints(sm, b, sj[b], sw[b], 4);
        if (b < npal && sn[b] > 0 && sj[b][0] < nj) vc[sj[b][0]]++;
    }
    k.vcount = vc;
    bool round = false;
    const s32 head = suit_decal_joints(&k, cls, &round);
    bool keep[SUIT_DJ_KINDS] = { false };
    keep[SUIT_DJ_TORSO] = keep[SUIT_DJ_CLOTH] = true;
    keep[SUIT_DJ_LEG] = e->skirt;
    // the box's own say (decal_boxes.toml cut / keep): a joint named there, and the joints under it, kept out or in whatever their class;
    // the nearest named joint at or above a joint decides
    u8 *ovs = calloc((size_t)nj, 1);   // 0 the class, 1 kept in, 2 kept out
    for (s32 j = 0; ov && j < nj; j++)
        for (s32 a = j, depth = 0; a >= 0 && a < nj && depth < 256 && !ovs[j]; a = jparent[a], depth++) {
            for (s32 q = 0; q < ov->ncut && !ovs[j]; q++)
                if (!strcmp(nm[a], ov->cut[q])) ovs[j] = 2;
            for (s32 q = 0; q < ov->nkeep && !ovs[j]; q++)
                if (!strcmp(nm[a], ov->keep[q])) ovs[j] = 1;
        }
    // a skeleton by its shape (SSB64's rigid parts): a head's part can carry the chest under the neck (Donkey Kong's): its corners more
    // than 0.04 of the height below the head's root at the bind pose are the chest's
    const bool shape = !tables && !(nm[0][0] && strncmp(nm[0], "joint", 5)) && strcmp(e->body, "band");   // (not a round body: Pikachu's chin)
    const f32 neck_y = head >= 0 ? rpos[head][1] - 0.04F * k.height : -1e30F;
    u8 *out = malloc(rm->nv ? rm->nv : 1);
    u32 ncut[SUIT_DJ_KINDS] = { 0 }, nv = 0, nchest = 0;
    for (u32 i = 0; i < rm->nv; i++) {
        const u32 b = rm->v[i].bone;
        f32 kw = 0.0F, tw = 0.0F;
        bool chest = false;
        if (shape && head >= 0 && b < npal) {
            const Mat43 *m = &rpal[b];
            const RmVertex *v = &rm->v[i];
            chest = m->m[0][1] * v->pos[0] + m->m[1][1] * v->pos[1] + m->m[2][1] * v->pos[2] + m->m[3][1] < neck_y;
        }
        for (s32 q = 0; b < npal && q < sn[b]; q++)
            if (sj[b][q] < nj) {
                const u8 c = cls[sj[b][q]], o = ovs[sj[b][q]];
                tw += sw[b][q], kw += o == 1 || (!o && (keep[c] || (chest && c == SUIT_DJ_HEAD))) ? sw[b][q] : 0.0F;
            }
        nchest += chest && b < npal && sn[b] > 0 && sj[b][0] < nj && cls[sj[b][0]] == SUIT_DJ_HEAD;
        out[i] = tw > 0.0F ? (u8)lrintf(kw / tw * 255.0F) : 255;
        if (b < npal && sn[b] > 0 && sj[b][0] < nj) nv++, ncut[cls[sj[b][0]]] += !keep[cls[sj[b][0]]] && !(chest && cls[sj[b][0]] == SUIT_DJ_HEAD);
    }
    if (getenv("SUIT_DECAL_DBG")) {   // (what it left out: per class, the joints and the vertices)
        char line[2048];
        int o = snprintf(line, sizeof line, "decaldbg %s: projection (%s%s%s): head root %s", s->fighter, tables ? "the parts table's names" : nm[0][0] && strncmp(nm[0], "joint", 5) ? "names" : "the shape",
                         round ? ", round" : "", e->skirt ? ", own skirt: legs kept" : "", head >= 0 ? nm[head] : "none");
        for (int c = 0; c < SUIT_DJ_KINDS && o < (int)sizeof line - 64; c++) {
            u32 nj_c = 0;
            for (s32 j = 0; j < nj; j++) nj_c += cls[j] == c;
            if (!nj_c) continue;
            o += snprintf(line + o, sizeof line - (size_t)o, "; %s%s %u joints %u verts:", kSuitDjName[c], keep[c] ? " (kept)" : "", nj_c, ncut[c]);
            int shown = 0;
            for (s32 j = 0; j < nj && o < (int)sizeof line - 48; j++)
                if (cls[j] == c && (c != SUIT_DJ_TORSO || shown < 12) && shown < 24) o += snprintf(line + o, sizeof line - (size_t)o, " %s", nm[j]), shown++;
        }
        fprintf(stderr, "%s (of %u verts; %u of the head's under its neck kept as the chest)\n", line, nv, nchest);
    }
    if (getenv("SUIT_DECAL_JOINTS")) {   // (each joint: its parent, place at the bind pose in heights from the floor, class, vertices)
        for (s32 j = 0; j < nj; j++)
            fprintf(stderr, "decaljoint %s %d %s p%d (%.2f %.2f %.2f) %s %u\n", s->fighter, (int)j, nm[j], (int)jparent[j], (double)(rpos[j][0] / k.height),
                    (double)((rpos[j][1] - k.floor_y) / k.height), (double)(rpos[j][2] / k.height), kSuitDjName[cls[j]], vc[j]);
    }
    // (kept for the prop studio's list)
    free(s->dj_name), free(s->dj_cls), free(s->dj_in), free(s->dj_ov), free(s->dj_vc);
    s->dj_n = nj, s->dj_name = nm, s->dj_cls = cls, s->dj_ov = ovs, s->dj_vc = vc;
    s->dj_in = malloc((size_t)nj);
    for (s32 j = 0; j < nj; j++) s->dj_in[j] = ovs[j] == 1 || (!ovs[j] && keep[cls[j]]);
    free(sj), free(sw), free(sn);
    return out;
}

// The decal tee is fitted on the unstretched model (the wide rule, research/ui/weeb_wide.md): its build poses the fighter with the menus'
// stretch off on this thread, and its draw lays the picture on the stretched body as the body's own skin is (sd_decal_draw_one).
static void sd_build_in(SuitDrawn *s);
static void sd_wide_off(bool off)
{
    ssb64_model_wide_off_this_thread(off), melee_model_wide_off_this_thread(off), brawl_model_wide_off_this_thread(off);
    sm4sh_model_wide_off_this_thread(off), ult_model_wide_off_this_thread(off);
}
static void sd_build(SuitDrawn *s)
{
    const bool off = SD.shirt && SD.decal;
    if (off) sd_wide_off(true);
    sd_build_in(s);
    if (off) sd_wide_off(false);
}

static void sd_build_in(SuitDrawn *s)
{
    const StudioBackend *be = s->be;
    s->glasses_slot = -1, s->head_joint = -1, s->root = -1, s->k0 = -1;
    // the costume: its index among the fighter's and its key ("c03": the files' costume blocks)
    StudioCostume cos[64];
    const int nc = be->costumes ? be->costumes(s->fighter, cos, 64) : 0;
    int ci = -1;
    for (int i = 0; i < nc; i++)
        if (cos[i].slot == s->slot) ci = i;
    if (ci < 0) {
        snprintf(s->log, sizeof s->log, "no costume with slot %d", s->slot);
        return;
    }
    char key[16];
    eye_costume_key(cos[ci].label, key, sizeof key);
    const char *ckey = ci > 0 ? key : NULL;
    char dir[700], path[900];
    // the glasses: the anchor from the file (a world placement needs the studio's detection to convert: skipped)
    if (SD.glasses) {
        snprintf(path, sizeof path, "%s/%s.toml", sd_anchors_dir(dir, sizeof dir), be->game);
        EyeFile *ef = eyefile_load(path);
        EyeAnchor a;
        // (a partner with no entry of its own wears its pair's: Nana's face is Popo's in the files that list only him)
        const char *afn = s->fighter;
        if (ef && !strcmp(afn, "nana") && !eyefile_get(ef, "nana", NULL)) afn = "popo";
        if (ef && eyefile_resolve(ef, afn, ckey, &a, NULL) && strcmp(a.how, "none") && a.slot >= 0 && !a.has_world) {
            s->glasses_slot = a.slot;
            eye_anchor_matrix(&a, &s->glasses_local);
            if (a.slot == 0) sd_head_carry(s, be, &cos[ci]);
        }
        eyefile_free(ef);
    }
    if (!SD.suit && !SD.shirt) return;
    if (SD.shirt && !SD.suit && !s->shirt[0]) {
        snprintf(s->log, sizeof s->log, "no art for this fighter in %s", be->game);
        return;
    }
    // the entry and the bake
    const bool edit = SD_SUIT.on && !strcmp(SD_SUIT.game, be->game) && !strcmp(SD_SUIT.fighter, s->fighter) && SD_SUIT.slot == s->slot;
    snprintf(path, sizeof path, "%s/%s.toml", sd_suits_dir(dir, sizeof dir), be->game);
    SuitEntry e;
    bool have_e = true;
    if (edit) e = SD_SUIT.e;   // (the prop studio's: its edits before they are saved)
    else {
        SuitFile *sf = suitfile_load(path);
        have_e = sf && suitfile_resolve(sf, s->fighter, ckey, &e, NULL);
        suitfile_free(sf);
    }
    if (!have_e || !strcmp(e.body, "none")) {
        snprintf(s->log, sizeof s->log, "%s", have_e ? "no suit (body = none)" : "no entry in the suits file");
        return;
    }
    SuitBake bk;
    if (edit && SD_SUIT.bake[0]) snprintf(path, sizeof path, "%s", SD_SUIT.bake);
    if (!((edit && SD_SUIT.bake[0]) || suitdraw_bake_path(path, sizeof path, be->game, s->fighter, s->slot, false)) || !suit_bake_load(path, &bk)) {
        snprintf(s->log, sizeof s->log, "no regions bake (open the skin studio's suit tab on it, or run --suit-sheet %s)", be->game);
        return;
    }
    if (!edit && bk.entry_hash != suit_entry_hash(&e))
        fprintf(stderr, "suitdraw: %s s%d: the regions bake is older than its entry in %s.toml (run --suit-sheet %s to refresh it)\n", s->fighter, s->slot,
                be->game, be->game);
    // the model
    StudioModel sm;
    char err[256] = "";
    if (SD.imp) importer_lock(SD.imp, be->lock_domain);
    bool ok = be->load(s->fighter, &cos[ci], &sm, err, sizeof err);
    static Mat43 pal[RM_MAX_BONES];
    static u32 parts[4096];
    u32 npal = 0, nparts = 0, nworld = 0;
    const RmMtx34 *world = NULL;
    s32 nj = 0;
    s16 *jparent = NULL;
    // the decal boxes: this fighter's, and its bind pose (the palette and the anchor joint's place the boxes were drawn on)
    DecalBox box;
    const bool decal_on = SD.shirt && !SD.suit && SD.decal;
    const bool have_box = decal_on && sd_box_find(be->game, s->fighter, &box);
    const bool gw = decal_on && sd_is_gamewatch(s->fighter) && !(have_box && box.skip);   // (Mr. Game & Watch: the picture over his whole body)
    static Mat43 rpal[RM_MAX_BONES];
    f32 ranchor[3] = { 0, 0, 0 };
    bool have_rest = false;
    f32 (*rpos)[3] = NULL;   // the joints' places at the bind pose (the projection's classifier)
    s32 rnj = 0;
    // the suit's details by the torso's own front (suit_body_facing), from the bind pose: Brawl's waits turn the head off the chest
    const bool body_face = SD.suit && suit_body_facing_game(be->game);
    if (ok && ((have_box && !box.skip) || gw || body_face) && be->bones && be->pose_joints) {
        // (posed first: SSB64's backend counts its joints from the posed tree, none before a pose)
        static u32 rparts[4096];
        u32 nrp = 0, nrparts = 0, nrw = 0;
        if (be->pose(&sm, STUDIO_MOTION_REST, 0.0F, rpal, RM_MAX_BONES, &nrp, rparts, &nrparts)) {
            rnj = be->bones(&sm, NULL, NULL, 0);
            s16 *rpar = rnj > 0 ? malloc(sizeof *rpar * (size_t)rnj) : NULL;
            if (rpar) {
                be->bones(&sm, NULL, rpar, rnj);
                s32 rj = 0;
                for (s32 j = 0; j < rnj; j++)
                    if (rpar[j] < 0) {
                        rj = j;
                        break;
                    }
                const RmMtx34 *rw = be->pose_joints(&sm, &nrw);
                if (rw && (u32)rj < nrw) ranchor[0] = rw[rj].m[0][3], ranchor[1] = rw[rj].m[1][3], ranchor[2] = rw[rj].m[2][3], have_rest = true;
                if (rw && nrw >= (u32)rnj) {
                    rpos = malloc(sizeof *rpos * (size_t)rnj);
                    for (s32 j = 0; j < rnj; j++) rpos[j][0] = rw[j].m[0][3], rpos[j][1] = rw[j].m[1][3], rpos[j][2] = rw[j].m[2][3];
                }
            }
            free(rpar);
        }
    }
    if (getenv("SUIT_DECAL_DBG")) fprintf(stderr, "decaldbg %s: box %s (rest %d)\n", s->fighter, have_box ? "found" : "none", (int)have_rest);
    if (ok) {
        if (sm.wait_motion >= 0 && be->motion_ready && !be->motion_ready(&sm, sm.wait_motion) && be->motion_warm) be->motion_warm(&sm, sm.wait_motion);
        ok = be->pose(&sm, sm.wait_motion, 0.0F, pal, RM_MAX_BONES, &npal, parts, &nparts) && nparts;
        world = ok && be->pose_joints ? be->pose_joints(&sm, &nworld) : NULL;
        nj = ok && be->bones ? be->bones(&sm, NULL, NULL, 0) : 0;
        if (nj > 0) {
            jparent = malloc(sizeof *jparent * (size_t)nj);
            be->bones(&sm, NULL, jparent, nj);
        }
    }
    if (SD.imp) importer_unlock(SD.imp, be->lock_domain);
    if (!ok) {
        snprintf(s->log, sizeof s->log, "model: %s", err[0] ? err : "no pose");
        if (err[0] || sm.rm) be->unload(&sm);
        suit_bake_free(&bk), free(jparent), free(rpos);
        return;
    }
    const RmModel *rm = sm.rm;
    if (bk.nv != rm->nv || bk.nd != rm->nd || bk.np != rm->np || bk.npal != npal || bk.nj != nj) {
        snprintf(s->log, sizeof s->log, "the regions bake is for another model (%u/%u verts, %u/%u draws): refresh it", bk.nv, rm->nv, bk.nd, rm->nd);
        be->unload(&sm), suit_bake_free(&bk), free(jparent), free(rpos);
        return;
    }
    // the set
    SuitSets sets;
    snprintf(path, sizeof path, "%s/sets.toml", sd_suits_dir(dir, sizeof dir));
    suit_sets_load(&sets, path);
    const SuitSet *set = suit_sets_find(&sets, SD.set);
    if (!set) set = &sets.set[0];
    if (edit && SD_SUIT.have_set) set = &SD_SUIT.set;
    const SuitTuning *tune = edit && SD_SUIT.have_tuning ? &SD_SUIT.tuning : &sets.tuning;   // (sets.toml's [tuning]: the global knobs)
    SuitShellIn in;
    memset(&in, 0, sizeof in);
    u32 *allp = malloc(sizeof *allp * (rm->np ? rm->np : 1));   // (every part, as the studio built it: a swapped-in body too)
    for (u32 p = 0; p < rm->np; p++) allp[p] = p;
    in.rm = rm, in.parts = allp, in.nparts = rm->np, in.pal = pal, in.npal = npal;
    u8 *shown = calloc(rm->np ? rm->np : 1, 1);   // (the parts the wait pose shows: the tee's hem goes in one of them)
    for (u32 i = 0; i < nparts; i++)
        if (parts[i] < rm->np) shown[parts[i]] = 1;
    in.part_shown = shown;
    in.vregion = bk.vreg, in.vclass = bk.vcls;
    u8 *not_shelled = malloc(rm->nd ? rm->nd : 1);
    for (u32 d = 0; d < rm->nd; d++) not_shelled[d] = (bk.dhide[d] & 2) != 0;
    in.draw_hidden = not_shelled;
    in.floor_y = bk.floor_y, in.height = bk.height;
    memcpy(in.fwd, bk.fwd, sizeof in.fwd);
    suit_facing_turn(&e, in.fwd);
    if (body_face && have_rest && !(SD.shirt && !SD.suit)) in.fwd_body = suit_body_facing(rm, pal, rpal, npal, bk.vcls, in.fwd);
    in.offset = (e.offset > 0 ? e.offset : tune->offset > 0.0F ? tune->offset : SUIT_OFFSET_DEFAULT) * bk.height;
    in.smooth = e.smooth >= 0 ? e.smooth : tune->smooth >= 0 ? tune->smooth : SUIT_SMOOTH_DEFAULT;
    in.cover = tune->cover;
    in.colorize = edit && SD_SUIT.colorize;
    in.cut_above_y = bk.cut_above_y, in.cut_below_y = bk.cut_below_y;
    const bool tee = SD.shirt && !SD.suit;
    in.pants = !e.skirt && !tee;   // (a t-shirt: no trousers)
    if (tee) {   // the tee's own knobs (data/suits/README.md "The tee"): the push, the hem over the hips (a humanoid without a skirt), the turn
        in.offset *= SD.oversize * (e.tee_oversize > 0.0F ? e.tee_oversize : 1.0F);
        in.tee = true;
        const bool hips = !strcmp(e.body, "humanoid") && !e.skirt;
        in.tee_hem = e.tee_hem < 0.0F ? 0.0F : e.tee_hem > 0.0F ? e.tee_hem : hips ? SUIT_TEE_HEM_DEFAULT : 0.0F;
        in.tee_rot = e.tee_rot_set ? e.tee_rot : -1;
        in.tee_round = !strcmp(e.body, "band");
        if (e.tee_band[0] > 0.0F) in.cut_below_y = bk.floor_y + e.tee_band[0] * bk.height;   // (the tee's own cuts)
        if (e.tee_band[1] > 0.0F) in.cut_above_y = bk.floor_y + e.tee_band[1] * bk.height;
    }
    memcpy(in.color, set->color, 3);
    u8 *img[SUIT_DECALS] = { 0 };
    for (int k = 0; k < SUIT_DECALS; k++) {
        memcpy(in.decal_tweak[k], e.decal[k], sizeof in.decal_tweak[k]);
        if (tee) {   // the t-shirt: this fighter's picture on the chest, nothing else (its tweak: tee_front, not the suit's shirt_front)
            if (k != SUIT_D_SHIRT_FRONT) continue;
            memcpy(in.decal_tweak[k], e.tee_front, sizeof in.decal_tweak[k]);
            // (the decal tee: the picture's cut-out when it has one, its matte kept as the alpha: where it's clear the fighter's own clothes show)
            const bool cut = SD.decal && s->cut[0] && !sd_decal_mirror();
            img[k] = cut ? suit_detail_load_cutout(s->cut, s->shirt, k, &in.decal_w[k], &in.decal_h[k], &in.decal_aspect[k]) : NULL;
            if (!img[k]) img[k] = suit_detail_load_photo(s->shirt, k, &in.decal_w[k], &in.decal_h[k], &in.decal_aspect[k]);
            in.decal_rgba[k] = img[k];
            continue;
        }
        if (!set->file[k][0]) continue;
        snprintf(path, sizeof path, "%s/details/%s", dir, set->file[k]);
        img[k] = suit_detail_load(path, k, &in.decal_w[k], &in.decal_h[k]);
        in.decal_rgba[k] = img[k];
    }
    in.narms = bk.narms;
    memcpy(in.arm, bk.arm, sizeof in.arm);
    // the decal tee: the shell built only for its frames (the picture's box, the sheets' close-up), the picture upright (no turn); the box
    // down to half the tee's hem (the regions' waist is an overall's top: Mario's bib is the pants region)
    const bool decal = tee && SD.decal;
    if (decal) in.tee_hem *= 0.5F, in.tee_rot = 0;
    SuitShellInfo info;
    s->have_shell = suit_shell_build(&in, &s->shell_rm, &info);
    if (!s->have_shell || decal) rm_free(&s->shell_rm), s->have_shell = false;
    s->print = info.frame[SUIT_D_SHIRT_FRONT], s->waist_y = info.waist_y, s->hem_y = info.hem_y;
    memcpy(s->frames, info.frame, sizeof s->frames), s->ref_floor = bk.floor_y, s->ref_height = bk.height;
    if (decal && img[SUIT_D_SHIRT_FRONT] && world && nworld) {
        // the anchor: the root joint (the first without a parent), the chest in its space, its scale, the fighter's height
        u32 root = 0;
        for (s32 j = 0; jparent && j < nj; j++)
            if (jparent[j] < 0) {
                root = (u32)j;
                break;
            }
        Mat43 R, Ri;
        sd_m43(&R, &world[root < nworld ? root : 0]);
        const SuitDecalFrame *f = &info.frame[SUIT_D_SHIRT_FRONT];
        static f32 chest_k = -1.0F;
        if (chest_k < 0.0F) {
            const char *ev = getenv("SM_SHIRT_DECAL_CHEST");   // (tuning: how far down the tee's front the face goes)
            chest_k = ev && ev[0] ? (f32)atof(ev) : SD_DECAL_CHEST;
        }
        f32 c[3];
        if (f->on && !f->cyl) {   // (the plane's axes are scaled by its extent)
            for (int j = 0; j < 3; j++) c[j] = f->o[j] + 0.5F * f->x[j] + chest_k * f->y[j];
        } else if (f->on) {   // (a band: down its axis)
            const f32 ly = sd_len3(f->y) > 1e-9F ? sd_len3(f->y) : 1.0F;
            for (int j = 0; j < 3; j++) c[j] = f->o[j] + f->y[j] / ly * chest_k * f->h;
        } else {   // (no frame: above the root, at a chest's height)
            c[0] = R.m[3][0], c[1] = bk.floor_y + 0.58F * bk.height, c[2] = R.m[3][2];
        }
        if (root < nworld && mat43_invert(&Ri, &R)) {
            for (int j = 0; j < 3; j++) s->chest[j] = Ri.m[0][j] * c[0] + Ri.m[1][j] * c[1] + Ri.m[2][j] * c[2] + Ri.m[3][j];
            memcpy(s->chest_w, c, sizeof s->chest_w), s->root_ref = R;
            s->root = (s32)root;
            s->root_scale = (sd_len3(R.m[0]) + sd_len3(R.m[1]) + sd_len3(R.m[2])) / 3.0F;
            s->body_h = bk.height;
            s->body_w = f->on && !f->cyl ? f->w : 0.0F;
        }
        // past the picture's edges nothing (clamped: detail_load's see-through ring is what's sampled there); the old mirrored repeat
        // ($SM_SHIRT_DECAL_MIRROR=1, before 2026-12-20's cut-outs) keeps the picture's own edge
        u8 *px = img[SUIT_D_SHIRT_FRONT];
        const s32 pw = in.decal_w[SUIT_D_SHIRT_FRONT], ph = in.decal_h[SUIT_D_SHIRT_FRONT];
        if (sd_decal_mirror()) {
            for (s32 i = 0; i < pw * ph; i++) px[(size_t)i * 4 + 3] = 255;
        } else {   // (the picture's frame faded out over its outer SD_DECAL_FADE: where the frame cuts the character, no hard line across the body)
            const f32 fw = SD_DECAL_FADE * (f32)pw, fh = SD_DECAL_FADE * (f32)ph;
            for (s32 y = 0; y < ph; y++)
                for (s32 x = 0; x < pw; x++) {
                    const f32 dx = (f32)(x < pw - 1 - x ? x : pw - 1 - x), dy = (f32)(y < ph - 1 - y ? y : ph - 1 - y);
                    const f32 k = (dx < fw ? dx / fw : 1.0F) * (dy < fh ? dy / fh : 1.0F);
                    if (k < 1.0F) px[((size_t)y * pw + x) * 4 + 3] = (u8)((f32)px[((size_t)y * pw + x) * 4 + 3] * k + 0.5F);
                }
        }
    }
    u8 *keep = NULL;   // (the projection's per-vertex share: sd_decal_keep)
    if (decal && img[SUIT_D_SHIRT_FRONT] && s->root >= 0 && !(have_box && box.skip)) {
        const char *sh = getenv("SM_SHIRT_DECAL_SHADE");
        // the decal boxes: each side's place at the reference pose, and where the body's front and back part there
        f32 bc[2][3], zmid[2] = { 0, 0 };
        bool bm[2] = { false, false };
        s32 fit = SUIT_FIT_BOX;
        if (gw && have_rest) {   // (Mr. Game & Watch: his whole body at the bind pose is the box, the picture covering it)
            f32 gb[4] = { 1e30F, 1e30F, -1e30F, -1e30F };
            for (u32 i = 0; i < rm->nv; i++) {
                const RmVertex *v = &rm->v[i];
                if (v->bone >= npal) continue;
                const Mat43 *m = &rpal[v->bone];
                const f32 x = m->m[0][0] * v->pos[0] + m->m[1][0] * v->pos[1] + m->m[2][0] * v->pos[2] + m->m[3][0] - ranchor[0];
                const f32 y = m->m[0][1] * v->pos[0] + m->m[1][1] * v->pos[1] + m->m[2][1] * v->pos[2] + m->m[3][1] - ranchor[1];
                gb[0] = x < gb[0] ? x : gb[0], gb[1] = y < gb[1] ? y : gb[1], gb[2] = x > gb[2] ? x : gb[2], gb[3] = y > gb[3] ? y : gb[3];
            }
            if (gb[2] > gb[0] && gb[3] > gb[1]) {
                memset(&box, 0, sizeof box);
                box.side = 'f', box.has[0] = true;
                memcpy(box.box[0], gb, sizeof gb);
                fit = SUIT_FIT_COVER;
                in.mask_all = true;
            }
        }
        if ((have_box || fit == SUIT_FIT_COVER) && have_rest) {
            in.rest_pal = rpal;
            // the projection: only the torso's joints (suit.h suit_decal_joints), Mr. Game & Watch all of him
            if (!in.mask_all && rpos && rnj == nj) in.mask_keep = keep = sd_decal_keep(s, be, &sm, rm, nj, jparent, (const f32 (*)[3])rpos, rpal, npal, &e, have_box ? &box : NULL);
            for (int k = 0; k < 2; k++)
                if (box.has[k] && (box.side == '2' || box.side == (k ? 'b' : 'f'))) {
                    bm[k] = sd_box_measure(&in, rpal, ranchor, box.box[k], k ? -1 : 1, keep, bc[k], &zmid[k]);
                    if (!bm[k] && keep) bm[k] = sd_box_measure(&in, rpal, ranchor, box.box[k], k ? -1 : 1, NULL, bc[k], &zmid[k]);   // (nothing kept in it)
                }
            if (!bm[0] && !bm[1] && (box.has[0] || box.has[1])) fprintf(stderr, "suitdraw: %s: its decal box covers none of the body at the bind pose: the rule's place\n", s->fighter);
        }
        const int k0 = bm[0] ? 0 : bm[1] ? 1 : -1;   // the first mask's box (the front's; the back's alone)
        const bool two = bm[0] && bm[1];
        in.mask_side_ramp = 0.03F * bk.height;
        in.mask_side = two ? 1 : k0 == 1 ? -1 : 0;   // (a front box alone: the whole mask, as the rule's)
        in.mask_mid_z = k0 >= 0 ? zmid[k0] : 0.0F;
        s->box_side = two ? '2' : k0 == 0 ? 'f' : k0 == 1 ? 'b' : 0;   // (tuning: how much of the body's shading the picture takes)
        s->mi = malloc(sizeof *s->mi);
        in.mask_upper = SD.decal_mask == SD_MASK_UPPER;
        in.mask_mirror = sd_decal_mirror();
        in.finish = SD.finish;
        const SuitDecalFrame *mbox = SD.decal_mask == SD_MASK_CHEST ? &info.frame[SUIT_D_SHIRT_FRONT] : NULL;
        suit_cloth_colour(&in, mbox, in.cloth);
        memcpy(s->cloth, in.cloth, sizeof s->cloth);
        if (SD.finish != SUIT_FIN_PRINT)
            suit_finish_picture(img[SUIT_D_SHIRT_FRONT], in.decal_w[SUIT_D_SHIRT_FRONT], in.decal_h[SUIT_D_SHIRT_FRONT], SD.finish, in.cloth);
        s->have_mask = suit_mask_build(&in, SD.decal_mask == SD_MASK_CHEST ? &info.frame[SUIT_D_SHIRT_FRONT] : NULL, img[SUIT_D_SHIRT_FRONT], in.decal_w[SUIT_D_SHIRT_FRONT], in.decal_h[SUIT_D_SHIRT_FRONT],
                                       sh && sh[0] ? (f32)atof(sh) : SD_DECAL_SHADE, &s->mask_rm, s->mi);
        if (!s->have_mask) rm_free(&s->mask_rm), free(s->mi), s->mi = NULL;
        if (s->have_mask && getenv("SUIT_DEBUG"))
            for (u32 p = 0; p < s->mask_rm.np; p++)
                if (s->mask_rm.p[p].ndraws)
                    fprintf(stderr, "suitdbg decal: part %u %s: %u triangles\n", p, shown[p] ? "shown" : "hidden", s->mask_rm.d[s->mask_rm.p[p].first_draw].count / 3);
        s->aspect = in.decal_aspect[SUIT_D_SHIRT_FRONT] > 0.0F ? in.decal_aspect[SUIT_D_SHIRT_FRONT] : 1.0F;
        s->fit = fit, s->k0 = s->have_mask ? k0 : -1;
        for (int k = 0; k < 2; k++)
            if (bm[k]) memcpy(s->bc[k], bc[k], sizeof s->bc[k]), memcpy(s->bbox[k], box.box[k], sizeof s->bbox[k]);
        if (s->have_mask && k0 >= 0) sd_box_place(s, bc[k0], box.box[k0], fit, s->chest, &s->pic_h, &s->pic_w, s->pic_uv);
        else if (s->have_mask) sd_decal_place(s, &in, &info.frame[SUIT_D_SHIRT_FRONT], &e);
        if (s->have_mask && two) {   // (both: the back's own mask, the back half, and its own place)
            SuitMaskInfo mi2;
            in.mask_side = -1, in.mask_mid_z = zmid[1];
            s->have_mask2 = suit_mask_build(&in, SD.decal_mask == SD_MASK_CHEST ? &info.frame[SUIT_D_SHIRT_FRONT] : NULL, img[SUIT_D_SHIRT_FRONT], in.decal_w[SUIT_D_SHIRT_FRONT],
                                            in.decal_h[SUIT_D_SHIRT_FRONT], sh && sh[0] ? (f32)atof(sh) : SD_DECAL_SHADE, &s->mask2_rm, &mi2);
            if (s->have_mask2) sd_box_place(s, bc[1], box.box[1], fit, s->chest2, &s->pic_h2, &s->pic_w2, s->pic_uv2);
            else rm_free(&s->mask2_rm);
        }
    }
    // the hidden cloth (the tee over a skirt or a dress: the fighter's own kept, nothing hidden or collapsed, no generated skirt)
    const bool own_skirt = tee && e.skirt;
    s->nd = rm->nd;
    s->dhide = calloc(rm->nd ? rm->nd : 1, 1);
    u32 nhid = 0;
    for (u32 d = 0; d < rm->nd && !own_skirt && !decal; d++) s->dhide[d] = bk.dhide[d] & 1, nhid += s->dhide[d];
    s->any_hidden = nhid > 0;
    u32 ncol = 0;
    for (u32 i = 0; i < bk.npal; i++) ncol += bk.shide[i] != 0;
    if (ncol && !decal) {   // (the decal tee: the fighter's own clothes all kept)
        s->shide = malloc(bk.npal), memcpy(s->shide, bk.shide, bk.npal), s->nshide = bk.npal;
        s->scen = malloc(sizeof *s->scen * bk.npal);
        suit_slot_centres(rm, bk.npal, s->scen);
        s->slead = malloc(sizeof *s->slead * bk.npal);
        suit_slot_leads(rm, bk.npal, bk.shide, s->slead);
        if (own_skirt) {   // (over its own skirt the tee keeps the cloth hung from the waist or below, and still takes off a cape or
                           // a mantle: a piece whose lead slot (where it hangs from) is above the waist at the wait pose; Zelda's, Lucina's)
            const f32 above = info.waist_y + 0.05F * bk.height;
            ncol = 0;
            for (u32 i = 0; i < bk.npal; i++) {
                if (!s->shide[i]) continue;
                const u32 l = s->slead[i] < npal ? s->slead[i] : i;
                const f32 *c = s->scen[l];
                const f32 y = pal[l].m[0][1] * c[0] + pal[l].m[1][1] * c[1] + pal[l].m[2][1] * c[2] + pal[l].m[3][1];
                s->shide[i] = y > above, ncol += s->shide[i];
            }
            if (!ncol) free(s->shide), free(s->scen), free(s->slead), s->shide = NULL, s->scen = NULL, s->slead = NULL, s->nshide = 0;
        }
    }
    s->have_shoes = s->have_shell && !own_skirt && suit_shoes_build(rm, bk.dhide, bk.vcls, &s->shoes_rm);
    // the skirt: its description at the reference pose, its mesh, the reference joints (each entity's rest frame)
    if (e.skirt && !(SD.shirt && !SD.suit) && s->have_shell && world && nworld &&
        suit_skirt_desc(bk.jcls, jparent, nj, world, nworld, &info, bk.floor_y, bk.height, in.offset, &s->skirt_d)) {
        suit_skirt_tune(&s->skirt_d, tune);
        SuitSkirt *sk = suit_skirt_new(&s->skirt_d, world, nworld);
        if (sk) {
            u8 *hem = NULL;
            s32 hw = 0, hh = 0;
            if (set->file[SUIT_D_SKIRT_HEM][0]) {
                snprintf(path, sizeof path, "%s/details/%s", dir, set->file[SUIT_D_SKIRT_HEM]);
                hem = suit_detail_load(path, SUIT_D_SKIRT_HEM, &hw, &hh);
            }
            suit_skirt_build(sk, &s->skirt_rm, set->color, hem, hw, hh);
            s->have_skirt = true;
            free(hem);
            suit_skirt_free(sk);
            s->ref_world = malloc(sizeof *s->ref_world * nworld);
            memcpy(s->ref_world, world, sizeof *s->ref_world * nworld);
            s->nref = nworld;
        }
    }
    snprintf(s->log, sizeof s->log, "%u of %u triangles shelled, %u hidden draws, %u print triangles%s%s%s%s", info.tris_shell, info.tris_in, nhid, info.tris_decal[SUIT_D_SHIRT_FRONT],
             s->have_skirt ? ", a skirt" : "", s->have_shoes ? ", the shoes kept" : "", info.tris_hem ? ", a hem" : "", own_skirt ? ", its own skirt" : "");
    if (decal)
        snprintf(s->log, sizeof s->log, "decal (%s): %u mask triangles, on joint %d, chest (%.2f %.2f %.2f), height %.2f, width %.2f, face %s%s",
                 SD.decal_mask == SD_MASK_CHEST ? "chest" : SD.decal_mask == SD_MASK_BODY ? "body" : "upper", s->mi ? s->mi->ntris : 0, (int)s->root, (double)s->chest[0], (double)s->chest[1], (double)s->chest[2], (double)s->body_h, (double)s->body_w,
                 s->face[2] > 0.0F ? "found" : s->pic_h > 0.0F ? "none (a portrait's)" : "none (the centre)", s->mi ? "" : " (no mask: nothing drawn)");
    if (decal && have_box && box.skip) snprintf(s->log + strlen(s->log), sizeof s->log - strlen(s->log), ", no decal (decal_boxes.toml)");
    if (decal && s->box_side)
        snprintf(s->log + strlen(s->log), sizeof s->log - strlen(s->log), ", decal box %s", s->box_side == '2' ? "front and back" : s->box_side == 'b' ? "back" : "front");
    if (decal && s->pic_h > 0.0F)
        snprintf(s->log + strlen(s->log), sizeof s->log - strlen(s->log), ", region %.2f..%.2f x %.2f, picture %.2f, %s, cloth #%02x%02x%02x",
                 (double)s->region[1], (double)s->region[0], (double)s->region[2], (double)s->pic_h, kSuitFinishName[SD.finish],
                 (unsigned)(s->cloth[0] * 255.0F), (unsigned)(s->cloth[1] * 255.0F), (unsigned)(s->cloth[2] * 255.0F));
    if (tee && info.frame[SUIT_D_SHIRT_FRONT].rot) snprintf(s->log + strlen(s->log), sizeof s->log - strlen(s->log), ", the picture turned %d", (int)info.frame[SUIT_D_SHIRT_FRONT].rot);
    for (int k = 0; k < SUIT_DECALS; k++) free(img[k]);
    free(not_shelled), free(jparent), free(allp), free(shown), free(keep), free(rpos);
    suit_bake_free(&bk);
    if (SD.imp) importer_lock(SD.imp, be->lock_domain);
    be->unload(&sm);
    if (SD.imp) importer_unlock(SD.imp, be->lock_domain);
}

static int SDLCALL sd_worker(void *p)
{
    sd_build((SuitDrawn *)p);
    SDL_SetAtomicInt(&SD.busy, 2);
    return 0;
}

// --- the main thread -----------------------------------------------------------------------------------------------------

static SuitDrawn *sd_new(const StudioBackend *be, const char *fighter, int slot)
{
    SuitDrawn *s = calloc(1, sizeof *s);
    s->be = be, s->slot = slot, s->gen = SD.gen, s->st = SD_QUEUED, s->used = SD.frame, s->glasses_slot = -1, s->head_joint = -1, s->root = -1;
    snprintf(s->fighter, sizeof s->fighter, "%s", fighter);
    if (SD.shirt) {   // (the art is looked up here, on the main thread: the table isn't read by the worker)
        StudioCostume cos[64];
        const int nc = be->costumes ? be->costumes(fighter, cos, 64) : 0;
        int ci = 0;
        for (int i = 0; i < nc; i++)
            if (cos[i].slot == slot) ci = i;
        const WeebArt *wa = weebart_find_kind(be->game, fighter, ci);
        s->face[0] = s->face[1] = 0.5F;
        if (wa) memcpy(s->face, wa->face, sizeof s->face), snprintf(s->cut, sizeof s->cut, "%s", wa->cut);
        if (wa) snprintf(s->shirt, sizeof s->shirt, "%s", wa->image), SDL_Log("suitdraw: %s %s slot %d (costume %d): shirt of %s (mal %ld)", be->game, fighter, slot, ci, wa->character, wa->mal);
    }
    return s;
}

// A finished build's meshes uploaded (main thread).
static void sd_upload(MeshGpu **g, RmModel *rm);
static void sd_finish(SuitDrawn *s)
{
    if (s->have_shell) sd_upload(&s->shell, &s->shell_rm), s->have_shell = false;
    if (s->have_skirt) sd_upload(&s->skirt, &s->skirt_rm), s->have_skirt = false;
    if (s->have_shoes) sd_upload(&s->shoes, &s->shoes_rm), s->have_shoes = false;
    if (s->have_mask) sd_upload(&s->mask, &s->mask_rm), s->have_mask = false;
    if (s->have_mask2) sd_upload(&s->mask2, &s->mask2_rm), s->have_mask2 = false;
    const bool any = s->shell || s->mask || s->glasses_slot >= 0;
    s->st = any ? SD_READY : SD_NONE;
    SDL_Log("suitdraw: %s %s s%d: %s", s->be->game, s->fighter, s->slot, s->log[0] ? s->log : any ? "ready" : "nothing to draw");
}

// Out of the table and freed (not the one building).
static void sd_remove(SuitDrawn *s)
{
    if (!s || s == SD.job) return;
    for (int i = 0; i < SD.ne; i++)
        if (SD.e[i] == s) {
            SD.e[i] = SD.e[--SD.ne];
            break;
        }
    sd_free(s);
}

SuitDrawn *suitdraw_build_now(const StudioBackend *be, const char *fighter, int slot)
{
    if (!suitdraw_on() || !be || !fighter || !fighter[0]) return NULL;
    for (int i = SD.ne - 1; i >= 0; i--)   // (an older build of the same costume: replaced)
        if (SD.e[i] != SD.job && SD.e[i]->be == be && SD.e[i]->slot == slot && !strcmp(SD.e[i]->fighter, fighter)) sd_remove(SD.e[i]);
    if (SD.ne == SD_MAX) {
        int lru = -1;
        for (int i = 0; i < SD.ne; i++)
            if (SD.e[i] != SD.job && (lru < 0 || SD.e[i]->used < SD.e[lru]->used)) lru = i;
        if (lru < 0) return NULL;
        sd_remove(SD.e[lru]);
    }
    SuitDrawn *s = sd_new(be, fighter, slot);
    s->st = SD_BUILDING;
    sd_build(s);
    sd_finish(s);
    SD.e[SD.ne++] = s;
    return s;
}

SuitDrawn *suitdraw_build_own(const StudioBackend *be, const char *fighter, int slot)
{
    if (!suitdraw_on() || !be || !fighter || !fighter[0]) return NULL;
    SuitDrawn *s = sd_new(be, fighter, slot);
    s->st = SD_BUILDING;
    sd_build(s);
    sd_finish(s);
    return s;   // (not in the table: the caller's, freed by suitdraw_release)
}

bool suitdraw_ready(const SuitDrawn *s) { return s && s->st == SD_READY; }
const char *suitdraw_log(const SuitDrawn *s) { return s ? s->log : ""; }
void suitdraw_release(SuitDrawn *s) { sd_remove(s); }

bool suitdraw_print_frame(const SuitDrawn *s, SuitDecalFrame *f, f32 *waist_y, f32 *hem_y)
{
    if (!s || !s->print.on) return false;
    *f = s->print;
    if (waist_y) *waist_y = s->waist_y;
    if (hem_y) *hem_y = s->hem_y;
    return true;
}

SuitDrawn *suitdraw_get(const StudioBackend *be, const char *fighter, int slot)
{
    if (!suitdraw_on() || !be || !fighter || !fighter[0]) return NULL;
    for (int i = 0; i < SD.ne; i++) {
        SuitDrawn *s = SD.e[i];
        if (s->be == be && s->slot == slot && !strcmp(s->fighter, fighter) && s->gen == SD.gen) {
            s->used = SD.frame;
            return s->st == SD_READY ? s : NULL;
        }
    }
    if (SD.ne == SD_MAX) {   // the least recently asked for out (not the one building)
        int lru = -1;
        for (int i = 0; i < SD.ne; i++)
            if (SD.e[i] != SD.job && (lru < 0 || SD.e[i]->used < SD.e[lru]->used)) lru = i;
        if (lru < 0) return NULL;
        sd_free(SD.e[lru]);
        SD.e[lru] = SD.e[--SD.ne];
    }
    SD.e[SD.ne++] = sd_new(be, fighter, slot);
    return NULL;
}

static void sd_upload(MeshGpu **g, RmModel *rm)
{
    *g = mesh_upload(rm);
    mesh_programs_want(rm);
    rm_free(rm);
}

void suitdraw_pump(void)
{
    SD.frame++;
    // a finished build: uploaded (or dropped when the props changed meanwhile)
    if (SD.job && SDL_GetAtomicInt(&SD.busy) == 2) {
        SDL_WaitThread(SD.thr, NULL);
        SD.thr = NULL;
        SuitDrawn *s = SD.job;
        SD.job = NULL;
        SDL_SetAtomicInt(&SD.busy, 0);
        bool kept = false;
        for (int i = 0; i < SD.ne; i++) kept |= SD.e[i] == s;
        if (!kept || s->gen != SD.gen) {
            if (kept)
                for (int i = 0; i < SD.ne; i++)
                    if (SD.e[i] == s) SD.e[i] = SD.e[--SD.ne];
            sd_free(s);
        } else {
            sd_finish(s);
        }
    }
    // the next build
    if (!SD.job)
        for (int i = 0; i < SD.ne; i++) {
            SuitDrawn *s = SD.e[i];
            if (s->st != SD_QUEUED) continue;
            s->st = SD_BUILDING;
            SD.job = s;
            SDL_SetAtomicInt(&SD.busy, 1);
            SD.thr = SD.imp ? SDL_CreateThread(sd_worker, "suitdraw", s) : NULL;   // (no importer, a scripted run: no lock to share the games' files with, so here)
            if (!SD.thr) sd_worker(s);
            break;
        }
}

bool suitdraw_pending(void)
{
    if (SD.job) return true;
    for (int i = 0; i < SD.ne; i++)
        if (SD.e[i]->st == SD_QUEUED) return true;
    return false;
}

const Mat43 *suitdraw_body_palette(const SuitDrawn *s, const Mat43 *pal, u32 npal)
{
    if (!s || !s->shide || !s->shell || npal > s->nshide || npal > RM_MAX_BONES) return pal;
    static Mat43 out[RM_MAX_BONES];
    return suit_collapse_slots(pal, npal, s->shide, (const f32(*)[3])s->scen, s->slead, out);
}

void suitdraw_body_begin(const SuitDrawn *s, const MeshGpu *body)
{
    if (!s || !s->any_hidden || !s->shell) return;
    mesh_set_draw_skip(body, s->dhide, s->nd);
    SD.skip_g = body;
}

void suitdraw_body_end(void)
{
    if (SD.skip_g) mesh_set_draw_skip(NULL, NULL, 0);
    SD.skip_g = NULL;
}

static SdSkirt *sd_skirt_of(const SuitDrawn *s, int entity)
{
    if (entity < 0 || entity >= SD_ENTS) return NULL;
    SdSkirt *k = &SD.ent[entity];
    if (k->owner != s) {
        suit_skirt_free(k->s);
        memset(k, 0, sizeof *k);
        k->owner = s;
        k->s = suit_skirt_new(&s->skirt_d, s->ref_world, s->nref);
    }
    return k->s ? k : NULL;
}

// The MLG winner's scene (mlg_victor.c) asks where the glasses are on the pose it measures (the eyes it aims the camera and the hit marker at), and may have a root-slot
// anchor carried into the head's joint (sd_head_carry).
static struct {
    bool probe, carry;
    bool seen, reached;
    f32 pos[3], fwd[3], up[3], width;    // probe: the last glasses matrix (pal's frame)
} SD_GF;


static void sd_glasses_note(const Mat43 *G)
{
    const f32 *x = G->m[0], *y = G->m[1], *z = G->m[2], *t = G->m[3];
    SD_GF.seen = true, SD_GF.width = sd_len3(x);
    for (int j = 0; j < 3; j++) SD_GF.pos[j] = t[j], SD_GF.fwd[j] = z[j], SD_GF.up[j] = y[j];
    const f32 lf = sd_len3(SD_GF.fwd), lu = sd_len3(SD_GF.up);
    for (int j = 0; j < 3 && lf > 1e-9F && lu > 1e-9F; j++) SD_GF.fwd[j] /= lf, SD_GF.up[j] /= lu;
}

void suitdraw_glasses_probe(bool on) { SD_GF.probe = on, SD_GF.seen = SD_GF.reached = false; }
bool suitdraw_glasses_ready(void) { return SD_GF.reached; }
bool suitdraw_glasses_seen(f32 pos[3], f32 fwd[3], f32 up[3], f32 *width)
{
    if (!SD_GF.seen) return false;
    for (int j = 0; j < 3; j++) pos[j] = SD_GF.pos[j], fwd[j] = SD_GF.fwd[j], up[j] = SD_GF.up[j];
    *width = SD_GF.width;
    return true;
}
void suitdraw_glasses_carry(bool on) { SD_GF.carry = on; }

// The decal tee's picture for this frame: upright and facing the camera, its face box's centre at the chest (the reference pose's chest
// carried by the root joint: the fighter's position and facing, not its pose), its size fixed per fighter (SD_DECAL_*: from its
// height and the face's share of the picture), a little larger where the body comes toward the viewer (the bulge: the print takes
// some of the body's shape). The mask moves over it as the fighter poses; past its edges nothing is drawn (clamped to the clear ring), and
// with a cut-out only the character is (its matte the alpha): the fighter's own model shows around it. Then the mask drawn with it.
static f32 sd_env(const char *name, f32 def)
{
    const char *e = getenv(name);
    return e && e[0] ? (f32)atof(e) : def;
}

static void sd_decal_draw_one(const SuitDrawn *s, MeshGpu *mask, const f32 chest[3], f32 pic_h, f32 pic_w, const f32 pic_uv[2], const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal,
                              const RmMtx34 *world, u32 nworld, const MeshView *v)
{
    if (s->root < 0 || !world || (u32)s->root >= nworld) return;
    f32 R[3], U[3], Z[3];
    for (int j = 0; j < 3; j++) R[j] = v->view[j * 4 + 0], U[j] = v->view[j * 4 + 1], Z[j] = v->view[j * 4 + 2];
    const f32 lr = sd_len3(R), lu = sd_len3(U), lz = sd_len3(Z);
    if (lr < 1e-9F || lu < 1e-9F || lz < 1e-9F) return;
    for (int j = 0; j < 3; j++) R[j] /= lr, U[j] /= lu, Z[j] /= lz;
    Mat43 m;
    sd_m43(&m, &world[s->root]);
    // the wide rule: the root's frame is stretched on world x and z (its x and z columns k times its y's; a rotation and a uniform scale
    // keep the three equal). The picture is placed and sized on the unstretched frame, then stretched with the body (M x the stretch's
    // inverse, about the root's origin, below): a k times wider picture on a k times wider chest
    f32 wx = 1.0F, wz = 1.0F;
    {
        const f32 cy = sqrtf(m.m[0][1] * m.m[0][1] + m.m[1][1] * m.m[1][1] + m.m[2][1] * m.m[2][1]);
        const f32 cx = sqrtf(m.m[0][0] * m.m[0][0] + m.m[1][0] * m.m[1][0] + m.m[2][0] * m.m[2][0]);
        const f32 cz = sqrtf(m.m[0][2] * m.m[0][2] + m.m[1][2] * m.m[1][2] + m.m[2][2] * m.m[2][2]);
        if (cy > 1e-9F) wx = cx / cy, wz = cz / cy;
        if (fabsf(wx - 1.0F) < 0.01F && fabsf(wz - 1.0F) < 0.01F) wx = wz = 1.0F;
        if (getenv("SM_SHIRT_DECAL_NOSTRETCH")) wx = wz = 1.0F;   // (comparing: the picture as before, unstretched)
        for (int r = 0; r < 3; r++) m.m[r][0] /= wx, m.m[r][2] /= wz;
        if (getenv("SUIT_DECAL_DBG")) fprintf(stderr, "decaldbg %s: the wide stretch %.3f x %.3f\n", s->fighter, (double)wx, (double)wz);
    }
    f32 C[3];
    for (int j = 0; j < 3; j++) C[j] = m.m[0][j] * chest[0] + m.m[1][j] * chest[1] + m.m[2][j] * chest[2] + m.m[3][j];
    const f32 sc = (sd_len3(m.m[0]) + sd_len3(m.m[1]) + sd_len3(m.m[2])) / 3.0F;
    const f32 Hb = s->body_h * (s->root_scale > 1e-9F ? sc / s->root_scale : 1.0F);
    if (Hb < 1e-6F) return;
    static f32 kface = -1.0F, kmin, kmax, knone, kwide, bulge;
    if (kface < 0.0F) {
        kface = sd_env("SM_SHIRT_DECAL_FACE", SD_DECAL_FACE), kmin = sd_env("SM_SHIRT_DECAL_MIN", SD_DECAL_MIN);
        kmax = sd_env("SM_SHIRT_DECAL_MAX", SD_DECAL_MAX), knone = sd_env("SM_SHIRT_DECAL_NOFACE", SD_DECAL_NOFACE);
        kwide = sd_env("SM_SHIRT_DECAL_WIDTH", SD_DECAL_WIDTH), bulge = sd_env("SM_SHIRT_DECAL_BULGE", SD_DECAL_BULGE);
    }
    // the size: the face kface x H tall, the picture between kmin and kmax x H; no face: knone x H, its centre at the chest; at least
    // kwide x the chest's width wide
    const bool face = s->face[2] > 0.0F && s->face[3] > 0.0F;
    const f32 ia = s->aspect > 1e-3F ? s->aspect : 1.0F;
    f32 PH = face ? kface * Hb / s->face[3] : knone * Hb;
    if (PH < kmin * Hb) PH = kmin * Hb;
    if (PH * ia < kwide * s->body_w * Hb / s->body_h) PH = kwide * s->body_w * Hb / s->body_h / ia;
    if (PH > kmax * Hb) PH = kmax * Hb;
    if (pic_h > 0.0F) PH = pic_h * Hb / s->body_h;   // (the placement rule's: sd_decal_place)
    const f32 PW = pic_h > 0.0F && pic_w > 0.0F ? pic_w * Hb / s->body_h : PH * ia;   // (a decal box's fit: its own width)
    if (getenv("SUIT_DECAL_DBG"))
        fprintf(stderr, "decaldbg %s: root (%.2f %.2f %.2f) chest (%.2f %.2f %.2f) H %.2f pic %.2f x %.2f face %.2f,%.2f\n", s->fighter, (double)m.m[3][0], (double)m.m[3][1],
                (double)m.m[3][2], (double)C[0], (double)C[1], (double)C[2], (double)Hb, (double)PW, (double)PH, (double)s->face[0], (double)s->face[1]);
    const f32 uc = pic_h > 0.0F ? pic_uv[0] : face ? s->face[0] + 0.5F * s->face[2] : 0.5F;
    const f32 vc = pic_h > 0.0F ? pic_uv[1] : face ? s->face[1] + 0.5F * s->face[3] : 0.5F;
    const f32 cr = C[0] * R[0] + C[1] * R[1] + C[2] * R[2], cu = C[0] * U[0] + C[1] * U[1] + C[2] * U[2], cz = C[0] * Z[0] + C[1] * Z[1] + C[2] * Z[2];
    const f32 kz = bulge / Hb, a0 = 1.0F + kz * cz;   // q = a0 - kz (p . Z): 1 at the chest's depth, below it nearer the viewer
    MeshView vv = *v;
    f32 *M = vv.tex_proj;   // (column-major: M[col * 4 + row]; rows s, t, the ripple (none), q)
    for (int j = 0; j < 3; j++) {
        M[j * 4 + 0] = -uc * kz * Z[j] + R[j] / PW;
        M[j * 4 + 1] = -vc * kz * Z[j] - U[j] / PH;
        M[j * 4 + 2] = 0.0F;
        M[j * 4 + 3] = -kz * Z[j];
    }
    M[12] = uc * a0 - cr / PW, M[13] = vc * a0 + cu / PH, M[14] = 0.0F, M[15] = a0;
    if (wx != 1.0F || wz != 1.0F) {   // (x the stretch's inverse: p -> o + (p - o) / k on x and z, o the root's origin)
        const f32 ox = m.m[3][0], oz = m.m[3][2];
        for (int r = 0; r < 4; r++) {
            M[12 + r] += M[0 + r] * (ox - ox / wx) + M[8 + r] * (oz - oz / wz);
            M[0 + r] /= wx, M[8 + r] /= wz;
        }
    }
    mesh_draw(mask, parts, nparts, pal, npal, &vv);
}

// The decal's draw: the mask with the picture; a fighter with boxes on both sides draws the back's mask with its own place too.
static void sd_decal_draw(const SuitDrawn *s, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const RmMtx34 *world, u32 nworld, const MeshView *v)
{
    sd_decal_draw_one(s, s->mask, s->chest, s->pic_h, s->pic_w, s->pic_uv, parts, nparts, pal, npal, world, nworld, v);
    if (s->mask2) sd_decal_draw_one(s, s->mask2, s->chest2, s->pic_h2, s->pic_w2, s->pic_uv2, parts, nparts, pal, npal, world, nworld, v);
}

void suitdraw_after(SuitDrawn *s, int entity, u32 tick, const u32 *parts, u32 nparts, const Mat43 *pal, u32 npal, const RmMtx34 *world, u32 nworld,
                    f32 floor_y, const MeshView *v)
{
    if (!s) return;
    if (SD_GF.probe && entity < 8) SD_GF.reached = true;
    mesh_set_recolor(NULL, 0);
    if (s->shell || s->mask || s->glasses_slot >= 0) s_drawn++;
    if (s->shell) mesh_draw(s->shell, parts, nparts, pal, npal, v);
    if (s->mask && s->mi && !s_decal_hidden) sd_decal_draw(s, parts, nparts, pal, npal, world, nworld, v);
    if (s->shell && s->shoes) mesh_draw(s->shoes, parts, nparts, pal, npal, v);   // (the hidden dress's shoes)
    // the skirt: once per sim tick from the joints drawn (a jump back, a long gap or a first sight: from rest)
    if (s->skirt && world && nworld) {
        SdSkirt *k = sd_skirt_of(s, entity);
        if (k) {
            if (!k->live || tick < k->tick || tick - k->tick > 4) {
                suit_skirt_step(k->s, world, nworld, floor_y, true);
                for (int i = 0; i < 30; i++) suit_skirt_step(k->s, world, nworld, floor_y, false);
                k->live = true;
            } else {
                for (u32 t = k->tick; t < tick; t++) suit_skirt_step(k->s, world, nworld, floor_y, false);
            }
            k->tick = tick;
            static Mat43 spal[SD_SKIRT_PAL];
            const u32 n = suit_skirt_palette(k->s, spal, SD_SKIRT_PAL);
            u32 part = 0;
            if (n) mesh_draw(s->skirt, &part, 1, spal, n, v);
        }
    }
    // the glasses at the eyeline anchor (the MLG winner's scene: with none, at the eyes it measured)
    const bool anchored = s->glasses_slot >= 0 && (u32)s->glasses_slot < npal;
    if (anchored) {
        const u8 gs = SD.glasses_style < EYE_GLASSES_STYLES ? SD.glasses_style : 0;
        if (!SD.glasses_gpu[gs]) {
            RmModel rm;
            eye_glasses_build_style(&rm, gs);
            SD.glasses_gpu[gs] = mesh_upload(&rm);
            mesh_programs_want(&rm);
            rm_free(&rm);
        }
        Mat43 G;
        if (SD_GF.carry && s->head_joint >= 0 && world && (u32)s->head_joint < nworld) {   // (a root-slot anchor: with the head)
            Mat43 H;
            sd_m43(&H, &world[s->head_joint]);
            mat43_mul(&G, &H, &s->head_local);
        } else {
            mat43_mul(&G, &pal[s->glasses_slot], &s->glasses_local);
        }
        if (SD_GF.probe) {
            if (entity < 8) sd_glasses_note(&G);   // (a group's first body's: its other bodies are `entity` 16 and up)
            return;   // (measured only: nothing drawn)
        }
        u32 part = 0;
        if (SD.glasses_gpu[gs]) mesh_draw(SD.glasses_gpu[gs], &part, 1, &G, 1, v);
    }
}

// --- the prop studio (skinprop.inc) ------------------------------------------------------------------------------------

void suitdraw_glasses_set(SuitDrawn *s, const EyeAnchor *a)
{
    if (!s) return;
    // (as the build reads the file: an anchor with how = "none", no slot or a world placement isn't drawn in a match)
    if (a && a->set && strcmp(a->how, "none") && a->slot >= 0 && !a->has_world) {
        s->glasses_slot = a->slot;
        eye_anchor_matrix(a, &s->glasses_local);
    } else {
        s->glasses_slot = -1;
    }
    if (s->st == SD_NONE && s->glasses_slot >= 0) s->st = SD_READY;
}

bool suitdraw_decal_refit(SuitDrawn *s, const f32 face[4])
{
    if (!s || s->k0 < 0 || !s->mask) return false;
    if (face) memcpy(s->face, face, sizeof s->face);
    sd_box_place(s, s->bc[s->k0], s->bbox[s->k0], s->fit, s->chest, &s->pic_h, &s->pic_w, s->pic_uv);
    if (s->mask2) sd_box_place(s, s->bc[1], s->bbox[1], s->fit, s->chest2, &s->pic_h2, &s->pic_w2, s->pic_uv2);
    return true;
}


int suitdraw_decal_njoints(const SuitDrawn *s) { return s && s->dj_name ? s->dj_n : 0; }

bool suitdraw_decal_joint(const SuitDrawn *s, int i, const char **name, int *cls, bool *in, int *ov, unsigned *verts)
{
    if (!s || !s->dj_name || i < 0 || i >= s->dj_n) return false;
    if (name) *name = s->dj_name[i];
    if (cls) *cls = s->dj_cls[i];
    if (in) *in = s->dj_in[i] != 0;
    if (ov) *ov = s->dj_ov[i];
    if (verts) *verts = s->dj_vc[i];
    return true;
}

// models.c's hooks (models.h ModelsSuitHooks): a game's kind (or the model's name) as the studio's backend and fighter name.
static SuitDrawn *sd_get_kind(s32 game, s32 kind, const char *name, s32 slot)
{
    const StudioBackend *be = NULL;
    const char *nm = name;
    switch (game) {
    case MGAME_SSB64: be = studio_ssb64_backend(), nm = ssb64_skin_name(kind); break;
    case MGAME_MELEE: be = studio_melee_backend(), nm = melee_skin_name(kind); break;
    case MGAME_BRAWL:
        be = studio_brawl_backend(), nm = NULL;
        for (int i = 0; i < BRAWL_NFIGHTERS && !nm; i++)
            if (kBrawlFighters[i].kind == kind) nm = kBrawlFighters[i].name;
        break;
    case MGAME_SM4SH: be = studio_sm4sh_backend(); break;
    case MGAME_ULTIMATE: be = studio_ult_backend(); break;
    default: break;
    }
    return be && nm ? suitdraw_get(be, nm, slot) : NULL;
}

void suitdraw_models_hooks(struct Models *m)
{
    (void)m;
    static const ModelsSuitHooks h = { suitdraw_on, sd_get_kind, suitdraw_body_palette, suitdraw_body_begin, suitdraw_body_end, suitdraw_after, suitdraw_glasses_carry };
    models_set_suit_hooks(&h);
}

void suitdraw_shutdown(void)
{
    if (SD.thr) SDL_WaitThread(SD.thr, NULL), SD.thr = NULL;
    if (SD.job) {
        bool kept = false;
        for (int i = 0; i < SD.ne; i++) kept |= SD.e[i] == SD.job;
        if (!kept) sd_free(SD.job);
        SD.job = NULL;
    }
    sd_drop_all();
    for (int i = 0; i < SD.ne; i++) sd_free(SD.e[i]);
    SD.ne = 0;
    for (int i = 0; i < EYE_GLASSES_STYLES; i++) mesh_destroy(SD.glasses_gpu[i]), SD.glasses_gpu[i] = NULL;
}
