// Ultimate effects (included by ult_vfx.c after the emitter helpers; no CMake edit). Presentation only: every value is read off the game's
// effect request logs (run_probe --fxlog) or fitted by eye to Eden frames, and marked as such. Claims: ult.vfx.burn-count, ult.vfx.dead-blast, ult.vfx.hit-sweat,
// ult.vfx.knockdown-crown, ult.vfx.freeze.

// ---- the burn / shock repeat count ---------------------------------------------------------------------------------------
// claim ult.vfx.burn-count (tier 4, five fire hits and two electric ones, request logs of ult30b): the victim's damage effect (SYS_DAMAGE_FIRE every 4 ticks,
// SYS_DAMAGE_ELEC every 8) repeats a number of times that follows the hit's DAMAGE, not its hitstun or the status: fire 3 times up to a 7.6 % hit (Luigi 7.56 and 6.55,
// Trail 6.05), 8 for Ike's 12.6 %, 13+ for Edge's two hits (3.78 and 13.23 %); electric 5 times for Pikachu's 7.56 % jolt and 16 for Ness's 13.86 % PK Thunder.
// Linear through those points (a guess between them): fire 3 + (d - 7.56), electric 5 + 1.75 (d - 7.56), at least 3 / 5, at most 24.
static u32 vcommon_burn_count(bool elec, f32 dmg)
{
    f32 n = elec ? 5.0F + 1.75F * (dmg - 7.56F) : 3.0F + (dmg - 7.56F);
    const f32 lo = elec ? 5.0F : 3.0F;
    if (getenv("SM_W31C_NOBURN")) return elec ? 5U : 3U;
    n = n < lo ? lo : n > 24.0F ? 24.0F : n;
    return (u32)(n + 0.5F);
}

static f32 envf(const char *name, f32 dflt);
// ULT-BLASTKO (claim ult.vfx.ko-evaluator): the KO blast (SYS_DEAD) is drawn by the effect evaluator from its own records, as every other set; the hand-fitted
// draws of rounds 31c / 32c / 33c below (the band's start, the streaks, the column, the star, the confetti) are kept for comparison only: $SM_ULTFX_KOOLD=1
static bool ult_ko_old(void)
{
    static int v = -1;
    if (v < 0) v = getenv("SM_ULTFX_KOOLD") != NULL;
    return v != 0;
}
// ---- the KO blast ----------------------------------------------------------------------------------------------------------
// claim ult.vfx.dead-blast (tier 4, one KO: ult30b/ko, request at 547 + frames 545-559): the game asks SYS_DEAD at the blast zone (world, size 1.19) with a rotation about
// z of -0.626 rad, and draws the effect as long diagonal streaks from the blast point toward the stage (frames 549-556: the white band is 54 degrees above horizontal at the
// bottom left corner, pos (-179.5, -140)). Our emitters' streaks are horizontal: the effect's own axis is vertical (90 - 35.9 = 54.1 degrees), so the draw turns every
// quad of the instance by 90 degrees + the request's z about its origin. The request's angle is a GUESS from the one sample: the direction from the blast point to a point
// 107 above the stage's centre (atan2(px, -(py - 107)) gives -0.6266 there), so the streaks lead inward from every side.
#define VCOMMON_DEAD_AIM_Y 107.0F
static f32 vcommon_dead_rot(f32 px, f32 py)
{
    return atan2f(px, -(py - envf("SM_W31C_DEADAIM", VCOMMON_DEAD_AIM_Y)));
}

