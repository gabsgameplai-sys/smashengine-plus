// brawl_enemy.c — the Subspace Emissary's enemies: importer and simulation core; see brawl_enemy.h and research/brawl/subspace.md.
#include "brawl_enemy.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "brawl_adventure.h"
#include "brawl_arc.h"
#include "brawl_math.h"
#include "brawl_brres.h"
#include "brawl_anim.h"
#include "brawl_skel.h"
#include "sm_be.h"
#include "sm_hit.h"

static u32 data_u32(const u8 *f, u32 n, u32 off)   // a word of the archive's data (data starts at file offset 0x20)
{
    return 0x20u + off + 4 <= n ? be_u32(f + 0x20 + off) : 0;
}

static f32 scalar(u32 v) { return (f32)(s32)v / 60000.0F; }

// One subaction's main script: walk the events in order, summing the synchronous timers (00 01) into a frame, and keep each Offensive
// Collision (06 00 / 06 15 / 06 2C, and the enemies' own 06 19) with the frame it appears and the frame a later Delete Hitbox (06 03 id) or
// Terminate Collisions (06 04) ends it on. Loops are not followed; a subroutine of the same file (00 07) is, at the frame it is called on (the Roader's
// AttackMove puts its three blows up from one: PB-M-SSE-NEXT2). An If (00 0A) takes its true branch and skips the Else
// (00 0E) up to its End If (00 0F), except an If Comparison on IC-Basic 21007, which is evaluated: 21007 is the enemy's kind ([Enemy+0xac],
// emValueAccesser::getVariableIntCore m41:22118 case 7; the key of emInfo's per-kind lookups in Enemy's init m41:3e50), and the Primid's blows sit in
// "if kind == 31" (the Big Primid's three 8% hitboxes) with the plain Primid's two 4% ones in the else (claim brawl.enemy.hitbox-branch).
// ref: brawl_hit.c set_hitbox (06 00 arguments), brawl_script.c (00 01 synchronous timer, 00 0A..0F flow);
// the lifted soCollisionAttackModuleImpl::notifyEventAnimCmd (m41 / sora_melee: types 0 / 21 / 25 / 26 share one hitbox set; 25 is the ramping form)
typedef struct ScanState { f32 frame; s16 open[BEN_MAX_HB]; u32 nopen; } ScanState;
static void scan_events(const u8 *f, u32 n, u32 script, BrawlEnemySub *s, s32 kind, ScanState *ss, u32 calls);
static void scan_script(const u8 *f, u32 n, u32 script, BrawlEnemySub *s, s32 kind)
{
    ScanState ss;
    memset(&ss, 0, sizeof ss);
    scan_events(f, n, script, s, kind, &ss, 0);
}

static void scan_events(const u8 *f, u32 n, u32 script, BrawlEnemySub *s, s32 kind, ScanState *ss, u32 calls)
{
    f32 frame = ss->frame;
    s16 *open = ss->open;
    u32 nopen = ss->nopen;
    u8 branch[16];   // per open If: 1 while its true branch runs
    u32 depth = 0;
    for (u32 ev = 0; ev < 400; ev++) {
        u32 at = 0x20u + script + 8 * ev;
        if (at + 8 > n) break;
        u8 mod = f[at], code = f[at + 1], argc = f[at + 2];
        if (!mod && !code && !be_u32(f + at + 4)) break;
        if (mod == 0x00 && code == 0x08 && calls) break;   // (a subroutine's Return)
        u32 ap = 0x20u + be_u32(f + at + 4);
        if (argc && ap + 8u * argc > n) continue;
        u32 pr[100] = { 0 };
        for (u32 k = 0; k < argc && k < 48; k++) pr[2 * k] = be_u32(f + ap + 8 * k), pr[2 * k + 1] = be_u32(f + ap + 8 * k + 4);
        if (mod == 0x00 && code == 0x0A && depth < 16) {
            u8 take = 1;
            if (argc >= 4 && pr[1] == 7 && pr[2] == 5 && pr[3] == 21007 && pr[6] == 1) {   // (requirement 7, IC-Basic 21007, method, a scalar)
                f32 l = (f32)kind, r = scalar(pr[7]);
                u32 m = pr[5];
                take = m == 0 ? l < r : m == 1 ? l <= r : m == 2 ? l == r : m == 3 ? l != r : m == 4 ? l >= r : l > r;
            }
            branch[depth++] = take;
            continue;
        }
        if (mod == 0x00 && code == 0x0E && depth) { branch[depth - 1] = !branch[depth - 1]; continue; }   // Else (an And, 00 0B, is not evaluated: it leaves the branch as it is)
        if (mod == 0x00 && code == 0x0F && depth) { depth--; continue; }
        bool live = true;
        for (u32 d = 0; d < depth; d++) live = live && branch[d];
        if (!live) continue;
        if (mod == 0x00 && code == 0x02 && argc >= 1) frame = pr[0] == 1 ? scalar(pr[1]) : (f32)(s32)pr[1];   // asynchronous timer: wait until frame n
        if (mod == 0x00 && code == 0x01 && argc >= 1) frame += pr[0] == 1 ? scalar(pr[1]) : (f32)(s32)pr[1];
        // a subroutine (00 07) at a data offset of this file: its events at the frame it is called on
        if (mod == 0x00 && code == 0x07 && argc >= 1 && pr[0] == 2 && pr[1] && pr[1] < n && calls < 4) {
            ss->frame = frame, ss->nopen = nopen;
            scan_events(f, n, pr[1], s, kind, ss, calls + 1);
            frame = ss->frame, nopen = ss->nopen;
        }
        // 65 0E (the enemy asks for a weapon: argument 0 is IC-Basic 44028 + k, its descriptor): its frame and descriptor (claim brawl.enemy.weapon-spawn)
        if (mod == 0x65 && code == 0x0E && argc >= 1 && pr[0] == 5 && (pr[1] & 0xFFFFFF) >= 44000 && (pr[1] & 0xFFFFFF) < 44000 + BEN_SW_TABLES && s->nw < 4) {
            s->wdesc[s->nw] = (u8)((pr[1] & 0xFFFFFF) - 44000);   // (the table: brawl_enemy_load maps it to its weapon slot)
            s->wfr[s->nw] = (s16)frame;
            s->nw++;
        }
        if (mod == 0x06 && code == 0x03 && argc >= 1)   // Delete Hitbox (id)
            for (u32 k = 0; k < nopen; k++)
                if (s->hb[open[k]].id == (s32)pr[1] && !s->hb[open[k]].end) s->hb[open[k]].end = (s16)frame;
        if (mod == 0x06 && code == 0x04) {   // Terminate Collisions
            for (u32 k = 0; k < nopen; k++)
                if (!s->hb[open[k]].end) s->hb[open[k]].end = (s16)frame;
            nopen = 0;
        }
        // 06 19, the enemies' own hitbox event (47 arguments). Value arguments (claim brawl.enemy.hitbox-event: the probe's enemy attack parts in level 030001 against the
        // scripts): 0 id, 2 bone, 3 damage and 4 its rate per D, 5 angle, 6 knockback growth and 7 its rate, 8 set knockback and 9 its rate, 10 base knockback and
        // 11 its rate (each int + rate x the level's D, truncated: brawl_enemy_hb_power), 12 the size, 14 / 15 / 16 the offset's x / y / z (scalars)
        // (a subroutine's box with no damage at any D -- the Roader's body box id 1 in every subaction, the Giant Goomba's and the Big Primid's -- is not taken: what
        // such a box does is not read; divergence brawl.enemy.zero-blows)
        bool zero = calls && argc >= 17 && (s32)pr[7] == 0 && scalar(pr[9]) == 0.0F;
        if (mod == 0x06 && code == 0x19 && argc >= 17 && s->nhb < BEN_MAX_HB && !zero) {
            BrawlEnemyHb *h = &s->hb[s->nhb];
            if (nopen < BEN_MAX_HB) open[nopen++] = (s16)s->nhb;
            s->nhb++;
            h->frame = (s16)frame;
            h->id = (s32)pr[1];
            h->group = (u8)(pr[3] & 7u);
            h->hl_mul = argc > 19 ? scalar(pr[39]) : 1.0F;
            h->rehit = argc > 36 && pr[72] != 5 && (s32)pr[73] > 0 && (s32)pr[73] < 256 ? (u8)pr[73] : 0;
            h->bone = (s16)pr[5];
            h->damage = (f32)(s32)pr[7];
            h->per_d[0] = scalar(pr[9]);
            h->angle = (s16)(s32)pr[11];
            h->kbg = (f32)(s32)pr[13];
            h->per_d[1] = scalar(pr[15]);
            h->wkb = (f32)(s32)pr[17];
            h->per_d[3] = scalar(pr[19]);
            h->bkb = (f32)(s32)pr[21];
            h->per_d[2] = scalar(pr[23]);
            h->radius = scalar(pr[25]);
            // value argument 23: the shield damage (the attacks' shield damage on SSBWiki's Tabuu table: ArmBlade 10 / 5, Boomerang 10, Cannon 30, Off Waves 20,
            // Rush 20; claim brawl.enemy.hitbox-shield)
            h->shield = argc > 23 ? (pr[46] == 1 ? scalar(pr[47]) : (f32)(s32)pr[47]) : 0.0F;
            h->off[0] = scalar(pr[29]), h->off[1] = scalar(pr[31]), h->off[2] = scalar(pr[33]);
            // the hit sound: value arguments 24 (its level 0..3) and 25 (its kind, 06 00's sound types: 1 punch, 2 kick, 3 cut, 8 fire), as 06 00's flag bits (level
            // 6-7, type 9-13); read off the blows (Punch 0 / 1, Kick 1 / 1, HardPunch 2 / 2, the boomerang 1 / 3, the flame 2 / 8): claim brawl.enemy.hit-sound
            u32 lv = argc > 25 ? pr[49] : 0, ty = argc > 25 ? pr[51] : 1;
            h->flags = 0x30000 | ((lv & 3u) << 6) | ((ty & 31u) << 9);
            // a line (the hit part from the bone to the offset's end): value argument 45 (an int) not 0. The game's recording of Tabuu holds the probe's pos_prev at the bone, pos at
            // the offset's end, for every hitbox that has it and none other: the Cannon's two (470 apart), TeleportAttack's ids 0 / 2 (10), GigantAttack's (105..125),
            // the Off Waves' (0); TeleportAttack's ids 1 / 3 (argument 45 clear) move apart as any blow (claim brawl.tabuu.lines, R10-TABUU-ATK). Bit 2: value argument 43
            // too (the Gigant beams only), the lines that hit once (claim brawl.tabuu.giant-beams)
            bool a45 = argc > 45 && (pr[90] == 0 || pr[90] == 3) && pr[91] != 0, a43 = argc > 43 && pr[86] == 3 && pr[87] != 0;
            // Bit 4: value argument 42 (a bool) set, the blow stops its attacker for no hitlag. The game's recording (rec2) holds Tabuu's motion frame for the hitlag
            // at every landed blow (SparkBit 20 frames, ArmBlade 16, the Cannon 7 and 29, TeleportAttack 5 a hit) but never at an Off Waves pulse (92% on Sonic, three
            // fights): of his blows only the Off Waves' and the Gigant beams' first set have it (claim brawl.tabuu.no-hitlag, inferred)
            bool a42 = argc > 42 && pr[84] == 3 && pr[85] != 0;
            h->line = (u8)((a45 || a43 ? 1u : 0u) | (a43 ? 2u : 0u) | (a42 ? 4u : 0u));
        }
        if (mod == 0x06 && (code == 0x00 || code == 0x15 || code == 0x2C) && argc >= 13 && s->nhb < BEN_MAX_HB) {
            BrawlEnemyHb *h = &s->hb[s->nhb];
            if (nopen < BEN_MAX_HB) open[nopen++] = (s16)s->nhb;
            s->nhb++;
            u32 v0 = pr[1];
            h->frame = (s16)frame;
            h->id = (s32)(v0 & 0xFF);
            h->bone = (s16)(v0 >> 16);
            h->damage = pr[2] == 5 ? 0.0F : (f32)(s32)pr[3];   // (a variable damage: not resolved here)
            h->angle = (s16)(s32)pr[5];
            h->wkb = (f32)(s16)(pr[7] >> 16);
            h->kbg = (f32)(s16)(pr[7] & 0xFFFF);
            h->bkb = (f32)(s16)(pr[9] & 0xFFFF);
            h->radius = scalar(pr[11]);
            h->off[0] = scalar(pr[13]), h->off[1] = scalar(pr[15]), h->off[2] = scalar(pr[17]);
            h->flags = pr[25];
        }
    }
    ss->frame = frame, ss->nopen = nopen;
}

// A program blow's place in the model's space: PRX's place `at` plus its axes `ax` (rows) times the turn Rx(prog[0]) Rz(prog[1]) of `v`, the place in its frame (as
// the skeleton poses PRXBit?N / PRZBit?N with those turns: brawl_mtx_srt).
bool brawl_enemy_prog_turns(const BrawlEnemy *e, const BrawlEnemyData *d, f32 out[2])
{
    if (!d || !d->nprog || e->status != BEN_TABUU_SPARKBIT) return false;
    out[0] = e->la_f[5] * 0.017453292F, out[1] = e->la_f[7] * 0.017453292F;
    return true;
}

