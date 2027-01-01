// ult_ft_tantan_art.inc — Min Min's arm articles (research/ultimate/status_interpreter.md section 50b). Included by ult_article.c after ult_ft_reflet_art.inc.
//
// What the recordings show (sp_tantan_side / _air / _charge; claims ult.tantan.arm-*):
//  - the fighter's interpreted attack code (ATTACK_WAIT and its helpers) generates the rope (tantan_spiralleft / _right) and changes its status to SHOOT (1); the rope makes its fist (tantan_punch1 .. 3: the
//    arm kind in the work int 0x100000D0 for the right arm (2 the Dragon, its fist the punch3 with a ring; 1 Megawatt, punch2; 0 Ram Ram, punch1: the down special cycles them, ult_ft_tantan.c) in the same record, so the pair is listed from the record of the generate (ids 0, 1);
//  - the fist's place is the rope's root plus a reach along the facing that is a function of the fist's motion frame (the rope's chain is simulated by the game: the sim reads the reach off the traces
//    as a table of whole frames, linear between them, which is also why a hit stop (the frame advancing 1/44 of a record) creeps the fist a 44th of a frame's step per record), then held; the
//    fist turns to BACK (1) three frames after the reach ends and the rope to REWIND (3) in the same record; BACK moves the fist a constant step toward the root per frame;
//  - the fist's box is its motion's game script on the node cakram1 of its model (a node at (-2.2796, 0, -1.7495) in the model's space, the script's offset along the node's turn).
enum { TM_REACH_MAX = 13 };
typedef struct TmRegime {
    f32 reach[TM_REACH_MAX];   // the reach beyond the start, at whole frames 0 .. n
    s32 n;                     // frames of the reach; the fist holds 3 frames, then turns back
    f32 back;                  // BACK: the step per frame toward the root
} TmRegime;
static const TmRegime kTmRegime[5] = {
    { { 0.0F, 8.4477F, 16.9436F, 23.0103F, 27.5300F, 30.9137F, 33.4767F, 35.4250F, 36.8914F }, 8, 3.5907F },   // 0: the side special on the ground (sp_tantan_side)
    { { 0.0F, 8.365F, 16.776F, 22.780F, 27.078F, 30.157F, 32.366F, 33.955F, 33.955F }, 7, 3.653F },     // 1: ... in the air (sp_tantan_air)
    { { 0.0F, 8.400F, 16.826F, 22.533F, 26.231F, 28.699F, 30.341F, 30.341F, 30.341F }, 6, 3.6535F },    // 2: the neutral special held (sp_tantan_charge)
    { { -4.02F, 0.215F, 4.45F, 8.685F, 12.92F, 17.155F, 17.155F, 17.155F, 17.155F }, 5, 0.62F },         // 3: the left arm's fist of the forward smash: from 11.28 beyond the root, 4.235 a frame (sp_tantan_fsmash_hit 342 .. 343, 576 .. 581; claim ult.tantan.punch1-reach)
    // 4: the left arm's fist of an aerial (sp_tantan_smash 802 .. 822, claim ult.tantan.air-left-reach): the same start and 4.235 a frame, then 2.688, 1.561, 0.950 and still: 35.06 beyond the start at
    // frame 11 (its motion frame holds at 10); the hold ends with the owner's landing (tm_air_left_end), BACK 4.524 a frame
    { { -4.02F, 0.215F, 4.45F, 8.685F, 12.92F, 17.155F, 21.39F, 25.625F, 29.86F, 32.548F, 34.109F, 35.059F, 35.059F }, 11, 4.524F },
};
#define TM_UP 6   // the regime of the up special's arms (ult_ft_tantan_art_special_hi.inc)
static void tm_up_act(World *w, Entity *e);
static void tm_up_move(World *w, Entity *e);
static void tm_up_made(World *w, Entity *owner, Entity *rope, Entity *fist);
#define TM_START 15.3F   // the fist at the rope's root plus this at its frame 0
#define TM_HOLD 3        // frames held at the end of the reach before BACK
// The Megawatt arm's fist (the right arm after one swap, the weapon tantan_punch2; claim ult.tantan.arm-megawatt). It runs through the regime 3 plumbing (the left fist's: counted from the rope's root of the
// made record, a hit holds it, BACK after a fixed time) with these tables. It is made 9.199 beyond the root (the Dragon's 15.3, the Ram Ram's 11.28) and flies at a constant world step per record
// (2.1885 the short punch of the neutral special, sp_tantan_w48c_charge1 554 .. 571; 2.176 the long one in the air, _air1 1582 .. 1600), then slows by 0.67 a record over four; the fist turns BACK
// 26 / 27 records after the make and steps home 3.581 / 4.105 a record; the pair is gone 9 records after BACK. A hit on the record after the make (the ground long punch, _side1 583)
// holds it where that record has it (11.36 beyond the made root), its motion frame creeping through the victim's stop (claim ult.tantan.fist-stop) to 2, where BACK starts; it is gone 11
// records later.
static const f32 kTmMwStart = 9.199F;
typedef struct TmMw {
    f32 step;       // the world step per record of the linear flight
    s32 nlin;       // records of it
    f32 dec[5];     // then the slowing steps (ratio about 0.67 .. 0.72)
    s32 ndec;
    s32 turn;       // records after the make at which the fist turns BACK
    f32 back;       // BACK: the step home per record
    s32 gone;       // records after BACK that the pair is gone (the fist is home)
} TmMw;
// mode 0 the short punch (the neutral special held, sp_tantan_w48c_charge1), 1 the long one in the air (_air1 1582), 2 the long one on the ground (_free1 556: 16 steps of 2.161, five slowing
// steps, BACK 30 records after the make at 3.546 a record, gone 11 records later)
static const TmMw kTmMw[3] = {
    { 2.1885F, 13, { 1.467F, 0.983F, 0.659F, 0.442F, 0.0F }, 4, 26, 3.581F, 9 },
    { 2.176F, 14, { 1.459F, 0.999F, 0.646F, 0.435F, 0.0F }, 4, 27, 4.105F, 9 },
    { 2.161F, 16, { 1.548F, 1.109F, 0.795F, 0.570F, 0.408F }, 5, 30, 3.546F, 11 },
};
static f32 tm_mw_free(f32 f, s32 mode)
{
    const TmMw *m = &kTmMw[mode];
    s32 k = (s32)f;
    f32 d = 0.0F;
    for (s32 i = 0; i < k && i < m->nlin + m->ndec; i++) d += i < m->nlin ? m->step : m->dec[i - m->nlin];
    if (k < m->nlin + m->ndec) d += (k < m->nlin ? m->step : m->dec[k - m->nlin]) * (f - (f32)k);
    return d;
}
static s32 tm_mw_mode(const UltArticle *a) { return a->bl_back ? 0 : a->air ? 1 : 2; }
static s32 tm_mw_turn(const UltArticle *a) { return kTmMw[tm_mw_mode(a)].turn; }
static f32 tm_mw_back(const UltArticle *a) { return kTmMw[tm_mw_mode(a)].back; }
static s32 tm_mw_gone(const UltArticle *a) { return a->pkw[6] ? 11 : kTmMw[tm_mw_mode(a)].gone; }   // (pkw[6]: the hit flag, TM_L_HIT)
static const f32 kTmMwBackHit[10] = { -0.066F, 0.066F, 0.086F, 0.172F, 0.211F, 0.222F, 0.226F, 0.224F, 0.224F, 0.230F };
// the ring (the third right arm's: thrown from the fist's node at the end of the reach, claim ult.tantan.ring-flight): a constant speed (6.188 / 7.858 / 6.410 by regime: the game's
// REWIND_SPEED, read off the records) along a heading that starts 30 degrees up from the facing and turns toward a target about the rope's root, at 0.4727 of the angle left, at most 33.0 a record
static const f32 kTmRingSpeed[3] = { 6.188F, 7.858F, 6.410F };
#define TM_RING_K 0.4727F
#define TM_RING_TAU 33.0F
#define TM_RING_TX 7.05F   // the target: this far along the facing from the rope's root ...
#define TM_RING_TY 3.43F   // ... and this far above it
#define TM_RING_H(a) ((a)->pkf[2])   // the ring's heading, degrees