// After an instance's emitters were drawn into `dl` (vertices from nv0): the KO blast's turn.
static void vcommon_post(const UltVfx *u, const UvPkg *p, const UvInst *in, const f32 pos[3], VfxDrawList *dl, u32 nv0)
{
    if (in->art || in->amb || in->handle < 0) return;
    if (strcmp(p->eff->h[in->handle].name, "SYS_DEAD") || !getenv("SM_W31C_POSTTURN")) return;   // (PB-KOFX: the streaks turn themselves by the request's z, ult_vfx_ko_streaks.inc; the others are round or radial)
    const f32 th = 1.5707963F + in->rot[2] * 0.017453293F, c = cosf(th), s = sinf(th);
    for (u32 k = nv0; k < dl->nv; k++) {
        f32 *q = dl->v[k].pos;
        const f32 dx = q[0] - pos[0], dy = q[1] - pos[1];
        q[0] = pos[0] + dx * c - dy * s;
        q[1] = pos[1] + dx * s + dy * c;
    }
    (void)u;
}

// An emitter's start frame (record word 0x808) is not always a delay: the KO blast's big band (dead1, dead1_Center, deadflare1: start 9) is full size 6 ticks after the request
// (ult30b/ko 553), so those draw from the first frame (claim ult.vfx.dead-blast).
static void vcommon_start(const char *set, const char *emitter, u32 *start)
{
    if (!strcmp(set, "SYS_DEAD") && !strncmp(emitter, "dead", 4) && ult_ko_old()) *start = (u32)envf("SM_W31C_DEADSTART", 0.0F);
}

