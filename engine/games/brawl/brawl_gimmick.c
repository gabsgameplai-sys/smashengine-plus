// brawl_gimmick.c — the moving parts of Brawl stages their modules run (brawl_gimmick.h; research/brawl/stages.md).
#include "brawl_gimmick.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_fxevent.h"
#include "brawl_damage.h"
#include "brawl_disc.h"
#include "brawl_game.h"
#include "brawl_ground.h"
#include "brawl_hit.h"
#include "brawl_hitfx.h"
#include "brawl_math.h"
#include "brawl_sound.h"
#include "sm_be.h"
#include "sm_data.h"
#include "sm_sim.h"

// --- the state (StageState.game; zero at match start) ----------------------------------------------------------------

#define GH_PIECES 3
#define PL_LEAVES 11
#define PL_LEFT 10          // the big leaf at the bottom left (grPlanktonAshibaLeft; collision object 10)
#define REC_ENT 16          // entities whose hits a part remembers (the fighters and their articles come first)

// What one entity's hitboxes have done to a part: the attack (Hitbox.instance) and its hit groups that already landed.
typedef struct GmRec { u32 instance; u8 groups, used, _pad[2]; } GmRec;

typedef struct GhPiece {
    u8 st;                  // grGreenhillBreak +0x150: 0 (re)starting, 1 standing, 2 crumbling, 3 gone, 4 blinking back
    u8 attack_on;           // +0x18d: the reform's hit is set (cleared 30 frames into standing)
    u8 broken;              // its flag in the shared array [+0x168][index]: crumbled (until it stands again); the neighbours' seams
    u8 blink_on;            // the blink's visibility this frame (vf74)
    u8 sh;                  // its state byte [+0x164] (each piece has its own): 5 standing, 2 told to crumble (its points ran out)
    u8 _pad[3];
    f32 t154, t158, t15c, t160, hp;
    f32 anim;               // frames into the __Break clip (shown from crumbling until back), -1 at rest
} GhPiece;

typedef struct PlLeaf {
    f32 angle;              // [+0x158]+4: degrees, + raises the tip
    f32 t16c;               // the restore wait
    f32 placed, placed_prev; // the collision's turn (world degrees, + counter-clockwise) this frame and the frame before
    u8 dir;                 // +0x178: 1 adds on a hit, 0 takes away
    u8 count;               // [+0x158]+0x20: hits taken (0..14): the leaf's colour
    u8 shown;               // +0x164: the count its colour shows
    u8 touched;             // a creature bounced on it (the leaf record's +0x21 cleared, m74:bb8c): its touch applies at its next update
    f32 t168;               // +0x168: frames to the count going down one
    f32 t170;               // +0x170: the creature-touch flash's frames left (m74:4994 sets 10, m74:4734 draws it)
} PlLeaf;

// Hanenbow's creatures (st_plankton): the stage's launch slots (stPlankton +0x490, 8 of 32 bytes) and the grPlanktonHanenbou grounds
// that fly them (ground j flies slot 7 - j), and the stage's scheduler (stPlankton vf240, m74:17dc). Research/brawl/stages.md.
#define PL_HANE 8
#define PL_TREE 6           // the leaves the creatures bounce on (A..F, the tree's; leaf records 0..5)
typedef struct PlHane {
    f32 x, y, px, py, vx, vy;   // the slot's position, last position, velocity
    f32 ang;                // its heading about z (degrees; +180 flying left)
    f32 water, floor;       // the ground's +0x168 (the launch height: below it the creature sinks) and +0x16c (where it is done)
    u8 slot;                // the slot's state byte (+0x1c): 0 launched, 1 back in the water, 2 its splash played, 3 free
    u8 st;                  // the ground's +0x150: 0 reset, 1 waiting for its slot, 2 flying, 3 sinking
    u8 left;                // +0x158: flying left (the model turned 180 about y)
    u8 bounces;             // +0x164
} PlHane;
// A water ring (grPlanktonHamon, 16 of them on the stage's 16 slots at +0x3d0, 12 bytes): where a fighter landed on a leaf, its
// StgPlanktonHamon__scale clip (it grows and fades) in the colour of the leaf's hit count
#define PL_RINGS 16
typedef struct PlRing {
    f32 x, y;               // the slot's place
    f32 frame;              // frames into its clip
    u8 slot;                // the slot's byte (+0x8): 0 new, 3 free
    u8 count;               // +0x9: the leaf's hit count (the ring's colour)
    u8 st;                  // the ground's +0x150: 0 reset, 1 waiting, 8 playing
    u8 _pad;
} PlRing;
typedef struct PlCreatures {
    u8 sst;                 // stage +0x1e2: 0 start, 1 single launches, 3 a pattern's launches, 4 the wait after it
    u8 pat, rep, step;      // +0xe98 the pattern, +0xe99 its repeats left, +0xe9a its next launch
    f32 t1e4, t1e8;         // the pattern wait (and the pattern's clock), the single launch's
    PlHane h[PL_HANE];
    PlRing ring[PL_RINGS];
    u32 airborne;           // the fighters (by entity index) last seen in the air: one on the ground again has landed
    // The flower at the tree's top (grPlanktonFlower, m74:322c): out while all six of the tree's leaves are at the most hits (14)
    u8 fst;                 // +0x150: 0 reset, 1 waiting, 4 out, 6 out with the leaves no longer all at 14 (shrinking)
    u8 fvol;                // +0x158: the stage's effect volume's ramp (0 off, 4 up, 1 on, 6 down)
    u8 _fpad[2];
    f32 ft154, ft15c, ft160, fscale;   // its shrink time, the volume ramp's, the chime's wait; its size
} PlCreatures;

// Luigi's Mansion (st_mansion, module 47): the four rooms (0 LU, 1 LD, 2 RU, 3 RD: the module's shared state bytes stage+0x24c..f),
// their pillars (grMansionPillar), the rooms' grounds (grMansionAreaUp / AreaDown) and the stage's own state machine (vf23c).
#define MN_ROOMS 4
typedef struct MnState {
    u8 sst;                 // stage +0x208: 0 start, 1 standing, 2 everything down (waiting), 3 rebuilding
    u8 room[MN_ROOMS];      // the shared state bytes: 0 whole, 1 its pillar broke, 2 collapsed, 3 the whole mansion down, 4 rebuilding
    u8 area[MN_ROOMS];      // the room ground's +0x150: 0 start, 2 whole, 3 pillar broken (10 frames), 4 falling, 5 gone, 6 back
    u8 pil[MN_ROOMS];       // the pillar's +0x150: 0 start, 1, 2 standing, 4 breaking, 5 gone, 6 back
    u8 front, _pad[2];      // grMansionFront +0x150: 0 start, 2 idle, 4 rebuild flash, 5 waits for the rooms to settle
    f32 st_t;               // stage +0x20c
    f32 sy, sy_prev;        // the rooms' collision height scale this frame and the frame before (max(prog, 0.001))
    f32 prog;               // stage +0x214: how far the mansion stands (1 whole, 0 flat on the ground, rising over the rebuild): its models' and collision's height
    f32 hp[MN_ROOMS];       // the pillars' points
    f32 a_t154[MN_ROOMS], a_len[MN_ROOMS], a_anim[MN_ROOMS];   // the area's wait, its fall's remaining frames, frames into the fall (-1 none)
    f32 c_anim[MN_ROOMS];   // frames the room's rubble has played (-1 not shown)
    f32 p_t188[MN_ROOMS], p_t170[MN_ROOMS], p_t190[MN_ROOMS], p_dy[MN_ROOMS];   // dust wait, shake time, break time left, shake offset
} MnState;

// Green Hill's checkpoint post (grGreenhillCheck, module 72) and the runners in the background (the stage's vf22c scheduler, three
// grGreenhillGuest and their grGreenhillGuestLine paths).
#define GH_GUESTS 3
#define GH_MARK_PART 3      // the post's hit records (after the three pieces')
#define GH_ATK_SLOTS 16
typedef struct GhMarker {
    u8 st;                  // +0x150: 0 next place, 1 waiting, 5 appearing, 9 standing, 8 spinning, 6 leaving, 7 falling
    u8 sh;                  // its state byte (vf1e8, stage +0x2c0): 3 hit (onDamage), 2 fallen, 4 standing, 0 gone
    u8 fallen;              // +0x16c
    u8 hit_on;              // hittable (Yakumono enableHit / disableHit)
    u8 red;                 // the ball's colour (vf1dc: 0 blue, 1 red while it spins)
    u8 clip;                // GH_MK_* (vf1e0)
    u8 shown;               // drawn (vf74)
    u8 atk;                 // its spin's attack is on (+0x185: vf1d8 sets it, vf190(0) clears it)
    s8 hitter;              // the fighter whose hit (or whose weapon's) set it spinning: its spin never hits him (-1 none)
    u8 again[GH_ATK_SLOTS]; // per entity (index < GH_ATK_SLOTS): frames before the attack may hit it again (its detection rate)
    u8 pos[4];              // +0x168..0x16b: the places' order, pos[0] the current one (4: none)
    f32 t154, t158;         // the wait / lifetime, the spin time
    f32 frame, f17c;        // frames into its clip; the spin's last frame (a wrap ends it)
} GhMarker;
typedef struct GhGuests {
    u8 sst, count;          // stage +0x1de, +0x1e4
    u8 order[3];            // +0x1e5..0x1e7 (255 none)
    u8 slot[GH_GUESTS];     // the shared byte per runner (stage +0x1e8 + 56 k): 3 go, 5 done
    u8 gst[GH_GUESTS];      // the runner's +0x150: 0, 1 waiting, 8 running (the line's the same)
    u8 voiced[GH_GUESTS];   // its +0x164
    u8 _pad[2];
    f32 t1e0;
    f32 speed[GH_GUESTS];   // the slot's +0x34: the path clip's rate
    f32 line_f[GH_GUESTS];  // frames into the path clip (StgGreenhillRunPosition__Run)
    f32 run_f[GH_GUESTS];   // frames the runner has run
} GhGuests;
enum { GH_MK_APPEAR, GH_MK_DISAPPEAR, GH_MK_FALL, GH_MK_ROTATE, GH_MK_STOP };   // the post's clips in vf1e0's order

// Lylat Cruise (st_starfox, module 58): stStarfox's background cycle (+472 its phases, +644 the background's time, +816 its events) and
// stLoaderStageStarFox's order of the backgrounds (sora_melee: +0xcf .. +0xd4).
#define SF_KINDS 4
#define SF_LOOPS 8          // the sequences' windowed (looping) sounds, at most (8 in the tables: 1, 5, 2, 0)
typedef struct SfState {
    u8 ph;                  // +472's phase: 0 the next background loading, 1 warping out, 2 in a background, 3 warping in, 4 / 5 its end
    u8 kind;                // +0x41c: the background (0 asteroid, 1 battleship, 2 Corneria, 3 space: the loader's file table)
    u8 from;                // +0x420: the background warped from (the warps' scenes)
    u8 flags;               // +0x428: 0x80 a warp was made, 0x40 toggled every cycle (deep space's sounds play every other time)
    u8 order[SF_KINDS];     // the loader's order (+0xd1..)
    u8 at;                  // +0xcf: the order's place
    u8 bg_on;               // the background's grounds are there (from its loading until the warp's tunnel closes over it)
    u8 warp;                // the tunnel model shown: 0 none, 1..3 grStarfoxWarp1..3
    u8 ship;                // the ship's motion (grMadein setMotion): 0 its own, 1 Corneria, 2 BattleShip, 3 Warp
    u8 scn;                 // the scene: 0..11 the warps' (3 x the background + 0 in, 1 the tunnel, 2 out), 12 the background's own
    u8 ready;               // +644 ran out (isReadyEnd)
    u8 loop_on;             // the windowed sounds playing (a bit per entry of the background's sequence)
    u8 gfox;                // deep space's Great Fox sound (0x1c19) is on
    f32 rem;                // +644's time left
    f32 load;               // frames until the next background is there (the loader's read)
    f32 bg_f, warp_f, ship_f, scn_f;   // frames into the background's grounds, the tunnel's clip, the ship's motion, the scene
    f32 seq_last;           // the sequence's last frame (StSeUtil::SeSeq +0x1c)
} SfState;

typedef struct BrawlGimmickState {
    u8 kind, started, _pad[2];
    union {
        GhPiece gh[GH_PIECES];
        PlLeaf pl[PL_LEAVES];
        MnState mn;
        SfState sf;
    } u;
    GmRec rec[PL_LEAVES][REC_ENT];
    GhMarker mk;            // (Green Hill only)
    GhGuests gu;
    PlCreatures pc;         // (Hanenbow only)
} BrawlGimmickState;
_Static_assert(sizeof(BrawlGimmickState) <= SM_STAGE_GAME_BYTES, "BrawlGimmickState too big");

static BrawlGimmickState *gst(World *w) { return (BrawlGimmickState *)w->stage.game; }
static const BrawlGimmickState *gst_c(const World *w) { return (const BrawlGimmickState *)w->stage.game; }

// --- the descriptor (big-endian words in the match's data) -------------------------------------------------------------

enum {   // Green Hill: word offsets after the kind
    GHW_HP = 1, GHW_TMIN, GHW_TMAX, GHW_GONE, GHW_BACK, GHW_PIECE0,   // then per piece: obj, place[6], sphere y[3]
};
#define GHW_PIECE_WORDS 14   // obj, place[6], sphere y[3], seam object and its ledge bits on the left, then on the right
enum {   // then the post's block (STDT +0x0 .. +0xc, its four places) and the runners' (STDT +0x34 .. +0x4c, the path clip's length)
    GHM_SPIN, GHM_LMIN, GHM_LMAX, GHM_WAIT, GHM_POS0, GHG_FIRST = GHM_POS0 + 8, GHG_WMIN, GHG_WMAX, GHG_ACC, GHG_VMAX, GHG_ALL, GHG_COUNT, GHG_LEN,
    GHM_WORDS,
};
#define GHW_MARK (GHW_PIECE0 + GHW_PIECE_WORDS * GH_PIECES)
enum {   // Luigi's Mansion: wait, rebuild time, the Up / Down pillars' points, the rooms' objects (LU LD RU RD), the pillars' x, y
    MNW_WAIT = 1, MNW_REBUILD, MNW_HP_UP, MNW_HP_DOWN, MNW_OBJ0, MNW_PIL0 = MNW_OBJ0 + 4,
};
enum {   // Hanenbow: params (degrees / frames), then per leaf {obj, side, pivot x, y, tip x, y}
    PLW_REST = 1, PLW_LO, PLW_HI, PLW_DANG, PLW_MAX, PLW_MIN, PLW_RFRAMES, PLW_RANG,
    PLW_L_INIT, PLW_L_LO, PLW_L_HI, PLW_L_DANG, PLW_L_MAX, PLW_L_MIN, PLW_L_RFRAMES, PLW_L_RANG, PLW_LEAF0,
};
#define PLW_LEAF_WORDS 6
#define PLW_TAB (PLW_LEAF0 + PLW_LEAF_WORDS * 11)   // then the colour wait (frames) and 15 pairs of TEV colours (RGBA words)
// then the creatures' block: STDT +0x4c .. +0x6d, the water's box (stPlankton +0x394: its left and right x walls, top and bottom y),
// and the launch patterns (the TBRM: their count, then per pattern 8 frame offsets and the wait after it)
enum { PLC_SPEED, PLC_G, PLC_SINK, PLC_PERIOD, PLC_PWAIT, PLC_PCHANCE, PLC_MAXB, PLC_REPMIN, PLC_REPMAX, PLC_BOX, PLC_FLIFE = PLC_BOX + 4, PLC_NPAT, PLC_PAT0 };
#define PLC (PLW_TAB + 31)
#define PL_PATS 8
#define PLC_PAT_WORDS 9

static const u8 *desc(const World *w)
{
    const MatchAssets *a = world_assets(w);
    DataAddr d = a ? a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GIMMICK] : 0;
    return d ? data_ptr(world_data(w, SM_GAME_BRAWL), d) : NULL;
}
static f32 wf(const u8 *d, u32 i) { return be_f32(d + 4 * i); }
static u32 wu(const u8 *d, u32 i) { return be_u32(d + 4 * i); }
static u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }

static bool stage_named(const char *stage, const char *want) { return stage && !strncmp(stage, want, strlen(want)); }

// --- match setup -------------------------------------------------------------------------------------------------------

// The STDT word at the param block's offset `off` (the module's [t1 + off]; t1 = the STDT's data offset) as a float.
static f32 stdt_f(const BrawlStageInfo *in, u32 off) { u32 i = off / 4; f32 f = 0.0F; if (i < in->nstdt) memcpy(&f, &in->stdt[i], 4); return f; }

static u32 put_f(u32 *out, u32 n, u32 cap, f32 f) { if (n < cap) out[n] = fbits(f); return n + 1; }
static u32 put_u(u32 *out, u32 n, u32 cap, u32 u) { if (n < cap) out[n] = u; return n + 1; }