static bool tms_kind(s32 k) { return k == ULT_WK_TANTAN_SPIRALLEFT || k == ULT_WK_TANTAN_SPIRALRIGHT; }
static bool tmp_kind(s32 k) { return k >= ULT_WK_TANTAN_PUNCH1 && k <= ULT_WK_TANTAN_PUNCH3; }
static bool tms_kind_(s32 k) { return tms_kind(k); }
static void tm_ring_make(World *w, Entity *fist);
// the rope of a fist's pair (its side: SPIRALRIGHT is the right arm, whatever kind of fist it holds)
static const Entity *tm_find_c(const World *w, const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || ult_cart(x)->ended) continue;
        if (x->art.id == (u32)a->pkw[1] && tms_kind(x->art.kind)) return x;
    }
    return NULL;
}
// the fist's news to the fighter (the game's link event handler sets these work flags): the fist turns back, and is home
static void tm_owner_flag(World *w, const Entity *fist, bool rewind, bool on)
{
    Entity *own = world_entity((World *)w, fist->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    const Entity *rope = tm_find_c(w, fist);
    bool right = rope ? rope->art.kind == ULT_WK_TANTAN_SPIRALRIGHT : (fist->art.kind == ULT_WK_TANTAN_PUNCH3 || fist->art.kind == ULT_WK_TANTAN_PUNCH2);   // (the right arm's fist is any of the three, by the arm kind: claim ult.tantan.arm-swap)
    char nm[80];
    snprintf(nm, sizeof nm, "FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_%s_%s", rewind ? "REWIND" : "BACK_PUNCH", right ? "R" : "L");
    bool ok;
    u32 id = ult_lua_cval(nm, &ok);
    if (ok) (void)ult_wk_set_flag(ult_ext(own), id, on);
}
// the fists' and the ring's instance flags that their scripts read (the regime stands for the work the spiral's C++ fills in): FLAG_AIR, FLAG_BOUND; the ring's IS_AIR and IS_LONG
static bool tm_flag(const Entity *e, u32 id, bool *val)
{
    static u32 s_air, s_bound, s_rair, s_rlong;
    static bool s_init;
    if (!s_init) {
        bool ok;
        s_air = ult_lua_cval("WEAPON_TANTAN_PUNCH1_INSTANCE_WORK_ID_FLAG_AIR", &ok);
        s_bound = ult_lua_cval("WEAPON_TANTAN_PUNCH1_INSTANCE_WORK_ID_FLAG_BOUND", &ok);
        s_rair = ult_lua_cval("WEAPON_TANTAN_RING_INSTANCE_WORK_ID_FLAG_IS_AIR", &ok);
        s_rlong = ult_lua_cval("WEAPON_TANTAN_RING_INSTANCE_WORK_ID_FLAG_IS_LONG", &ok);
        s_init = true;
    }
    const UltArticle *a = ult_cart(e);
    s32 rg = a->pkw[0];
    if (e->art.kind == ULT_WK_TANTAN_RING) {
        if (id == s_rair) { *val = rg == 1; return true; }
        if (id == s_rlong) { *val = rg != 2; return true; }
        return false;
    }
    if (id == s_air) { *val = rg == 1 || rg == 4 || (e->art.kind == ULT_WK_TANTAN_PUNCH2 && a->air); return true; }   // (the Megawatt arm runs as regime 3 in the air too)
    if (id == s_bound) { *val = a->status == ULT_WS_TM_PUNCH_BOUND; return true; }
    return false;
}
static bool tm_kind(s32 k) { return tms_kind(k) || tmp_kind(k) || k == ULT_WK_TANTAN_RING; }

#define TM_REGIME(a) ((a)->pkw[0])
#define TM_PAIR(a) ((a)->pkw[1])   // the pair's art.id

static Entity *tm_find(World *w, const Entity *e, bool want_spiral)
{
    UltArticle *a = ult_art((Entity *)e);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || ult_cart(x)->ended) continue;
        if (x->art.id != (u32)TM_PAIR(a)) continue;
        if (want_spiral ? tms_kind(x->art.kind) : tmp_kind(x->art.kind)) return x;
    }
    return NULL;
}