// ---- the knockdown's crown and ring ---------------------------------------------------------------------------------------------------
// claim ult.vfx.knockdown-crown (tier 4, by eye, ult30c/tumble 513-530, Fox's knockdown at 512): the game's SYS_CROWN (asked at the top joint, size 1, with SYS_DOWN_SMOKE) is a fan of
// coloured spikes (yellow, pink, green, cyan in turn) rising about 1.2 fighter heights from the feet over +-70 degrees at the 3rd tick, shrinking and fading by the 11th, under a
// flat white ring that opens from the feet to about two fighter widths between the 3rd and the 16th. The set's own emitters (spike sheets of ef_cmn_impact08, rotated by words
// the generic path does not read: they drew nothing) are not drawn; the first of them draws this stand-in for the whole set.
// PT1230 (claim ult.vfx.crown-meshes): retired. The set's emitters are mesh emitters (crown1..3 on p_cmncrown_crown1 / _crown2, wind1 on p_cmncrown_wind1, impact1)
// and the record path draws them now as the game does (sp_donkey_ground 761 .. 771 side by side: the yellow spikes, then the pink, green and cyan crowns and the
// white ring, at the game's size); this camera-facing fan was the playtest's "green and purple triangular prism at the fighter's origin" (2026-12-30, mario-fox 6,
// donkeykong-fox 4). SM_W31C_CROWN=1: the stand-in again.
static bool vcommon_draw_crown(const UltVfx *u, const UvPkg *p, const UvInst *in, const f32 pos[3], const UltEffEmitter *m, const VfxView *view, VfxDrawList *dl)
{
    if (in->art || in->amb || in->handle < 0 || strcmp(p->eff->h[in->handle].name, "SYS_CROWN") || !getenv("SM_W31C_CROWN")) return false;
    if (strcmp(m->name, "crown1_back")) return true;
    const f32 R[3] = { view->inv_view[0][0], view->inv_view[1][0], view->inv_view[2][0] };
    const f32 U[3] = { view->inv_view[0][1], view->inv_view[1][1], view->inv_view[2][1] };
    const f32 age = (f32)in->age, size = in->scale / u->unit, H = envf("SM_W31C_CROWNH", 13.0F) * size;
    VfxState st = vfx_state_default();
    st.blend = VFX_BLEND_ALPHA;
    st.flags = 0;
    static const f32 kCol[4][3] = { { 1.0F, 0.95F, 0.3F }, { 1.0F, 0.55F, 0.85F }, { 0.55F, 1.0F, 0.4F }, { 0.4F, 0.85F, 1.0F } };
    const f32 uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    if (age < 11.0F) {   // the spikes
        const f32 fade = age < 7.0F ? 1.0F : 1.0F - (age - 7.0F) / 4.0F, len = H * (1.0F - 0.05F * age), wid = 0.1F * H;
        const int N = 11;
        for (int k = 0; k < N; k++) {
            const f32 th = ((f32)k - (f32)(N - 1) * 0.5F) * (2.44F / (f32)(N - 1)) * (age < 3.0F ? (age + 1.0F) / 4.0F : 1.0F);   // (+-70 degrees, opening over the first ticks)
            const f32 l = len * (0.75F + 0.25F * cosf(th * 2.0F)), dx = sinf(th), dy = cosf(th);
            u8 pr[4][4], en[4][4];
            for (int q = 0; q < 4; q++) {
                pr[q][0] = u8c(0.25F + 0.75F * kCol[k & 3][0]), pr[q][1] = u8c(0.25F + 0.75F * kCol[k & 3][1]), pr[q][2] = u8c(0.25F + 0.75F * kCol[k & 3][2]), pr[q][3] = u8c(fade);
                memset(en[q], 0, 4);
            }
            f32 P[4][3];
            for (int a = 0; a < 3; a++) {
                P[0][a] = pos[a] + R[a] * (-dy * wid) + U[a] * (dx * wid);
                P[1][a] = pos[a] + R[a] * (dy * wid) + U[a] * (-dx * wid);
                P[2][a] = pos[a] + R[a] * (dx * l) + U[a] * (dy * l);
                P[3][a] = P[2][a];
            }
            f32 UVk[4][2];
            memcpy(UVk, uv, sizeof UVk);
            vfx_dl_quad(dl, &st, P, UVk, pr, en);
        }
    }
    if (age >= 2.0F && age < 16.0F) {   // the ring: an ellipse of 24 segments
        const f32 t = (age - 2.0F) / 14.0F, r = H * (0.5F + 0.9F * t), th0 = 0.05F * H * (1.0F - 0.5F * t), a = 1.0F - t * t;
        const int M = 24;
        for (int j = 0; j < M; j++) {
            const f32 a0 = 6.2831853F * (f32)j / (f32)M, a1 = 6.2831853F * (f32)(j + 1) / (f32)M;
            f32 P[4][3];
            u8 pr[4][4], en[4][4];
            for (int a2 = 0; a2 < 3; a2++) {
                P[0][a2] = pos[a2] + R[a2] * (cosf(a0) * (r + th0)) + U[a2] * (sinf(a0) * (r + th0) * 0.22F);
                P[1][a2] = pos[a2] + R[a2] * (cosf(a1) * (r + th0)) + U[a2] * (sinf(a1) * (r + th0) * 0.22F);
                P[2][a2] = pos[a2] + R[a2] * (cosf(a1) * (r - th0)) + U[a2] * (sinf(a1) * (r - th0) * 0.22F);
                P[3][a2] = pos[a2] + R[a2] * (cosf(a0) * (r - th0)) + U[a2] * (sinf(a0) * (r - th0) * 0.22F);
            }
            for (int q = 0; q < 4; q++) {
                pr[q][0] = pr[q][1] = pr[q][2] = 255, pr[q][3] = u8c(a);
                memset(en[q], 0, 4);
            }
            f32 UVk[4][2];
            memcpy(UVk, uv, sizeof UVk);
            vfx_dl_quad(dl, &st, P, UVk, pr, en);
        }
    }
    return true;
}

// ---- SYS_HIT_SWEAT: the rule is lifted now (ult_vfx_rules.h ult_vfx_sweat_attr / ult_vfx_sweat_roll, claim ult.vfx.hit-sweat) -----------------------------------