Vec3 brawl_enemy_prog_place(const f32 turns[2], const f32 ax[9], const f32 v[3], const f32 at[3])
{
    const f32 rx[3] = { turns[0], 0.0F, 0.0F }, rz[3] = { 0.0F, 0.0F, turns[1] };
    Mat43 mx, mz;
    brawl_mtx_srt(&mx, v3(1.0F, 1.0F, 1.0F), rx, v3(0.0F, 0.0F, 0.0F));
    brawl_mtx_srt(&mz, v3(1.0F, 1.0F, 1.0F), rz, v3(0.0F, 0.0F, 0.0F));
    Vec3 u = mat43_apply(&mx, mat43_apply(&mz, v3(v[0], v[1], v[2])));
    return v3(at[0] + ax[0] * u.x + ax[3] * u.y + ax[6] * u.z, at[1] + ax[1] * u.x + ax[4] * u.y + ax[7] * u.z, at[2] + ax[2] * u.x + ax[5] * u.y + ax[8] * u.z);
}

// The program-node set (BrawlEnemyData.prog_node) whose PRX node is an ancestor of `bone`, -1 none.
static s32 prog_set_of(const Skeleton *sk, const BrawlEnemyData *d, s32 bone)
{
    for (u32 j = 0; d && j < d->nprog; j++)
        for (s32 b = bone, guard = 0; b >= 0 && b < (s32)sk->njoints && guard < SM_MAX_BONES; b = sk->parent[b], guard++)
            if (b == d->prog_node[j][0]) return (s32)j;
    return -1;
}

// A hit part's centre: the bone's origin plus the offset along the bone's own axes, each axis unscaled (the game's: claim brawl.hit.offset-unscaled).
// ref: brawl_hit.c hitbox_centre
static Vec3 blow_centre(const Mat43 *b, const f32 off[3])
{
    Vec3 p = v3(b->m[3][0], b->m[3][1], b->m[3][2]);
    for (int i = 0; i < 3; i++) {
        f32 l2 = b->m[i][0] * b->m[i][0] + b->m[i][1] * b->m[i][1] + b->m[i][2] * b->m[i][2];
        if (!(l2 > 0.0F) || off[i] == 0.0F) continue;
        f32 k = off[i] / sm_sqrtf(l2);
        p.x += b->m[i][0] * k, p.y += b->m[i][1] * k, p.z += b->m[i][2] * k;
    }
    return p;
}

// The blows of one subaction placed by the motion: for each frame a hitbox is up (from its first, at most BEN_TRACK, to its end or 4 frames after it), the bone
// posed at that frame of the CHR0 and the centre taken in the model's space at the model's scale (brawl_enemy_model_scale). Rest root, no TransN move (the walk and the blows stay on the spot).
static void pose_blows(const Skeleton *sk, const BrawlSkeleton *bsk, const BrawlBres *anim, const u8 *chr, u32 csz, BrawlEnemySub *s, const BrawlEnemyWpn *wpn, f32 scale,
                       const BrawlEnemyData *pd, BrawlEnemyHurtOut *lo)
{
    const Clip *cl = brawl_clip_load(anim, chr, csz, bsk, NULL);
    if (!cl) return;
    Mat43 m[SM_MAX_BONES];
    if ((s->flags & 4) && s->nframes > 1 && bsk->trans_n >= 0) {   // the motion moves the character: TransN's travel along z
        u32 n0 = brawl_skel_pose_clip(sk, cl, 0.0F, (s16)bsk->trans_n, false, NULL, m);
        f32 z0 = (u32)bsk->trans_n < n0 ? m[bsk->trans_n].m[3][2] : 0.0F, x0 = (u32)bsk->trans_n < n0 ? m[bsk->trans_n].m[3][0] : 0.0F;
        u32 n1 = brawl_skel_pose_clip(sk, cl, (f32)(s->nframes - 1), (s16)bsk->trans_n, false, NULL, m);
        f32 z1 = (u32)bsk->trans_n < n1 ? m[bsk->trans_n].m[3][2] : z0, x1 = (u32)bsk->trans_n < n1 ? m[bsk->trans_n].m[3][0] : x0;
        // (the Primids' models face +z and walk along it; the Goomba's and others', modelled side-on, along x: the longer travel is the stride; claim brawl.enemy.stride-axis)
        // (at the model's scale, as the root's scale carries TransN: Tabuu's 1.2, his GigantMove's 113 units go 135.6 in the game's trace; claim brawl.tabuu.giant-move)
        f32 dz = (z1 - z0) * scale, dx = (x1 - x0) * scale;
        bool alx = (dx < 0.0F ? -dx : dx) > (dz < 0.0F ? -dz : dz);
        // forward positive: a side-on model's x travel is its stride whichever way it points; a z travel keeps its sign (the model faces +z: Tabuu's GigantAttack,
        // -112 along z, backs away 133 units in the game's trace)
        const f32 sg = alx && dx < 0.0F ? -1.0F : 1.0F;
        s->move_z = (alx ? sg * dx : dz) / (f32)(s->nframes - 1);
        // the travel at each frame, forward positive, for the step to follow (claim brawl.enemy.transn-curve)
        if (lo) {   // (a kind with a long-track block: the whole path, forward along the stride and up, at the model's scale; claim brawl.tabuu.transn-path)
            f32 (*nl)[3] = realloc(lo->ltrk, (lo->nltrk + (u32)s->nframes) * sizeof *nl);
            if (nl) {
                lo->ltrk = nl;
                f32 a0 = alx ? x0 : z0, y0 = 0.0F;
                for (u32 f = 0; f < (u32)s->nframes; f++) {
                    u32 nf = brawl_skel_pose_clip(sk, cl, (f32)f, (s16)bsk->trans_n, false, NULL, m);
                    f32 av = (u32)bsk->trans_n < nf ? (alx ? m[bsk->trans_n].m[3][0] : m[bsk->trans_n].m[3][2]) : a0;
                    f32 yv = (u32)bsk->trans_n < nf ? m[bsk->trans_n].m[3][1] : 0.0F;
                    if (f == 0) y0 = yv;
                    nl[lo->nltrk + f][0] = (av - a0) * sg * scale, nl[lo->nltrk + f][1] = (yv - y0) * scale, nl[lo->nltrk + f][2] = 0.0F;
                }
                s->ltn = lo->nltrk, s->nltn = (u16)s->nframes;
                lo->nltrk += (u32)s->nframes;
            }
        }
        if (s->nframes <= BEN_TN && s->move_z != 0.0F) {
            f32 ks = sg * scale, a0 = alx ? x0 : z0;
            for (u32 f = 0; f < (u32)s->nframes; f++) {
                u32 nf = brawl_skel_pose_clip(sk, cl, (f32)f, (s16)bsk->trans_n, false, NULL, m);
                f32 av = (u32)bsk->trans_n < nf ? (alx ? m[bsk->trans_n].m[3][0] : m[bsk->trans_n].m[3][2]) : a0;
                s->tn[f] = (av - a0) * ks;
            }
            s->ntn = (u16)s->nframes;
        }
    }
    for (u32 i = 0; i < s->nhb; i++) {
        BrawlEnemyHb *h = &s->hb[i];
        s32 until = h->end > h->frame ? h->end : h->frame + 4;
        s32 full = until > s->nframes ? s->nframes : until;   // (a blow ended by the subaction's end: to its last frame)
        if (h->end <= h->frame && s->nframes > h->frame + 4) full = s->nframes;
        if (until - h->frame > BEN_TRACK) until = h->frame + BEN_TRACK;
        // (a kind with a long-track block, Tabuu: the whole of a blow up longer than BEN_TRACK frames, and every line's (its places, then its bone's))
        f32 (*lt)[3] = NULL;
        const u32 nfull = full > h->frame ? (u32)(full - h->frame) : 0u;
        const bool two = h->line || prog_set_of(sk, pd, h->bone) >= 0;   // (a line's bone, a program blow's anchor: a second run of places)
        if (lo && nfull && (nfull > BEN_TRACK || h->line)) {
            f32 (*nl)[3] = realloc(lo->ltrk, (lo->nltrk + (two ? 2u : 1u) * nfull) * sizeof *nl);
            if (nl) lo->ltrk = nl, lt = &nl[lo->nltrk], h->ltrk = lo->nltrk, h->nltrk = 0;
        }
        // (a moving motion's TransN stays at rest: its travel is the character's, the step's (or its whole path's, claim brawl.tabuu.transn-path). Tabuu's
        // GigantAttack holds TransN at (-412, -312) from frame 0, and his beams' bones then lie where the game's trace has them only with it at rest: bone 97 at
        // (-119.5, 120.3), the game's (-119.47, 120.27); claim brawl.tabuu.giant-beams)
        const bool rest = (s->flags & 4) != 0;
        // (a bone under a program node, Tabuu's SparkBit bits: posed with its MTBit translation doubled and the program turns at 0, then kept in the program
        // nodes' parent's frame, which the step turns by the attack's draw; claim brawl.tabuu.sparkbit-orbit)
        s32 pg = prog_set_of(sk, pd, h->bone);
        BrawlNodeSet ps = { pg >= 0 ? pd->prog_node[pg][2] : -1, BRAWL_NODESET_TMUL, { BEN_PROG_TMUL, 0.0F, 0.0F } };
        const s16 prx = pg >= 0 ? pd->prog_node[pg][0] : -1;
        if (!lt) pg = -1;   // (only a long blow carries its frame's places)
        for (s32 f = h->frame; f < (lt ? full : until); f++) {
            u32 n = brawl_skel_pose_clip_set(sk, cl, (f32)f, (s16)bsk->trans_n, rest, &ps, pg >= 0 ? 1u : 0u, NULL, m);
            if (h->bone < 0 || (u32)h->bone >= n) break;
            Vec3 p = blow_centre(&m[h->bone], h->off);
            // the model's scale moves the bone, not the offset (claim brawl.hit.offset-unscaled; brawl.enemy.model-scale)
            p.x += (scale - 1.0F) * m[h->bone].m[3][0], p.y += (scale - 1.0F) * m[h->bone].m[3][1], p.z += (scale - 1.0F) * m[h->bone].m[3][2];
            if (pg >= 0 && (u32)prx < n) {   // the place in PRX's frame (its axes at rest turn: its parent's), and PRX's own place after the track
                const Mat43 *a = &m[prx];
                const f32 cx = scale * a->m[3][0], cy = scale * a->m[3][1], cz = scale * a->m[3][2];
                f32 ax[9];
                for (int r = 0; r < 3; r++) {
                    f32 l = sm_sqrtf(a->m[r][0] * a->m[r][0] + a->m[r][1] * a->m[r][1] + a->m[r][2] * a->m[r][2]);
                    l = l > 0.0F ? 1.0F / l : 0.0F;
                    ax[3 * r] = a->m[r][0] * l, ax[3 * r + 1] = a->m[r][1] * l, ax[3 * r + 2] = a->m[r][2] * l;
                }
                if (f == h->frame) memcpy(h->prog_m, ax, sizeof ax), h->prog = 1;
                const f32 dx = p.x - cx, dy = p.y - cy, dz = p.z - cz;
                u32 k = (u32)(f - h->frame);
                lt[nfull + k][0] = cx, lt[nfull + k][1] = cy, lt[nfull + k][2] = cz;
                p.x = ax[0] * dx + ax[1] * dy + ax[2] * dz, p.y = ax[3] * dx + ax[4] * dy + ax[5] * dz, p.z = ax[6] * dx + ax[7] * dy + ax[8] * dz;
            }
            if (f < until) {
                h->trk[f - h->frame][0] = p.x, h->trk[f - h->frame][1] = p.y, h->trk[f - h->frame][2] = p.z;
                h->ntrack = (u8)(f - h->frame + 1);
            }
            if (lt) {
                u32 k = (u32)(f - h->frame);
                lt[k][0] = p.x, lt[k][1] = p.y, lt[k][2] = p.z, h->nltrk = (u16)(k + 1);
                // (a line's bone, from entry nfull on: forward and up at the model's scale)
                if (h->line) lt[nfull + k][0] = 0.0F, lt[nfull + k][1] = scale * m[h->bone].m[3][1], lt[nfull + k][2] = scale * m[h->bone].m[3][2];
            }
        }
        if (lt && two && h->nltrk < nfull)   // (posed short of its time: its bone's places follow its own at once)
            memmove(&lt[h->nltrk], &lt[nfull], h->nltrk * sizeof *lt);
        if (lt) lo->nltrk += (two ? 2u : 1u) * h->nltrk;
    }
    // the weapons' places: the descriptor's bone posed at the frame of the 65 0E that asks for it, the offset along its axes (m41:47470: Model.getNodeGlobalPosition(bone, offset))
    for (u32 i = 0; i < s->nw; i++) {
        const BrawlEnemyWpn *wp = &wpn[s->wdesc[i]];
        u32 n = brawl_skel_pose_clip(sk, cl, (f32)s->wfr[i], (s16)bsk->trans_n, false, NULL, m);
        if (wp->bone < 0 || (u32)wp->bone >= n) continue;
        f32 off[3] = { wp->off[0], wp->off[1], 0.0F };
        Vec3 p = blow_centre(&m[wp->bone], off);   // (Model.getNodeGlobalPosition: the node's world matrix, the model's scale with it)
        s->wpos[i][0] = scale * p.x, s->wpos[i][1] = scale * p.y, s->wpos[i][2] = scale * p.z;
    }
    brawl_clip_free(cl);
}