// The far ends of an object's floor lines: the leftmost and rightmost floor vertices.
static void floor_span(const Stage *st, s32 obj, Vec2 *lo, Vec2 *hi)
{
    bool any = false;
    for (s32 i = 0; i < st->nlines; i++) {
        const StageLine *l = &st->lines[i];
        if (l->object != obj || l->kind != SM_LINE_FLOOR) continue;
        for (s32 k = 0; k < l->nverts; k++) {
            Vec2 p = st->verts[l->v0 + k].pos;
            if (!any || p.x < lo->x) *lo = p;
            if (!any || p.x > hi->x) *hi = p;
            any = true;
        }
    }
    if (!any) *lo = *hi = (Vec2){ 0, 0 };
}

// Lylat's sound sequences: stStarfox's StSeUtil::SeSeq tables (m58 .data +0x0, +0x190, +0x980, +0x9c0: 25, 127, 4, 126 entries of
// {sound, pan, from frame, to frame (0 a one-shot)}, the asteroid field's, the battleship's, Corneria's, deep space's), read from the
// user's st_starfox.rel (its section 5); the pan isn't kept (stage sounds play centred).
static u32 sf_seq_words(const struct BrawlFs *fs, u32 *out, u32 n, u32 cap)
{
    static const u32 kOff[SF_KINDS] = { 0x0, 0x190, 0x980, 0x9c0 }, kCount[SF_KINDS] = { 25, 127, 4, 126 };
    u32 size = 0;
    u8 *rel = fs ? brawl_fs_read(fs, "module/st_starfox.rel", &size) : NULL;
    u32 sec = 0, secn = 0;
    if (rel && size >= 0x40 && be_u32(rel + 0xc) > 5 && be_u32(rel + 0x10) + 8 * 6 <= size) {
        sec = be_u32(rel + be_u32(rel + 0x10) + 8 * 5) & ~3u;
        secn = be_u32(rel + be_u32(rel + 0x10) + 8 * 5 + 4);
        if (sec + secn > size) sec = secn = 0;
    }
    for (u32 k = 0; k < SF_KINDS; k++) {
        bool ok = secn && kOff[k] + 16 * kCount[k] <= secn;
        n = put_u(out, n, cap, ok ? kCount[k] : 0);
        for (u32 i = 0; ok && i < kCount[k]; i++) {
            const u8 *e = rel + sec + kOff[k] + 16 * i;
            n = put_u(out, n, cap, be_u32(e));
            n = put_u(out, n, cap, be_u32(e + 8));
            n = put_u(out, n, cap, be_u32(e + 12));
        }
    }
    free(rel);
    return n;
}

u32 brawl_gimmick_build(const struct BrawlFs *fs, const char *stage, Stage *st, const BrawlStageInfo *info, u32 *out, u32 cap)
{
    u32 n = 0;
    if (stage_named(stage, "STARFOX_GDIFF")) {
        n = put_u(out, n, cap, BRAWL_GIMMICK_STARFOX);
        n = sf_seq_words(fs, out, n, cap);
        return n <= cap ? n : 0;
    }
    if (stage_named(stage, "GREENHILL")) {
        // ref: brawl st_greenhill grGreenhillBreak (m72:a3b4 its update, m72:bb5c onDamage, m72:a9d0 its hit spheres): the STDT block
        // +0x10 the points (125), +0x24 / +0x28 the lifetime range (5400, 9000), +0x2c the time gone (1200), +0x30 when it comes back (60)
        n = put_u(out, n, cap, BRAWL_GIMMICK_GREENHILL);
        n = put_f(out, n, cap, stdt_f(info, 0x10));
        n = put_f(out, n, cap, stdt_f(info, 0x24));
        n = put_f(out, n, cap, stdt_f(info, 0x28));
        n = put_f(out, n, cap, stdt_f(info, 0x2c));
        n = put_f(out, n, cap, stdt_f(info, 0x30));
        // the pieces: gake01 the middle one (module index 0), gake02 the left (1), gake03 the right (2); the spheres' heights in
        // the piece's bone at x -10, 0, +10 (m72:a9d0: index 0 7.5 / 7 / 7.5, 1 8.5 / 5.5 / 2.5, 2 2.5 / 5.5 / 9.5)
        static const f32 kY[GH_PIECES][3] = { { 7.5F, 7.0F, 7.5F }, { 8.5F, 5.5F, 2.5F }, { 2.5F, 5.5F, 9.5F } };
        for (s32 k = 0; k < GH_PIECES; k++) {
            char want[40];
            snprintf(want, sizeof want, "StgGreenhillBrk_gake%02d", k + 1);
            s32 obj = -1;
            for (s32 o = 0; o < st->nobjects && o < 32; o++)
                if (!strcmp(info->obj_model[o], want)) obj = o;
            n = put_u(out, n, cap, (u32)obj);
            for (int q = 0; q < 6; q++) n = put_f(out, n, cap, obj >= 0 ? info->obj_place[obj][q] : 0.0F);
            for (int q = 0; q < 3; q++) n = put_f(out, n, cap, kY[k][q]);
            // The seams between the pieces carry ledges the module turns on only while the neighbour there is crumbled (m72:a174:
            // the joint's flags 0x2000 / 0x4000 while it stands). Each seam's line goes to an object of its own (the piece's
            // transform: they are all at rest), its ledge flag moved from the line to that object's flags while it applies.
            s32 seam[2] = { -1, -1 };
            u32 bits[2] = { 0, 0 };
            for (s32 i = 0; obj >= 0 && i < st->nlines; i++) {
                StageLine *l = &st->lines[i];
                u32 fl = st->verts[l->v0].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R);
                if (l->object != obj || l->kind != SM_LINE_FLOOR || !fl) continue;
                int side = (fl & SM_SURF_LEDGE_L) ? 0 : 1;
                if (seam[side] >= 0) continue;
                StageObject *grown = realloc(st->objects, sizeof *st->objects * (size_t)(st->nobjects + 1));
                if (!grown) continue;
                st->objects = grown;
                st->objects[st->nobjects] = st->objects[obj];
                seam[side] = st->nobjects++;
                bits[side] = fl;
                l->object = seam[side];
                for (s32 v = 0; v < l->nverts; v++) st->verts[l->v0 + v].flags &= ~(u32)(SM_SURF_LEDGE_L | SM_SURF_LEDGE_R);
            }
            for (int q = 0; q < 2; q++) n = put_u(out, n, cap, (u32)seam[q]), n = put_u(out, n, cap, bits[q]);
        }
        // ref: grGreenhillCheck (m72:1e48 its update, m72:36f8 onDamage, m72:2774 its hit part): STDT +0x0 the spin (240), +0x4 / +0x8 how
        // long it stands (900..1500), +0xc the wait before it comes up (180); its places are StgGreenhillMain's markerPosition01..04
        // (grGreenhillBg +0x10, m72:1360: the nodes' rest places, read from the model; claim brawl.stage.greenhill-check)
        static const f32 kMarkPos[4][2] = { { -67.0F, 0.0F }, { -16.5F, -30.14F }, { 36.5F, -26.89F }, { 85.0F, 14.4F } };
        n = put_f(out, n, cap, stdt_f(info, 0x0));
        n = put_f(out, n, cap, stdt_f(info, 0x4));
        n = put_f(out, n, cap, stdt_f(info, 0x8));
        n = put_f(out, n, cap, stdt_f(info, 0xc));
        for (int k = 0; k < 4; k++) n = put_f(out, n, cap, kMarkPos[k][0]), n = put_f(out, n, cap, kMarkPos[k][1]);
        // ref: stGreenhill vf22c (m72:b9c) and grGreenhillGuest / GuestLine (m72:c248, m72:c7a8): STDT +0x34 the first wait (900), +0x38 /
        // +0x3c the waits after (1800..3200), +0x40 / +0x44 the path's rate up per frame and its top (0.025, 2), +0x48 the chance all three
        // run (0.1), +0x4c the runs of one before all three surely do (10, a word); the path clip StgGreenhillRunPosition__Run is 1200 frames
        n = put_f(out, n, cap, stdt_f(info, 0x34));
        n = put_f(out, n, cap, stdt_f(info, 0x38));
        n = put_f(out, n, cap, stdt_f(info, 0x3c));
        n = put_f(out, n, cap, stdt_f(info, 0x40));
        n = put_f(out, n, cap, stdt_f(info, 0x44));
        n = put_f(out, n, cap, stdt_f(info, 0x48));
        n = put_u(out, n, cap, 0x4c / 4 < info->nstdt ? info->stdt[0x4c / 4] : 10);
        n = put_f(out, n, cap, 1200.0F);
        return n <= cap ? n : 0;
    }
    if (stage_named(stage, "PLANKTON")) {
        // ref: brawl st_plankton grPlanktonAshiba (m74:43b4 the restore, m74:4d8c onDamage, m74:4aac the stem's turn)
        // and grPlanktonAshibaLeft (m74:afc8): STDT +0x8 rest, +0xc / +0x10 the damage thresholds, +0x14 the step,
        // +0x18 / +0x1c the limits, +0x20 the restore wait, +0x24 the restore step; the left leaf's from +0x2c (its start angle)
        n = put_u(out, n, cap, BRAWL_GIMMICK_PLANKTON);
        static const u16 kOff[] = { 0x8, 0xc, 0x10, 0x14, 0x18, 0x1c, 0x20, 0x24, 0x2c, 0x30, 0x34, 0x38, 0x3c, 0x40, 0x44, 0x48 };
        for (size_t q = 0; q < SM_ARRAY_COUNT(kOff); q++) n = put_f(out, n, cap, stdt_f(info, kOff[q]));
        for (s32 k = 0; k < PL_LEAVES; k++) {
            char want[40];
            if (k == PL_LEFT) snprintf(want, sizeof want, "gr2_StgPlanktonAshibaLeft");
            else snprintf(want, sizeof want, "gr2_StgPlanktonAshiba%c", 'A' + k);
            s32 obj = -1;
            for (s32 o = 0; o < st->nobjects && o < 32; o++)
                if (!strcmp(info->obj_model[o], want)) obj = o;
            // the stem: the leaf's bone (its placement's translation); the tip: the far end of its floor
            Vec2 pv = { obj >= 0 ? info->obj_place[obj][4] : 0.0F, obj >= 0 ? info->obj_place[obj][5] : 0.0F }, lo, hi;
            floor_span(st, obj, &lo, &hi);
            f32 dl = lo.x - pv.x, dh = hi.x - pv.x;
            Vec2 tip = (dl < 0.0F ? -dl : dl) > (dh < 0.0F ? -dh : dh) ? lo : hi;
            u32 side = tip.x > pv.x ? 1u : 0u;   // [+0x158]+0x23: 1 the stem on the left (the angle as is), 0 on the right (negated)
            n = put_u(out, n, cap, (u32)obj);
            n = put_u(out, n, cap, side);
            n = put_f(out, n, cap, pv.x);
            n = put_f(out, n, cap, pv.y);
            n = put_f(out, n, cap, tip.x);
            n = put_f(out, n, cap, tip.y);
        }
        // the colour by the hits taken: the wait (STDT +0x4), then per count 0..14 the TEV colours 0 (+0x7c + 4 i) and 1 (+0xb8 + 4 i), RGBA
        n = put_f(out, n, cap, stdt_f(info, 0x4));
        for (u32 q = 0; q < 15; q++) {
            u32 a0 = (0x7cu + 4 * q) / 4, a1 = (0xb8u + 4 * q) / 4;
            n = put_u(out, n, cap, a0 < info->nstdt ? info->stdt[a0] : 0);
            n = put_u(out, n, cap, a1 < info->nstdt ? info->stdt[a1] : 0);
        }
        // ref: stPlankton vf240 (m74:17dc, the scheduler), vf254 (m74:1ea4, a launch) and grPlanktonHanenbou (m74:b6b4): STDT +0x4c the launch
        // speed, +0x50 / +0x54 the flight's and the sink's gravity, +0x58 the single launches' period, +0x60 / +0x64 the patterns' period and
        // chance, +0x68 the bounces at most (a word), +0x6c / +0x6d the repeats' range (bytes)
        n = put_f(out, n, cap, stdt_f(info, 0x4c));
        n = put_f(out, n, cap, stdt_f(info, 0x50));
        n = put_f(out, n, cap, stdt_f(info, 0x54));
        n = put_f(out, n, cap, stdt_f(info, 0x58));
        n = put_f(out, n, cap, stdt_f(info, 0x60));
        n = put_f(out, n, cap, stdt_f(info, 0x64));
        n = put_u(out, n, cap, 0x68 / 4 < info->nstdt ? info->stdt[0x68 / 4] : 30);
        u32 rb = 0x6c / 4 < info->nstdt ? info->stdt[0x6c / 4] : 0;
        n = put_u(out, n, cap, rb >> 24);
        n = put_u(out, n, cap, rb >> 16 & 0xFF);
        // The water's box (stPlankton +0x394 / +0x3a0, measured from a dump: claim brawl.stage.plankton-water-box): the walls the creatures
        // bounce off (m74:be8c) at its sides, their splash panned across it (m74:2238), their dive ends 5 under its bottom (m74:b6b4)
        static const f32 kBox[4] = { -143.860687F, 143.860687F, 146.689606F, -58.1895981F };
        for (int q = 0; q < 4; q++) n = put_f(out, n, cap, kBox[q]);
        n = put_f(out, n, cap, stdt_f(info, 0x28));   // the flower's shrink (grPlanktonFlower [t1+0x28], 600)
        // the launch patterns (stDataContainer over the TBRM, m74:a6c: entry i at its offset i, 8 halfword frame offsets then the f32 wait)
        const u8 *tb = info->tbrm;
        u32 npat = info->ntbrm >= 0x10 ? be_u32(tb + 4) : 0;
        if (npat > PL_PATS) npat = PL_PATS;
        u32 at = n;
        n = put_u(out, n, cap, 0);
        u32 got = 0;
        for (u32 q = 0; q < npat; q++) {
            u32 off = 0x10 + 4 * q + 4 <= info->ntbrm ? be_u32(tb + 0x10 + 4 * q) : 0;
            if (!off || off + 0x14 > info->ntbrm) break;
            for (u32 h = 0; h < 8; h++) n = put_u(out, n, cap, be_u16(tb + off + 2 * h));
            n = put_u(out, n, cap, be_u32(tb + off + 0x10));
            got++;
        }
        if (at < cap) out[at] = got;
        return n <= cap ? n : 0;
    }
    if (stage_named(stage, "MANSION")) {
        // ref: brawl st_mansion stMansion vf23c (m47:f78 the stage's state machine), grMansionPillar (m47:31d8 onDamage, m47:1fac its
        // states), grMansionAreaUp / AreaDown (m47:a20c, m47:a698), claim brawl.stage.mansion-rooms. STDT +0x0 the wait with everything
        // down (1200), +0x4 the rebuild (120), +0x20 / +0x24 the Down / Up pillars' points (35 / 25). The rooms' collision objects, then the
        // pillars' places (the module's stage+0x21c..: measured from a dump; the model's z -6.93 cancels in the hit part's own)
        n = put_u(out, n, cap, BRAWL_GIMMICK_MANSION);
        n = put_f(out, n, cap, stdt_f(info, 0x0));
        n = put_f(out, n, cap, stdt_f(info, 0x4));
        n = put_f(out, n, cap, stdt_f(info, 0x24));
        n = put_f(out, n, cap, stdt_f(info, 0x20));
        static const char *const kRoom[MN_ROOMS] = { "StgManshon00LUClash", "StgManshon00LDClash", "StgManshon00RUClash", "StgManshon00RDClash" };
        for (s32 k = 0; k < MN_ROOMS; k++) {
            s32 obj = -1;
            for (s32 o = 0; o < st->nobjects && o < 32; o++)
                if (!strcmp(info->obj_model[o], kRoom[k])) obj = o;
            n = put_u(out, n, cap, (u32)obj);
        }
        static const f32 kPil[MN_ROOMS][2] = { { -46.59375F, 34.78125F }, { -63.0F, 0.0F }, { 46.59375F, 34.78125F }, { 63.0F, 0.0F } };
        for (s32 k = 0; k < MN_ROOMS; k++) n = put_f(out, n, cap, kPil[k][0]), n = put_f(out, n, cap, kPil[k][1]);
        return n <= cap ? n : 0;
    }
    if (stage_named(stage, "NORFAIR")) {
        // Hazards off: the lava and the escape capsule. The capsule's collision (the zone gr2_StgNorfairSafetyZone and its door
        // StgNorfairSafetydoor, bound at rest over the middle of the main platform) is only switched on while the capsule is up
        // (grNorfairZone m54:b874 / grNorfairDoor m54:3ae8 setEnableCollisionStatus; the probe: Fox runs and jumps through that
        // place at the start, stage_norfair), so it stays off. Then the objects to switch off (count, indices).
        n = put_u(out, n, cap, BRAWL_GIMMICK_NORFAIR);
        static const char *const kOff[] = { "gr2_StgNorfairSafetyZone", "StgNorfairSafetydoor" };
        u32 at = n, cnt = 0;
        n = put_u(out, n, cap, 0);
        for (s32 o = 0; o < st->nobjects && o < 32; o++)
            for (size_t q = 0; q < SM_ARRAY_COUNT(kOff); q++)
                if (!strcmp(info->obj_model[o], kOff[q])) n = put_u(out, n, cap, (u32)o), cnt++;
        if (at < cap) out[at] = cnt;
        return n <= cap ? n : 0;
    }
    return 0;
}