// the other article of an arm's pair (ult_ft_tantan_art.h)
const Entity *ult_tantan_pair(const World *w, const Entity *e, bool *right)
{
    if (!e || e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !(tms_kind(e->art.kind) || tmp_kind(e->art.kind))) return NULL;
    const UltArticle *a = ult_cart(e);
    const bool rope = tms_kind(e->art.kind), grab = TM_REGIME(a) == 5;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *x = &w->entities[i];
        if (x == e || x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || ult_cart(x)->ended || x->art.spawner != e->art.spawner) continue;
        if (rope ? !tmp_kind(x->art.kind) : !tms_kind(x->art.kind)) continue;
        const UltArticle *b = ult_cart(x);
        if (grab ? TM_REGIME(b) == 5 && b->pkw[3] == (a->pkw[3] ^ 1) : TM_REGIME(b) != 5 && x->art.id == (u32)TM_PAIR(a)) {
            if (right) *right = (rope ? e : x)->art.kind == ULT_WK_TANTAN_SPIRALRIGHT;
            return x;
        }
    }
    return NULL;
}

// the rope's root: a joint of the owner's upper body
static Vec3 tm_root(World *w, const Entity *owner, bool right)
{
    Vec3 p = owner->posture.pos;
    static const u64 kJ[2] = { 0, 0 };
    (void)kJ;
    Vec3 j;
    // (the rope's root is the arm's shoulder1 joint: aaa0a8627 for the right rope, a7e4bb9f8 for the left; the dump of the game's joint matrices of sp_tantan_swap 576 .. 582 puts it at the traced
    // place to 0.001 once the partial's set starts at the waist's parent; claim ult.tantan.rope-root)
    if (ult_joint_world(w, owner, right ? 0xaaa0a8627ULL : 0xa7e4bb9f8ULL, &j)) p = v3(j.x, j.y, 0.0F);   // (the article lies in the plane)
    return p;
}

static void tm_play(World *w, Entity *e, u64 motion, u64 script_hash)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    const UltWeaponDef *d = weapon_def(e->art.kind);
    a->motion = motion;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = 0;
    u64 ag = d ? ult_hash40(d->agent) : 0;
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].agent == ag && c->ascripts[i].name == script_hash) s = c->ascripts[i].script;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
}

// the arm goes out behind him (ATTACK_BEHIND_L / _R): the pair faces the other way
static bool tm_behind(const Entity *owner, bool right)
{
    bool ok, v = false;
    u32 id = ult_lua_cval(right ? "FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_BEHIND_R" : "FIGHTER_TANTAN_INSTANCE_WORK_ID_FLAG_ATTACK_BEHIND_L", &ok);
    return ok && ult_wk_get_flag(ult_cext(owner), id, &v) && v;
}

// the left arm's short moves (the tilts: attack_short_start_l / attack_short_l) make the weapon motion attack_short too, with the left arm's reach (regime 3); its
// script is the short punch's, here with damage 8 (sp_tantan_tilt 340; claim ult.tantan.short-left)
static bool tm_short_left(const World *w, const Entity *owner)
{
    static const char *const kShortL[2] = { "attack_short_start_l", "attack_short_l" };
    for (int i = 0; i < 2; i++)
        if (ult_cext(owner)->part_motion >= 0 && ult_cext(owner)->part_slot && ult_cext(owner)->part_motion == (s32)ult_motion_index(ult_char(w, owner), ult_hash40(kShortL[i]))) return true;
    return false;
}

// the neutral special released after a hold (the work flag ATTACK_CHARGE of the hold's start): the short punch, regime 2
static bool tm_charged(const World *w, const Entity *owner)
{
    // the arm moves of the short punch (attack_short_start_r / attack_short_r: the neutral special, held or tapped): the fist is the short one (regime 2: weapon motion attack_short, the
    // script with damage 5 / kbg 95; claim ult.tantan.short-punch, sp_tantan_charge 334)
    static const char *const kShort[2] = { "attack_short_start_r", "attack_short_r" };
    for (int i = 0; i < 2; i++)
        if (ult_cext(owner)->part_motion >= 0 && ult_cext(owner)->part_slot && ult_cext(owner)->part_motion == (s32)ult_motion_index(ult_char(w, owner), ult_hash40(kShort[i]))) return true;
    bool ok;
    f32 v = 0.0F;
    u32 id = ult_lua_cval("FIGHTER_TANTAN_INSTANCE_WORK_ID_FLOAT_ATTACK_RESTART_FRAME", &ok);   // (set at the hold's start from the arm motion's frame, cleared when a new attack starts)
    return ok && ult_wk_get_float(ult_cext(owner), id, &v) && v > 0.0F;
}