bool brawl_enemy_hurt_posed(s32 kind) { return brawl_enemy_base_kind(kind) == BEN_KIND_TABUU; }

// The hurt parts of one subaction posed by its motion (claim brawl.enemy.hurt-parts): a sample every BEN_HURT_STEP frames from frame 0 to the last, each part's two
// ends the bone's matrix applied to its offset and stretch (as a fighter's: brawl_hit.c's place, mat43_apply) and the radius times the bone's scale, all at the
// model's scale; the same rest root as the blows' tracks (no TransN travel: the step moves the enemy). Appended to `ho`; its first sample and count in `d`.
static void pose_hurt(const Skeleton *sk, const BrawlSkeleton *bsk, const BrawlBres *anim, const u8 *chr, u32 csz, BrawlEnemyData *d, u32 si, f32 scale, BrawlEnemyHurtOut *ho)
{
    const BrawlEnemySub *s = &d->sub[si];
    if (!d->nhurt || s->nframes <= 0) return;
    const Clip *cl = brawl_clip_load(anim, chr, csz, bsk, NULL);
    if (!cl) return;
    u32 ns = (u32)(s->nframes - 1) / BEN_HURT_STEP + 1;
    if ((u32)(s->nframes - 1) % BEN_HURT_STEP) ns++;   // (and the last frame)
    BrawlEnemyHurtPose *np = realloc(ho->pose, (ho->n + ns * d->nhurt) * sizeof *np);
    if (!np) {
        brawl_clip_free(cl);
        return;
    }
    ho->pose = np;
    d->hurt_sub[si] = ho->n;
    d->hurt_nsmp[si] = (u16)ns;
    Mat43 m[SM_MAX_BONES];
    for (u32 k = 0; k < ns; k++) {
        f32 fr = (f32)(k * BEN_HURT_STEP);
        if (fr > (f32)(s->nframes - 1)) fr = (f32)(s->nframes - 1);
        u32 n = brawl_skel_pose_clip(sk, cl, fr, (s16)bsk->trans_n, s->nltn != 0, NULL, m);   // (about the moving root when its TransN path moves it)
        for (u32 j = 0; j < d->nhurt; j++) {
            BrawlEnemyHurtPose *o = &ho->pose[ho->n + k * d->nhurt + j];
            memset(o, 0, sizeof *o);
            s32 b = d->hurt[j].bone;
            if (b < 0 || (u32)b >= n) continue;
            Vec3 pa = mat43_apply(&m[b], v3(d->hurt[j].a[0], d->hurt[j].a[1], d->hurt[j].a[2]));
            Vec3 pb = mat43_apply(&m[b], v3(d->hurt[j].b[0], d->hurt[j].b[1], d->hurt[j].b[2]));
            Vec3 sc = mat43_row_scale(&m[b]);
            f32 q[5] = { pa.z * scale, pa.y * scale, pb.z * scale, pb.y * scale, d->hurt[j].radius * sc.x * scale };
            for (u32 t = 0; t < 4; t++) {
                f32 v = q[t] * 16.0F;
                v = v > 32767.0F ? 32767.0F : v < -32767.0F ? -32767.0F : v;
                s16 iv = (s16)(v < 0.0F ? v - 0.5F : v + 0.5F);
                if (t == 0) o->a[0] = iv;
                else if (t == 1) o->a[1] = iv;
                else if (t == 2) o->b[0] = iv;
                else o->b[1] = iv;
            }
            f32 r = q[4] * 256.0F;
            o->r = (u16)(r > 65535.0F ? 65535.0F : r < 0.0F ? 0.0F : r + 0.5F);
        }
    }
    ho->n += ns * d->nhurt;
    brawl_clip_free(cl);
}

// EnmCommon (adventure_common child 300), the constants every enemy shares: the archive's `commonData` root. Its word 0 points at the common value block (ids 3000..3072
// of emValueAccesser, m41:22480: `BrawlEnemyData.common`) and its word 3 at the difficulty table (IC 43002, m41:229f8: five rows (the SSE difficulty) of 15 floats (the
// placement's tier), read by m41:3678). claims brawl.enemy.common, brawl.enemy.hp.
static void load_common(const BrawlArc *common, BrawlEnemyData *out)
{
    int ic = brawl_arc_find(common, 1, 300);
    u32 sz = 0;
    u8 *own = NULL, *own2 = NULL;
    const u8 *cb = ic >= 0 ? brawl_arc_child_bytes(common, (u32)ic, &sz, &own) : NULL;
    BrawlArc ca = { 0 };
    if (cb && brawl_arc_parse(cb, sz, &ca)) {
        u32 fn = 0;
        int i0 = brawl_arc_find(&ca, 1, 0);
        const u8 *f = i0 >= 0 ? brawl_arc_child_bytes(&ca, (u32)i0, &fn, &own2) : NULL;
        if (f && fn > 0x100) {
            u32 lk = be_u32(f + 4), nl = be_u32(f + 8), ns = be_u32(f + 12), ne = be_u32(f + 16);
            u32 sec = 0x20 + lk + 4 * nl, ext = sec + 8 * ns, names = ext + 8 * ne, root = 0;
            for (u32 i = 0; i < ns; i++) {
                u32 nm = names + be_u32(f + sec + 8 * i + 4);
                if (nm + 11 <= fn && !memcmp(f + nm, "commonData", 11)) root = be_u32(f + sec + 8 * i);
            }
            u32 cv = root ? data_u32(f, fn, root) : 0, ht = root ? data_u32(f, fn, root + 12) : 0;
            if (cv && 0x20 + cv + 4 * BEN_NCOMMON <= fn)
                for (u32 k = 0; k < BEN_NCOMMON; k++) out->common[k] = be_f32(f + 0x20 + cv + 4 * k);
            if (ht && 0x20 + ht + 4 * 75 <= fn)
                for (u32 k = 0; k < 75; k++) out->hp_tier[k / 15][k % 15] = be_f32(f + 0x20 + ht + 4 * k);
        }
        brawl_arc_free(&ca);
    }
    free(own), free(own2);
}

// --- where a kind's archives are ---------------------------------------------------------------------------------------------------------------------------
// Every level file holds the enemies its generators name, each its own copy of the pair of children 2k / 2k + 1 in the file's child 1.0 (claim brawl.enemy.level-archives);
// adventure_common.arc holds the Primid's. The smallest level file that has a kind is tried first (the hints: found by reading all 270 files' child tables); a kind with no
// hint, or whose hinted file is missing, is searched for among the level files, smallest first.
static const struct { s32 kind; const char *file; } kEnemyHints[] = {
    { 0, "060002a" }, { 1, "340002" }, { 2, "400001" }, { 3, "120001a" }, { 4, "370101" }, { 5, "370201" }, { 6, "320001" }, { 7, "090202" }, { 8, "060004" }, { 9, "280003" },
    { 10, "410002" }, { 11, "420005c" }, { 12, "330101" }, { 13, "060003" }, { 14, "330103" }, { 15, "390001" }, { 16, "400008" }, { 17, "310001" }, { 18, "370202" },
    { 19, "060003" }, { 20, "140105" }, { 21, "330101" }, { 22, "400007" }, { 24, "310001" }, { 25, "060002a" }, { 26, "330102" }, { 27, "400001" }, { 29, "330104" },
    { 30, "400002" }, { 36, "410003" }, { 37, "140101" }, { 38, "140101" }, { 39, "140105" }, { 40, "140101" }, { 41, "330102" }, { 42, "360001b" }, { 43, "330101a" },
    { 44, "400001" }, { 45, "140104" }, { 46, "920001" }, { 47, "410003" }, { 51, "250001" }, { 52, "280301" }, { 53, "080001" }, { 54, "350001" }, { 55, "090101" },
    { 56, "370301" }, { 57, "370301" }, { 58, "420101" }, { 59, "900101" }, { 60, "900201" },
};

// Whether child `ip` of `a` is an enemy's script archive (an ARC named Enm<Name>): adventure_common.arc's low child indices are other things.
static bool is_enemy_archive(const BrawlArc *a, int ip)
{
    if (ip < 0 || !a->child[ip].size || strcmp(a->child[ip].tag, "ARC")) return false;
    u32 sz = 0;
    u8 *own = NULL;
    const u8 *cb = brawl_arc_child_bytes(a, (u32)ip, &sz, &own);
    BrawlArc ca = { 0 };
    bool ok = cb && brawl_arc_parse(cb, sz, &ca) && !strncmp(ca.name, "Enm", 3);
    brawl_arc_free(&ca);
    free(own);
    return ok;
}

static bool home_try_level(const BrawlFs *fs, s32 kind, const char *lvpath, BrawlEnemyHome *h)
{
    u32 n = 0;
    u8 *file = brawl_fs_read(fs, lvpath, &n);
    if (!file) return false;
    BrawlArc lv = { 0 };
    bool ok = false;
    if (brawl_arc_parse(file, n, &lv)) {
        int i0 = brawl_arc_find(&lv, 1, 0);
        u32 sz = 0;
        u8 *own = NULL;
        const u8 *cb = i0 >= 0 ? brawl_arc_child_bytes(&lv, (u32)i0, &sz, &own) : NULL;
        BrawlArc in = { 0 };
        if (cb && brawl_arc_parse(cb, sz, &in)) {
            int ip = brawl_arc_find(&in, 1, 2 * kind), ib = brawl_arc_find(&in, 1, 2 * kind + 1);
            // (the moveset must be real: a variant's Brres is a redirect to the base kind's)
            if (ip >= 0 && ib >= 0 && is_enemy_archive(&in, ip)) {
                h->inner = in;
                h->home = &h->inner;
                ok = true;
            } else {
                brawl_arc_free(&in);
            }
        }
        free(own);
        brawl_arc_free(&lv);
    }
    free(file);
    return ok;
}

typedef struct HomeScan { char (*p)[64]; u32 *sz; u32 n; } HomeScan;
static void home_scan_entry(const char *fpath, u32 size, bool is_dir, void *user)
{
    HomeScan *s = user;
    if (is_dir || strncasecmp(fpath, "stage/adventure/", 16) || strcasecmp(fpath + strlen(fpath) - 4, ".pac") || s->n >= 400 || strlen(fpath) >= 64) return;
    snprintf(s->p[s->n], 64, "%s", fpath);
    s->sz[s->n++] = size;
}

bool brawl_enemy_home_open(const BrawlFs *fs, s32 kind, BrawlEnemyHome *h)
{
    kind = brawl_enemy_base_kind(kind);
    memset(h, 0, sizeof *h);
    u32 n = 0;
    u8 *file = brawl_fs_read(fs, "stage/adventure/adventure_common.arc", &n);
    if (!file) return false;
    bool ok = brawl_arc_parse(file, n, &h->common);
    free(file);
    if (!ok) return false;
    int ip = brawl_arc_find(&h->common, 1, 2 * kind), ib = brawl_arc_find(&h->common, 1, 2 * kind + 1);
    if (ip >= 0 && ib >= 0 && is_enemy_archive(&h->common, ip)) {
        h->home = &h->common;
        snprintf(h->where, sizeof h->where, "adventure_common.arc");
        return true;
    }
    char lvpath[96];
    for (u32 i = 0; i < sizeof kEnemyHints / sizeof kEnemyHints[0]; i++) {
        if (kEnemyHints[i].kind != kind) continue;
        snprintf(lvpath, sizeof lvpath, "stage/adventure/%s.pac", kEnemyHints[i].file);
        if (home_try_level(fs, kind, lvpath, h)) {
            snprintf(h->where, sizeof h->where, "%s.pac", kEnemyHints[i].file);
            return true;
        }
    }
    if (fs->disc) {   // not hinted (or the hinted file isn't there): the level files, smallest first
        char (*names)[64] = malloc(400 * 64);
        u32 *sizes = malloc(400 * sizeof(u32));
        HomeScan sc = { names, sizes, 0 };
        if (names && sizes) brawl_disc_walk(fs->disc, home_scan_entry, &sc);
        for (u32 done = 0; names && sizes && done < sc.n; done++) {
            u32 best = 0xFFFFFFFFu, bi = 0;
            for (u32 i = 0; i < sc.n; i++)
                if (sizes[i] < best) best = sizes[i], bi = i;
            if (best == 0xFFFFFFFFu) break;
            sizes[bi] = 0xFFFFFFFFu;
            if (home_try_level(fs, kind, names[bi], h)) {
                snprintf(h->where, sizeof h->where, "%s", names[bi] + 16);
                free(names), free(sizes);
                return true;
            }
        }
        free(names), free(sizes);
    }
    brawl_arc_free(&h->common);
    return false;
}

void brawl_enemy_home_close(BrawlEnemyHome *h)
{
    brawl_arc_free(&h->common);
    if (h->home == &h->inner) brawl_arc_free(&h->inner);
    memset(h, 0, sizeof *h);
}

// ref: m41:f5a8 (the number of target-search units a kind has: soTargetSearchModuleImpl's constructor argument): tbl_806e00d4, indexed by kind
static const u8 kSearchUnits[53] = { 2, 3, 3, 1, 2, 1, 2, 4, 3, 4, 1, 3, 6, 2, 3, 3, 7, 3, 5, 2, 2, 3, 2, 12, 2, 3, 4, 3, 12, 3, 2, 12, 12, 12, 12, 12, 1, 1, 5, 1, 4, 5, 9, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 };