// ---- the freeze ----------------------------------------------------------------------------------------------------------------
// claim ult.vfx.freeze (tier 4, run_probe --fxlog + frames of sp_popo_blizzard_hit, ult31c): the victim's ICE status (203) starts SYS_ICE as a follower on the joint 0x031d39a761
// (offset 0, 0, 1.2; size 0.906 on Fox: one fighter, not derived), one tick before the trace shows the status; the exit into ICE_JUMP (204, 49 ticks later: 395 -> 444) removes it
// and asks SYS_FREEZER (the break: a white spiky flash and ice fragments) on the same joint, size 1.3588 = 1.5 x the first, beside the script's jump smoke.
// ---- Hero's critical forward smash ------------------------------------------------------------------------------------------------
// claim ult.vfx.brave-swordflare (tier 4, sp_brave_crit_f, ult30b/crit): with the critical flag (work flag 0xE6) the forward smash asks BRAVE_SWORDFLARE1 as a follower on the joint
// 0x0613f917e1, rotation z -90, size 1, on motion frame 15 (the tick before the boxes' frame 16; request 405, trace 406; ours starts when the sim raises the flag, 2 ticks later) and kills it on frame 28 (request 428): the script does not
// ask for it. Up and down smash unmeasured.
static void vcommon_brave_crit(const UvEmitter *c, const World *w, const Entity *e, const UltExt *x, s32 st)
{
    if (st != UST_ATTACK_S4 || !ult_iflag(x, 0xE6) || strcmp(ult_char(w, e)->base.name, "brave") || getenv("SM_W31C_NOFLARE")) return;
    if (x->frame > 16.0F && x->frame < 16.015F) {   // (the sim raises the flag at the boxes' frame 16, the game asks one frame earlier: ours is 2 ticks late, the hitlag creeps the frame by 0.01 a tick)
        s_force_rot[2] = -90.0F;
        emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("brave_swordflare1"), 0x0613f917e1ull, 0, 0, 0, 1.0F);
        s_force_rot[2] = 0.0F;
    }
    if (x->frame == 28.0F) emit_fx(c, UC_OFF_KIND, 0, ult_hash40("brave_swordflare1"), 0, 0, 0, 0, 0);
}

static void vcommon_status_fx(const UvEmitter *c, const World *w, const Entity *e, const UltExt *x, s32 st, bool entered)
{
    vcommon_brave_crit(c, w, e, x, st);
    // R10-U-CHARS (claim ult.reflet.sword-revival-fx): the Levin Sword's return (RESURRECTION_THUNDERSWORD 504) asks REFLET_THUNDERSWOED_REVIVAL as a follower on
    // the `sword` joint, size 1, no offset or rotation, the record before the trace shows 504 (fx sweep reflet 2718 / 2719); its status code asks it (no effect script
    // has it). In the game's frames it is the yellow glow round Robin and the white crescent that sweeps him (sp_reflet_pt_bookthrow 830 .. 832). SM_ULTFX_NOREVIVALFX=1: none
    if (entered && st == 504 && !strcmp(ult_char(w, e)->base.name, "reflet") && !getenv("SM_ULTFX_NOREVIVALFX"))
        emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("reflet_thunderswoed_revival"), 0x059ae5c70full, 0, 0, 0, 1.0F);
    if (!entered) return;
    if (st == 203) emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_ice"), UB_STEEL_HAND, 0, 0, 1.2F, envf("SM_W31C_ICESIZE", 0.90588F * 1.15F));   // (1.15: a by-eye factor against the game's block, sp_trail_thunder_hit 615 (PT-U-MISC1). The 3.6 it was drew a sheet six fighters wide: the 2026-12-19 playtest's lucas-fox note 1, Lucas's PK Freeze on Fox. The block still draws faint and dark where the game's is a bright crystal, see claim ult.vfx.freeze)
    if (st == 204) {
        emit_fx(c, UC_OFF_KIND, 0, ult_hash40("sys_ice"), 0, 0, 0, 0, 0);
        emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_freezer"), UB_STEEL_HAND, 0, 0, 1.2F, envf("SM_W31C_ICESIZE", 0.90588F * 1.15F) * 1.5F);
    }
}