static void tm_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    bool behind = tms_kind(d->kind) && tm_behind(owner, d->kind == ULT_WK_TANTAN_SPIRALRIGHT);
    const bool up = tms_kind(d->kind) && ult_cext(owner)->status >= 500 && ult_cext(owner)->status <= 505;   // (SPECIAL_HI_GROUND .. _AIR_END: the up special's arms, claim ult.w52e.up-arms)
    f32 lr = behind ? -(f32)owner->posture.facing : (f32)owner->posture.facing;
    e->posture.facing = behind ? -owner->posture.facing : owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    a->air = owner->situation != SM_GROUND;
    a->init_life = a->life = 0;
    e->art.life = 0.0F;
    e->situation = SM_GROUND;
    a->speed[0] = a->speed[1] = 0.0F;
    if (tms_kind(d->kind)) {
        bool right = d->kind == ULT_WK_TANTAN_SPIRALRIGHT;
        Vec3 r = tm_root(w, owner, right);
        e->posture.pos = e->posture.pos_prev = r;
        a->frame = 12.0F;
        a->rate = 1.0F;
        a->motion = 0x647c02d3bULL;
        // its fist, in the same record
        s32 pk = 0;
        bool g = ult_wk_get_int(ult_cext(owner), right ? 0x100000D0u : 0x100000D1u, &pk);
        (void)g;
        s32 pkind = right ? ULT_WK_TANTAN_PUNCH1 + (g && pk >= 0 && pk <= 2 ? pk : 2) : ULT_WK_TANTAN_PUNCH1;   // (the right arm's weapon is GENERATE_ARTICLE_PUNCH1 + PUNCH_KIND_R, claim ult.tantan.arm-swap)
        const UltWeaponDef *pd = weapon_def(pkind);
        Entity *f = pd ? article_spawn(w, entity_game(w, owner), owner, pkind, 0, pd->flags) : NULL;
        if (f) {
            f->art.id = next_item_id(w);
            f->fighter.chr = owner->fighter.chr;
            f->fighter.port = -1;
            UltArticle *fa = ult_art(f);
            fa->hit_victim = fa->shield_victim = fa->clank_other = -1;
            fa->power_mul = fa->speed_mul = 1.0F;
            fa->visible = 1;
            fa->rate = 1.0F;
            f->posture.facing = e->posture.facing;
            fa->born = w->tick;
            fa->fresh = 1;
            fa->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
            fa->pkf[6] = r.y;
            fa->pkf[4] = behind ? 1.0F : 0.0F;   // (regime 4: made behind her, see tm_air_left_end)
            fa->pkf[5] = r.x;   // (the rope's root of the made record: the left fist's held place counts from it)
            TM_PAIR(fa) = (s32)e->art.id;
            TM_PAIR(a) = (s32)f->art.id;
            fa->air = a->air;
            fa->bl_back = right ? ((pk == 0 || pk == 1) && tm_charged(w, owner)) : tm_short_left(w, owner);   // (the right arm as Ram Ram (kind 0) is the same fist as the left: the neutral special's short punch is its short move; the Megawatt's short punch is its own, regime 3 of kTmRegime above)   // (the left arm's short move: the tilts, claim ult.tantan.short-left)
            { const bool lp = !right || pk == 0, mw = right && pk == 1;   // (the left fist's reach tables serve the Ram Ram right arm too, claim ult.tantan.arm-ram; the Megawatt's own tables, claim ult.tantan.arm-megawatt)
                TM_REGIME(fa) = (lp && !a->air) || mw ? 3 : lp && !fa->bl_back ? 4 : a->air ? 1 : tm_charged(w, owner) ? 2 : 0; }   // (the left arm's fist: its own reach, regime 3)
            f->posture.pos = f->posture.pos_prev = v3(r.x + lr * (f->art.kind == ULT_WK_TANTAN_PUNCH2 ? kTmMwStart : TM_START + kTmRegime[TM_REGIME(fa)].reach[0]), r.y, r.z);   // (the left fist's reach starts 4.02 short of the right ones': 28.05 at the made record, sp_tantan_fsmash_hit 342)
            f->situation = SM_GROUND;
            if (up) TM_REGIME(fa) = TM_UP;   // (the up special's springs: ult_ft_tantan_art_special_hi.inc; no box, no reach)
            set_status(w, f, ULT_WS_TM_PUNCH_SHOOT);
        }
        if (up) { tm_up_made(w, owner, e, f); return; }
        set_status(w, e, ULT_WS_TM_SPIRAL_SHOOT);
        return;
    }
}

static void tm_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    if (TM_REGIME(a) == 5 || TM_REGIME(a) == TM_UP) return;
    if (tms_kind(e->art.kind)) {
        a->frame = 12.0F;
        if (status == ULT_WS_TM_SPIRAL_REWIND) a->frame = 0.0F;   // (its first record shows 0, then 12 again)
        return;
    }
    if (tmp_kind(e->art.kind)) {
        if (status == ULT_WS_TM_PUNCH_SHOOT) {
            hitbox_clear_all(&e->hit);
            bool sh = TM_REGIME(a) == 2 || a->bl_back;   // (bl_back: the left fist of a tilt plays the short motion with the left arm's reach)
            tm_play(w, e, sh ? 0xc516415a6ULL : 0xbcc8c6885ULL, sh ? 0x10fb436356ULL : 0x0fe1b6c7ebULL);
        }
    }
}