// --- shared helpers ----------------------------------------------------------------------------------------------------

static void stage_sfx(World *w, u32 id)
{
    u32 a[BSFX_NARGS] = { id, 0, 0x0A00, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
    sim_emit_game(w, SM_GAME_BRAWL, BRAWL_EV_SFX, a, BSFX_NARGS);
}

static void stage_gfx(World *w, u32 id, Vec3 pos, f32 scale)
{
    u32 a[BGFX_NARGS];
    memset(a, 0, sizeof a);
    a[BGFX_WORD] = 0x11020000u;
    a[BGFX_ID] = id;
    a[BGFX_POS] = fbits(pos.x), a[BGFX_POS + 1] = fbits(pos.y), a[BGFX_POS + 2] = fbits(pos.z);
    a[BGFX_SCALE] = fbits(scale);
    a[BGFX_FLAGS] = 2;
    sim_emit_game(w, SM_GAME_BRAWL, 0x1102, a, BGFX_NARGS);
}

static f32 dec(f32 t) { t -= 1.0F; return t < 0.0F ? 0.0F : t; }
static f32 v3_dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 v3_scale(Vec3 a, f32 s) { return v3(a.x * s, a.y * s, a.z * s); }
// The game's randf (a float in [0, 1)) from the sim's gameplay stream; the stage draws as no entity.
static f32 stage_randf(World *w, const char *purpose)
{
    u32 raw = rng_gameplay(w, -1, purpose, 0) & 0x7FFFFFFFu;
    return (f32)(raw >> 8) * (1.0F / 8388608.0F);
}

// Squared distance between segments p0-p1 and q0-q1 (Ericson, Real-Time Collision Detection 5.1.9; divisions only).
static f32 seg_seg_d2(Vec3 p0, Vec3 p1, Vec3 q0, Vec3 q1)
{
    Vec3 d1 = v3_sub(p1, p0), d2 = v3_sub(q1, q0), r = v3_sub(p0, q0);
    f32 a = v3_dot(d1, d1), e = v3_dot(d2, d2), f = v3_dot(d2, r), s = 0.0F, t = 0.0F;
    if (a <= 1e-12F && e <= 1e-12F) return v3_dot(r, r);
    if (a <= 1e-12F) {
        t = f / e;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    } else {
        f32 c = v3_dot(d1, r);
        if (e <= 1e-12F) {
            s = -c / a;
            s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
        } else {
            f32 b = v3_dot(d1, d2), den = a * e - b * b;
            s = den != 0.0F ? (b * f - c * e) / den : 0.0F;
            s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
            t = (b * s + f) / e;
            if (t < 0.0F) {
                t = 0.0F;
                s = -c / a;
                s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
            } else if (t > 1.0F) {
                t = 1.0F;
                s = (b - c) / a;
                s = s < 0.0F ? 0.0F : s > 1.0F ? 1.0F : s;
            }
        }
    }
    Vec3 c1 = v3_add(p0, v3_scale(d1, s)), c2 = v3_add(q0, v3_scale(d2, t)), d = v3_sub(c1, c2);
    return v3_dot(d, d);
}

// Entity e's hitbox against part `part` (a capsule a-b of radius r): true once per hit group per attack (the part's record:
// cleared when the entity has no hitbox out, and for a group whose hitbox is new this frame).
static bool part_hit(World *w, Entity *e, const Hitbox *hb, u32 part, Vec3 a, Vec3 b, f32 r)
{
    s32 ei = entity_index(w, e);
    if (ei < 0 || ei >= REC_ENT || part >= PL_LEAVES) return false;
    f32 reach = hb->radius + r;
    if (seg_seg_d2(hb->state == SM_HB_SWEPT ? hb->pos_prev : hb->pos, hb->pos, a, b) > reach * reach) return false;
    GmRec *rc = &gst(w)->rec[part][ei];
    u8 g = (u8)(1u << (hb->group & 7));
    if (rc->used && (rc->groups & g)) return false;
    rc->used = 1, rc->instance = hb->instance, rc->groups |= g;
    return true;
}

// The hit records of entity e: a group whose hitbox is new this frame may land again; an entity with no hitbox out starts over.
static void part_records(World *w, Entity *e)
{
    s32 ei = entity_index(w, e);
    if (ei < 0 || ei >= REC_ENT) return;
    u8 fresh = 0;
    bool any = false;
    for (u32 h = 0; h < SM_HITBOXES; h++) {
        const Hitbox *hb = &e->hit.hb[h];
        if (hb->state != SM_HB_OFF) any = true;
        if (hb->state == SM_HB_FIRST) fresh |= (u8)(1u << (hb->group & 7));
    }
    for (u32 k = 0; k < PL_LEAVES; k++) {
        GmRec *rc = &gst(w)->rec[k][ei];
        if (!any) memset(rc, 0, sizeof *rc);
        else rc->groups &= (u8)~fresh;
    }
}

// The hit as the game logs it (the probe's hit event for a stage part: the attacker, its hitbox, the part's hit sphere, the
// damage; no victim): the trace's events, nothing resolves it (the attacker takes no hitlag from a stage part: probe pl_smash).
static void log_stage_hit(World *w, Entity *e, u32 hitbox, u32 part, f32 dmg)
{
    HitEvent *ev = hitlog_add(w, SM_HEV_HIT, (s8)entity_index(w, e), -1);
    if (!ev) return;
    ev->hitbox = (s8)hitbox;
    ev->other = (s8)part;
    ev->damage = dmg;
    // the part's hit spark (ykDamageModule notifyEventCollisionHit2nd: the common hit effects by the hitbox's element at the hit,
    // ef_common 1 / 2 for Fox's down smash in the probe), as a weapon victim's: the spark alone
    const Hitbox *hb = &e->hit.hb[hitbox];
    u32 a[BHF_NARGS] = { 0 };
    a[BHF_ELEM] = hb->element;
    a[BHF_POS] = fbits(hb->pos.x), a[BHF_POS + 1] = fbits(hb->pos.y), a[BHF_POS + 2] = fbits(hb->pos.z);
    a[BHF_DAMAGE] = fbits(dmg);
    a[BHF_LR] = fbits(e->posture.facing < 0 ? -1.0F : 1.0F);
    a[BHF_ANGLE] = fbits((f32)hb->angle);
    a[BHF_LEVEL] = 1;
    a[BHF_FLAGS] = BHF_F_WEAPON | BHF_F_NOREACT;
    a[BHF_ATTACKER] = (u32)entity_index(w, e);
    sim_emit(w, e, BRAWL_EV_HIT_FX, a, BHF_NARGS);
}

static Vec2 place_pt(const u8 *pl, f32 x, f32 y)   // pl: 6 words {L row-major, t}
{
    return (Vec2){ wf(pl, 0) * x + wf(pl, 1) * y + wf(pl, 4), wf(pl, 2) * x + wf(pl, 3) * y + wf(pl, 5) };
}

// --- Green Hill Zone -------------------------------------------------------------------------------------------------------

static void gh_set_collision(World *w, s32 obj, bool on)
{
    if (obj < 0 || obj >= w->stage.nobjects) return;
    if (on) w->stage.obj[obj].flags &= ~(u32)SM_OBJ_OFF;
    else w->stage.obj[obj].flags |= SM_OBJ_OFF;
}

// A piece's collision: its object and its seams' own objects
static void gh_piece_collision(World *w, const u8 *d, s32 k, bool on)
{
    const u8 *pc = d + 4 * (GHW_PIECE0 + GHW_PIECE_WORDS * (u32)k);
    gh_set_collision(w, (s32)wu(pc, 0), on);
    gh_set_collision(w, (s32)wu(pc, 10), on);
    gh_set_collision(w, (s32)wu(pc, 12), on);
}

// The seams' ledges (m72:a174): a piece's ledge at a seam is there while the piece across it is crumbled (its flag in the
// shared array). The module's neighbours: the middle piece (0) has the left (1) and the right (2) one; each of those has the middle.
static void gh_seams(World *w, const u8 *d)
{
    static const s8 kAcross[GH_PIECES][2] = { { 1, 2 }, { -1, 0 }, { 0, -1 } };
    const BrawlGimmickState *g = gst(w);
    for (s32 k = 0; k < GH_PIECES; k++) {
        const u8 *pc = d + 4 * (GHW_PIECE0 + GHW_PIECE_WORDS * (u32)k);
        for (int side = 0; side < 2; side++) {
            s32 o = (s32)wu(pc, 10 + 2 * (u32)side);
            if (o < 0 || o >= w->stage.nobjects) continue;
            s32 n = kAcross[k][side];
            bool open = n >= 0 && g->u.gh[n].broken;
            u32 keep = w->stage.obj[o].flags & ~(0xFFu << SM_OBJ_SURF_SHIFT);
            w->stage.obj[o].flags = keep | (open ? (wu(pc, 11 + 2 * (u32)side) & 0xFFu) << SM_OBJ_SURF_SHIFT : 0u);
        }
    }
}

static void gh_marker_step(World *w, const u8 *d);
static void gh_guests_step(World *w, const u8 *d);

// ref: brawl st_greenhill grGreenhillBreak::update (m72:a3b4), one piece a frame in index order
static void gh_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    for (s32 k = 0; k < GH_PIECES; k++) {
        GhPiece *p = &g->u.gh[k];
        p->t154 = dec(p->t154), p->t15c = dec(p->t15c), p->t160 = dec(p->t160);
        if (p->anim >= 0.0F) p->anim += 1.0F;
        switch (p->st) {
        case 0:   // standing again: collision, hittable, the points back, a new lifetime
            gh_piece_collision(w, d, k, true);
            p->broken = 0;
            p->anim = -1.0F;
            p->blink_on = 1;
            p->sh = 5;
            p->hp = wf(d, GHW_HP);
            p->t154 = wf(d, GHW_TMIN) + (wf(d, GHW_TMAX) - wf(d, GHW_TMIN)) * stage_randf(w, "greenhill_life");
            p->st = 1;
            break;
        case 1:
            if (p->t15c == 0.0F && p->attack_on) p->attack_on = 0;   // the reform's hit off (disableAttack x3)
            if (p->sh == 2 || p->t154 == 0.0F) {   // crumble: its points ran out (onDamage set the byte) or its lifetime did
                p->sh = 2;
                p->anim = 0.0F;   // the __Break clip from its start
                p->broken = 1;
                p->t154 = 25.0F;
                stage_sfx(w, 0x1D19);   // startGimmickSE(0): its SE table's entry 0, snd_se_stage_Greenhill_landslide (claim brawl.stage.greenhill-sounds)
                p->st = 2;
            }
            break;
        case 2:
            if (p->t154 == 0.0F) {
                gh_piece_collision(w, d, k, false);
                p->t154 = wf(d, GHW_GONE);
                p->st = 3;
            }
            break;
        case 3:
            if (p->t154 <= wf(d, GHW_BACK)) {   // back: the collision, the reform's hit (setAttack x3, not applied: divergence), the blink
                gh_piece_collision(w, d, k, true);
                p->anim = -1.0F;
                p->attack_on = 1;
                p->st = 4;
                p->t158 = 4.0F;
            }
            break;
        case 4:
            if (p->t154 == 0.0F) {
                p->st = 0;
                p->t15c = 30.0F;
                p->blink_on = 1;
            } else {
                p->t158 = dec(p->t158);
                p->blink_on = p->t158 > 2.0F;
                if (p->t158 == 0.0F) p->t158 = 4.0F;
            }
            break;
        }
    }
    gh_seams(w, d);
    gh_marker_step(w, d);
    gh_guests_step(w, d);
}

// --- Green Hill's checkpoint post ---

static const f32 kGhMarkLen[5] = { 79.0F, 79.0F, 98.0F, 59.0F, 0.0F };   // the clips' lengths (StgGreenhillMarker__Appear .. __Stop; __Rotate loops)
#define GH_MARK_BALL_Y 25.777F   // the hit part's centre over the post's place: the "ball" node in the __Stop pose (20.777) and the part's 5 up
#define GH_MARK_FX_Y 25.476F     // "ballPosition" in that pose: where the spin's sparkle (0x540002) starts

static Vec2 gh_mark_pos(const u8 *d, u32 k) { return (Vec2){ wf(d, GHW_MARK + GHM_POS0 + 2 * k), wf(d, GHW_MARK + GHM_POS0 + 2 * k + 1) }; }

static void gh_mark_clip(GhMarker *m, u8 clip) { m->clip = clip, m->frame = 0.0F; }

// ref: grGreenhillCheck +0x1cc (m72:1e48) state 0: the next of the four places; once all four were used, a new order (each place swapped
// with a random one, until the first isn't the last used)
static void gh_mark_next(World *w, GhMarker *m)
{
    if (m->pos[1] != 4) {
        m->pos[0] = m->pos[1], m->pos[1] = m->pos[2], m->pos[2] = m->pos[3], m->pos[3] = 4;
        return;
    }
    u8 prev = m->pos[0];
    for (int tries = 0; tries < 16; tries++) {
        for (u8 k = 0; k < 4; k++) m->pos[k] = k;
        for (u32 k = 0; k < 4; k++) {
            u32 j = (u32)(4.0F * stage_randf(w, "greenhill_marker"));
            if (j > 3) j = 3;
            u8 t = m->pos[k];
            m->pos[k] = m->pos[j], m->pos[j] = t;
        }
        if (m->pos[0] != prev) break;
    }
}

// ref: grGreenhillCheck +0x1cc (m72:1e48): the post comes up at one of four places after a wait (Appear, snd 0x1D17), stands for a while
// (Stop, hittable), spins when hit (Rotate, red, its sparkle 0x540002) until the spin time is up and the clip wraps, then stands again, and
// goes down when its time is up (Disappear, snd 0x1D18) to come up at the next place. Standing on a crumbling piece it falls with it (Fall).
// Its spin hits fighters (vf1d8: gh_marker_attack).
static void gh_marker_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    GhMarker *m = &g->mk;
    const u8 *b = d + 4 * GHW_MARK;
    if (!g->started) {
        memset(m, 0, sizeof *m);
        m->pos[0] = m->pos[1] = m->pos[2] = m->pos[3] = 4;
        m->clip = GH_MK_STOP;
        m->hitter = -1;
    }
    m->t154 = dec(m->t154), m->t158 = dec(m->t158);
    for (u32 k = 0; k < GH_ATK_SLOTS; k++)
        if (m->again[k]) m->again[k]--;
    if (g->started) {
        m->frame += 1.0F;
        if (m->clip == GH_MK_ROTATE && m->frame >= kGhMarkLen[GH_MK_ROTATE]) m->frame -= kGhMarkLen[GH_MK_ROTATE];
    }
    switch (m->st) {
    case 0:
        gh_mark_clip(m, GH_MK_STOP);
        m->shown = 0, m->hit_on = 0, m->fallen = 0, m->atk = 0;
        gh_mark_next(w, m);
        m->sh = 5;
        m->t154 = wf(b, GHM_WAIT);
        m->st = 1;
        break;
    case 1:
        if (m->t154 == 0.0F) {
            u8 at = m->pos[0];
            if (!((at == 1 && g->u.gh[1].sh == 2) || (at == 2 && g->u.gh[2].sh == 2))) {
                gh_mark_clip(m, GH_MK_APPEAR);
                m->sh = 0;
                stage_sfx(w, 0x1D17);   // snd_se_stage_Greenhill_checkpoint_up
                m->st = 5;
            }
        }
        break;
    case 5:
        if (m->frame >= kGhMarkLen[GH_MK_APPEAR]) {
            gh_mark_clip(m, GH_MK_STOP);
            m->hit_on = 1;
            m->t154 = wf(b, GHM_LMIN) + (wf(b, GHM_LMAX) - wf(b, GHM_LMIN)) * stage_randf(w, "greenhill_marker");
            m->sh = 4;
            m->st = 9;
        } else {
            m->shown = 1;
        }
        break;
    case 6:
    case 7:
        if (m->frame >= kGhMarkLen[m->clip]) m->st = 0;
        break;
    case 8:   // spinning: until the spin time is up and the clip wraps
        if (m->t158 == 0.0F) {
            if (m->frame < m->f17c) {
                gh_mark_clip(m, GH_MK_STOP);
                m->hit_on = 1;
                m->red = 0;
                m->atk = 0;   // (vf190(0): the attack off)
                m->sh = 4;
                m->st = 9;
            } else {
                m->f17c = m->frame;
            }
        } else {
            m->f17c = m->frame;
        }
        break;
    case 9:
        if (m->t154 == 0.0F) {
            gh_mark_clip(m, GH_MK_DISAPPEAR);
            m->hit_on = 0;
            stage_sfx(w, 0x1D18);   // snd_se_stage_Greenhill_checkpoint_down
            m->st = 6;
        } else if (m->sh == 3) {   // hit: it spins
            gh_mark_clip(m, GH_MK_ROTATE);
            m->f17c = 0.0F;
            m->hit_on = 0;
            m->red = 1;
            m->atk = 1;   // vf1d8 (m72:2fbc): the spin's attack (brawl_gimmick_attack)
            memset(m->again, 0, sizeof m->again);
            Vec2 p = gh_mark_pos(d, m->pos[0] < 4 ? m->pos[0] : 0);
            stage_gfx(w, 0x540002, (Vec3){ p.x, p.y + GH_MARK_FX_Y, 0.0F }, 1.0F);   // (on the "ballPosition" node in the game)
            m->t158 = wf(b, GHM_SPIN);
            m->st = 8;
        }
        break;
    default: break;
    }
    // ref: m72:1e48 after every state: a post on a crumbling piece (places 1 and 2 stand on the left and right pieces) falls with it
    if (!m->fallen && m->st != 0 && ((m->pos[0] == 1 && g->u.gh[1].sh == 2) || (m->pos[0] == 2 && g->u.gh[2].sh == 2))) {
        gh_mark_clip(m, GH_MK_FALL);
        m->hit_on = 0;
        m->atk = 0;
        m->sh = 2;
        m->fallen = 1;
        m->st = 7;
    }
}