// A kind's motion path (research/brawl/subspace.md §16, claim brawl.enemy.path-model): the first generator of the level file the kind's archive comes from that names a path
// model (GEG1 +0x06, BrawlAdvSpawn.path) points at a type-2 child of the level's ARC (model data index): a BRRES with a bone `path_locator` whose CHR0 translation
// (x, y) over the frames is the path (grGimmickMotionPath::getTRS); the CHR0's policy says whether it loops. Frames are kept as they are (no resampling).
static bool load_level_path_in(const BrawlFs *fs, const char *lvfile, s32 kind, BrawlEnemyData *out);
static bool load_level_path(const BrawlFs *fs, const BrawlEnemyHome *h, s32 kind, BrawlEnemyData *out)
{
    if (strstr(h->where, ".pac") && load_level_path_in(fs, h->where, kind, out)) return true;
    // (the Paratroopa's own level file places none: the Jungle's 060001 places 42 on paths of the same archive)
    return kind == 25 && load_level_path_in(fs, "060001.pac", kind, out);
}
static bool load_level_path_in(const BrawlFs *fs, const char *lvfile, s32 kind, BrawlEnemyData *out)
{
    char lvpath[96];
    snprintf(lvpath, sizeof lvpath, "stage/adventure/%s", lvfile);
    u32 n = 0;
    u8 *file = brawl_fs_read(fs, lvpath, &n);
    if (!file) return false;
    BrawlArc pac = { 0 };
    BrawlAdvLevel l;
    char err[64];
    bool ok = false;
    if (brawl_arc_parse(file, n, &pac) && brawl_adv_level_open(&pac, &l, err, sizeof err)) {
        s32 want = -1;
        for (u32 i = 0; i < l.nspawn && want < 0; i++)
            if (l.spawn[i].kind == kind && l.spawn[i].path >= 0) want = l.spawn[i].path;
        for (u32 i = 0; want >= 0 && i < pac.nchildren && !ok; i++) {
            if (pac.child[i].redirect >= 0) continue;
            u8 *own = NULL;
            u32 sz;
            const u8 *dd = brawl_arc_child_bytes(&pac, i, &sz, &own);
            BrawlArc in = { 0 };
            if (dd && sz > 4 && !memcmp(dd, "ARC", 3) && brawl_arc_parse(dd, sz, &in)) {
                for (u32 k = 0; k < in.nchildren && !ok; k++) {
                    const BrawlArcChild *c = &in.child[k];
                    if (c->redirect >= 0 || c->type != 2 || c->index != want) continue;
                    u8 *o2 = NULL;
                    u32 s2;
                    const u8 *bb = brawl_arc_child_bytes(&in, k, &s2, &o2);
                    BrawlBres br;
                    BrawlSkeleton sk;
                    if (bb && brawl_bres_open(&br, bb, s2) && brawl_skeleton_load(&br, NULL, &sk)) {
                        s32 j = brawl_skeleton_find(&sk, "path_locator");
                        const char *nm;
                        u32 cs;
                        const u8 *ch = brawl_bres_count(&br, "AnmChr(NW4R)") > 0 ? brawl_bres_file(&br, "AnmChr(NW4R)", 0, &nm, &cs) : NULL;
                        BrawlClipInfo info;
                        const Clip *cl = ch && j >= 0 ? brawl_clip_load(&br, ch, cs, &sk, &info) : NULL;
                        const AnimTrack *tx = cl ? anim_find_track(cl, (u16)j, SM_CH_TRA_X) : NULL, *ty = cl ? anim_find_track(cl, (u16)j, SM_CH_TRA_Y) : NULL;
                        if (tx && ty && info.frames >= 2) {
                            u32 nf = info.frames > BEN_PATH_MAX ? BEN_PATH_MAX : info.frames;
                            for (u32 f = 0; f < nf; f++) out->path[f][0] = anim_track_eval(tx, (f32)f), out->path[f][1] = anim_track_eval(ty, (f32)f);
                            out->npath = (u16)nf, out->path_loop = info.policy == 1, out->path_level = 1;
                            ok = true;
                        }
                        if (cl) brawl_clip_free(cl);
                        brawl_skeleton_free(&sk);
                    }
                    free(o2);
                }
                brawl_arc_free(&in);
            }
            free(own);
        }
        brawl_adv_level_free(&l);
    }
    brawl_arc_free(&pac);
    free(file);
    return ok;
}

// ref: m41:f4f8 (the number of areas of a kind's area module, built-in ones included: tbl_806dfeec); the records of IC-Basic 44001 are the ones from area 6 on
static const u8 kAreaCount[61] = { 9, 9, 10, 7, 9, 8, 10, 13, 10, 11, 7, 9, 15, 9, 9, 10, 13, 9, 11, 8, 8, 13, 9, 17, 8, 11, 11, 9, 17, 9, 9, 17, 17, 17, 17, 17, 7, 8, 12, 8, 11, 12, 15, 7, 7, 7, 7, 7, 7, 7, 7, 7, 11, 7, 10, 9, 8, 7, 7, 8, 7 };

static bool load_placement(const BrawlFs *fs, s32 kind_in, BrawlEnemyData *out);
bool brawl_enemy_load(const BrawlFs *fs, s32 kind_in, BrawlEnemyData *out) { return brawl_enemy_load_ex(fs, kind_in, out, NULL); }