// The left fist after it hit (regime 3; sp_tantan_fsmash_hit 343 .. 366, claim ult.tantan.punch1-hit): it stays where the hit found it (a stop at the made record + 1) through the victim's stop and
// the frames to 2 of its motion, then BACK steps toward the root: 0.531, 0.553, 0.605, 0.644, 0.655, 0.658, 0.657, 0.657, 0.663 a record; the pair is gone 24 records after it was made
#define TM_L_HIT(a) ((a)->pkw[6])
#define TM_L_HELD(a) ((a)->pkf[4])
// The left fist of a tilt / smash that hits nothing (regime 3, no hit: sp_tantan_nrm_w46b_arms 434 .. 460, 856 .. 887; claim ult.tantan.left-free): the reach goes on past the 5 frames the hit
// recordings show: the short move (the tilt) keeps 4.27 a frame for 7 frames and brakes 2.59, 1.57, 0.95 (35.0 beyond the start), the long one (the smash) 4.236 for 9 frames and brakes 2.84, 1.91,
// 1.27, 0.86 (45.0); BACK comes 18 / 21 records after the make and steps 4.66 / 4.71 a record, the pair is gone 8 / 10 records after BACK turned
static f32 tm_free_reach(f32 f, bool shorter)
{
    static const f32 kShort[10] = { 4.235F, 4.235F, 4.235F, 4.235F, 4.235F, 4.27F, 4.27F, 2.59F, 1.57F, 0.95F };
    static const f32 kLong[13] = { 4.236F, 4.236F, 4.236F, 4.236F, 4.236F, 4.236F, 4.236F, 4.236F, 4.236F, 2.84F, 1.91F, 1.27F, 0.86F };
    const f32 *st = shorter ? kShort : kLong;
    s32 n = shorter ? 10 : 13, k = (s32)f;
    f32 d = 0.0F;
    for (s32 i = 0; i < n && i < k; i++) d += st[i];
    if (k < n) d += st[k] * (f - (f32)k);
    return d;
}
static const f32 kTmLBack[9] = { 0.531F, 0.553F, 0.605F, 0.644F, 0.655F, 0.658F, 0.657F, 0.657F, 0.663F };
static f32 tm_dist(const Entity *e)
{
    const UltArticle *a = ult_cart(e);
    const TmRegime *r = &kTmRegime[TM_REGIME(a) < 5 ? TM_REGIME(a) : 0];
    f32 f = a->frame;
    if (TM_REGIME(a) == 3 && e->art.kind == ULT_WK_TANTAN_PUNCH2) {   // (the Megawatt arm, the tables above)
        if (TM_L_HIT(a)) {
            f32 d = 0.0F;
            for (s32 k = 0; k < (s32)f - 2; k++) d += kTmMwBackHit[k < 10 ? k : 9];
            return d;
        }
        const s32 mode = tm_mw_mode(a);
        if (a->status == ULT_WS_TM_PUNCH_BACK) {
            f32 d = kTmMwStart + tm_mw_free(99.0F, mode) - tm_mw_back(a) * (f - a->pkf[3]);
            return d < kTmMwStart ? kTmMwStart : d;
        }
        return kTmMwStart + tm_mw_free(f, mode);
    }
    if (TM_REGIME(a) == 3 && TM_L_HIT(a)) {
        f32 d = 0.0F;   // (the distance BACK has come home from the held place: added to the held x by tm_move)
        for (s32 k = 0; k < (s32)f - 2; k++) d += a->bl_back ? 0.8433F : a->pkf[7] > 25.0F ? 2.3153F : kTmLBack[k < 9 ? k : 8];   // (hit at the end of the reach (49.23, sp_tantan_fsmash_hit 581): a constant 2.3153 a record)
        return d;
    }
    if (TM_REGIME(a) == 3) {   // (no hit: the free flight above)
        f32 end = tm_free_reach(99.0F, a->bl_back);
        if (a->status == ULT_WS_TM_PUNCH_BACK) return TM_START + r->reach[0] + end - (a->bl_back ? 4.66F : 4.71F) * (f - a->pkf[3]);
        return TM_START + r->reach[0] + tm_free_reach(f, a->bl_back);
    }
    f32 hold = TM_START + r->reach[r->n];
    if (a->status == ULT_WS_TM_PUNCH_BACK) {
        f32 from = TM_REGIME(a) == 4 ? a->pkf[3] : (f32)(r->n + TM_HOLD);   // (the aerial's left fist turns when the owner lands: the frame it turned at)
        return hold - r->back * (f - from);
    }
    if (f >= (f32)r->n) return hold;
    s32 k = (s32)f;
    f32 u = f - (f32)k;
    return TM_START + r->reach[k] + (r->reach[k + 1] - r->reach[k]) * u;
}


// the ring leaves the fist at the first record past the reach (the record after the reach's last frame), from the fist's node
static void tm_ring_make(World *w, Entity *fist)
{
    UltArticle *a = ult_art(fist);
    const TmRegime *r = &kTmRegime[TM_REGIME(a) < 5 ? TM_REGIME(a) : 0];
    if (fist->art.kind != ULT_WK_TANTAN_PUNCH3 || a->status != ULT_WS_TM_PUNCH_SHOOT || a->pkw[4] || a->frame < (f32)(r->n + 1)) return;
    Entity *own = world_entity(w, fist->art.spawner);
    const UltWeaponDef *d = weapon_def(ULT_WK_TANTAN_RING);
    if (!own || !d) return;
    a->pkw[4] = 1;
    Entity *e = article_spawn(w, entity_game(w, own), own, ULT_WK_TANTAN_RING, 0, d->flags);
    if (!e) return;
    e->art.id = next_item_id(w);
    e->fighter.chr = own->fighter.chr;
    e->fighter.port = -1;
    UltArticle *ra = ult_art(e);
    ra->hit_victim = ra->shield_victim = ra->clank_other = -1;
    ra->power_mul = ra->speed_mul = 1.0F;
    ra->visible = 1;
    ra->rate = 1.0F;
    ra->born = w->tick;
    ra->fresh = 1;
    ra->use = ult_cext(own)->attack_instance * 4096u + (ult_cext(own)->status_serial & 4095u) + 1u;
    e->posture.facing = fist->posture.facing;
    f32 lr = (f32)fist->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(fist->posture.pos.x + lr * 2.2796F, fist->posture.pos.y, 0.0F);   // (the fist's node: -lr * -2.2796)
    e->situation = SM_AIR;
    TM_REGIME(ra) = TM_REGIME(a);
    TM_PAIR(ra) = TM_PAIR(a);
    TM_RING_H(ra) = lr < 0.0F ? 150.0F : 30.0F;
    ra->pkf[3] = 0.0F;
    {   // (the first step: 30 degrees up from the facing)
        f32 sp = kTmRingSpeed[TM_REGIME(ra) < 3 ? TM_REGIME(ra) : 0], sn, cs;
        ult_sincos(TM_RING_H(ra) * (ULT_PI / 180.0F), &sn, &cs);
        ra->speed[0] = sp * cs;
        ra->speed[1] = sp * sn;
        e->kin.ch[KIN_SELF] = v3(ra->speed[0], ra->speed[1], 0.0F);
    }
    tm_play(w, e, 0xa2a1c3327ULL, 0x0e125cd0d8ULL);
}