// ref: grGreenhillCheck::onDamage (m72:36f8): any hit sets its byte to 3 (it spins at its next frame) and plays snd 0x1D16
static void gh_marker_hits(World *w, Entity *e, const u8 *d, bool *pushed)
{
    GhMarker *m = &gst(w)->mk;
    if (!m->hit_on || m->pos[0] >= 4) return;
    Vec2 p = gh_mark_pos(d, m->pos[0]);
    Vec3 c = { p.x, p.y + GH_MARK_BALL_Y, 0.0F };
    for (u32 h = 0; h < SM_HITBOXES; h++) {
        const Hitbox *hb = &e->hit.hb[h];
        if ((hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) || (hb->flags & SM_HBF_GRAB)) continue;
        if (!part_hit(w, e, hb, GH_MARK_PART, c, c, 8.0F)) continue;   // (m72:2774: a sphere of 8 at the ball, 5 above it)
        f32 dmg = brawl_hit_stage_damage(w, e, hb, !*pushed);
        *pushed = true;
        log_stage_hit(w, e, h, 0, dmg);
        if (m->sh != 3) stage_sfx(w, 0x1D16);   // snd_se_stage_Greenhill_checkpoint
        if (m->sh != 3) m->hitter = (s8)article_credit(w, entity_index(w, e));
        m->sh = 3;
    }
}

// ref: grGreenhillCheck vf1d8 (m72:2fbc): the spin's attack, set once (+0x185) through grYakumono::setAttackGimmickDetails: power 10,
// on node "ball" offset (0, 5, -its z) (the hit part's centre, in the stage's plane), vector 361, growth 70, set 0, base 70, size 5,
// trip 1, hitstop and SDI x1, every kind and situation, the normal attribute, sound punch M, shieldable, no clank, rehit after 60
// frames (its detection rate), invincibility and intangibility respected, the damage's side by position. The fighter who set it spinning
// is never hit by it (Dolphin probe: Fox inside the ball for its whole spin after his up air, Marth beside him hit at once: 10%,
// knockback 88.89, 37 degrees, hitlag 8; claim brawl.stage.greenhill-check)
#define GH_ATK_REHIT 60
static void gh_marker_attack(World *w, Entity *e, const u8 *d)
{
    GhMarker *m = &gst(w)->mk;
    s32 me = entity_index(w, e);
    if (!m->atk || m->pos[0] >= 4 || me < 0 || me >= GH_ATK_SLOTS || m->again[me] || me == m->hitter) return;
    Vec2 p = gh_mark_pos(d, m->pos[0]);
    BrawlStageAttack sa;
    memset(&sa, 0, sizeof sa);
    sa.pos = (Vec3){ p.x, p.y + GH_MARK_BALL_Y, 0.0F };
    sa.radius = 5.0F;
    sa.damage = 10.0F;
    sa.angle = 361;
    sa.kbg = 70.0F, sa.wkb = 0.0F, sa.bkb = 70.0F;
    sa.trip = 1.0F, sa.hitlag_mul = 1.0F, sa.sdi_mul = 1.0F;
    sa.shieldable = 1;
    sa.snd = (1u << 9) | (1u << 6);   // (the punch kind, level M)
    if (brawl_stage_attack_hit(w, e, &sa)) m->again[me] = GH_ATK_REHIT;
}

// --- Green Hill's runners ---

// ref: stGreenhill vf22c (m72:b9c): after a wait one runner (at random, its path's rate 0.5..0.8) runs the background's path, or, by chance
// or after enough single runs, all three one after another (15 frames, then 24..45 between them); once they are all done, a new wait
static void gh_guests_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    GhGuests *u = &g->gu;
    const u8 *b = d + 4 * GHW_MARK;
    if (!g->started) {
        memset(u, 0, sizeof *u);
        for (u32 k = 0; k < GH_GUESTS; k++) u->slot[k] = 5, u->speed[k] = 0.5F;
        u->order[0] = u->order[1] = u->order[2] = 255;
    }
    u->t1e0 = dec(u->t1e0);
    bool all_done = u->slot[0] == 5 && u->slot[1] == 5 && u->slot[2] == 5;
    switch (u->sst) {
    case 0:
        u->t1e0 = wf(b, GHG_FIRST);
        u->sst = 1;
        break;
    case 1:
        if (u->t1e0 == 0.0F) {
            if (u->count >= wu(b, GHG_COUNT) || stage_randf(w, "greenhill_guest") < wf(b, GHG_ALL)) {
                u->count = 0;
                u->sst = 3;
            } else {
                u32 k = (u32)(3.0F * stage_randf(w, "greenhill_guest"));
                if (k > 2) k = 2;
                u->slot[k] = 3;
                u->speed[k] = 0.5F + 0.3F * stage_randf(w, "greenhill_guest");
                u->sst = 2;
                u->count++;
            }
        }
        break;
    case 2:
        if (all_done) u->sst = 5;
        break;
    case 3: {
        static const u8 kOrder[3][2][3] = { { { 0, 1, 2 }, { 0, 2, 1 } }, { { 1, 0, 2 }, { 1, 2, 0 } }, { { 2, 0, 1 }, { 2, 1, 0 } } };
        f32 r = stage_randf(w, "greenhill_guest");
        u32 first = r < 0.33333334F ? 0u : r < 0.6666667F ? 1u : 2u;
        u32 alt = stage_randf(w, "greenhill_guest") < 0.5F ? 0u : 1u;
        memcpy(u->order, kOrder[first][alt], 3);
        u->sst = 4;
        u->t1e0 = 15.0F;
        break;
    }
    case 4:
        if (u->t1e0 == 0.0F) {
            if (u->order[0] == 255) {
                if (all_done) u->sst = 5;
            } else {
                u->slot[u->order[0]] = 3;
                u->order[0] = u->order[1], u->order[1] = u->order[2], u->order[2] = 255;
                u->t1e0 = 24.0F + 21.0F * stage_randf(w, "greenhill_guest");
            }
        }
        break;
    case 5:
        u->t1e0 = wf(b, GHG_WMIN) + (wf(b, GHG_WMAX) - wf(b, GHG_WMIN)) * stage_randf(w, "greenhill_guest");
        u->sst = 1;
        break;
    default: break;
    }
    // ref: grGreenhillGuest +0x1c8 (m72:c248) and grGreenhillGuestLine +0x1c8 (m72:c7a8): a runner told to go runs its path at the slot's
    // rate, which climbs 0.025 a frame to 2; its voice once 370 frames in (Knuckles 0x1D1B, Silver 0x1D1C, Tails 0x1D1A); at the path's end
    // its slot is done and it is hidden again
    static const u32 kVoice[GH_GUESTS] = { 0x1D1B, 0x1D1C, 0x1D1A };
    for (u32 k = 0; k < GH_GUESTS; k++) {
        if (u->gst[k] != 8) {
            if (u->slot[k] == 3) {
                u->gst[k] = 8;
                u->line_f[k] = 0.0F, u->run_f[k] = 0.0F, u->voiced[k] = 0;
            }
            continue;
        }
        u->run_f[k] += 1.0F;
        u->line_f[k] += u->speed[k];
        if (!u->voiced[k] && u->run_f[k] >= 370.0F) {
            stage_sfx(w, kVoice[k]);
            u->voiced[k] = 1;
        }
        u->speed[k] += wf(b, GHG_ACC);
        if (u->speed[k] > wf(b, GHG_VMAX)) u->speed[k] = wf(b, GHG_VMAX);
        if (u->line_f[k] >= wf(b, GHG_LEN)) {
            u->slot[k] = 5;
            u->gst[k] = 0;
        }
    }
}

// ref: grGreenhillBreak::onDamage (m72:bb5c): the points go down by the hit's damage; at 0 the piece's byte tells it to crumble.
// The dust (ef_ptc_stg_greenhill_zimen_damage 0x540001) at most every 10..15 frames.
static void gh_hits(World *w, Entity *e, const u8 *d, bool *pushed)
{
    BrawlGimmickState *g = gst(w);
    for (s32 k = 0; k < GH_PIECES; k++) {
        GhPiece *p = &g->u.gh[k];
        if (p->st != 1) continue;   // hittable while standing (enableHit at 0, disableHit at the crumble)
        const u8 *pc = d + 4 * (GHW_PIECE0 + GHW_PIECE_WORDS * (u32)k);
        for (u32 h = 0; h < SM_HITBOXES; h++) {
            const Hitbox *hb = &e->hit.hb[h];
            if ((hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) || (hb->flags & SM_HBF_GRAB)) continue;
            bool hit = false;
            Vec2 at = { 0, 0 };
            int s = 0;
            for (; s < 3 && !hit; s++) {
                at = place_pt(pc + 4, -10.0F + 10.0F * (f32)s, wf(pc, 7 + (u32)s));
                Vec3 c = { at.x, at.y, 0.0F };
                hit = part_hit(w, e, hb, (u32)k, c, c, 10.0F);
            }
            if (!hit) continue;
            f32 dmg = brawl_hit_stage_damage(w, e, hb, !*pushed);
            log_stage_hit(w, e, h, (u32)(s - 1), dmg);
            p->hp -= dmg;
            *pushed = true;
            if (p->hp < 0.0F) p->hp = 0.0F;
            if (p->hp == 0.0F && p->sh != 2) p->sh = 2;
            if (p->t160 == 0.0F) {
                stage_gfx(w, 0x540001, (Vec3){ wf(pc, 5), wf(pc, 6), 0.0F }, 1.0F);   // (setParent on the piece's node: its bone)
                p->t160 = 10.0F + 5.0F * (f32)rng_cosmetic(w, 1u << 16) * (1.0F / 65536.0F);
            }
        }
    }
}

// --- Hanenbow ------------------------------------------------------------------------------------------------------------

static f32 pl_param(const u8 *d, u32 leaf, u32 normal, u32 left) { return wf(d, leaf == PL_LEFT ? left : normal); }

// The leaf's collision turned by its angle about its stem: world = R (p - pivot) + pivot, as StageObject lin (R - I) and offset.
static void pl_place(World *w, const u8 *d, u32 k, f32 angle)
{
    const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
    s32 obj = (s32)wu(lf, 0);
    if (obj < 0 || obj >= w->stage.nobjects) return;
    f32 deg = wu(lf, 1) || k == PL_LEFT ? angle : -angle;
    f32 s, c;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(deg), &s, &c);
    f32 px = wf(lf, 2), py = wf(lf, 3);
    StageObject *o = &w->stage.obj[obj];
    Vec2 off = { px - (c * px - s * py), py - (s * px + c * py) };
    PlLeaf *l = &gst(w)->u.pl[k];
    l->placed_prev = gst(w)->started ? l->placed : deg;
    l->placed = deg;
    o->vel = (Vec2){ 0.0F, 0.0F };   // (a turn carries each point by itself: brawl_line_speed)
    o->offset = off;
    o->lin[0] = c - 1.0F, o->lin[1] = -s, o->lin[2] = s, o->lin[3] = c - 1.0F;
}

// --- Hanenbow's creatures ------------------------------------------------------------------------------------------------

#define PL_PREROLL 3        // the scheduler's updates before tick 0's step (the probe: its first launch at tick 271, 274 frames after its start)

static f32 pl_absf(f32 x) { return x < 0.0F ? -x : x; }

// ref: grPlanktonHanenbou vf1e0 (m74:c294): the direction from (x1, y1) to (x2, y2) in radians, 0 .. 2 pi: its octant's Atan2FIdx
// (the table's arctangent) plus the quarter turns
static f32 pl_dir(f32 x1, f32 y1, f32 x2, f32 y2)
{
    f32 dx = x2 - x1, dy = y2 - y1, a, b;
    u32 q;
    if (dx >= 0.0F) {
        if (dy >= 0.0F) a = dy, b = dx, q = 0;
        else a = dx, b = -dy, q = 3;
    } else if (dy >= 0.0F) {
        a = -dx, b = dy, q = 1;
    } else {
        a = -dy, b = -dx, q = 2;
    }
    f32 r = a > b ? 1.5707964F - 0.024543693F * brawl_atan2_fidx(b, a) : 0.024543693F * brawl_atan2_fidx(a, b);
    return r + 1.5707964F * (f32)q;
}

// ref: vf1e4 (m74:c390): (x, y) turned by `rad` (the table's sine and cosine)
static Vec2 pl_turn(f32 rad, f32 x, f32 y)
{
    f32 s, c;
    brawl_sincos_fidx(40.743664F * rad, &s, &c);
    return (Vec2){ x * c - y * s, x * s + y * c };
}

// ref: vf1dc (m74:c180): where the move from p0 (last) to p1 (now) crosses the segment a-b (false: it doesn't)
static bool pl_cross(Vec2 p1, Vec2 p0, Vec2 a, Vec2 b, Vec2 *out)
{
    f32 e1 = b.x - p0.x, e2 = b.y - p0.y, e3 = a.y - b.y, e4 = p1.x - p0.x, e5 = p1.y - p0.y, e6 = a.x - b.x;
    f32 e7 = e6 * e5 - e4 * e3;
    if (pl_absf(e7) < 1e-05F) return false;
    f32 e8 = (e4 * e2 - e1 * e5) / e7;
    if (e8 < 0.0F || e8 > 1.0F) return false;
    f32 f3 = p1.x != p0.x ? (e8 * e6 + e1) / e4 : (e8 * e3 + e2) / e5;
    if (f3 < 0.0F || f3 > 1.0F) return false;
    *out = (Vec2){ p1.x * f3 + p0.x * (1.0F - f3), p1.y * f3 + p0.y * (1.0F - f3) };
    return true;
}

// The ends of leaf k (A..F) as its record holds them: the stem (the leaf's bone) and the tip (AshibaX_Loc), turned by the leaf's angle as
// of the last frame's pose (the record is refilled from the model's nodes after the update, m74:3b38)
static void pl_leaf_ends(const World *w, const u8 *d, u32 k, Vec2 *stem, Vec2 *tip)
{
    const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
    f32 px = wf(lf, 2), py = wf(lf, 3);
    f32 s, c;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(gst_c(w)->u.pl[k].placed_prev), &s, &c);
    f32 lx = wf(lf, 4) - px;   // (the tip's rest place: the floor's far end, at the stem's height)
    *stem = (Vec2){ px, py };
    *tip = (Vec2){ px + c * lx, py + s * lx };
}

// ref: grPlanktonHanenbou vf1d4 (m74:bb8c) / vf1d8 (m74:be8c): the bounce off the segment a-b crossed at hit: the move's direction mirrored
// about the segment, the speed turned to it (x0.99 across, x0.9 up), the creature put just off the hit
static void pl_bounce(PlHane *h, Vec2 a, Vec2 b, Vec2 hit)
{
    f32 t2 = pl_dir(a.x, a.y, b.x, b.y);
    Vec2 u = pl_turn(-t2, h->x - hit.x, h->y - hit.y);
    Vec2 o = pl_turn(t2, -u.x, u.y);
    f32 t5 = pl_dir(h->x, h->y, h->px, h->py), t6 = pl_dir(0.0F, 0.0F, o.x, o.y);
    f32 s, c;
    brawl_sincos_fidx(40.743664F * (t6 - t5), &s, &c);
    f32 vx = h->vx, vy = h->vy;
    h->vx = 0.99F * (vx * c - vy * s);
    h->vy = 0.9F * (vx * s + vy * c);
    h->x = hit.x + 0.01F * h->vx;
    h->y = hit.y + 0.01F * h->vy;
    h->left = h->vx < 0.0F;
}

// The angle of (dx, dy) in degrees (Atan2FIdx), folded as the note code folds it
static f32 pl_deg(f32 dy, f32 dx) { return 1.40625F * brawl_atan2_fidx(dy, dx); }