bool brawl_enemy_load_ex(const BrawlFs *fs, s32 kind_in, BrawlEnemyData *out, BrawlEnemyHurtOut *hurt)
{
    if (hurt) hurt->pose = NULL, hurt->n = 0;
    if (hurt && !brawl_enemy_hurt_posed(kind_in)) hurt = NULL;
    s32 kind = brawl_enemy_base_kind(kind_in);   // (a placement variant: its kind's archives, then its placement's block below)
    memset(out, 0, sizeof *out);
    out->kind = kind;
    BrawlEnemyHome home;
    if (!brawl_enemy_home_open(fs, kind, &home)) return false;
    const BrawlArc *homearc = home.home;
    BrawlArc *common = &home.common;
    bool ok = false;
    BrawlArc par = { 0 }, brr = { 0 };
    u8 *own1 = NULL, *own2 = NULL, *own3 = NULL;
    int ip = brawl_arc_find(homearc, 1, 2 * kind), ib = brawl_arc_find(homearc, 1, 2 * kind + 1);
    u32 sz1 = 0, sz2 = 0;
    const u8 *pb = ip >= 0 ? brawl_arc_child_bytes(homearc, (u32)ip, &sz1, &own1) : NULL;
    const u8 *bb = ib >= 0 ? brawl_arc_child_bytes(homearc, (u32)ib, &sz2, &own2) : NULL;
    if (pb && bb && brawl_arc_parse(pb, sz1, &par) && brawl_arc_parse(bb, sz2, &brr)) {
        load_common(common, out);
        u32 fn = 0;
        int ic = brawl_arc_find(&par, 1, 0);
        const u8 *f = ic >= 0 ? brawl_arc_child_bytes(&par, (u32)ic, &fn, &own3) : NULL;
        if (f && fn > 0x100) {
            // the data header: {u32 size, lookup offset, lookup count, section count, external count}; the "data" section is a named root (brawl_moveset.h);
            // its word 0 is the subaction-flags table, words 9..12 are... the main script table is found below by the table that follows the name pointers
            u32 lk = be_u32(f + 4), nl = be_u32(f + 8), ns = be_u32(f + 12), ne = be_u32(f + 16);
            u32 sec = 0x20 + lk + 4 * nl, ext = sec + 8 * ns, names = ext + 8 * ne;
            u32 root = 0, hds = 0;
            for (u32 i = 0; i < ns; i++) {
                u32 nm = names + be_u32(f + sec + 8 * i + 4);
                if (nm + 5 <= fn && !memcmp(f + nm, "data", 5)) root = be_u32(f + sec + 8 * i);
                if (nm + 11 <= fn && !memcmp(f + nm, "HitDataSet", 11)) hds = be_u32(f + sec + 8 * i);
            }
            // the hurt parts: HitDataSet word 0 / 1, the list and its count, 32-byte records {offset xyz, stretch xyz, radius, u16 flags (bone << 7 | ...), u16}
            // (a fighter's misc-section hurtboxes, brawl_match.c; claim brawl.enemy.hurt-parts). Tabuu: 10, WaistN (38, radius 6.5), HeadN (95, 3), the shoulders and
            // arms (66 / 69, 102 / 105: 4.5), the legs and knees (20 / 22, 29 / 31: 5); the Primid: 5 (3.1 body, 1.3 arms, 1.7 legs)
            if (hds) {
                u32 hl = data_u32(f, fn, hds), hn = data_u32(f, fn, hds + 4);
                for (u32 i = 0; hl && i < hn && out->nhurt < BEN_MAX_HURT && 0x20 + hl + 0x20 * (i + 1) <= fn; i++) {
                    const u8 *r = f + 0x20 + hl + 0x20 * i;
                    u32 k = out->nhurt++;
                    for (u32 t = 0; t < 3; t++) out->hurt[k].a[t] = be_f32(r + 4 * t), out->hurt[k].b[t] = be_f32(r + 12 + 4 * t);
                    out->hurt[k].radius = be_f32(r + 24);
                    out->hurt[k].bone = (s16)(be_u16(r + 28) >> 7);
                }
            }
            u32 flags_tab = root ? data_u32(f, fn, root) : 0, main_tab = 0;
            u32 pw = root ? data_u32(f, fn, root + 4 * 7) : 0;
            u32 w8 = root ? data_u32(f, fn, root + 4 * 8) : 0;   // ref: emPrimParamAccesser (m41:41628 -> the per-id functions at m41:4168c..): IC 4000 + k at word 8 + these offsets
            // the class's accessor (claim brawl.enemy.accessors): IC 4000 + k floats, 24000 + k ints, 44000 + k tables, each at a byte offset into word 8's block
            const BrawlEnemyAcc *ac = brawl_enemy_acc(kind);
            u32 poff[BEN_SW_TABLES], kin_end = 0xd80;
            for (u32 k = 0; k < BEN_SW_TABLES; k++) poff[k] = 0xFFFFFFFFu;
            for (u32 k = 0; ac && w8 && k < ac->nf; k++)
                if (ac->f[k][0] < 16 && 0x20 + w8 + ac->f[k][1] + 4 <= fn) out->icf[ac->f[k][0]] = be_f32(f + 0x20 + w8 + ac->f[k][1]);
            for (u32 k = 0; ac && w8 && k < ac->ni; k++)
                if (ac->i[k][0] < 8 && (ac->i[k][1] & 0x8000) && 0x20 + w8 + (ac->i[k][1] & 0x7FFFu) + 1 <= fn) out->ici[ac->i[k][0]] = f[0x20 + w8 + (ac->i[k][1] & 0x7FFFu)];   // (a byte: lbz)
                else if (ac->i[k][0] < 8 && 0x20 + w8 + ac->i[k][1] + 4 <= fn) out->ici[ac->i[k][0]] = (s32)be_u32(f + 0x20 + w8 + ac->i[k][1]);
            for (u32 k = 0; ac && k < ac->np; k++)
                if (ac->p[k][0] < BEN_SW_TABLES) poff[ac->p[k][0]] = ac->p[k][1];
            // the search units (IC-Basic 44002): the number per kind from the module's table (m41:f5a8 -> tbl_806e00d4, claim brawl.enemy.search-units), each 8 words
            if (ac && w8 && poff[2] != 0xFFFFFFFFu && kind >= 0 && kind < (s32)SM_ARRAY_COUNT(kSearchUnits)) {
                u32 o = 0x20 + w8 + poff[2], n = kSearchUnits[kind];
                for (u32 q = 0; q < n && q < SM_ARRAY_COUNT(out->su_int) && o + 32 * q + 32 <= fn; q++) {
                    out->su_int[q] = (s16)be_u32(f + o + 32 * q + 16), out->su_id[q] = (s16)be_u32(f + o + 32 * q), out->nsu = (u8)(q + 1);
                    out->su_intk[q] = be_f32(f + o + 32 * q + 20);
                }
            }
            // the area records (IC-Basic 44001): 9 words each {group, shape << 24, node (-1: the enemy's position), x, y, w, w scale, h, h scale}
            if (ac && w8 && poff[1] != 0xFFFFFFFFu && kind >= 0 && kind < (s32)SM_ARRAY_COUNT(kAreaCount) && kAreaCount[kind] > 6) {
                u32 o = 0x20 + w8 + poff[1], n = (u32)kAreaCount[kind] - 6;
                for (u32 q = 0; q < n && q < SM_ARRAY_COUNT(out->area) && o + 36 * q + 36 <= fn; q++) {
                    const u8 *r = f + o + 36 * q;
                    out->area[q].group = (u8)be_u32(r), out->area[q].shape = (u8)(be_u32(r + 4) >> 24);
                    out->area[q].x = be_f32(r + 12), out->area[q].y = be_f32(r + 16), out->area[q].w = be_f32(r + 20), out->area[q].wk = be_f32(r + 24);
                    out->area[q].h = be_f32(r + 28), out->area[q].hk = be_f32(r + 32);
                    out->narea = (u8)(q + 1);
                }
            }
            if (ac) {   // the kinetic records (IC 44000: the block's start) run to the next table
                kin_end = 0x10000;
                for (u32 k = 1; k < BEN_SW_TABLES; k++)
                    if (poff[k] != 0xFFFFFFFFu && poff[k] > 0 && poff[k] < kin_end) kin_end = poff[k];
            }
            for (u32 k = 0; w8 && k < 56 && 64 * k + 64 <= kin_end; k++) {
                if (0x20 + w8 + 64 * k + 64 > fn) break;
                for (u32 j = 0; j < 10; j++) out->kin[k][j] = j == 0 ? (f32)be_u32(f + 0x20 + w8 + 64 * k) : be_f32(f + 0x20 + w8 + 64 * k + 4 * j);
                out->nkin = k + 1;
            }
            if (pw && 0x20 + pw + 4 * BEN_NPARAM <= fn)
                for (u32 k = 0; k < BEN_NPARAM; k++) out->param[k] = be_f32(f + 0x20 + pw + 4 * k);
            // data root word 9: the statuses' descriptors (16 bytes each; word 3's top nibble is the situation the status keeps: soStatusModuleImpl::changeStatus)
            u32 sd = root ? data_u32(f, fn, root + 4 * 9) : 0;
            for (u32 k = 0; sd && k < BEN_MAX_STATUS && 0x20 + sd + 16 * k + 16 <= fn; k++) {
                out->st_word3[k] = be_u32(f + 0x20 + sd + 16 * k + 12);
                out->st_sit[k] = (u8)(out->st_word3[k] >> 28);
            }
            // header word 6: the enemy's own value block (ids 3047..3059, 3070; claim brawl.enemy.own-values). Word 6 is 0 for the Primids: the block starts the data
            u32 ow = root ? data_u32(f, fn, root + 4 * 6) : 0;
            if (0x20 + ow + 4 * BEN_NOWN <= fn)
                for (u32 k = 0; k < BEN_NOWN; k++) out->own[k] = be_f32(f + 0x20 + ow + 4 * k);
            // the weapon descriptors (IC 44028..44031): 31 words each from data root word 8 + 0x13b0 + 0x7c k (m41:4175c). Each pointer is an archive offset; the activation
            // script's hitbox is read as the subactions' blows are (a script that has a 06 19). ref: m41:3091c (the activation reads), m41:30788 / 47a2c (launch)
            // the tables of the weapon slots: the Primid's class's 28..31; another class's the IC-Basic 44000 + n its scripts' 65 0E events name (a scan of the archive's
            // events: {0x650E01xx, args} with argument 0 IC-Basic {5, 44000 + n}), in the order first met
            memset(out->wpn_tab, 0xFF, sizeof out->wpn_tab);
            if (kind == 23 || kind == 28 || (kind >= 31 && kind <= 35)) {
                for (u32 k = 0; k < BEN_WPNS; k++) out->wpn_tab[k] = (u8)(28 + k);
            } else {
                u32 nt = 0;
                for (u32 o = 0x20; o + 8 <= fn && nt < BEN_WPNS; o += 4) {
                    if ((be_u32(f + o) & 0xFFFFFF00u) != 0x650E0100u) continue;
                    u32 ap = 0x20 + be_u32(f + o + 4);
                    if (ap + 8 > fn || be_u32(f + ap) != 5) continue;
                    u32 idx = be_u32(f + ap + 4) & 0xFFFFFF;
                    if (idx < 44000 || idx >= 44000 + BEN_SW_TABLES) continue;
                    bool seen = false;
                    for (u32 q = 0; q < nt; q++) seen = seen || out->wpn_tab[q] == idx - 44000;
                    if (!seen) out->wpn_tab[nt++] = (u8)(idx - 44000);
                }
            }
            for (u32 k = 0; w8 && k < BEN_WPNS; k++) {
                u32 tab = out->wpn_tab[k];
                if (tab >= BEN_SW_TABLES || poff[tab] == 0xFFFFFFFFu) continue;
                u32 o = 0x20 + w8 + poff[tab];
                if (o + 4 * 31 > fn) break;
                BrawlEnemyWpn *wp = &out->wpn[k];
                u32 W[31];
                for (u32 j = 0; j < 31; j++) W[j] = be_u32(f + o + 4 * j);
                f32 F[31];
                for (u32 j = 0; j < 31; j++) memcpy(&F[j], &W[j], 4);
                wp->life = (s32)W[4];
                wp->valid = W[4] > 0 && W[4] < 1000;
                // Tabuu's comet markers (IC 44066, CometAttack's 65 0E): life 0, their life comes with their proc (CometBulletFly sets it from the bullets' block, word 29:
                // brawl_ewpn_message), sent by the 6E 00 03 right after (claim brawl.tabuu.comet)
                if (kind == BEN_KIND_TABUU && W[4] == 0 && W[29] >= 44000 && W[29] < 44000 + BEN_SW_TABLES) wp->valid = true;
                if (!wp->valid) continue;
                wp->model = (s16)(W[1] & 0xFFFF);
                wp->slot = (s32)W[3];
                wp->scale = F[5];
                wp->bone = (s16)(s32)W[7];
                wp->off[0] = F[24], wp->off[1] = F[25];
                for (u32 j = 0; j < 4; j++) wp->flags[j] = (u8)(W[9] >> (24 - 8 * j)), wp->spd[j] = F[14 + j], wp->ang[j] = F[18 + j];
                wp->acc = F[22];
                wp->grav = F[23];   // (word 23: the fall, added to the vertical speed each frame: the Hammer Bro's hammer -0.0545, the Poppant's -0.03; claim brawl.enemy.weapon-gravity)
                BrawlEnemySub tmp;
                memset(&tmp, 0, sizeof tmp);
                // the activation script is calls (00 07 Subroutine) to the scripts that put the hitbox up: the scan follows them (scan_events)
                if (W[6] && W[6] < fn) scan_script(f, fn, W[6], &tmp, out->kind);
                for (u32 j = 0; j < tmp.nhb && j < 2; j++) wp->hb[j] = tmp.hb[j], wp->nhb++;
                // the activation's 06 10 (an inert attack collision: arguments 0 id, 2 bone, 3 the size): what the split's clone meets a fighter with (m41:32d1c, the hit proc)
                for (u32 ev = 0; W[6] && ev < 64; ev++) {
                    u32 at = 0x20u + W[6] + 8 * ev;
                    if (at + 8 > fn || (!f[at] && !f[at + 1] && !be_u32(f + at + 4))) break;
                    u32 ap = 0x20u + be_u32(f + at + 4);
                    if (f[at] == 0x06 && f[at + 1] == 0x10 && f[at + 2] >= 4 && ap + 32 <= fn) wp->inert = be_f32(f + ap + 28);
                }
                // word 13: the ground shape {flags, ?, the bottom (negative: under the centre), ?}; the split's clones stop 10 over the floor in the game's recording
                if (W[13] && 0x20 + W[13] + 16 <= fn) wp->bottom = -be_f32(f + 0x20 + W[13] + 8);
                // word 29: Tabuu's bullets' block (IC-Basic 44067: the bursts of the split's clones and the comets; brawl_enemy_psa.c reads its scripts); its hitboxes here
                u32 xt = W[29] >= 44000 && W[29] < 44000 + BEN_SW_TABLES ? W[29] - 44000 : 0xFFFFFFFFu;
                if (kind == BEN_KIND_TABUU && xt != 0xFFFFFFFFu && poff[xt] != 0xFFFFFFFFu && 0x20 + w8 + poff[xt] + 20 <= fn) {
                    u32 xo = 0x20 + w8 + poff[xt];
                    wp->xlen[0] = (s16)be_u32(f + xo), wp->clife = (s16)be_u32(f + xo + 8), wp->xlen[1] = (s16)be_u32(f + xo + 12);
                    for (u32 b = 0; b < 2; b++) {
                        u32 sc = be_u32(f + xo + (b ? 16 : 4));
                        memset(&tmp, 0, sizeof tmp);
                        if (sc && sc < fn) scan_script(f, fn, sc, &tmp, out->kind);
                        if (tmp.nhb) wp->xhb[b] = tmp.hb[0], wp->nxhb[b] = 1;
                    }
                }
            }
            // the CHR0 motions by name
            if (flags_tab) {
                for (u32 i = 0; i < BEN_MAX_SUB; i++) {
                    u32 ent = 0x20 + flags_tab + 8 * i;
                    if (ent + 8 > fn) break;
                    u32 np = be_u32(f + ent + 4);
                    if (!np || 0x20 + np + 4 > fn || f[0x20 + np] < 'A' || f[0x20 + np] > 'z') break;   // names are plain ASCII; the table ends where they stop
                    BrawlEnemySub *s = &out->sub[i];
                    const char *nm = (const char *)f + 0x20 + np;
                    if (!strncmp(nm, "EnmPrim", 7)) nm += 7;
                    strncpy(s->name, nm, sizeof s->name - 1);
                    s->blend = f[ent], s->flags = f[ent + 1];
                    s->clip = -1;
                    out->nsub = i + 1;
                }
                // The script tables are header words 10..18 in threes (main, gfx, sfx; 93 entries apart by 0x174 bytes): the table that is the
                // main one is the one whose scripts hold the most Offensive Collisions (claim brawl.enemy.script-tables)
                u32 best = 0;
                for (u32 t = 10; t < 19 && root; t++) {
                    u32 tab = data_u32(f, fn, root + 4 * t), tot = 0;
                    if (!tab) continue;
                    for (u32 i = 0; i < out->nsub; i++) {
                        BrawlEnemySub tmp = { 0 };
                        u32 sp = data_u32(f, fn, tab + 4 * i);
                        if (sp && sp < fn) scan_script(f, fn, sp, &tmp, kind);
                        tot += tmp.nhb;
                    }
                    if (tot > best) best = tot, main_tab = tab;
                }
                for (u32 i = 0; main_tab && i < out->nsub; i++) {
                    u32 sp = data_u32(f, fn, main_tab + 4 * i);
                    if (sp && sp < fn) scan_script(f, fn, sp, &out->sub[i], kind);
                    BrawlEnemySub *sb = &out->sub[i];   // (the 65 0E tables found: their weapon slots)
                    for (u32 q = 0; q < sb->nw; q++) {
                        u8 slot = 0;
                        for (u32 k = 0; k < BEN_WPNS; k++)
                            if (out->wpn_tab[k] == sb->wdesc[q]) slot = (u8)k;
                        sb->wdesc[q] = slot;
                    }
                }
            }
            // the model's skeleton, to pose the blows' bones (the hit parts' places)
            BrawlSkeleton bsk;
            Skeleton core;
            bool have_sk = false;
            memset(&core, 0, sizeof core);
            for (u32 c = 0; c < brr.nchildren && !have_sk; c++) {
                if (brr.child[c].type != 2) continue;
                u32 cn = 0;
                u8 *own = NULL;
                const u8 *cb = brawl_arc_child_bytes(&brr, c, &cn, &own);
                BrawlBres mb;
                if (cb && brawl_bres_open(&mb, cb, cn) && brawl_skeleton_load(&mb, NULL, &bsk)) {
                    core = brawl_skeleton_core(&bsk);
                    have_sk = true;
                    // the program nodes, by name: PRXBit?N, PRZBit?N, MTBit?N for each bit (Tabuu's A..C; claim brawl.tabuu.sparkbit-orbit)
                    out->nprog = 0;
                    for (u32 j = 0; j < BEN_PROG; j++) {
                        static const char *kPre[3] = { "PRXBit", "PRZBit", "MTBit" };
                        s16 at[3] = { -1, -1, -1 };
                        for (u32 q = 0; q < 3; q++) {
                            char nm[16];
                            snprintf(nm, sizeof nm, "%s%cN", kPre[q], 'A' + (int)j);
                            at[q] = (s16)brawl_skeleton_find(&bsk, nm);
                        }
                        if (at[0] < 0 || at[1] < 0 || at[2] < 0) break;
                        memcpy(out->prog_node[out->nprog++], at, sizeof at);
                    }
                    free(own);   // (the skeleton owns copies)
                    break;
                }
                free(own);
            }
            // frame counts: every type-4 child of the brres is one BRRES with one CHR0 named "EnmPrim<anim>"
            for (u32 c = 0; c < brr.nchildren; c++) {
                if (brr.child[c].type != 4) continue;
                u32 cn = 0;
                u8 *own = NULL;
                const u8 *cb = brawl_arc_child_bytes(&brr, c, &cn, &own);
                BrawlBres b;
                const char *nm = NULL;
                u32 fsz = 0;
                if (cb && brawl_bres_open(&b, cb, cn)) {
                    const u8 *chr = brawl_bres_file(&b, "AnmChr(NW4R)", 0, &nm, &fsz);
                    if (chr && nm && fsz > 0x20) {
                        (void)nm;
                        for (u32 i = 0; i < out->nsub; i++)
                            if (out->sub[i].clip < 0 && i == (u32)brr.child[c].index) {   // (subaction i plays motion i: Punch is EnmPrimPunch, RunLoop EnmPrimRun)
                                out->sub[i].clip = (s16)brr.child[c].index;
                                out->sub[i].nframes = (s16)be_u16(chr + 0x1C);
                                if (have_sk && (out->sub[i].nhb || out->sub[i].nw || (out->sub[i].flags & 4)))
                                    pose_blows(&core, &bsk, &b, chr, fsz, &out->sub[i], out->wpn, brawl_enemy_model_scale(out), out, hurt && brawl_enemy_hurt_posed(out->kind) ? hurt : NULL);
                                if (have_sk && hurt) pose_hurt(&core, &bsk, &b, chr, fsz, out, i, brawl_enemy_model_scale(out), hurt);
                            }
                    }
                }
                free(own);
            }
            if (have_sk) {
                brawl_skeleton_free(&bsk);
                free((void *)core.parent);
                free((void *)core.rest_translate);
                free((void *)core.rest_rotate);
                free((void *)core.rest_scale);
            }
            ok = out->nsub > 0;
        }
    }
    if (ok && kind_in != kind) ok = load_placement(fs, kind_in, out);
    if (ok && !load_level_path(fs, &home, kind, out)) {
        // no generator of its level file places it on a path: a sway of 40 units to either side over 240 frames, looped (the debug spawn's own; claim brawl.enemy.path-model)
        out->npath = 240, out->path_loop = 1, out->path_level = 0;
        for (u32 f = 0; f < 240; f++) {
            f32 sn, cs;
            brawl_sincos_rad((f32)f * (6.2831853F / 240.0F), &sn, &cs);
            out->path[f][0] = 40.0F * sn, out->path[f][1] = 0.0F;
        }
    }
    free(own1), free(own2), free(own3);
    brawl_arc_free(&par), brawl_arc_free(&brr), brawl_enemy_home_close(&home);
    return ok;
}