static void tm_ring_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (a->born == w->tick) return;
    f32 lr = (f32)e->posture.facing;
    const Entity *s = tm_find(w, e, true);
    Vec3 root = s ? s->posture.pos : e->posture.pos;
    f32 sp = kTmRingSpeed[TM_REGIME(a) < 3 ? TM_REGIME(a) : 0];
    f32 h = TM_RING_H(a), sn, cs;
    e->posture.pos.x += a->speed[0];
    e->posture.pos.y += a->speed[1];
    // steer: toward the target by k of the angle left, at most tau
    f32 tx = root.x + lr * TM_RING_TX, ty = root.y + TM_RING_TY;
    f32 d = ult_atan2(ty - e->posture.pos.y, tx - e->posture.pos.x) * (180.0F / ULT_PI);
    f32 dd = d - h;
    while (dd > 180.0F) dd -= 360.0F;
    while (dd < -180.0F) dd += 360.0F;
    f32 st = TM_RING_K * dd;
    if (st > TM_RING_TAU) st = TM_RING_TAU;
    if (st < -TM_RING_TAU) st = -TM_RING_TAU;
    TM_RING_H(a) = h + st;
    ult_sincos(TM_RING_H(a) * (ULT_PI / 180.0F), &sn, &cs);   // (the vel shown is the step the next record takes)
    a->speed[0] = sp * cs;
    a->speed[1] = sp * sn;
    e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
}

// The aerial's left fist holds its reach until its owner's landing is 3 frames old (ATTACK_LANDING 489, sp_tantan_smash 821: the owner at 489 frame 3, the fist and the rope turn in that record; the
// fist's C++ reads the owner, claim ult.tantan.air-left-end); it also turns once it has held 60 frames, a bound the recordings do not reach
static bool tm_air_left_end(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    const Entity *own = world_entity(w, e->art.spawner);
    if (a->frame < (f32)kTmRegime[4].n) return false;
    if (a->frame >= (f32)(kTmRegime[4].n + 60)) return true;
    // (a behind arm (the back air, sp_tantan_nrm_w46b_air2 387): the owner has turned round by then (the arm's end reverses her) and the fist turns a record earlier, at the landing's frame 2; claim ult.tantan.bair-turn)
    s32 landed = a->pkf[4] != 0.0F && a->pkf[2] == 1.0F ? 2 : 3;   // (pkf[4] of a regime 4 fist: made behind; pkf[2] 1: the check came in the jump, so he turned before the landing; a turn at the landing (2) waits a record more: sp_tantan_w48c_air1 1201)
    return own && own->kind == SM_KIND_FIGHTER && ult_ext(own)->status == 489 && ult_ext(own)->status_frame >= landed;
}

static void tm_catch_act(World *w, Entity *e);
static void tm_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (TM_REGIME(a) == 5) { tm_catch_act(w, e); return; }   // (a grab arm, ult_ft_tantan_art_grab.inc)
    if (TM_REGIME(a) == TM_UP) { tm_up_act(w, e); return; }   // (the up special's springs, ult_ft_tantan_art_special_hi.inc)
    f32 was = a->frame;
    if (a->born == w->tick) return;
    if (tmp_kind(e->art.kind)) {
        const TmRegime *r = &kTmRegime[TM_REGIME(a) < 5 ? TM_REGIME(a) : 0];
        a->rate = 1.0F;
        if (a->pkw[2] > 0) {   // (creeping through the victim's stop; then the rest of the frame)
            a->rate = a->pkf[0];
            if (--a->pkw[2] == 0) a->pkw[3] = 1;
        } else if (a->pkw[3]) {
            a->rate = a->pkf[1];
            a->pkw[3] = 0;
        }
        a->frame += a->rate;
        if (TM_REGIME(a) == 3 && TM_L_HIT(a) && a->frame > 10.0F) a->frame = 10.0F;   // (its motion ends at 10 and waits there)
        if (a->status == ULT_WS_TM_PUNCH_SHOOT && (TM_REGIME(a) == 4 ? tm_air_left_end(w, e) : (TM_REGIME(a) == 3 && !TM_L_HIT(a) ? (s32)(w->tick - a->born) >= (e->art.kind == ULT_WK_TANTAN_PUNCH2 ? tm_mw_turn(a) : a->bl_back ? 18 : 21) : a->frame >= (TM_REGIME(a) == 3 && TM_L_HIT(a) ? 2.0F : (f32)(r->n + TM_HOLD))))) {
            set_status(w, e, ULT_WS_TM_PUNCH_BACK);
            a->pkf[3] = a->frame;
            a->pkw[7] = (s32)w->tick;   // (the left fist is home 10 records after it turns)
            Entity *s = tm_find(w, e, true);
            if (s) set_status(w, s, ULT_WS_TM_SPIRAL_REWIND);
        }
        script_step(w, e, &e->scripts[0], a->rate, was);
        if (TM_REGIME(a) == 3 && TM_L_HIT(a)) hitbox_clear_all(&e->hit);   // (the left fist's box stays cleared after its hit)
        tm_ring_make(w, e);
        if (a->status == ULT_WS_TM_PUNCH_BACK && (TM_REGIME(a) == 3 ? (s32)w->tick >= a->pkw[7] + (e->art.kind == ULT_WK_TANTAN_PUNCH2 ? tm_mw_gone(a) : a->bl_back ? 8 : 10) : a->frame >= (TM_REGIME(a) == 4 ? a->pkf[3] + 9.0F : (f32)(2 * r->n + 7))) && !a->pkw[5]) {   // the fist is home: the owner's BACK_PUNCH flag (the game's link event) picks the arm's end motion in this record's status code, which removes the pair
            a->pkw[5] = 1;
            // the game's link event makes the interpreted arm code end the move: the long arm's end motions (the main one by hash, the arm's attack_long_end_r), the pair gone
            // (the lifted code does not show which branch picks them: the sim does what the game's records show, claim ult.tantan.arm-end)
            Entity *own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER) {
                const Entity *rope0 = tm_find_c(w, e);
                bool right = rope0 && rope0->art.kind == ULT_WK_TANTAN_SPIRALRIGHT;
                bool shorter = right && (TM_REGIME(a) == 2 || a->bl_back);   // (the short punch's end: attack_legs_short_end_r1, sp_tantan_charge 353; claim ult.tantan.short-punch)
                // (an owner that landed meanwhile (ATTACK_LANDING 489) keeps the landing's legs: only the arm plays its end motion, sp_tantan_air 583; claim ult.tantan.arm-end-landing)
                bool shortl = !right && a->bl_back;   // (the left arm's short end: attack_legs_short_end_l, sp_tantan_tilt 361; claim ult.tantan.short-left)
                bool rb = right && !shorter && tm_behind(own, true);   // (the behind arm's end: attack_legs_long_end_rb, sp_tantan_side 519; claim ult.tantan.behind-end)
                if (ult_ext(own)->status != 489) ult_change_motion(w, own, shorter ? 0x17531997d8ULL : shortl ? 0x17a916aabbULL : rb ? 0x17ca7e4f82ULL : right ? 0x16cbe778b5ULL : 0x1631e845d6ULL, 0.0F, 1.0F);
                ult_partial_add_mode(w, own, ult_hash40(shorter && ult_has_motion(w, own, "attack_short_end_r") ? "attack_short_end_r" : shortl && ult_has_motion(w, own, "attack_short_end_l") ? "attack_short_end_l" : rb ? "attack_long_end_rb" : right ? "attack_long_end_r" : "attack_long_end_l"), 0.0F, 1.0F, 2);
                tm_owner_flag(w, e, true, false);
            }
            Entity *sp = tm_find(w, e, true);
            if (sp) remove_weapon(w, sp);
            for (s32 i = 0; i < w->nentities; i++)
                if (w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].art.kind == ULT_WK_TANTAN_RING && TM_PAIR(ult_art(&w->entities[i])) == TM_PAIR(a)) remove_weapon(w, &w->entities[i]);
            remove_weapon(w, e);
            return;
        }
        return;
    }
    if (e->art.kind == ULT_WK_TANTAN_RING) {
        a->frame += a->rate;
        script_step(w, e, &e->scripts[0], a->rate, was);
        return;
    }
    if (tms_kind(e->art.kind)) {
        if (a->status == ULT_WS_TM_SPIRAL_REWIND && a->status_frame > 0) a->frame = 12.0F;
        {   // (the rope of a Megawatt fist that hit shows frame 0 again in the record before the pair is gone, sp_tantan_w48c_side1 612)
            const Entity *pf = tm_find(w, e, false);
            if (pf && pf->art.kind == ULT_WK_TANTAN_PUNCH2 && ult_cart(pf)->pkw[6] && (s32)w->tick == ult_cart(pf)->pkw[7] + tm_mw_gone(ult_cart(pf)) - 1) a->frame = 0.0F;
        }
        a->status_frame++;
    }
}