// ref: vf1e8 (m74:c44c): the note of a bounce off leaf k: its register by the leaf's hit count (0-2, 3-5, 6-8, 9-11, 12-14), its pitch
// (1..14) by the angle between the creature's coming and the leaf, in 90 / 14 degree steps from square on (the highest)
static void pl_leaf_note(World *w, const PlHane *h, const PlLeaf *l, Vec2 stem, Vec2 tip, Vec2 hit)
{
    f32 f31 = pl_deg(h->py - hit.y, h->px - hit.x);
    if (pl_absf(f31) > 90.0F) f31 = 180.0F - pl_absf(f31);
    f32 t3 = pl_deg(tip.y - hit.y, tip.x - hit.x), t4 = pl_deg(stem.y - hit.y, stem.x - hit.x);
    f32 f30 = pl_absf(t3) < pl_absf(t4) ? t3 : t4;
    bool neg = f30 < 0.0F;
    if (pl_absf(f30) > 90.0F) {
        f30 = 180.0F - pl_absf(f30);
        if (neg) f30 *= -1.0F;
    }
    f32 diff = pl_absf(f31 - f30);
    u32 note = 0;
    for (u32 r = 0; r < 14 && !note; r++) {
        f32 e = 6.428571F * (f32)(r + 1);
        if (diff >= 90.0F - e && diff <= 90.0F + e) note = 14 - r;
    }
    if (!note || l->count >= 15) return;
    static const u16 kBase[5] = { 0x1d36, 0x1d44, 0x1d52, 0x1d60, 0x1d6e };
    stage_sfx(w, kBase[l->count / 3] + note - 1);
}

// ref: vf1ec (m74:c9d4): the note of a bounce off the water's side walls (0x1d7c..0x1d89): the higher the flatter it came
static void pl_wall_note(World *w, const PlHane *h, Vec2 hit)
{
    f32 f2 = pl_deg(h->py - hit.y, h->px - hit.x);
    if (pl_absf(f2) > 90.0F) f2 = 180.0F - pl_absf(f2);
    f32 v = 90.0F - pl_absf(f2);
    for (u32 r = 0; r < 14; r++) {
        f32 e = 6.428571F * (f32)(r + 1);
        if (v >= 90.0F - e && v <= 90.0F + e) {
            stage_sfx(w, 0x1d7c + (13 - r));
            return;
        }
    }
}

// ref: vf1d0 (m74:bac8): at most STDT +0x68 bounces: the tree's six leaves first, then the walls
static void pl_collide(World *w, const u8 *d, PlHane *h)
{
    const u8 *cb = d + 4 * PLC;
    if (h->bounces >= wu(cb, PLC_MAXB)) return;
    Vec2 p1 = { h->x, h->y }, p0 = { h->px, h->py }, hit;
    for (u32 k = 0; k < PL_TREE; k++) {
        Vec2 stem, tip;
        pl_leaf_ends(w, d, k, &stem, &tip);
        if (!pl_cross(p1, p0, stem, tip, &hit)) continue;
        PlLeaf *l = &gst(w)->u.pl[k];
        pl_bounce(h, stem, tip, hit);
        l->touched = 1;
        pl_leaf_note(w, h, l, stem, tip, hit);
        h->bounces++;
        return;
    }
    f32 x = h->x < 0.0F ? wf(cb, PLC_BOX) : wf(cb, PLC_BOX + 1);
    Vec2 a = { x, wf(cb, PLC_BOX + 2) }, b = { x, wf(cb, PLC_BOX + 3) };
    if (!pl_cross(p1, p0, a, b, &hit)) return;
    pl_bounce(h, a, b, hit);
    pl_wall_note(w, h, hit);
    h->bounces++;
}

// ref: grPlanktonHanenbou +0x1c8 (m74:b6b4): one creature's frame
static void pl_hane_step(World *w, const u8 *d, PlHane *h)
{
    const u8 *cb = d + 4 * PLC;
    switch (h->st) {
    case 0:
        h->left = 0, h->bounces = 0, h->water = 0.0F, h->floor = 0.0F;
        h->st = 1;
        /* fallthrough */
    case 1:
        if (h->slot != 0) return;
        h->water = h->y;
        h->floor = wf(cb, PLC_BOX + 3) - 5.0F;
        h->px = h->x, h->py = h->y;
        h->st = 2;
        /* fallthrough */
    case 2:
        pl_collide(w, d, h);
        h->px = h->x, h->py = h->y;
        h->vy -= wf(cb, PLC_G);
        h->x += h->vx;
        h->y += h->vy;
        h->ang = pl_deg(h->y - h->py, h->x - h->px);
        if (h->vx < 0.0F) h->ang += 180.0F;
        if (h->y <= h->water) {
            h->vx *= 0.2F;
            h->vy = 0.0005F;
            h->slot = 1;
            h->st = 3;
        }
        return;
    case 3:
        h->px = h->x, h->py = h->y;
        h->vy -= wf(cb, PLC_SINK);
        h->x += h->vx;
        h->y += h->vy;
        h->ang += 1.0F;
        if (h->y <= h->floor) h->slot = 3, h->st = 0;
        return;
    default: return;
    }
}

// ref: stPlankton vf254 (m74:1ea4): a creature leaves the water from the big left leaf's stem along the leaf (its stem-to-tip line, as of
// the last frame's pose: vf23c reads the two nodes) at STDT +0x4c, into the first free slot
static void pl_launch(World *w, const u8 *d, PlCreatures *c)
{
    PlHane *h = NULL;
    for (u32 k = 0; k < PL_HANE && !h; k++)
        if (c->h[k].slot == 3) h = &c->h[k];
    if (!h) return;
    const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * PL_LEFT);
    f32 px = wf(lf, 2), py = wf(lf, 3), lx = wf(lf, 4) - px, s, co;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(gst_c(w)->u.pl[PL_LEFT].placed), &s, &co);
    f32 dx = co * lx, dy = s * lx, len = sm_sqrtf(dx * dx + dy * dy);
    if (len > 0.0F) dx /= len, dy /= len;
    f32 v = wf(d + 4 * PLC, PLC_SPEED);
    h->x = px, h->y = py;
    h->px = h->py = 0.0F;
    h->vx = dx * v, h->vy = dy * v;
    h->ang = pl_deg(dy, dx);
    h->slot = 0;
}

// ref: stPlankton vf240 (m74:17dc): a single launch every STDT +0x58 frames; every +0x60 frames (with chance +0x64) a pattern instead: its
// launches at its frame offsets, the wait after it, the whole repeated a count drawn in [+0x6c, +0x6d)
static void pl_sched(World *w, const u8 *d, PlCreatures *c)
{
    const u8 *cb = d + 4 * PLC;
    c->t1e8 = dec(c->t1e8);
    switch (c->sst) {
    case 0:
        c->t1e8 = wf(cb, PLC_PERIOD);
        c->t1e4 = wf(cb, PLC_PWAIT);
        c->sst = 1;
        /* fallthrough */
    case 1:
        c->t1e4 = dec(c->t1e4);
        if (c->t1e4 == 0.0F && stage_randf(w, "plankton_chance") < wf(cb, PLC_PCHANCE)) {
            u32 npat = wu(cb, PLC_NPAT);
            c->pat = (u8)(s32)((f32)npat * stage_randf(w, "plankton_pick"));
            if (c->pat >= npat) {
                c->t1e4 = wf(cb, PLC_PWAIT);
            } else {
                f32 r = stage_randf(w, "plankton_repeat");
                u32 lo = wu(cb, PLC_REPMIN), hi = wu(cb, PLC_REPMAX);
                c->sst = 3;
                c->step = 0;
                c->rep = (u8)(s32)((f32)lo + (f32)(s32)(hi - lo) * r);
            }
            return;
        }
        if (c->t1e8 == 0.0F) {
            pl_launch(w, d, c);
            c->t1e8 = wf(cb, PLC_PERIOD);
        }
        return;
    case 3: {
        const u8 *pt = cb + 4 * (PLC_PAT0 + PLC_PAT_WORDS * c->pat);
        c->t1e4 += 1.0F;
        if (c->step < 8 && c->t1e4 >= (f32)wu(pt, c->step)) {
            pl_launch(w, d, c);
            c->step++;
            if (c->step == 8 || wu(pt, c->step) == 0) {
                c->t1e4 = wf(pt, 8);
                c->sst = 4;
            }
        }
        return;
    }
    case 4:
        c->t1e4 = dec(c->t1e4);
        if (c->t1e4 != 0.0F) return;
        if (c->rep == 0) {
            c->t1e4 = wf(cb, PLC_PWAIT);
            c->sst = 1;
        } else {
            c->rep--;
            c->step = 0;
            c->sst = 3;
        }
        return;
    default: return;
    }
}

// ref: stPlankton vf248 (m74:1bc8): a creature back in the water: the splash (0x1d2f, panned by its x across the water: vf264, m74:2238)
// and the surface raised there (vf258, m74:1fc8: presentation, not drawn)
static void pl_splashes(World *w, PlCreatures *c)
{
    for (u32 k = 0; k < PL_HANE; k++)
        if (c->h[k].slot == 1) {
            stage_sfx(w, 0x1d2f);
            c->h[k].slot = 2;
        }
}

// ref: grPlanktonAshiba +0x84 (m74:4f98, its landing message: a fighter landed on it): a note by how far along the leaf (0x1d8a at the
// stem .. 0x1d91 at the tip, in eighths), and a water ring there (stPlankton vf250, m74:1e24) in the leaf's colour. The big left leaf
// (grPlanktonAshibaLeft) has neither.
static void pl_landed(World *w, const u8 *d, const Entity *e)
{
    s32 line = e->coll.floor_line;
    const Stage *st = &world_assets(w)->stage;
    if (line < 0 || line >= st->nlines) return;
    s32 obj = st->lines[line].object;
    for (u32 k = 0; k < PL_LEFT; k++) {
        const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
        if ((s32)wu(lf, 0) != obj) continue;
        f32 lx = wf(lf, 4) - wf(lf, 2), rx = e->posture.pos.x - wf(lf, 2), ry = e->posture.pos.y - wf(lf, 3);
        f32 len = lx < 0.0F ? -lx : lx, at = sm_sqrtf(rx * rx + ry * ry);
        f32 r = len > 0.0F ? at / len : 0.0F;
        u32 note = r < 0.125F ? 0 : r < 0.25F ? 1 : r < 0.375F ? 2 : r < 0.5F ? 3 : r < 0.625F ? 4 : r < 0.75F ? 5 : r < 0.875F ? 6 : 7;
        stage_sfx(w, 0x1d8a + note);
        PlCreatures *c = &gst(w)->pc;
        for (u32 q = 0; q < PL_RINGS; q++) {
            PlRing *g = &c->ring[q];
            if (g->slot != 3) continue;
            g->x = e->posture.pos.x, g->y = e->posture.pos.y;
            g->slot = 0;
            g->count = gst(w)->u.pl[k].count;
            break;
        }
        return;
    }
}

// The landings since the last look: a fighter on the ground that was last seen in the air
static void pl_landings(World *w, const u8 *d, const Entity *e)
{
    s32 i = (s32)(e - w->entities);
    if (i < 0 || i >= 32 || e->kind != SM_KIND_FIGHTER) return;
    PlCreatures *c = &gst(w)->pc;
    u32 bit = 1u << i;
    if (!entity_live(e) || e->situation == SM_LEDGE) c->airborne &= ~bit;   // (a ledge's climb or a respawn is no landing)
    else if (e->situation == SM_AIR) c->airborne |= bit;
    else if (c->airborne & bit) {
        c->airborne &= ~bit;
        pl_landed(w, d, e);
    }
}

#define PL_FLOWER_X 35.25F       // the flower's node (StgPlanktonFlower at rest: brawlmodeltool --nodes), what its size is about
#define PL_FLOWER_Y 113.071F
#define PL_RING_LEN 119.0F  // StgPlanktonHamon__scale's frames: the ring is done when its clip is

// ref: grPlanktonHamon +0x1c8 (m74:d050): a ring waits for its slot to be filled, plays its clip once, frees the slot
static void pl_rings(PlCreatures *c)
{
    for (u32 q = 0; q < PL_RINGS; q++) {
        PlRing *g = &c->ring[q];
        switch (g->st) {
        case 0:
            g->st = 1;
            /* fallthrough */
        case 1:
            if (g->slot != 0) break;
            g->frame = 0.0F;
            g->st = 8;
            break;
        case 8:
            g->frame += 1.0F;
            if (g->frame >= PL_RING_LEN) g->slot = 3, g->x = g->y = 0.0F, g->count = 0, g->st = 0;
            break;
        default: break;
        }
    }
}

// ref: grPlanktonFlower +0x1c8 (m74:322c), vf1d8 (m74:3734): the flower comes out at full size while the tree's six leaves all show 14
// hits, chiming (0x1d2d) every 75 frames, and shrinks away over STDT +0x28 frames once one of them goes down
static void pl_flower(World *w, const u8 *d, PlCreatures *c)
{
    bool all = true;
    for (u32 k = 0; k < PL_TREE; k++) all = all && gst(w)->u.pl[k].count == 14;
    f32 life = wf(d + 4 * PLC, PLC_FLIFE);
    c->ft154 = dec(c->ft154), c->ft15c = dec(c->ft15c), c->ft160 = dec(c->ft160);
    switch (c->fst) {
    case 0:
        c->fscale = 0.001F;
        c->fst = 1;
        /* fallthrough */
    case 1:
        if (!all) return;
        /* fallthrough */
    case 4:
        c->fscale = 1.0F;
        if (c->ft160 == 0.0F) {
            stage_sfx(w, 0x1d2d);
            c->ft160 = 75.0F;
        }
        c->ft154 = life;
        if (c->fvol == 0) c->ft15c = 15.0F;
        else if (c->fvol == 6) c->ft15c = 0.0F;
        c->fvol = 4;
        c->fst = 6;
        /* fallthrough */
    case 6: {
        if (all) {
            c->fst = 4;
            break;
        }
        f32 e = life > 0.0F ? c->ft154 / life : 0.0F;
        e = e < 0.001F ? 0.001F : e > 1.0F ? 1.0F : e;
        c->fscale = e;
        if (e == 0.001F) c->fst = 0;
        if (e <= 0.5F && c->fvol == 1) c->fvol = 6, c->ft15c = 0.5F * life;
        break;
    }
    default: return;
    }
    // the stage's sound effect (its reverb) up over 15 frames while it is out, down over half its shrink: presentation, not applied
    if (c->fvol == 4 && c->ft15c == 0.0F) c->fvol = 1;
    else if (c->fvol == 6 && c->ft15c == 0.0F) c->fvol = 0;
}

// ref: brawl st_plankton grPlanktonAshiba +0x1cc (m74:43b4) and grPlanktonAshibaLeft +0x1cc (m74:afc8): every restore-wait frames
// the angle steps back toward rest; while waiting it keeps to its limits
static void pl_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    PlCreatures *pc = &g->pc;
    if (!g->started) {   // ref: stPlankton vf204 (m74:15d8) state 0: the stage's ambient effect (0x560001) and sound (0x1d2b), once
        stage_gfx(w, 0x560001, (Vec3){ 0.0F, 0.0F, 0.0F }, 1.0F);
        stage_sfx(w, 0x1d2b);
        for (u32 k = 0; k < PL_HANE; k++) pc->h[k].slot = 3;
        for (u32 k = 0; k < PL_RINGS; k++) pc->ring[k].slot = 3;
        for (u32 r = 0; r < PL_PREROLL; r++) pl_sched(w, d, pc);
    }
    // the stage's update first (its scheduler, then the splashes: vf240, vf244), then the grounds in the order the stage made them: the
    // leaves, then the creatures (ground j flies slot 7 - j)
    pl_sched(w, d, pc);
    pl_splashes(w, pc);
    for (u32 k = 0; k < PL_LEAVES; k++) {
        PlLeaf *l = &g->u.pl[k];
        if (!g->started) {
            l->angle = k == PL_LEFT ? wf(d, PLW_L_INIT) : wf(d, PLW_REST);
            l->dir = 1;
        }
        f32 rest = k == PL_LEFT ? wf(d, PLW_L_INIT) : wf(d, PLW_REST);
        f32 rstep = pl_param(d, k, PLW_RANG, PLW_L_RANG), rwait = pl_param(d, k, PLW_RFRAMES, PLW_L_RFRAMES);
        f32 hi = pl_param(d, k, PLW_MAX, PLW_L_MAX), lo = pl_param(d, k, PLW_MIN, PLW_L_MIN);
        l->t16c = dec(l->t16c);
        f32 a = l->angle;
        if (l->t16c == 0.0F) {
            if (a > rest) {
                f32 e = a - rstep;
                if (e < rest) a = rest;
                else a = e, l->t16c = rwait;
            } else if (a < rest) {
                f32 e = a + rstep;
                if (e > rest) a = rest;
                else a = e, l->t16c = rwait;
            }
        } else {
            if (a < lo) a = lo;
            if (a > hi) a = hi;
        }
        l->angle = a;
        pl_place(w, d, k, a);
        // ref: grPlanktonAshiba +0x1d0 (m74:44c8): the colour follows the hit count; with it settled and the wait over the count goes down one
        l->t168 = dec(l->t168);
        if (l->count == l->shown) {
            if (l->t168 == 0.0F && l->count != 0) l->count--;
        } else {
            l->shown = l->count;
            l->t168 = wf(d, PLW_TAB);
        }
        // ref: +0x1d4 (m74:4734) the touch's flash runs down; +0x1dc (m74:4994) a creature's touch: the flash (10 frames) and a hit more
        l->t170 = dec(l->t170);
        if (l->touched) {
            l->touched = 0;
            l->t170 = 10.0F;
            if (++l->count >= 15) l->count = 14;
            l->t168 = wf(d, PLW_TAB);
        }
    }
    for (u32 k = PL_HANE; k-- > 0;) pl_hane_step(w, d, &pc->h[k]);
    pl_flower(w, d, pc);
    pl_rings(pc);
    // landings of other games' fighters (a Brawl fighter's are seen as it lands: brawl_gimmick_hits)
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].game != SM_GAME_BRAWL) pl_landings(w, d, &w->entities[i]);
}