// The Primid and its variants share one script archive layout and one model (adventure_common's EnmPrimBrres, redirected); their behaviour branches on the kind
// in the scripts (If IC-Basic 21007 == 28 / 31 / 32 / 33 / 34 / 35). claims brawl.enemy.metal, brawl.enemy.variants. The Boom (32), Fire (33) and Scope (34) Primids
// throw weapons (wnemSimple from a descriptor: brawl_art_enemy.c, claims brawl.enemy.weapon-*). The Sword and Big Primids' blows fall short of the fighters their AI
// picks them against (divergence brawl.enemy.variant-reach).
f32 brawl_enemy_air_height(s32 kind)
{
    switch (kind) {
    case 25: return 12.0F;   // Paratroopa: its bite area (soAreaInstance 6, claim brawl.enemy.area-records) starts 14 over its feet; 12 puts a standing fighter's head in it
    case 13: case BEN_PLACED + 13: return 2.0F;   // Killer: its body (bone 4, 9.5 over its origin) at a standing fighter's chest
    // PB-M-SSE-NEXT2: the heights the probe's traces show them at over the fighter's floor (subspace.md section 29)
    case 9: return 35.0F;    // Buckot: floats 30..45 over the fighter's floor (levels 090001 / 100205), its Attack's body comes down onto a fighter under it
    case 12: return 8.0F;    // Armight: floats about a fighter's height (level 220003: 8 over the fighter's floor in its SwordAttack)
    case 4: return 40.0F;    // Auroros: floats 40 over the floor it dives into (R9-SSE-ENEMIES, level 090201: Float at (530, 40), PierceStart down to 0)
    case 30: return 90.0F;   // Trowlon: cruises high (level 240001: 170 over the floor) and dives at a fighter under it (its unit 0's area, 3..133 below)
    default: return 0.0F;    // (the Pacci floats on its own at a fighter's height)
    }
}

const BrawlEnemyName kBrawlEnemyNames[] = {
    { "primid", 23, "Primid" },
    { "metalprimid", 28, "Metal Primid" },
    { "swordprimid", 35, "Sword Primid (swings its beam sword)" },
    { "bigprimid", 31, "Big Primid (drawn and hit at the Primid's size)" },
    { "boomprimid", 32, "Boom Primid (throws its boomerang)" },
    { "fireprimid", 33, "Fire Primid (breathes flames)" },
    { "scopeprimid", 34, "Scope Primid (fires shots)" },
    // the kinds of the level files (claim brawl.enemy.level-archives; subspace.md section 14): the ones that run. Any other kind the data has can be named `kN`
    // (`--pve-enemy brawl:k25`): it loads and its scripts run, but the energies its AI aims with are not read (the fliers), so it does not chase
    { "goomba", 0, "Goomba (Kuribo)" },
    { "mite", 16, "Mite (jumps at the fighter)" },
    { "paratroopa", 25, "Paratroopa (Patapata: flies, swoops and bites)" },
    { "pacci", 2, "Pacci (floats, chases and attacks)" },
    { "jyakeel", 3, "Jyakeel (flies its motion path, hurts on touch, takes no damage)" },
    { "killer", 13, "Killer (Bullet Bill: flies its generator's course, explodes where it meets the stage)" },
    { "homingkiller", BEN_PLACED + 13, "Killer as five of the levels place it (turns toward the fighter it notices)" },
    { "bytan", 20, "Bytan (Bitan: multiplies by CopyBirth, jumps at the fighter)" },
    { "auroros", 4, "Auroros (Aroaros: floats, dives at the fighter under it)" },
    { "spaak", 15, "Spaak (Spar: patrols, chases, fires its shots; they fly over a standing fighter)" },
    { "floow", 21, "Floow (Flows: drifts in circles; its curse attack is not reached)" },
    { "robopunch", 40, "R.O.B. Launcher (Robopunch: runs up and punches)" },
    // PB-M-SSENEW (research/brawl/subspace.md section 27); the names are the game's own messages (adv_enemy_name_en.msbin, the kind's value 23019)
    { "giantgoomba", 8, "Giant Goomba (Dekakuribo: walks, notices, runs into the fighter)" },
    { "hammerbro", 19, "Hammer Bro (Hammerbros: jumps high, throws falling hammers)" },
    { "robblaster", 37, "R.O.B. Blaster on its treads (Robobeam: turns its head, fires its beam)" },
    { "robblasterair", 38, "R.O.B. Blaster flying (Robodistance: hovers, closes in, fires its beam)" },
    // PB-M-SSE-NEXT (research/brawl/subspace.md section 28)
    { "ticken", 17, "Ticken (Teckin: walks, winds up and charges in its Tackle)" },
    { "autolance", 41, "Autolance (Cataguard: rolls up, thrusts its lance, launches itself)" },
    { "roturret", 6, "Roturret (Deathpod: locks on and fires its shots from its two barrels)" },
    // PB-M-SSE-NEXT2 (research/brawl/subspace.md section 29)
    { "buckot", 9, "Buckot (Botron: floats over a fighter and attacks it from above)" },
    { "armight", 12, "Armight (Siralamos: comes on screen, floats, flies, sword swings and shots)" },
    { "roader", 14, "Roader (Roada: rolls up on its wheel, spins it and runs the fighter down)" },
    { "trowlon", 30, "Trowlon (Faulong: flies its patrol, swoops and rises again)" },
    { NULL, 0, NULL },
};

s32 brawl_enemy_base_kind(s32 kind) { return kind >= BEN_PLACED && kind < BEN_PLACED + 64 ? kind - BEN_PLACED : kind; }

// The placement variants: the level file and its generator whose EPSP is applied (the first generator of the kind there with one)
static const struct { s32 kind; const char *level; } kPlaced[] = {
    { BEN_PLACED + 13, "060003.pac" },   // the Killer that homes (its EPSP's IC 24000 byte is 1: status 4 enables AI record 8, the notice that starts FlightHoming)
};

// ref: m40:12f14 (emCreate's parameters from the generator: GEG1 +0x0A names its EPSP) and emParamAccesser's [resource+0x2c] (the block the class's accessor reads): the EPSP's
// data from +0x20 is a copy of the archive's word 8 block (the kinetic records at its start, the class's constants at the accessor's offsets). Claim brawl.enemy.epsp
static bool load_placement(const BrawlFs *fs, s32 kind_in, BrawlEnemyData *out)
{
    const char *lv = NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kPlaced); i++)
        if (kPlaced[i].kind == kind_in) lv = kPlaced[i].level;
    if (!lv) return false;
    s32 kind = brawl_enemy_base_kind(kind_in);
    char lvpath[96];
    snprintf(lvpath, sizeof lvpath, "stage/adventure/%s", lv);
    u32 n = 0;
    u8 *file = brawl_fs_read(fs, lvpath, &n);
    if (!file) return false;
    BrawlArc pac = { 0 };
    BrawlAdvLevel l;
    char err[64];
    bool ok = false;
    if (brawl_arc_parse(file, n, &pac) && brawl_adv_level_open(&pac, &l, err, sizeof err)) {
        s32 want = -1;
        for (u32 i = 0; i < l.nspawn && want < 0; i++)
            if (l.spawn[i].kind == kind && l.spawn[i].epsp != 0xFFFF) want = l.spawn[i].epsp;
        for (u32 i = 0; want >= 0 && i < l.nrec && !ok; i++) {
            const BrawlAdvRec *r = &l.rec[i];
            if (strcmp(r->tag, "EPSP") || r->index != (u16)want || r->size < 0x20 + 64) continue;
            const u8 *b = r->data + 0x20;
            u32 bn = r->size - 0x20;
            for (u32 k = 0; k < out->nkin && 64 * k + 40 <= bn; k++)
                for (u32 q = 0; q < 10; q++) {
                    u32 v = be_u32(b + 64 * k + 4 * q);
                    out->kin[k][q] = q == 0 ? (f32)v : be_f32(b + 64 * k + 4 * q);
                }
            const BrawlEnemyAcc *ac = brawl_enemy_acc(kind);
            for (u32 k = 0; ac && k < ac->ni; k++) {
                u32 o = ac->i[k][1] & 0x7FFFu;
                if (ac->i[k][0] >= 8) continue;
                if ((ac->i[k][1] & 0x8000) && o < bn) out->ici[ac->i[k][0]] = b[o];
                else if (!(ac->i[k][1] & 0x8000) && o + 4 <= bn) out->ici[ac->i[k][0]] = (s32)be_u32(b + o);
            }
            for (u32 k = 0; ac && k < ac->nf; k++)
                if (ac->f[k][0] < 16 && ac->f[k][1] + 4u <= bn) out->icf[ac->f[k][0]] = be_f32(b + ac->f[k][1]);
            ok = true;
        }
        brawl_adv_level_free(&l);
    }
    brawl_arc_free(&pac);
    free(file);
    return ok;
}

s32 brawl_enemy_kind_by_name(const char *name)
{
    if (name[0] == 'k' && name[1] >= '0' && name[1] <= '9') {   // kN: a kind by its number (0..63), whatever the data holds
        char *end;
        long k = strtol(name + 1, &end, 10);
        if (!*end && k >= 0 && k < 64) return (s32)k;
    }
    for (u32 i = 0; kBrawlEnemyNames[i].name; i++)
        if (!strcmp(kBrawlEnemyNames[i].name, name)) return kBrawlEnemyNames[i].kind;
    return -1;
}

s32 brawl_enemy_sub(const BrawlEnemyData *d, const char *name)
{
    for (u32 i = 0; i < d->nsub; i++)
        if (!strcmp(d->sub[i].name, name)) return (s32)i;
    return -1;
}

// --- the hit rule and the state -----------------------------------------------------------------------------------
// Still inferred (claim brawl.enemy.primid-constants): the weight the knockback formula reads (the module holds none, and the parameter words that would
// name one were not found).
static const f32 kWeight = 95.0F;       // inferred

// EnmCommon's value block is indexed by byte offset; emValueAccesser (m41:22480) maps id 3000 + k to these offsets (ids 3047.. read a second block through the enemy
// archive's header word 6, which the Primid does not have; the ids here are in the common block).
static s32 common_slot(s32 id)
{
    static const u16 kOff[47] = { 0x00, 0x04, 0x08, 0x0c, 0x10, 0x14, 0x18, 0x1c, 0x20, 0x24, 0x28, 0x2c, 0x30, 0x48, 0x50, 0x54, 0x5c, 0x60, 0x64, 0x6c, 0x70, 0x74, 0x78, 0xa0,
                                 0xa4, 0xa8, 0xac, 0xb0, 0xb4, 0xb8, 0xbc, 0xc0, 0xc4, 0xc8, 0xcc, 0xdc, 0xe0, 0xe4, 0xe8, 0xec, 0xf0, 0xf4, 0xf8, 0xfc, 0x100, 0x104, 0x108 };
    if (id >= 3000 && id <= 3046) return kOff[id - 3000] / 4;
    switch (id) {
    case 3064: return 0x10c / 4;
    case 3065: return 0x84 / 4;
    case 3066: return 0x88 / 4;
    case 3067: return 0x8c / 4;
    case 3068: return 0x90 / 4;
    case 3069: return 0x94 / 4;
    case 3071: return 0x98 / 4;
    case 3072: return 0x9c / 4;
    default: return -1;
    }
}

// ref: m41:22480 (emValueAccesser): ids 3047..3059 and 3070 read [resource+0x24], the enemy archive's header word 6 block, at these byte offsets
static s32 own_slot(s32 id)
{
    static const u8 kOff[13] = { 0x00, 0x04, 0x18, 0x1c, 0x24, 0x30, 0x34, 0x58, 0x5c, 0x08, 0x9c, 0xa0, 0xac };
    if (id >= 3047 && id <= 3059) return kOff[id - 3047] / 4;
    return id == 3070 ? 0xa4 / 4 : -1;
}

f32 brawl_enemy_common(const BrawlEnemyData *d, s32 id)
{
    s32 o = own_slot(id);
    if (o >= 0) return o < BEN_NOWN ? d->own[o] : 0.0F;
    s32 k = common_slot(id);
    return k >= 0 && k < BEN_NCOMMON ? d->common[k] : 0.0F;
}