// the last frame of a fist's outward reach (its motion frame): the regimes' tables, the Megawatt's linear flight and its slowing steps, the left fist's free flight
static s32 tm_reach_end(const UltArticle *a, s32 kind)
{
    if (TM_REGIME(a) == 3 && kind == ULT_WK_TANTAN_PUNCH2) return kTmMw[tm_mw_mode(a)].nlin + kTmMw[tm_mw_mode(a)].ndec;
    if (TM_REGIME(a) == 3) return a->bl_back ? 10 : 13;
    return kTmRegime[TM_REGIME(a) < 5 ? TM_REGIME(a) : 0].n;
}

static void tm_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (TM_REGIME(a) == 5) return;
    if (TM_REGIME(a) == TM_UP) { tm_up_move(w, e); return; }
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    if (e->art.kind == ULT_WK_TANTAN_RING) { tm_ring_move(w, e); return; }
    if (a->born != w->tick) e->situation = SM_AIR;   // (listed on the ground in the record of the generate, in the air after)
    if (tms_kind(e->art.kind)) {
        Vec3 r = tm_root(w, own, e->art.kind == ULT_WK_TANTAN_SPIRALRIGHT);
        e->posture.pos = r;
        return;
    }
    if (tmp_kind(e->art.kind)) {
        // the end of a fist's reach is the game's link event to the owner (the weapon's handler runs check_attack_reverse): one record after the fist's last outward step (sp_tantan_w48c_air1
        // 1194 / 1601, _air2 1754, sp_tantan_nrm_w46b_air2 380); the owner turns round where his status next asks for it (claim ult.tantan.attack-reverse)
        if (a->frame >= (f32)tm_reach_end(a, e->art.kind) + 1.0F || a->status == ULT_WS_TM_PUNCH_BACK) {
            if (TM_REGIME(a) == 4 && a->pkf[2] == 0.0F) a->pkf[2] = ult_ext(own)->status >= 487 ? 2.0F : 1.0F;   // (the owner's status at the check: 1 still in the jump (he turns at the fall's start), 2 in the fall (he turns at the landing))
            ult_tantan_check_reverse(ult_ext(own));
        }
        Entity *s = tm_find(w, e, true);
        if (!s) return;
        f32 lr = (f32)e->posture.facing;
        const f32 ox = e->posture.pos.x;
        if (TM_REGIME(a) == 3 && TM_L_HIT(a)) e->posture.pos.x = TM_L_HELD(a) - lr * tm_dist(e);   // (held at the place of the hit, in the world: the rope's root moves on)
        else e->posture.pos.x = (TM_REGIME(a) == 3 ? a->pkf[5] : s->posture.pos.x) + lr * tm_dist(e);   // (the left fist counts from the rope's root of the record it was made in: 577 .. 580 of sp_tantan_fsmash_hit, claim ult.tantan.punch1-hit)
        // PT1230b ULT-MINMIN (claim ult.tantan.fist-air-sink): in the air the fist sinks with her, 0.9 of her own fall each record (sp_tantan_w48c_air1 1583 .. 1597, sp_tantan_air
        // 563 .. 571, sp_tantan_w45b_air 365 .. 377: 0.900 of the fighter's step from her second record on), and BACK takes it home along the line to the rope's root (the game's
        // 1610 .. 1612 of _air1: 0.17 down for each unit across). Ours flew it on at the height it was made at: an aerial's fist hit up to 16 units above the game's by the landing
        // (the playtest of 2026-12-30, minmin-fox 6: "check her range")
        if (own->situation == SM_AIR && a->born != w->tick && a->status == ULT_WS_TM_PUNCH_SHOOT) a->pkf[6] += 0.9F * (own->posture.pos.y - own->posture.pos_prev.y);
        if (a->status == ULT_WS_TM_PUNCH_BACK) {
            const f32 px = ox - s->posture.pos_prev.x, nx = e->posture.pos.x - s->posture.pos.x;
            if (px * px > 1e-4F) {
                const f32 rt = (nx < 0.0F ? -nx : nx) / (px < 0.0F ? -px : px);
                a->pkf[6] = s->posture.pos.y + (a->pkf[6] - s->posture.pos_prev.y) * (rt < 1.0F ? rt : 1.0F);
            }
        }
        e->posture.pos.y = a->pkf[6];   // (the fist flies at the height of the rope root of the record it was made in: sp_tantan_swap 578 .. 583, claim ult.tantan.rope-root)
    }
}