// ref: grPlanktonAshiba::onDamage (m74:4d8c): a hit under the low threshold turns the leaf one step, from the high one two, in
// its current direction, which reverses past the limits; the restore wait starts over and the hit count goes up
static void pl_hits(World *w, Entity *e, const u8 *d, bool *pushed)
{
    BrawlGimmickState *g = gst(w);
    for (u32 k = 0; k < PL_LEAVES; k++) {
        PlLeaf *l = &g->u.pl[k];
        const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
        s32 obj = (s32)wu(lf, 0);
        if (obj < 0 || obj >= w->stage.nobjects) continue;
        // the hit capsule: stem to tip, radius 1.5 (m74:3cc8), turned with the leaf
        const StageObject *o = &w->stage.obj[obj];
        Vec2 a0 = { wf(lf, 2), wf(lf, 3) }, b0 = { wf(lf, 4), wf(lf, 5) };
        Vec3 a = { a0.x + o->lin[0] * a0.x + o->lin[1] * a0.y + o->offset.x, a0.y + o->lin[2] * a0.x + o->lin[3] * a0.y + o->offset.y, 0.0F };
        Vec3 b = { b0.x + o->lin[0] * b0.x + o->lin[1] * b0.y + o->offset.x, b0.y + o->lin[2] * b0.x + o->lin[3] * b0.y + o->offset.y, 0.0F };
        for (u32 h = 0; h < SM_HITBOXES; h++) {
            const Hitbox *hb = &e->hit.hb[h];
            if ((hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) || (hb->flags & SM_HBF_GRAB) || hb->damage == 0.0F) continue;
            if (!part_hit(w, e, hb, k, a, b, 1.5F)) continue;
            f32 dmg = brawl_hit_stage_damage(w, e, hb, !*pushed), step = pl_param(d, k, PLW_DANG, PLW_L_DANG), f3 = 0.0F;
            *pushed = true;
            log_stage_hit(w, e, h, 0, dmg);
            if (dmg < pl_param(d, k, PLW_LO, PLW_L_LO)) f3 = l->dir ? step : -step;
            else if (dmg >= pl_param(d, k, PLW_HI, PLW_L_HI)) f3 = l->dir ? 2.0F * step : -2.0F * step;
            l->angle += f3;
            if (l->dir == 1 && l->angle > pl_param(d, k, PLW_MAX, PLW_L_MAX)) l->dir = 0;
            if (l->dir == 0 && l->angle < pl_param(d, k, PLW_MIN, PLW_L_MIN)) l->dir = 1;
            l->t16c = pl_param(d, k, PLW_RFRAMES, PLW_L_RFRAMES);
            if (++l->count >= 15) l->count = 14;
            l->t168 = wf(d, PLW_TAB);
        }
    }
}

// --- Luigi's Mansion ---------------------------------------------------------------------------------------------------------

#define MN_SCALE 0.875F     // the mansion's models are drawn at this size (the objects' placement; the pillar's hit part with them)
#define MN_PIL_LEN 31.0F    // the pillar's break clip (grMansionPillar +0x190 after its anim bind: the dump)
static const f32 kMnRoomLen[MN_ROOMS] = { 47.0F, 48.0F, 47.0F, 48.0F };   // the rooms' break clips (grMansionArea* +0x178 after its anim bind)

static bool mn_up(u32 k) { return (k & 1) == 0; }
static Vec2 mn_pil(const u8 *d, u32 k) { return (Vec2){ wf(d, MNW_PIL0 + 2 * k), wf(d, MNW_PIL0 + 2 * k + 1) }; }
static s32 mn_obj(const u8 *d, u32 k) { return (s32)wu(d, MNW_OBJ0 + k); }
static void mn_quake(World *w, u32 kind)
{
    u32 a[3] = { 0x21110000u, 0u, kind };
    sim_emit_game(w, SM_GAME_BRAWL, 0x2111, a, 3);
}

// Where a pillar's effects start: the middle of the pillar (the module parents them to the model's own bone)
static Vec3 mn_pil_mid(const u8 *d, u32 k)
{
    Vec2 p = mn_pil(d, k);
    return (Vec3){ p.x, p.y + 17.5F * MN_SCALE, 0.0F };
}

// ref: brawl st_mansion grMansionAreaUp::update (m47:a20c) / grMansionAreaDown::update (m47:a698), one room a frame
static void mn_area(World *w, const u8 *d, MnState *m, u32 k)
{
    m->a_t154[k] = dec(m->a_t154[k]);
    bool up = mn_up(k), right = k >= 2;
    switch (m->area[k]) {
    case 0:
        gh_set_collision(w, mn_obj(d, k), true);
        m->a_len[k] = kMnRoomLen[k];
        m->a_anim[k] = -1.0F;
        m->area[k] = 2;
        break;
    case 1:
    case 2:
        if (m->room[k] == 1) {   // its pillar broke: the room's collision goes, ten frames to the first dust
            gh_set_collision(w, mn_obj(d, k), false);
            m->area[k] = 3;
            m->a_t154[k] = 10.0F;
        }
        break;
    case 3:
        if (m->a_t154[k] == 0.0F) {
            Vec2 p = mn_pil(d, k);
            stage_gfx(w, (up ? 0x350001u : 0x350002u) + (right ? 2u : 0u), (Vec3){ p.x, up ? p.y + 20.0F : p.y + 17.0F, 0.0F }, 1.0F);
            f32 r = stage_randf(w, "mansion_area_se");
            u32 base = up ? 0x1b6bu : 0x1b68u;
            stage_sfx(w, r < 0.33333334F ? base : r < 0.6666667F ? base + 1u : base + 2u);
            mn_quake(w, 4);
            m->a_anim[k] = 0.0F;
            m->area[k] = 4;
        }
        break;
    case 4:
        m->a_anim[k] += 1.0F;
        m->a_len[k] = dec(m->a_len[k]);
        if (m->a_len[k] == 0.0F) {   // the fall is over: collapsed (the module quakes again and plays the room's crash)
            mn_quake(w, up ? 4u : 5u);
            m->room[k] = 2;
            m->c_anim[k] = 0.0F;
            stage_sfx(w, 0x1b6e);
            m->area[k] = 5;
        }
        break;
    case 5:
        if (m->room[k] == 4) {   // rebuilding
            gh_set_collision(w, mn_obj(d, k), true);
            m->a_len[k] = kMnRoomLen[k];
            m->a_anim[k] = -1.0F;
            m->c_anim[k] = -1.0F;
            m->area[k] = 6;
        }
        break;
    case 6:
        if (m->room[k] == 0) m->area[k] = 0;
        break;
    default: break;
    }
    if (m->c_anim[k] >= 0.0F && m->room[k] == 2) m->c_anim[k] += 1.0F;
}

// ref: brawl st_mansion grMansionPillar::update (m47:1d0c): the shake (vf1cc m47:1ea8) and the states (vf1d0 m47:1fac)
static void mn_pillar(World *w, const u8 *d, MnState *m, u32 k)
{
    m->p_t188[k] = dec(m->p_t188[k]);
    f32 t = m->p_t170[k] - 1.0F;
    m->p_t170[k] = t <= 0.0F ? 0.0F : t;
    if (m->p_t170[k] > 0.0F) {
        if (((u32)m->p_t170[k] % 3u) == 0) m->p_dy[k] = 0.5F + 0.8F * stage_randf(w, "mansion_shake");
    } else {
        m->p_dy[k] = 0.0F;
    }
    switch (m->pil[k]) {
    case 0: m->pil[k] = 1; break;
    case 1: m->pil[k] = 2; break;
    case 2:
        if (m->room[k] == 1) {   // its points ran out: it breaks (the effect on its bone, the quake, one of four crashes)
            stage_gfx(w, 0x350005, mn_pil_mid(d, k), 1.0F);
            mn_quake(w, 5);
            f32 r = stage_randf(w, "mansion_pillar_se");
            stage_sfx(w, r < 0.25F ? 0x1b64u : r < 0.5F ? 0x1b65u : r < 0.75F ? 0x1b66u : 0x1b67u);
            m->p_t190[k] = MN_PIL_LEN;
            m->pil[k] = 4;
        }
        break;
    case 4:
        m->p_t190[k] = dec(m->p_t190[k]);
        if (m->p_t190[k] == 0.0F) m->pil[k] = 5;
        break;
    case 5:
        if (m->room[k] == 4) m->pil[k] = 6;
        break;
    case 6:
        if (m->room[k] == 0) m->pil[k] = 0;
        break;
    default: break;
    }
}

// ref: brawl st_mansion stMansion vf23c (m47:f78), grMansionFront::vf1cc (m47:afe8: the rebuild's flash)
static void mn_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    MnState *m = &g->u.mn;
    if (!g->started) {
        for (u32 k = 0; k < MN_ROOMS; k++) m->hp[k] = wf(d, mn_up(k) ? MNW_HP_UP : MNW_HP_DOWN), m->a_anim[k] = -1.0F, m->c_anim[k] = -1.0F;
    }
    m->st_t = dec(m->st_t);
    switch (m->sst) {
    case 0:
        for (u32 k = 0; k < MN_ROOMS; k++) m->room[k] = 0;
        m->prog = 1.0F;
        m->sst = 1;
        break;
    case 1:
        if (m->room[0] == 2 && m->room[1] == 2 && m->room[2] == 2 && m->room[3] == 2) {   // every room down: the whole mansion falls
            for (u32 k = 0; k < MN_ROOMS; k++) m->room[k] = 3;
            m->prog = 0.0F;
            m->st_t = wf(d, MNW_WAIT);
            m->sst = 2;
        }
        break;
    case 2:
        if (m->st_t == 0.0F) {   // rebuild
            for (u32 k = 0; k < MN_ROOMS; k++) m->room[k] = 4;
            m->st_t = wf(d, MNW_REBUILD);
            mn_quake(w, 1);
            m->sst = 3;
        }
        break;
    case 3:
        if (m->st_t == 0.0F) {
            m->sst = 0;
        } else {
            f32 f = 1.0F - m->st_t / wf(d, MNW_REBUILD);
            m->prog = f < 0.0F ? 0.0F : f > 1.0F ? 1.0F : f;
        }
        break;
    default: break;
    }
    for (u32 k = 0; k < MN_ROOMS; k++) mn_area(w, d, m, k);
    for (u32 k = 0; k < MN_ROOMS; k++) mn_pillar(w, d, m, k);
    // the rooms' collision is bound to their models, which the rebuild grows from the ground (the callbacks' y scale is
    // max(progress, 0.001): m47:9bbc, m47:22fc); the floors rise with it and carry what stands on them (the probe: 70.45 / 120 a frame)
    f32 sy = m->prog > 0.001F ? m->prog : 0.001F;
    m->sy_prev = g->started ? m->sy : sy;
    m->sy = sy;
    for (u32 k = 0; k < MN_ROOMS; k++) {
        s32 o = mn_obj(d, k);
        if (o < 0 || o >= w->stage.nobjects) continue;
        StageObject *so = &w->stage.obj[o];
        so->offset = (Vec2){ 0.0F, 0.0F };
        so->lin[0] = so->lin[1] = so->lin[2] = 0.0F;
        so->lin[3] = sy - 1.0F;
        so->vel = (Vec2){ 0.0F, sy > m->sy_prev ? 1.0F : 0.0F };   // (a point's own carry is brawl_line_speed's; this marks the floors as rising)
    }
    // the front wall's flash when the rebuild starts
    switch (m->front) {
    case 0: m->front = 2; break;
    case 2:
        if (m->room[0] == 4 || m->room[1] == 4 || m->room[2] == 4 || m->room[3] == 4) {
            stage_gfx(w, 0x350006, (Vec3){ 0.0F, 30.0F, 0.0F }, 1.0F);
            stage_sfx(w, 0x1b6f);
            m->front = 5;
        }
        break;
    case 5:
        if (m->room[0] == 0 && m->room[1] == 0 && m->room[2] == 0 && m->room[3] == 0) m->front = 2;
        break;
    default: break;
    }
}

// ref: brawl st_mansion grMansionPillar::onDamage (m47:31d8): a crash sound at every hit; the Down pillars take damage only
// once the room above has collapsed (the byte before their own); the dust at most every 10..15 frames; at 0 points the room's byte is 1.
static void mn_hits(World *w, Entity *e, const u8 *d, bool *pushed)
{
    MnState *m = &gst(w)->u.mn;
    for (u32 k = 0; k < MN_ROOMS; k++) {
        if (m->pil[k] != 2) continue;   // hittable while it stands
        Vec2 p = mn_pil(d, k);
        Vec3 a = { p.x, p.y + 2.5F * MN_SCALE, 0.0F }, b = { p.x, p.y + 32.5F * MN_SCALE, 0.0F };
        for (u32 h = 0; h < SM_HITBOXES; h++) {
            const Hitbox *hb = &e->hit.hb[h];
            if ((hb->state != SM_HB_FIRST && hb->state != SM_HB_SWEPT) || (hb->flags & SM_HBF_GRAB)) continue;
            if (!part_hit(w, e, hb, k, a, b, 5.0F * MN_SCALE)) continue;
            bool first = !*pushed;
            f32 dmg = brawl_hit_stage_damage(w, e, hb, first);
            *pushed = true;
            log_stage_hit(w, e, h, 0, dmg);
            if (first && e->kind == SM_KIND_FIGHTER) brawl_stale_push(w, e, hb->move);   // (the move enters its attacker's queue like any hit)
            // the pillar's hit freezes its attacker like any hit (the probe: 10 / 9 / 9 frames for 14.7 / 12.6 / 11.34)
            if (e->kind == SM_KIND_FIGHTER) e->fighter.hitlag = brawl_hitlag(w, e, dmg, brawl_hitlag_mul(w, e, hb));
            f32 r = stage_randf(w, "mansion_hit_se");
            stage_sfx(w, r < 0.25F ? 0x1b60u : r < 0.5F ? 0x1b61u : r < 0.75F ? 0x1b62u : 0x1b63u);
            if (!mn_up(k) && m->room[k - 1] != 2) {   // the ground floor's pillars hold until the room above is down: the spark alone
                if (m->p_t188[k] == 0.0F) stage_gfx(w, 0x350008, mn_pil_mid(d, k), 1.0F);
                continue;
            }
            if (m->p_t188[k] == 0.0F) {
                stage_gfx(w, 0x350007, mn_pil_mid(d, k), 1.0F);
                m->p_t188[k] = 10.0F + 5.0F * stage_randf(w, "mansion_dust");
            }
            m->hp[k] -= dmg;
            if (m->hp[k] < 0.0F) m->hp[k] = 0.0F;
            if (m->hp[k] == 0.0F) m->room[k] = 1;
            else m->p_t170[k] = 2.5F + 2.5F * stage_randf(w, "mansion_shake_t");
        }
    }
}

// The rooms', rubble and pillars' pose this frame (brawl_ground.c adds it to the stage logic's pose): the rubble of each Down room and
// the whole mansion's, and the pillars (one model drawn four times: the instances "...Pillar", "...Pillar#1" .. "#3").
bool brawl_gimmick_pose_mansion(const World *w, BrawlGrPose *out)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_MANSION) return false;
    const MnState *m = &gst_c(w)->u.mn;
    static const char *const kClash[MN_ROOMS] = { "StgManshon00LUClash", "StgManshon00LDClash", "StgManshon00RUClash", "StgManshon00RDClash" };
    for (u32 k = 0; k < MN_ROOMS && out->n < BRAWL_GR_POSE_MODELS; k++) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "%s", kClash[k]);
        snprintf(pm->clip, sizeof pm->clip, "%s", kClash[k]);
        f32 f = 0.0F;
        if (m->area[k] == 4) f = m->a_anim[k];
        else if (!mn_up(k) && m->room[k - 1] == 2 && m->area[k] != 6) f = 1.0F;   // the ground floor with its ceiling gone
        f = f > 2.0F && m->area[k] == 4 ? f - 2.0F : f;   // (the game's clip starts two frames after the state: the probe's frames at 348 / 354)
        pm->clip_frame = f;
        pm->mat_frame_set = true;
        pm->mat_frame = f;
        pm->hidden = m->area[k] == 5;
        pm->scale_y = m->prog > 0.001F ? m->prog : 0.001F;
    }
    static const char *const kRub[2] = { "StgManshon00LDCollapse", "StgManshon00RDCollapse" };
    for (u32 q = 0; q < 2 && out->n < BRAWL_GR_POSE_MODELS; q++) {
        u32 k = 1 + 2 * q;
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "%s", kRub[q]);
        snprintf(pm->clip, sizeof pm->clip, "%s", kRub[q]);
        pm->clip_frame = m->c_anim[k] > 0.0F ? m->c_anim[k] : 0.0F;
        pm->hidden = !(m->room[k] == 2 && m->area[k] == 5);
    }
    if (out->n < BRAWL_GR_POSE_MODELS) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "StgManshon00LRAllCollapse");
        pm->hidden = m->room[0] != 3;
    }
    for (u32 k = 0; k < MN_ROOMS && out->n < BRAWL_GR_POSE_MODELS; k++) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        if (k) snprintf(pm->model, sizeof pm->model, "StgManshon00Pillar#%u", k);
        else snprintf(pm->model, sizeof pm->model, "StgManshon00Pillar");
        snprintf(pm->clip, sizeof pm->clip, "StgManshon00Pillar");
        Vec2 p = mn_pil(d, k);
        pm->offset = (Vec3){ p.x, p.y + m->p_dy[k], 0.0F };
        pm->scale = MN_SCALE;
        pm->scale_y = m->prog > 0.001F ? m->prog : 0.001F;
        pm->clip_frame = m->pil[k] == 4 ? MN_PIL_LEN - m->p_t190[k] : 0.0F;
        pm->hidden = m->pil[k] == 5;
    }
    return true;
}