// ref: m41:3e50 (the enemy's init: HP = VAL[3060] (+ VAL[3061] * D when it is not zero), -1 left alone) and m41:3678 (D = the difficulty table's [difficulty - 1][tier] entry; 0 outside 1..5 / 0..14)
// ref: the probe's enemy trace (BRAWL_PROBE_EMNODES): every node of the drawn model carries the kind's own value 3047 as its scale (the Goomba 1.2, the Primid and
// the Boom Primid 1.4, the Pacci 1.5, the Spaak, Boobas and Teckin 1); where the module applies it was not lifted. Claim brawl.enemy.model-scale.
f32 brawl_enemy_model_scale(const BrawlEnemyData *d)
{
    f32 s = d ? brawl_enemy_common(d, 3047) : 0.0F;
    return s > 0.0F ? s : 1.0F;
}

// ref: the probe's enemy attack parts (level 030001, D 2.5): the Primid's HardPunch 12 + 2.5 D = 18 damage, kbg 25 + 0.5 D = 26, bkb 120; its Sliding 6 + 2.4 D = 12,
// bkb 52 - D = 49; its Rush 1 + 0.3 D = 1 (truncated)
void brawl_enemy_hb_power(const BrawlEnemyHb *h, f32 D, f32 *damage, f32 *kbg, f32 *bkb, f32 *wkb)
{
    *damage = (f32)(s32)(h->damage + h->per_d[0] * D);
    *kbg = (f32)(s32)(h->kbg + h->per_d[1] * D);
    *bkb = (f32)(s32)(h->bkb + h->per_d[2] * D);
    *wkb = (f32)(s32)(h->wkb + h->per_d[3] * D);
}

f32 brawl_enemy_hp_at(const BrawlEnemyData *d, s32 difficulty, s32 tier)
{
    f32 hp = d->param[BEN_P_HP];
    if (hp == -1.0F) return hp;
    f32 dd = difficulty >= 1 && difficulty <= 5 && tier >= 0 && tier <= 14 ? d->hp_tier[difficulty - 1][tier] : 0.0F;
    if (d->param[BEN_P_HP_SCALE] != 0.0F) hp = hp + d->param[BEN_P_HP_SCALE] * dd;
    return hp;
}

f32 brawl_enemy_level_d(const BrawlEnemy *e, const BrawlEnemyData *d)
{
    return e->difficulty >= 1 && e->difficulty <= 5 && e->tier <= 14 ? d->hp_tier[e->difficulty - 1][e->tier] : 0.0F;
}

// ref: m41:3e50 (Enemy's init: LA-Float 1 / 3 the hit points, LA-Float 12 the difficulty entry D the AI's switch weights scale by: m41:2988c reads VAL[LA-Float 12])
void brawl_enemy_set_level(BrawlEnemy *e, const BrawlEnemyData *d, s32 difficulty, s32 tier)
{
    e->difficulty = (u8)(difficulty < 1 ? 1 : difficulty > 5 ? 5 : difficulty);
    e->tier = (u8)(tier < 0 ? 0 : tier > 14 ? 14 : tier);
    e->hp = brawl_enemy_hp_at(d, e->difficulty, e->tier);
    e->la_f[1] = e->la_f[3] = e->hp;
    e->la_f[12] = brawl_enemy_level_d(e, d);
}

bool brawl_enemy_is_boss(s32 kind) { return kind == BEN_KIND_TABUU; }

void brawl_enemy_boss_level(BrawlEnemy *e, const BrawlEnemyData *d, s32 sse)
{
    sse = sse < 1 ? 1 : sse > 5 ? 5 : sse;
    brawl_enemy_set_level(e, d, 4, 2 + 3 * (sse - 1));
}

void brawl_enemy_spawn(BrawlEnemy *e, const BrawlEnemyData *d, f32 x, f32 y, bool facing_right, u32 seed)
{
    memset(e, 0, sizeof *e);
    e->x = x, e->y = y;
    e->facing_right = facing_right;
    e->alive = 1;
    e->rng = seed;
    e->sub = -1;
    e->status = e->prev_status = -1;
    e->rate = e->rate_now = 1.0F;
    e->ai_cur = -2, e->ai_ma = -1, e->ai_pref = -1;
    for (u32 i = 0; i < d->nai && i < BEN_MAX_AI; i++)   // the AI records enabled at creation (m41:28e00 -> 2a4c0)
        if (d->ai[i].on0) e->ai_on[i >> 5] |= 1u << (i & 31);
    e->sx = x, e->sy = y;
    // ref: m41:3e50 (Enemy's init): the work variables' first values. LA-Basic 0 / 3 / 4 / 6 / 8 / 9 are -1 (LA-Basic 4 then holds the status's situation, m41:a2a4:
    // set at each status change, brawl_enemy_change_status), LA-Float 14 -1, LA-Float 6 |VAL[3049]|, LA-Float 10 / 11 / 13 the float maximum
    static const u8 kNeg[6] = { 0, 3, 4, 6, 8, 9 };
    for (u32 i = 0; i < 6; i++) e->la_i[kNeg[i]] = -1;
    e->la_f[14] = -1.0F;
    e->la_f[6] = brawl_enemy_common(d, 3049) < 0.0F ? -brawl_enemy_common(d, 3049) : brawl_enemy_common(d, 3049);
    e->la_f[10] = e->la_f[11] = e->la_f[13] = 3.4028235e38F;
    e->rot[0] = e->rot[4] = e->rot[8] = 1.0F;   // (the model unturned)
    e->parent = e->team_owner = -1;
    for (u32 i = 0; i < 8; i++) e->en_of[i] = -1;
    if (brawl_enemy_is_boss(d->kind)) brawl_enemy_boss_level(e, d, BEN_DEF_DIFFICULTY);
    else brawl_enemy_set_level(e, d, BEN_DEF_DIFFICULTY, BEN_DEF_TIER);
}

// ref: m41:fd44 (the damage motion's level from reaction frames: under VAL[3032] 0, VAL[3033] 1, VAL[3034] 2, else 3)
s32 brawl_enemy_damage_level(const BrawlEnemyData *d, f32 frames)
{
    return frames < brawl_enemy_common(d, 3032) ? 0 : frames < brawl_enemy_common(d, 3033) ? 1 : frames < brawl_enemy_common(d, 3034) ? 2 : 3;
}

// The hit. ref: m41:12100 (the enemy's damage update: the hit's damage comes off the hit points (m41:11cbc), then the reaction is chosen: the kill blow when they ran
// out, a flinch when the knockback is within the flinch limit (m41:118d0), else the launch (m41:108f8)); brawl_damage.c brawl_knockback_weight for the knockback
// (the fighters' formula: ((p/10 + p*d/20) * 200/(w+100) * 1.4 + 18) * kbg/100 + bkb). claims brawl.enemy.hp, brawl.enemy.death.
bool brawl_enemy_take_hit(BrawlEnemy *e, const BrawlEnemyData *d, const BrawlEnemyHit *h)
{
    if (!e->alive) return false;
    // ref: CommonAICheckDamageInvalidity (EnmCommon: RA-Bit 7 fires it): an enemy whose hit points word is -1 (the Jyakeel) takes no damage and no reaction; the AI's record 1 plays its spark
    if (d->param[BEN_P_HP] == -1.0F) {
        e->ra_b |= (1u << 7) | 1u;   // (RA-Bit 0 opens the AI's reaction window, where the record's priority -200 is)
        e->hitlag = (s16)(h->hitlag > 0 ? h->hitlag : 0);
        return true;
    }
    // percent: storeDamage(damage * IC[3066]) (m41:10270), the number the knockback formula reads
    e->damage += h->damage * brawl_enemy_common(d, 3066);
    // hit points: LA-Float[1] -= damage; at or under 1e-5 they are spent (LA-Bit[0]). -1: none, the hits never end it. A spent enemy is already marked: further hits
    // launch it again (m41:12100's first branch) until its reaction ends
    if (e->hp != -1.0F && !e->spent) {
        e->hp -= h->damage;
        if (e->hp <= 1.0e-5F) e->hp = 0.0F, e->spent = 1;
        e->la_f[1] = e->hp;
    }
    if (e->spent) e->la_b |= 1u;   // LA-Bit 0: CommonDamageProcEnd and CommonAICheckDeath read it
    // a boss: the damage and its hitlag only. Tabuu's scripts never enter a damage status (his damage records 4..7 run execs with no status) and his defeat is his own
    // record 3 on LA-Bit 0 (statusAnimCmd_AICheckDeathFlag -> 39 -> 40 Down -> 0); no knockback, no turn (claim brawl.tabuu.no-reaction, inferred from the scripts)
    if (brawl_enemy_is_boss(d->kind)) {
        // RA-Bit 2 (and 1 in the air) for his damage records 4..7: their execs raise his level once under 55% (65 23; claim brawl.tabuu.level-up), no status.
        // ref: m41:108f8 (the launch's bits): RA-Bit 0 opens the AI's late window (priority -200, where those records are) when the reaction has no frames, as
        // his has none, and LA-Bit 4 is cleared: only the damage statuses' scripts (CommonDamageProcInit / Proc) set LA-Bit 4, and he has none. An RA bit goes
        // with the status, so a blow that spends him inside an earlier hit's hitlag (the records not yet run) no longer leaves the window open into his
        // defeat's status 39, whose record 9 (priority 200) then never ran: he stood frozen with his gauge gone (the player's report; claim
        // brawl.tabuu.hit-window). Not the blow that spends him: his defeat is record 3's, which the window would hold off (inferred)
        if (!e->spent) e->ra_b |= 1u | (1u << 2) | (!e->ground ? 1u << 1 : 0u);
        e->la_b &= ~(1u << 4);
        e->hitlag = (s16)(h->hitlag > 0 ? h->hitlag : 0);
        e->kb = 0.0F;
        return true;
    }
    f32 p = e->damage, dm = h->damage;
    f32 kb = ((p / 10.0F + p * dm / 20.0F) * (200.0F / (kWeight + 100.0F)) * 1.4F + 18.0F) * h->kbg / 100.0F + h->bkb;
    if (h->wkb > 0.0F) kb = ((h->wkb * 10.0F * 1.4F * (200.0F / (kWeight + 100.0F))) / 20.0F + 18.0F) * h->kbg / 100.0F + h->bkb;
    s32 ang = h->angle == 361 ? (kb < 32.1F ? 0 : 44) : h->angle;   // (the Sakurai angle: flat under 32.1 knockback, 44 degrees above)
    e->facing_right = h->dir > 0.0F;   // it turns to the attacker
    e->hitlag = (s16)(h->hitlag > 0 ? h->hitlag : 0);
    // the flinch limit (IC[43037] = param words 43, 44: limit = 13 + 0.9 * D): a hit that does not out-knock it only flinches in place, unless it spent the hit points
    f32 dd = brawl_enemy_level_d(e, d);
    f32 limit = d->param[BEN_P_FLINCH] + (d->param[BEN_P_FLINCH_SCALE] != 0.0F ? d->param[BEN_P_FLINCH_SCALE] * dd : 0.0F);
    e->kb = kb;
    if (!e->spent && kb <= limit) {
        e->vx = 0.0F;
        if (e->vy > 0.0F) e->vy = 0.0F;
        e->hitstun = (s16)(kb * 0.4F);   // inferred (the flinch sets no reaction frames in the code, m41:118d0: hitstop and the motion; the status counts these)
        if (e->hitstun < 6) e->hitstun = 6;
        e->react = 0;
        e->hit_new = 1;
        e->ra_b |= 1u << 2;   // RA-Bit 2: damaged (CommonAICheckDamageGround / Air fire on it), LA-Bit 4: in a reaction (the AI's late window), LA-Basic 0 its frames
        e->la_b |= 1u << 4;
        e->la_i[0] = e->hitstun;
        e->la_i[10] = brawl_enemy_damage_level(d, kb * brawl_enemy_common(d, 3028));   // ref: m41:118d0 (the flinch's motion: m41:fd44 of knockback x VAL[3028])
        return true;
    }
    // ref: m41:108f8 (the launch): the log's knockback x VAL[3000] against a floor of VAL[3067] x the enemy's knockback scale VAL[3050] (its own block: the Primid 105,
    // the Big Primid 36.75): under it the floor, over it the floor + the rest x VAL[3068]; the reaction frames are that x VAL[3028] x VAL[3001], the speed that x VAL[3027]
    // x VAL[3003]. Not followed: the in-air scale VAL[3019] and the reaction-time scale VAL[3002] on their conditions (not read), the [log+0x58] case (x VAL[3064] = 1).
    f32 e1 = kb * brawl_enemy_common(d, 3000), floor = brawl_enemy_common(d, 3067) * brawl_enemy_common(d, 3050);
    f32 f29 = e1 < floor ? floor : floor + (e1 - floor) * brawl_enemy_common(d, 3068);
    f32 stun = f29 * brawl_enemy_common(d, 3028) * brawl_enemy_common(d, 3001);
    f32 sp = f29 * brawl_enemy_common(d, 3027) * brawl_enemy_common(d, 3003);
    if (e->spent) {
        // the kill blow (the same function's branch for a player's hit on an enemy whose hit points ran out): that knockback x VAL[3004] held to VAL[3005..3006]
        // (100..200), the reaction frames the enemy's own VAL[3051] (120), the speed it x VAL[3027] x VAL[3007] held to VAL[3008..3009] (2..5), then x VAL[3052] (0.7)
        f29 *= brawl_enemy_common(d, 3004);
        f32 lo = brawl_enemy_common(d, 3005), hi = brawl_enemy_common(d, 3006);
        f29 = f29 < lo ? lo : f29 > hi ? hi : f29;
        stun = brawl_enemy_common(d, 3051);
        sp = f29 * brawl_enemy_common(d, 3027) * brawl_enemy_common(d, 3007);
        lo = brawl_enemy_common(d, 3008), hi = brawl_enemy_common(d, 3009);
        sp = sp < lo ? lo : sp > hi ? hi : sp;
        sp *= brawl_enemy_common(d, 3052);
        if (ang > -20 && ang < 20) ang = 44;   // inferred: the kill blow sends it into the air
        // ref: m41:108f8 (the kill blow's branch for a player's hit): LA-Bit 1, the enemy's team becomes the attacker's: its damage statuses' CommonAICheckDamageBullet
        // (RA-Bit 2 with LA-Bit 1) takes it to the bullet status, whose flight hurts the other enemies (brawl_art_enemy.c). PB-B-SSE10; claim brawl.enemy.team-switch
        if (!h->by_enemy && !e->team) {
            e->team = 1;
            e->la_b |= 1u << 1;
            e->bul_dmg = h->damage, e->bul_kbg = h->kbg, e->bul_bkb = h->bkb, e->bul_ang = h->angle;
            e->bul_seen = 0;
        }
    }
    f32 c = 1.0F, s = 0.0F;
    // no libm in the sim: the few angles that matter by a small table (degrees -> cos / sin), linear between entries
    static const f32 kC[10] = { 1.0F, 0.9848F, 0.9397F, 0.8660F, 0.7660F, 0.6428F, 0.5000F, 0.3420F, 0.1736F, 0.0F };
    s32 a = ang < 0 ? -ang : ang;
    a %= 360;
    if (a > 180) a = 360 - a;
    bool upper = a > 90;
    if (upper) a = 180 - a;
    f32 pos = (f32)a / 10.0F;
    s32 i0 = (s32)pos > 9 ? 9 : (s32)pos, i1 = i0 + 1 > 9 ? 9 : i0 + 1;
    f32 fr = pos - (f32)i0;
    c = kC[i0] + (kC[i1] - kC[i0]) * fr;
    s = kC[9 - i0] + (kC[9 - (i1 > 9 ? 9 : i1)] - kC[9 - i0]) * fr;
    if (upper) c = -c;
    if (ang < 0) s = -s;
    e->vx = -h->dir * c * sp;
    e->vy = s * sp;
    e->hitstun = (s16)stun;
    if (e->hitstun < 6) e->hitstun = 6;
    e->react = e->spent ? 2 : 1;
    e->hit_new = 1;
    e->ra_b |= (1u << 2) | (e->vy > 0.0F || !e->ground ? 1u << 1 : 0u);   // (RA-Bit 1: the reaction is in the air -- launched up, or hit in the air: CommonAICheckDamageAir)
    e->la_b |= 1u << 4;
    e->la_i[0] = e->hitstun;
    // LA-Basic 10: which damage motion the damage status plays (m41:108f8: m41:fd44 of the reaction frames, cut at VAL[3032..3034] = 10 / 21 / 32)
    e->la_i[10] = brawl_enemy_damage_level(d, stun);
    return true;
}