static void tm_collide(World *w, Entity *e)
{
    (void)w;
    (void)e;
}

// the fist's hit: the victim's hit stop is the owner's too (he and the fist creep through it, claim ult.tantan.fist-stop)
static void tm_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (TM_REGIME(a) == 5 || TM_REGIME(a) == TM_UP) return;
    if (!tmp_kind(e->art.kind)) return;
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER) return;
    s32 lag = 0;
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) lag = l->hitstop - 1;
    }
    if (TM_REGIME(a) == 3 && !TM_L_HIT(a) && a->status == ULT_WS_TM_PUNCH_SHOOT) {   // (the left fist: held where it is, its box cleared, its motion frame back to 0)
        f32 dd = tm_dist(e);   // (the Megawatt arm's fist too stops where the hit's record has it: -21.049 from Min Min at 583 .. 601 in sp_tantan_w48c_side1, 2.161 short of the step after)
        TM_L_HELD(a) = a->pkf[5] + (f32)e->posture.facing * dd;
        a->pkf[7] = dd;
        TM_L_HIT(a) = 1;
        a->frame = 0.0F;
        hitbox_clear_all(&e->hit);
    }
    if (lag <= 0 || a->pkw[2] > 0) return;
    // he and the fist creep through the victim's stop at 1 / (4 (H + 1)) of a frame a tick, then take the rest of the frame in one (the status frame held; his hitlag reads 0), claim ult.tantan.fist-stop
    UltExt *x = ult_ext(own);
    f32 r = 1.0F / (4.0F * ((f32)lag + 1.0F));
    x->nana_slow_n = (u8)lag;
    x->nana_slow_r = r;
    x->nana_slow_last = 1.0F - (f32)lag * r;
    a->pkw[2] = lag;
    a->pkf[0] = r;
    a->pkf[1] = 1.0F - (f32)lag * r;
}

// the fist's box: the node cakram1 of its model (a turn about the model's y), the script's offset along the node's axes; world = place + (-lr x, y, -lr z) of the model's space
static bool tm_up_place_hb(World *w, Entity *e, Hitbox *hb);
static bool tm_place_hb(World *w, Entity *e, Hitbox *hb)
{
    if (TM_REGIME(ult_cart(e)) == TM_UP) return tm_up_place_hb(w, e, hb);
    if (e->art.kind == ULT_WK_TANTAN_RING) {   // (its box stands at its place, 0.2867 off the plane: the fist's node z)
        Vec3 q = v3(e->posture.pos.x, e->posture.pos.y, 0.2867F);
        if (hb->state == SM_HB_NEW) { hb->pos = hb->pos_prev = q; hb->state = SM_HB_FIRST; }
        else { hb->pos_prev = hb->pos; hb->pos = q; hb->state = SM_HB_SWEPT; }
        return true;
    }
    f32 lr = (f32)e->posture.facing;
    f32 t[3] = { -2.2796F, 0.0F, -1.7133F };
    // the left fist (punch1: its model's node is its own origin; the script's x runs along the facing and its y along z, at 0.9275 of its length): the box stands at (lr x, 0, 0.9275 y) from the fist
    // in every record (sp_tantan_fsmash_hit 342 .. 580: (-3.1, 0, 0.464) for the script's (3.1, 0.5)); claim ult.tantan.punch1-box
    if (e->art.kind == ULT_WK_TANTAN_PUNCH1) { t[0] = -hb->offset.x; t[1] = 0.0F; t[2] = 0.0F; }
    if (e->art.kind == ULT_WK_TANTAN_PUNCH2) { t[0] = -3.49F; t[2] = -2.0F; }   // (the Megawatt's node: the box 3.49 along the facing from the fist, z 0.04 at the made record of sp_tantan_w48c_side1; claim ult.tantan.arm-megawatt)
    Vec3 p = v3(e->posture.pos.x - lr * t[0], e->posture.pos.y + t[1], e->posture.pos.z - lr * (t[2] + hb->offset.y));   // (the script's y runs along the node's z; its x and z are 0 in the fists' scripts)
    if (e->art.kind == ULT_WK_TANTAN_PUNCH1) p.z = e->posture.pos.z + 0.9275F * hb->offset.y;
    if (hb->state == SM_HB_NEW) {   // (the first record sweeps from where the node stood before the fist was set, the point of claim ult.w52b.spawn-pos-prev, which is what reaches Fox in the record it is made, sp_tantan_side 342)
        hb->pos = hb->pos_prev = p;
        ult_art(e)->sp_flag = 1;   // (the fists are made by the rope's own code, not by ult_article_generate)
        safepos_spawn_prev(w, e, hb);   // (the point is the founder's rhombus centre moved toward the box by its radius, claim ult.w52b.spawn-pos-prev: it replaces the fitted chest (owner + (0.696 lr, 4.27)))
        hb->state = SM_HB_SWEPT;
    } else {
        hb->pos_prev = hb->pos;
        hb->pos = p;
        hb->state = SM_HB_SWEPT;
    }
    return true;
}