// Green Hill's post and runners this frame (brawl_ground.c's pose for a stage with no logic of its own there): the post at its place on
// its clip, each runner on its own copy of the path model ("StgGreenhillRunPosition", "#1", "#2") at the path clip's frame, the runner at
// that path's "ChrRunNode" on its run cycle; hidden while not running.
bool brawl_gimmick_pose_greenhill(const World *w, BrawlGrPose *out)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_GREENHILL) return false;
    const BrawlGimmickState *g = gst_c(w);
    static const char *const kMarkClip[5] = { "StgGreenhillMarker__Appear", "StgGreenhillMarker__Disappear", "StgGreenhillMarker__Fall",
                                              "StgGreenhillMarker__Rotate", "StgGreenhillMarker__Stop" };
    if (out->n < BRAWL_GR_POSE_MODELS) {
        const GhMarker *m = &g->mk;
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "StgGreenhillMarker");
        snprintf(pm->clip, sizeof pm->clip, "%s", kMarkClip[m->clip < 5 ? m->clip : GH_MK_STOP]);
        pm->clip_frame = m->frame;
        // its colour animations (CLR0 __Appear, __Disappear, __Fall: grey as it comes up, as it goes down); __Rotate and __Stop have none
        pm->mat_frame_set = m->clip <= GH_MK_FALL;
        pm->mat_frame = m->frame;
        Vec2 p = gh_mark_pos(d, m->pos[0] < 4 ? m->pos[0] : 0);
        pm->offset = (Vec3){ p.x, p.y, -10.0F };   // (the places' z: markerPosition0N)
        pm->hidden = !g->started || !m->shown;
    }
    // the runners' models and run cycles (StgGreenhill<Name>Run: 16, 24 and 30 frames, looping)
    static const char *const kGuest[GH_GUESTS] = { "StgGreenhillKnuckles", "StgGreenhillSilver", "StgGreenhillTails" };
    static const u32 kRunLen[GH_GUESTS] = { 16, 24, 30 };
    for (u32 k = 0; k < GH_GUESTS && out->n + 2 <= BRAWL_GR_POSE_MODELS; k++) {
        const GhGuests *u = &g->gu;
        bool on = g->started && u->gst[k] == 8;
        BrawlGrPoseModel *ln = &out->m[out->n++];
        memset(ln, 0, sizeof *ln);
        if (k) snprintf(ln->model, sizeof ln->model, "StgGreenhillRunPosition#%u", k);
        else snprintf(ln->model, sizeof ln->model, "StgGreenhillRunPosition");
        snprintf(ln->clip, sizeof ln->clip, "StgGreenhillRunPosition__Run");
        ln->clip_frame = on ? u->line_f[k] : 0.0F;
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "%s", kGuest[k]);
        snprintf(pm->clip, sizeof pm->clip, "%sRun", kGuest[k]);
        u32 rf = on ? (u32)u->run_f[k] : 0;
        pm->clip_frame = (f32)(rf % kRunLen[k]);
        snprintf(pm->follow_model, sizeof pm->follow_model, "%s", ln->model);
        snprintf(pm->follow_bone, sizeof pm->follow_bone, "ChrRunNode");
        pm->hidden = !on;
    }
    return true;
}

// Hanenbow's creatures, water rings and flower this frame: each creature on its own copy of gr2_StgPlanktonHanenbou at its place, turned
// along its flight (and 180 about y flying left: m74:b9ec), hidden while it waits; each ring on its copy of gr2_StgPlanktonHamon at its
// landing, its StgPlanktonHamon__scale clip at its frame; the flower (gr2_StgPlanktonFlower) at its size about its node (m74:3624).
bool brawl_gimmick_pose_plankton(const World *w, BrawlGrPose *out)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_PLANKTON) return false;
    const PlCreatures *c = &gst_c(w)->pc;
    for (u32 k = 0; k < PL_HANE && out->n < BRAWL_GR_POSE_MODELS; k++) {
        const PlHane *h = &c->h[k];
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        if (k) snprintf(pm->model, sizeof pm->model, "gr2_StgPlanktonHanenbou#%u", k);
        else snprintf(pm->model, sizeof pm->model, "gr2_StgPlanktonHanenbou");
        pm->hidden = h->st < 2;
        pm->offset = (Vec3){ h->x, h->y, 0.0F };
        pm->rot_z = h->ang;
        pm->rot_y = h->left ? 180.0F : 0.0F;
    }
    for (u32 k = 0; k < PL_RINGS && out->n < BRAWL_GR_POSE_MODELS; k++) {
        const PlRing *g = &c->ring[k];
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        if (k) snprintf(pm->model, sizeof pm->model, "gr2_StgPlanktonHamon#%u", k);
        else snprintf(pm->model, sizeof pm->model, "gr2_StgPlanktonHamon");
        snprintf(pm->clip, sizeof pm->clip, "StgPlanktonHamon__scale");
        pm->clip_frame = g->frame;
        pm->mat_frame_set = true;
        pm->mat_frame = g->frame;
        pm->hidden = g->st != 8;
        pm->offset = (Vec3){ g->x, g->y, 0.0F };
    }
    if (out->n < BRAWL_GR_POSE_MODELS) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "gr2_StgPlanktonFlower");
        f32 sc = c->fscale > 0.001F ? c->fscale : 0.001F;
        pm->hidden = c->fst < 4;
        pm->scale = sc;
        pm->offset = (Vec3){ PL_FLOWER_X * (1.0F - sc), PL_FLOWER_Y * (1.0F - sc), 0.0F };   // (about its node, not the origin)
    }
    return true;
}

void brawl_gimmick_break_pillar(World *w, u32 k)
{
    const u8 *d = desc(w);
    if (d && wu(d, 0) == BRAWL_GIMMICK_MANSION && k < MN_ROOMS) {
        gst(w)->u.mn.hp[k] = 0.0F;
        gst(w)->u.mn.room[k] = 1;
    }
}

s32 brawl_gimmick_room(const World *w, u32 k, f32 *hp)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_MANSION || k >= MN_ROOMS) return -1;
    if (hp) *hp = gst_c(w)->u.mn.hp[k];
    return gst_c(w)->u.mn.room[k];
}

// --- Lylat Cruise ----------------------------------------------------------------------------------------------------------

// The backgrounds' timings and models (the user's STGSTARFOX_*.PAC: each background file's grounds are its BRRES type 2 indices 0..n,
// stStarfox +0x3f0 counts them: 2, 1, 1, 4). ref: brawl st_starfox m58:750 (each background's time, +644's set(min, max), and the ship's
// motion), m58:910 (the phases). The read of the next file: the Dolphin probe's 143 frames from the warp in to deep space's coming (2.43
// MB) and 151 to the battleship's (3.35 MB), the warp's 62 frames taken away; the asteroid field's and Corneria's by their sizes (claim
// brawl.stage.lylat-cycle).
static const struct {
    f32 tmin, tmax;         // the background's time (m58:750)
    u8 ship;                // the ship's motion (setMotion)
    f32 load;               // frames its file takes to load
    u32 nmodel;
    const char *model[4];   // its grounds' models (the first's frame drives the events and the sequence)
    f32 len[4];             // their clips' lengths (looping)
    const char *scene;      // its own scene
    char warp;              // the letter of its warps' scenes (the GDIFF's other ARC, type 5 indices 3 k .. 3 k + 2)
} kSf[SF_KINDS] = {
    { 1000.0F, 1700.0F, 0, 77.0F, 2, { "StgStarfox00Asteroid", "StgStarfox00AsteroidArwing" }, { 1800.0F, 1800.0F }, "StgStarfox00AsteroidScene", 'B' },
    { 2900.0F, 2900.0F, 2, 89.0F, 1, { "StgStarfox00BattleShip" }, { 3000.0F }, "StgStarfox00BattleShipScene", 'D' },
    { 2300.0F, 2300.0F, 1, 89.0F, 1, { "StgStarfox00Corneria" }, { 2640.0F }, "StgStarfox00CorneriaScene", 'C' },
    { 3000.0F, 3500.0F, 0, 81.0F, 4, { "StgStarfox00Space", "StgStarfox00SpaceArwing1200", "StgStarfox00SpaceArwing510", "StgStarfox00SpaceGfox" },
      { 3600.0F, 1200.0F, 765.0F, 3600.0F }, "StgStarfox00SpaceScene", 'A' },
};
static const char *const kSfShip[4] = { "StgStarfox00ZGdiff", "StgStarfox00ZGdiffCorneria", "StgStarfox00ZGdiffBattleShip", "StgStarfox00ZGdiffWarp" };
static const f32 kSfShipLen[4] = { 6.0F, 2640.0F, 3000.0F, 6.0F };
#define SF_WARP_LEN 60.0F   // StgStarfox00Warp01..03's clips (grMadein::isEndEntity after its 60 frames: the probe's 1473 -> 1533)

static f32 sf_mod(f32 f, f32 len) { return len > 0.0F ? f - len * (f32)(s32)(f / len) : f; }
static f32 sf_randf(World *w) { return (f32)(rng_cosmetic(w, 0) >> 8) * (1.0F / 16777216.0F); }

static void stage_sfx_stop(World *w, u32 id)
{
    u32 a[2] = { BSTOP_ID, id };
    sim_emit_game(w, SM_GAME_BRAWL, BRAWL_EV_SFX_STOP, a, 2);
}

// The background's sequence (the descriptor's words after the kind: per background its count, then {sound, from, to} each)
static const u8 *sf_seq(const u8 *d, u32 kind, u32 *count)
{
    const u8 *p = d + 4;
    for (u32 k = 0; k < kind; k++) p += 4 * (1 + 3 * be_u32(p));
    *count = be_u32(p);
    return p + 4;
}

// ref: StSeUtil::SeSeq::playFrame (0x8092fcf4): a one-shot plays when the frame passes its start (the background's loop wrapping
// round counts); a windowed sound runs while the frame is inside its window and stops when it leaves
static void sf_seq_play(World *w, const u8 *d, SfState *s, f32 f)
{
    u32 n;
    const u8 *e = sf_seq(d, s->kind, &n);
    f32 last = s->seq_last;
    u32 li = 0;
    for (u32 i = 0; i < n; i++, e += 12) {
        u32 id = be_u32(e);
        f32 from = be_f32(e + 4), to = be_f32(e + 8);
        if (to == 0.0F) {
            bool hit = last <= f ? last < from && from <= f : from > last || from <= f;
            if (hit) stage_sfx(w, id);
            continue;
        }
        if (li >= SF_LOOPS) continue;
        u8 bit = (u8)(1u << li++);
        bool in = from <= f && f <= to;
        if (in && !(s->loop_on & bit)) stage_sfx(w, id), s->loop_on |= bit;
        else if (!in && (s->loop_on & bit)) stage_sfx_stop(w, id), s->loop_on &= (u8)~bit;
    }
    s->seq_last = f;
}

static void sf_seq_stop(World *w, const u8 *d, SfState *s)
{
    u32 n, li = 0;
    const u8 *e = sf_seq(d, s->kind, &n);
    for (u32 i = 0; i < n && li < SF_LOOPS; i++, e += 12) {
        if (be_f32(e + 8) == 0.0F) continue;
        if (s->loop_on & (1u << li)) stage_sfx_stop(w, be_u32(e));
        li++;
    }
    s->loop_on = 0;
}

// ref: stLoaderStageStarFox::shuffuleTable (0x8094ae9c): 32 swaps of random places; a new round never starts with the background it
// ended on (the first two are swapped then)
static void sf_shuffle(World *w, SfState *s)
{
    u8 last = s->order[SF_KINDS - 1];
    for (int i = 0; i < 32; i++) {
        u32 a = rng_cosmetic(w, SF_KINDS), b = rng_cosmetic(w, SF_KINDS);
        u8 t = s->order[a];
        s->order[a] = s->order[b], s->order[b] = t;
    }
    if (s->order[0] == last) {
        u8 t = s->order[0];
        s->order[0] = s->order[1], s->order[1] = t;
    }
    s->at = 0;
}

// A background's grounds come (m58:910 phase 0 and m58:750): its time, the ship's motion, the events
static void sf_bg_start(World *w, SfState *s, u32 kind)
{
    s->kind = (u8)kind;
    s->bg_on = 1;
    s->bg_f = 0.0F;
    s->rem = kSf[kind].tmin + (kSf[kind].tmax - kSf[kind].tmin) * sf_randf(w);
    s->ready = 0;
    s->ship = kSf[kind].ship;
    s->ship_f = 0.0F;
    s->seq_last = -1.0F;
}

// ref: stStarfox vf204 (m58:15a0) -> m58:910: the phases; then, while the background's events run, its sequence and (deep space) the
// Great Fox's sound; then the timers. The grounds' clips advance after the stage's frame.
static void sf_step(World *w, const u8 *d)
{
    BrawlGimmickState *g = gst(w);
    SfState *s = &g->u.sf;
    if (!g->started) {   // (the game's first frames ran before the match's tick 0: the probe's +644 had run 4 frames by then)
        memset(s, 0, sizeof *s);
        for (u8 k = 0; k < SF_KINDS; k++) s->order[k] = k;   // the file table's order, shuffled by scMelee::start (shuffuleTable(4))
        sf_shuffle(w, s);   // (the probe's boots all drew 0, 3, 1, 2: the asteroid field first)
        sf_bg_start(w, s, s->order[0]);
        s->ph = 2;
        s->scn = 12;
        s->bg_f = s->ship_f = s->scn_f = 4.0F;
        s->rem -= 4.0F;
        stage_sfx(w, 0x1c0a);   // the stage's ambient (snd3DGenerator at the origin, m58:290)
        return;
    }
    switch (s->ph) {
    case 0:   // the next background: there once its file has loaded
        s->load -= 1.0F;
        if (s->load <= 0.0F) {
            sf_bg_start(w, s, s->order[s->at]);
            s->scn = (u8)(3 * s->kind + 2), s->scn_f = 0.0F;   // (a warp was made: the way out)
            s->warp = 3, s->warp_f = 0.0F;
            stage_sfx(w, 0x1c09);
            s->ph = 1;
        }
        break;
    case 1:
        if (s->warp_f >= SF_WARP_LEN) {
            s->warp = 0;
            s->scn = 12, s->scn_f = 0.0F;
            s->ph = 2;
        }
        break;
    case 2:
        if (s->ready) {   // the warp in: the tunnel, its scene and sound, the ship's Warp motion (its wind isn't simulated)
            s->from = s->kind;
            s->flags |= 0x80;
            s->scn = (u8)(3 * s->from), s->scn_f = 0.0F;
            stage_sfx(w, 0x1c08);
            s->ship = 3, s->ship_f = 0.0F;
            if (s->gfox) stage_sfx_stop(w, 0x1c19), s->gfox = 0;
            s->warp = 1, s->warp_f = 0.0F;
            s->ph = 3;
        }
        break;
    case 3:
        if (s->warp_f >= SF_WARP_LEN) {
            s->warp = 2, s->warp_f = 0.0F;
            s->scn = (u8)(3 * s->from + 1), s->scn_f = 0.0F;
            s->ph = 4;
        }
        break;
    case 4:   // the background's events end, its grounds go
        sf_seq_stop(w, d, s);
        s->bg_on = 0;
        s->ph = 5;
        break;
    case 5:   // the next one asked for (+0x410): the loader takes the next of its order, a new round shuffled
        s->flags ^= 0x40;
        if (++s->at >= SF_KINDS) sf_shuffle(w, s);
        s->load = kSf[s->order[s->at]].load;
        s->ph = 0;
        break;
    }
    if (s->bg_on) {
        f32 f = sf_mod(s->bg_f, kSf[s->kind].len[0]);
        if ((s->flags & 0x40) || s->kind != 3) sf_seq_play(w, d, s, f);
        if (s->kind == 3 && s->ph <= 2 && !s->gfox) stage_sfx(w, 0x1c19), s->gfox = 1;   // m58:102c: the Great Fox's engines (at its node in the game)
    }
    s->rem -= 1.0F;
    if (s->rem < 0.0F && s->ph == 2) s->ready = 1;
    s->bg_f += 1.0F, s->warp_f += 1.0F, s->ship_f += 1.0F, s->scn_f += 1.0F;
}