// A subaction may put the same hitbox id up again at a later frame with another place and power (the Sword Primid's SwordAttackF: ids 0..2 at frame 13, again at
// 15, the blade swept forward): the one in force is the latest put up by the motion's frame. Before, the first was always taken, so the blade stayed at its frame-13
// track's end, 9 units short of the game's (R9-SSE-ENEMIES, level 100205's trace with its attack parts: 19.5..31 ahead at frame 16.5, ours 7..19).
const BrawlEnemyHb *brawl_enemy_hb(const BrawlEnemyData *d, s32 sub, s32 id, f32 frame)
{
    if (sub < 0 || (u32)sub >= d->nsub) return NULL;
    const BrawlEnemyHb *best = NULL;
    for (u32 i = 0; i < d->sub[sub].nhb; i++) {
        const BrawlEnemyHb *h = &d->sub[sub].hb[i];
        if (h->id != id) continue;
        if (!best) best = h;
        else if ((f32)h->frame <= frame && h->frame >= best->frame) best = h;
    }
    return best;
}

// The hitboxes the main script has up (hb_up: its 06 19 events, until its 06 03 / 06 04), each at its posed place for the motion's frame (the track from the
// frame it appears; past the track's end, its last place).
u32 brawl_enemy_hitboxes(const BrawlEnemy *e, const BrawlEnemyData *d, const f32 (*ltrk)[3], BrawlEnemyHitbox *out, u32 max)
{
    if (!e->alive || e->sub < 0 || !e->hb_up) return 0;
    u32 n = 0;
    for (s32 id = 0; id < 32 && n < max; id++) {
        if (!((e->hb_up >> id) & 1) || ((e->hit_seen >> id) & 1)) continue;
        const BrawlEnemyHb *h = brawl_enemy_hb(d, e->sub, id, e->frame);
        if (!h) continue;
        BrawlEnemyHitbox *o = &out[n++];
        o->line = 0, o->x0 = o->y0 = 0.0F;
        f32 side = e->facing_right ? 1.0F : -1.0F;
        if (h->ntrack && e->rot_on) {   // a turned model (the Killer's heading): the posed place through its orientation, about its feet
            s32 k = (s32)e->frame - h->frame;
            k = k < 0 ? 0 : k >= h->ntrack ? h->ntrack - 1 : k;
            f32 w[9];
            brawl_enemy_orient(e, w);
            const f32 *p = h->trk[k];
            o->x = e->x + w[0] * p[0] + w[1] * p[1] + w[2] * p[2];
            o->y = e->y + w[3] * p[0] + w[4] * p[1] + w[5] * p[2];
        } else if (h->nltrk && ltrk && h->prog) {   // a bit under the program nodes (Tabuu's SparkBit): its place turned by the attack's draw in PRX's frame
            s32 k = (s32)e->frame - h->frame;
            k = k < 0 ? 0 : k >= h->nltrk ? h->nltrk - 1 : k;
            f32 tn[2] = { 0.0F, 0.0F };
            brawl_enemy_prog_turns(e, d, tn);
            Vec3 p = brawl_enemy_prog_place(tn, h->prog_m, ltrk[h->ltrk + (u32)k], ltrk[h->ltrk + h->nltrk + (u32)k]);
            o->x = e->x + side * p.z;
            o->y = e->y + p.y;
        } else if (h->nltrk && ltrk) {   // a long blow or a line (Tabuu's): its whole track (a line's bone after it)
            s32 k = (s32)e->frame - h->frame;
            k = k < 0 ? 0 : k >= h->nltrk ? h->nltrk - 1 : k;
            o->x = e->x + side * ltrk[h->ltrk + (u32)k][2];
            o->y = e->y + ltrk[h->ltrk + (u32)k][1];
            if (h->line) {   // (a line: between the motion's frames by a straight line, as the game poses it at the motion's own frame; its bone after its places)
                f32 t = e->frame - (f32)h->frame;
                t = t < 0.0F ? 0.0F : t > (f32)(h->nltrk - 1) ? (f32)(h->nltrk - 1) : t;
                u32 k0 = (u32)t, k1 = k0 + 1 < h->nltrk ? k0 + 1 : k0;
                f32 u = t - (f32)k0;
                const f32 *p0 = ltrk[h->ltrk + k0], *p1 = ltrk[h->ltrk + k1], *q0 = ltrk[h->ltrk + h->nltrk + k0], *q1 = ltrk[h->ltrk + h->nltrk + k1];
                o->line = h->line;
                o->x = e->x + side * (p0[2] + u * (p1[2] - p0[2])), o->y = e->y + p0[1] + u * (p1[1] - p0[1]);
                o->x0 = e->x + side * (q0[2] + u * (q1[2] - q0[2])), o->y0 = e->y + q0[1] + u * (q1[1] - q0[1]);
            }
        } else if (h->ntrack) {   // the posed place: forward is the model's +z, up its y
            s32 k = (s32)e->frame - h->frame;
            k = k < 0 ? 0 : k >= h->ntrack ? h->ntrack - 1 : k;
            o->x = e->x + side * h->trk[k][2];
            o->y = e->y + h->trk[k][1];
        } else {   // (no model: the offset taken as forward and up from the body)
            o->x = e->x + side * (h->off[0] > 0.0F ? h->off[0] : -h->off[0] + 4.0F);
            o->y = e->y + 8.0F + h->off[1];
        }
        o->radius = h->radius;
        brawl_enemy_hb_power(h, e->la_f[12], &o->damage, &o->kbg, &o->bkb, &o->wkb);
        o->angle = h->angle, o->id = (s16)h->id, o->flags = h->flags, o->shield = h->shield, o->group = h->group, o->rehit = h->rehit;
    }
    return n;
}

// --- the model's rotation (PB-B-SSE10) ----------------------------------------------------------------------------
// Y(lr): the facing's quarter turn about y (model +z toward +x facing right, toward -x facing left): [[0 0 lr] [0 1 0] [-lr 0 0]].
static void m3_mul(const f32 a[9], const f32 b[9], f32 o[9])
{
    f32 t[9];
    for (u32 r = 0; r < 3; r++)
        for (u32 c = 0; c < 3; c++) t[3 * r + c] = a[3 * r] * b[c] + a[3 * r + 1] * b[3 + c] + a[3 * r + 2] * b[6 + c];
    memcpy(o, t, sizeof t);
}

static void m3_facing(bool right, f32 y[9])
{
    f32 lr = right ? 1.0F : -1.0F;
    const f32 m[9] = { 0.0F, 0.0F, lr, 0.0F, 1.0F, 0.0F, -lr, 0.0F, 0.0F };
    memcpy(y, m, sizeof m);
}

void brawl_enemy_orient(const BrawlEnemy *e, f32 w[9])
{
    f32 y[9];
    m3_facing(e->facing_right != 0, y);
    if (!e->rot_on) {
        memcpy(w, y, sizeof y);
        return;
    }
    m3_mul(y, e->rot, w);
}

void brawl_enemy_axis(const BrawlEnemy *e, s32 word, f32 out[3])
{
    f32 w[9];
    brawl_enemy_orient(e, w);
    s32 k = word - 35782;   // 0 -z, 1 -y, 2 -x, 3 +z, 4 +y, 5 +x
    s32 col = k == 0 || k == 3 ? 2 : k == 1 || k == 4 ? 1 : 0;
    f32 s = k < 3 ? -1.0F : 1.0F;
    if (k < 0 || k > 5) col = 2, s = 1.0F;
    for (u32 r = 0; r < 3; r++) out[r] = s * w[3 * r + col];
}

// Gram-Schmidt on R's columns: a run of small turns keeps it a rotation
static void m3_orthonormal(f32 m[9])
{
    f32 c0[3] = { m[0], m[3], m[6] }, c1[3] = { m[1], m[4], m[7] };
    f32 n = sm_sqrtf(c0[0] * c0[0] + c0[1] * c0[1] + c0[2] * c0[2]);
    if (n <= 1e-6F) return;
    for (u32 i = 0; i < 3; i++) c0[i] /= n;
    f32 d = c0[0] * c1[0] + c0[1] * c1[1] + c0[2] * c1[2];
    for (u32 i = 0; i < 3; i++) c1[i] -= d * c0[i];
    n = sm_sqrtf(c1[0] * c1[0] + c1[1] * c1[1] + c1[2] * c1[2]);
    if (n <= 1e-6F) return;
    for (u32 i = 0; i < 3; i++) c1[i] /= n;
    f32 c2[3] = { c0[1] * c1[2] - c0[2] * c1[1], c0[2] * c1[0] - c0[0] * c1[2], c0[0] * c1[1] - c0[1] * c1[0] };
    for (u32 r = 0; r < 3; r++) m[3 * r] = c0[r], m[3 * r + 1] = c1[r], m[3 * r + 2] = c2[r];
}

void brawl_enemy_rotate(BrawlEnemy *e, s32 axis, f32 deg, bool world)
{
    if (deg == 0.0F || axis < 0 || axis > 2) return;
    f32 s, c;
    brawl_sincos_rad(deg * 0.017453292F, &s, &c);
    f32 q[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (axis == 0) q[4] = c, q[5] = -s, q[7] = s, q[8] = c;
    else if (axis == 1) q[0] = c, q[2] = s, q[6] = -s, q[8] = c;
    else q[0] = c, q[1] = -s, q[3] = s, q[4] = c;
    if (world) {   // W' = Q W: R' = Y^T Q Y R
        f32 y[9], yt[9], t[9];
        m3_facing(e->facing_right != 0, y);
        for (u32 r = 0; r < 3; r++)
            for (u32 k = 0; k < 3; k++) yt[3 * r + k] = y[3 * k + r];
        m3_mul(yt, q, t);
        m3_mul(t, y, t);
        m3_mul(t, e->rot, e->rot);
    } else {
        m3_mul(e->rot, q, e->rot);
    }
    m3_orthonormal(e->rot);
    e->rot_on = 1;
}

void brawl_enemy_rot_keep(BrawlEnemy *e)
{
    // Y(lr)^T Y(-lr) is the half turn about y, diag(-1, 1, -1), whichever way it faces now
    for (u32 c = 0; c < 3; c++) e->rot[c] = -e->rot[c], e->rot[6 + c] = -e->rot[6 + c];
    e->rot_on = 1;
}