bool brawl_gimmick_pose_starfox(const World *w, BrawlGrPose *out)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_STARFOX) return false;
    const SfState *s = &gst_c(w)->u.sf;
    bool started = gst_c(w)->started;
    for (u32 k = 0; k < SF_KINDS; k++)
        for (u32 i = 0; i < kSf[k].nmodel && out->n < BRAWL_GR_POSE_MODELS; i++) {
            BrawlGrPoseModel *pm = &out->m[out->n++];
            memset(pm, 0, sizeof *pm);
            snprintf(pm->model, sizeof pm->model, "%s", kSf[k].model[i]);
            snprintf(pm->clip, sizeof pm->clip, "%s", kSf[k].model[i]);
            pm->clip_frame = sf_mod(s->bg_f, kSf[k].len[i]);
            pm->mat_frame_set = true;
            pm->mat_frame = pm->clip_frame;
            pm->hidden = started ? !(s->bg_on && s->kind == k) : k != 0;
        }
    for (u32 i = 0; i < 3 && out->n < BRAWL_GR_POSE_MODELS; i++) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        snprintf(pm->model, sizeof pm->model, "StgStarfox00Warp%02u", i + 1);
        snprintf(pm->clip, sizeof pm->clip, "%s", pm->model);
        pm->clip_frame = s->warp == 2 ? sf_mod(s->warp_f, SF_WARP_LEN) : s->warp_f < SF_WARP_LEN ? s->warp_f : SF_WARP_LEN;
        pm->mat_frame_set = true;
        pm->mat_frame = pm->clip_frame;
        pm->hidden = !started || s->warp != i + 1;
    }
    if (out->n < BRAWL_GR_POSE_MODELS) {
        BrawlGrPoseModel *pm = &out->m[out->n++];
        memset(pm, 0, sizeof *pm);
        u32 sh = started && s->ship < 4 ? s->ship : 0;
        snprintf(pm->model, sizeof pm->model, "StgStarfox00ZGdiff");
        snprintf(pm->clip, sizeof pm->clip, "%s", kSfShip[sh]);
        pm->clip_frame = sf_mod(started ? s->ship_f : 0.0F, kSfShipLen[sh]);
        pm->mat_frame_set = true;
        pm->mat_frame = pm->clip_frame;
    }
    if (started && s->scn < 12) snprintf(out->scene, sizeof out->scene, "StgStarfox00WarpScene%c%02u", kSf[s->scn / 3].warp, s->scn % 3 + 1);
    else snprintf(out->scene, sizeof out->scene, "%s", kSf[started ? s->kind : 0].scene);
    out->scene_frame = started ? s->scn_f : 0.0F;
    return true;
}

// --- the entry points ------------------------------------------------------------------------------------------------------

// The height of a line's rest geometry at x (the nearest vertex's past its ends)
static f32 mn_line_y(const Stage *st, s32 line, f32 x)
{
    f32 best = 0.0F, bd = 1e30F;
    for (s32 i = 0; i + 1 < st->lines[line].nverts; i++) {
        Vec2 a = stage_line_vert(st, line, i), b = stage_line_vert(st, line, i + 1);
        f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
        if (x >= lo && x <= hi && hi > lo) return a.y + (b.y - a.y) * ((x - a.x) / (b.x - a.x));
        f32 da = (a.x - x) * (a.x - x), db = (b.x - x) * (b.x - x);
        if (da < bd) bd = da, best = a.y;
        if (db < bd) bd = db, best = b.y;
    }
    return best;
}

bool brawl_line_speed(const World *w, s32 line, Vec2 p, Vec2 *out)
{
    const Stage *st = &world_assets(w)->stage;
    if (line < 0 || line >= st->nlines) return false;
    s32 obj = st->lines[line].object;
    *out = obj >= 0 && obj < w->stage.nobjects ? w->stage.obj[obj].vel : (Vec2){ 0.0F, 0.0F };
    const u8 *d = desc(w);
    if (d && wu(d, 0) == BRAWL_GIMMICK_MANSION) {
        // a room's floor grows from the ground on the rebuild: a point on it rises by its height times the growth of this frame
        const MnState *m = &gst_c(w)->u.mn;
        for (u32 k = 0; k < MN_ROOMS; k++)
            if (mn_obj(d, k) == obj) *out = (Vec2){ 0.0F, mn_line_y(st, line, p.x) * (m->sy - m->sy_prev) };
        return true;
    }
    if (!d || wu(d, 0) != BRAWL_GIMMICK_PLANKTON) return true;
    for (u32 k = 0; k < PL_LEAVES; k++) {
        const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
        if ((s32)wu(lf, 0) != obj) continue;
        // the point's own move under this frame's turn about the stem (the game carries what stands on a leaf round with it)
        const PlLeaf *l = &gst_c(w)->u.pl[k];
        f32 s, c, px = wf(lf, 2), py = wf(lf, 3);
        brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(l->placed - l->placed_prev), &s, &c);
        f32 rx = p.x - px, ry = p.y - py;
        *out = (Vec2){ c * rx - s * ry - rx, s * rx + c * ry - ry };
        break;
    }
    return true;
}

void brawl_gimmick_step(World *w)
{
    const u8 *d = desc(w);
    if (!d) return;
    BrawlGimmickState *g = gst(w);
    u32 kind = wu(d, 0);
    if (!g->started) g->kind = (u8)kind;
    switch (kind) {
    case BRAWL_GIMMICK_GREENHILL: gh_step(w, d); break;
    case BRAWL_GIMMICK_PLANKTON: pl_step(w, d); break;
    case BRAWL_GIMMICK_MANSION: mn_step(w, d); break;
    case BRAWL_GIMMICK_STARFOX: sf_step(w, d); break;
    case BRAWL_GIMMICK_NORFAIR:
        for (u32 i = 0; i < wu(d, 1); i++) gh_set_collision(w, (s32)wu(d, 2 + i), false);
        break;
    default: break;
    }
    g->started = 1;
}

void brawl_gimmick_hits(World *w, Entity *e)
{
    const u8 *d = desc(w);
    if (!d || e->game != SM_GAME_BRAWL || !gst(w)->started) return;
    if (wu(d, 0) == BRAWL_GIMMICK_PLANKTON) pl_landings(w, d, e);
    part_records(w, e);
    bool pushed = false;
    switch (wu(d, 0)) {
    case BRAWL_GIMMICK_GREENHILL:
        gh_hits(w, e, d, &pushed);
        gh_marker_hits(w, e, d, &pushed);
        break;
    case BRAWL_GIMMICK_PLANKTON: pl_hits(w, e, d, &pushed); break;
    case BRAWL_GIMMICK_MANSION: mn_hits(w, e, d, &pushed); break;
    default: break;
    }
}

void brawl_gimmick_attack(World *w, Entity *e)
{
    const u8 *d = desc(w);
    if (!d || e->game != SM_GAME_BRAWL || !gst(w)->started) return;
    if (wu(d, 0) == BRAWL_GIMMICK_GREENHILL) gh_marker_attack(w, e, d);
}

u32 brawl_gimmick_present(const World *w, BrawlGimmickModel *out, u32 cap)
{
    const u8 *d = desc(w);
    if (!d) return 0;
    const BrawlGimmickState *g = gst_c(w);
    u32 n = 0;
    switch (wu(d, 0)) {
    case BRAWL_GIMMICK_GREENHILL: {
        static const char *const kModel[GH_PIECES] = { "StgGreenhillBrk_gake01", "StgGreenhillBrk_gake02", "StgGreenhillBrk_gake03" };
        static const char *const kClip[GH_PIECES] = { "StgGreenhillBrk_gake01__Break", "StgGreenhillBrk_gake02__Break", "StgGreenhillBrk_gake03__Break" };
        for (u32 k = 0; k < GH_PIECES && n < cap; k++) {
            const GhPiece *p = &g->u.gh[k];
            BrawlGimmickModel *m = &out[n++];
            memset(m, 0, sizeof *m);
            m->model = kModel[k];
            m->have_frame = true;
            m->clip = g->started && p->anim >= 0.0F ? kClip[k] : NULL;   // NULL: at rest; the __Break clip from the crumble until it is back (its own end held)
            m->frame = p->anim >= 0.0F ? p->anim : 0.0F;
            m->hide = p->st == 4 && !p->blink_on;
        }
        // the post's ball: blue, red while it spins (grGreenhillCheck vf1dc, m72:3158: TEV colour 0 of "markerBall"); its place and clip
        // and the runners are the stage's pose (brawl_gimmick_pose_greenhill). While a colour clip plays (__Appear, __Disappear, __Fall:
        // CLR0 on markerBall's TEV colour 0, grey 80,80,80 turning blue as it stands) the clip's colour is the ball's.
        if (n < cap && g->mk.clip > GH_MK_FALL) {
            static const u8 kBall[2][4] = { { 0, 80, 128, 255 }, { 128, 0, 0, 255 } };
            BrawlGimmickModel *m = &out[n++];
            memset(m, 0, sizeof *m);
            m->model = "StgGreenhillMarker";
            m->tint = true;
            memcpy(m->tev[0], kBall[g->mk.red ? 1 : 0], 4);
            memcpy(m->tev[1], kBall[g->mk.red ? 1 : 0], 4);
        }
        break;
    }
    case BRAWL_GIMMICK_PLANKTON:
        for (u32 k = 0; k < PL_LEAVES && n < cap; k++) {
            static const char *const kLeaf[PL_LEAVES] = { "gr2_StgPlanktonAshibaA", "gr2_StgPlanktonAshibaB", "gr2_StgPlanktonAshibaC", "gr2_StgPlanktonAshibaD",
                                                          "gr2_StgPlanktonAshibaE", "gr2_StgPlanktonAshibaF", "gr2_StgPlanktonAshibaG", "gr2_StgPlanktonAshibaH",
                                                          "gr2_StgPlanktonAshibaI", "gr2_StgPlanktonAshibaJ", "gr2_StgPlanktonAshibaLeft" };
            const u8 *lf = d + 4 * (PLW_LEAF0 + PLW_LEAF_WORDS * k);
            BrawlGimmickModel *m = &out[n++];
            memset(m, 0, sizeof *m);
            m->model = kLeaf[k];
            m->have_rot = true;
            f32 a = g->u.pl[k].angle;
            m->rot_deg = wu(lf, 1) || k == PL_LEFT ? a : -a;
            m->px = wf(lf, 2), m->py = wf(lf, 3);
            // the leaf's colour by the hits it shows (TEV colours 0 / 1 of its "leafA" material)
            u32 sh = g->u.pl[k].shown < 15 ? g->u.pl[k].shown : 14;
            m->tint = true;
            for (u32 r = 0; r < 2; r++) {
                u32 word = wu(d, PLW_TAB + 1 + 2 * sh + r);
                for (u32 c = 0; c < 4; c++) m->tev[r][c] = (u8)(word >> (24 - 8 * c));
            }
            // ref: grPlanktonAshiba +0x1d4 (m74:4734): a creature's touch flashes its "leafB" white, back over 10 frames along a quarter sine
            // (TEV colour 1 (255 - 83 f, 255 - 83 f, 255 - 43 f), colour 2 255 - 255 f, f = sin(90 (1 - t / 10)) degrees)
            f32 t = g->u.pl[k].t170;
            if (t > 0.0F) {
                f32 f = brawl_sin_fidx((f32)(s32)(16384.0F * (1.0F - t / 10.0F)) * 0.00390625F);
                f = f < 0.0F ? 0.0F : f > 1.0F ? 1.0F : f;
                u8 a = (u8)(s32)(255.0F - 83.0F * f), b = (u8)(s32)(255.0F - 43.0F * f), c2 = (u8)(s32)(255.0F - 255.0F * f);
                m->tint2 = true;
                m->tev2[0][0] = a, m->tev2[0][1] = a, m->tev2[0][2] = b, m->tev2[0][3] = 0;
                m->tev2[1][0] = c2, m->tev2[1][1] = c2, m->tev2[1][2] = c2, m->tev2[1][3] = 0;
            }
        }
        // (the creatures, the water rings and the flower are the stage's pose: brawl_gimmick_pose_plankton)
        break;
    case BRAWL_GIMMICK_NORFAIR: {
        // hazards off: the capsule (zone, door, shutter), the side lava walls and the wave are not drawn, and the lava floor
        // holds its rest pose (its CHR0 is the rise the module plays during an event, not a loop of the stage clock)
        static const char *const kHide[] = { "gr2_StgNorfairSafetyZone", "StgNorfairSafetydoor", "StgNorfairSafetyZoneshutter",
                                             "StgNorfairWall01", "StgNorfairWall02", "StgNorfairWave" };
        for (u32 k = 0; k < SM_ARRAY_COUNT(kHide) && n < cap; k++) {
            BrawlGimmickModel *m = &out[n++];
            memset(m, 0, sizeof *m);
            m->model = kHide[k];
            m->hide = true;
        }
        if (n < cap) {
            BrawlGimmickModel *m = &out[n++];
            memset(m, 0, sizeof *m);
            m->model = "StgNorfairMagma";
            m->have_frame = true;
        }
        break;
    }
    }
    return n;
}

void brawl_gimmick_trace(const World *w, FILE *out)
{
    const u8 *d = desc(w);
    if (!d) return;
    const BrawlGimmickState *g = gst_c(w);
    switch (wu(d, 0)) {
    case BRAWL_GIMMICK_GREENHILL:
        fputs(",\"stage\":{\"pieces\":[", out);
        for (u32 k = 0; k < GH_PIECES; k++) {
            const GhPiece *p = &g->u.gh[k];
            fprintf(out, "%s{\"st\":%u,\"hp\":%.9g,\"t154\":%.9g}", k ? "," : "", p->st, p->hp, p->t154);
        }
        fputs("]}", out);
        break;
    case BRAWL_GIMMICK_MANSION: {
        const MnState *m = &g->u.mn;
        fprintf(out, ",\"stage\":{\"sst\":%u,\"t\":%.9g,\"rooms\":[%u,%u,%u,%u],\"hp\":[%.9g,%.9g,%.9g,%.9g]}", m->sst, m->st_t, m->room[0], m->room[1],
                m->room[2], m->room[3], m->hp[0], m->hp[1], m->hp[2], m->hp[3]);
        break;
    }
    case BRAWL_GIMMICK_STARFOX:
        fprintf(out, ",\"stage\":{\"ph\":%u,\"kind\":%u,\"rem\":%.9g}", g->u.sf.ph, g->u.sf.kind, g->u.sf.rem);
        break;
    case BRAWL_GIMMICK_PLANKTON:
        fputs(",\"stage\":{\"leaves\":[", out);
        for (u32 k = 0; k < PL_LEAVES; k++) fprintf(out, "%s[%.9g,%.9g,%u]", k ? "," : "", g->u.pl[k].angle, g->u.pl[k].t16c, g->u.pl[k].dir);
        // the creatures in the air or the water (slot: x, y, vx, vy, its state byte), the scheduler's state and timers
        fprintf(out, "],\"sched\":[%u,%.9g,%.9g],\"hane\":[", g->pc.sst, g->pc.t1e4, g->pc.t1e8);
        for (u32 k = 0, any = 0; k < PL_HANE; k++) {
            const PlHane *h = &g->pc.h[k];
            if (h->st < 2) continue;
            fprintf(out, "%s[%u,%.9g,%.9g,%.9g,%.9g,%u]", any++ ? "," : "", k, h->x, h->y, h->vx, h->vy, h->slot);
        }
        fputs("]}", out);
        break;
    }
}

s32 brawl_gimmick_piece(const World *w, u32 k, f32 *hp)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_GREENHILL || k >= GH_PIECES) return -1;
    if (hp) *hp = gst_c(w)->u.gh[k].hp;
    return gst_c(w)->u.gh[k].st;
}

f32 brawl_gimmick_leaf(const World *w, u32 k)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_PLANKTON || k >= PL_LEAVES) return -999.0F;
    return gst_c(w)->u.pl[k].angle;
}

void brawl_gimmick_cut_life(World *w, u32 k, f32 frames)
{
    const u8 *d = desc(w);
    if (d && wu(d, 0) == BRAWL_GIMMICK_GREENHILL && k < GH_PIECES && gst(w)->u.gh[k].st == 1) gst(w)->u.gh[k].t154 = frames;
}

s32 brawl_gimmick_marker(const World *w, u32 *place)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_GREENHILL) return -1;
    if (place) *place = gst_c(w)->mk.pos[0];
    return gst_c(w)->mk.st;
}

Vec2 brawl_gimmick_marker_pos(const World *w)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_GREENHILL || gst_c(w)->mk.pos[0] >= 4) return (Vec2){ 0.0F, 0.0F };
    return gh_mark_pos(d, gst_c(w)->mk.pos[0]);
}

void brawl_gimmick_hit_marker(World *w)
{
    const u8 *d = desc(w);
    if (d && wu(d, 0) == BRAWL_GIMMICK_GREENHILL && gst(w)->mk.hit_on) gst(w)->mk.sh = 3, gst(w)->mk.hitter = -1;   // (nobody's hit)
}

s32 brawl_gimmick_runner(const World *w, u32 k)
{
    const u8 *d = desc(w);
    if (!d || wu(d, 0) != BRAWL_GIMMICK_GREENHILL || k >= GH_GUESTS) return -1;
    return gst_c(w)->gu.gst[k];
}
