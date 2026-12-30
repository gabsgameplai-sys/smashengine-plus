// ult_ft_pikmin_art.inc — Olimar's Pikmin (WEAPON_KIND_PIKMIN_PIKMIN 0x9d; claims ult.pikmin.*, research/ultimate/status_interpreter.md section 49a).
// Included by ult_article.c after ult_ft_gamewatch_art.inc.
//
// ref: lua2cpp_pikmin agent pikmin_pikmin (statuses WAIT 0 .. COMP 27, WEAPON_PIKMIN_PIKMIN_STATUS_KIND_*), the troop manager in main (the party, the follow AI), vl.prc param_pikmin and
// param_pikmin_particular (row = colour: 0 red, 1 yellow, 2 blue, 3 white, 4 purple). The statuses the traces show are modelled: the Pluck's pull-out (the entrance does the same three times,
// ticks 44 / 62 / 79), the party's waiting, the hand (HOLD), the throw (FLY), the cling (CLING) and the Order; the follow AI (the walk back to the queue) is a fit.
//
// A Pikmin's fields: pkw[0] colour, pkw[1] victim entity of a cling, pkw[2] the victim's hurtbox of a cling, pkw[3] flick throw, pkw[4] frames in the status, pkw[5] the owner's order seen (SORT),
// pkw[6] the queue slot it walks to, pkf[0..1] the speed of the hand lerp, pkf[2..4] the cling offset to the victim's joint, pkf[5] the follow speed.

#define OLM_ID_ID 0x100000F0u      // the next id minus 1001 (a work int of Olimar's of the sim's own)
#define OLM_COL_ID 0x100000F1u     // the next Pikmin's colour (the entrance's three are 0, 1, 2)
#define OLM_HOLD_ID 0x100000F2u    // the art.id of the Pikmin in his hand, 0 none
#define OLM_MAX_PARTY 3

static bool olm_kind(s32 kind) { return kind == ULT_WK_PIKMIN; }
static void olm_queue_decide(World *w, Entity *e);   // (wave 39e: the queue follows him, ult_ft_pikmin_art_follow.inc)
static void olm_follow_move(World *w, Entity *e);
static void olm_follow_resume(World *w, Entity *e);
static void olm_air_decide(World *w, Entity *e);   // (PB-U-OLIMAR: the queue's jump and air follow, ult_ft_pikmin_art_follow.inc)
static void olm_air_move(World *w, Entity *e);
static void olm_air_collide(World *w, Entity *e);
static u64 olm_wait_clip(World *w, Entity *e);
static f32 olm_wait_len(u64 motion);

// the queue order: unused Pikmin by id, then the ones that left the queue (hold, throw, smash, air attack), the last one last (claim ult.pikmin.queue-order: the Pikmin of sp_pikmin_usmash_hit's second
// up smash is the second one of the party, the first having gone to the back); path_hist[0][0] is free for this kind
static f32 olm_key(const Entity *e) { return ult_cart(e)->path_hist[0][0]; }
static void olm_left_queue(World *w, Entity *e) { ult_art(e)->path_hist[0][0] = 100000.0F + (f32)w->tick; }

static const f32 kOlmPower[5] = { 1.0F, 0.866667F, 0.866667F, 1.0F, 0.866667F };   // (only the Chain's throws keep this colour factor, ult_ft_pikmin_art_chain.inc: the thrown, clinging and smash Pikmin take Olimar's staleness instead, which the factor stood in for: claim ult.pikmin.stale; the Chain's non-red throws are unrecorded)
// the queue behind him (claim ult.pikmin.queue: sp_pikmin_art at 340: 5.71, 9.81, 14.604 behind his place)
static const f32 kOlmSlot[OLM_MAX_PARTY] = { 5.71F, 9.81F, 14.604F };
// the HP a Pikmin has lost (its HP, WEAPON_PIKMIN_PIKMIN_INSTANCE_WORK_ID_INT_HP, is param_pikmin_particular hp x param_pikmin hp_mul less this: red 6, yellow 6, blue 8, white 5, purple 11), the victim's mashing taken off its cling, the last hit's identity and the last counted mash's record (PT1219 round 4)
#define OLM_LOST(a) ((a)->path_hist[39][0])   // (row 39: rows 31 .. 38 are also the queue's y history, olm_hist_y; the cling's other values below are reset when it starts)
#define OLM_HOLD(a) ((a)->path_hist[39][1])   // (the record up to which the cling's motion holds for a hit that does not stop the Pikmin itself)
#define OLM_MASH(a) ((a)->path_hist[31][1])
#define OLM_LOCK(a) ((a)->path_hist[32][0])
#define OLM_MASH_AT(a) ((a)->path_hist[32][1])
#define OLM_MASH_DIR(a) ((a)->path_hist[33][0])


// ref: a Pikmin's attack takes Olimar's staleness for its move when it starts (SPECIAL_S_CLING main: Attack.set_power_mul_status from his module; the probe's power_mul shows it on the
// Pikmin) and no colour factor: the 0.8667 of the old ult.pikmin.power-alone was 1.05 x 0.8667 = 0.91, one entry of the same move (claim ult.pikmin.stale: sp_pikmin_fsmash_stale 492 a red
// forward smash fresh with two Pikmin out, 661 the yellow one after it 0.91; sp_pikmin_cling_smash 388 a yellow one fresh beside a red one clinging). Its hits enter his queue as the move
// (ult_article_hit_stale), the cling one entry when it begins (sp_pikmin_colors 972: the purple throw 0.91 after the white one's cling; sp_pikmin_hit: the yellow one's bites 0.91 after the red one's)
static const char *const kOlmAirMot[5] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
static s32 olm_stale_move_of(s32 status, s32 air)
{
    switch (status) {
    case ULT_PK_FLY: case ULT_PK_CLING: return (s32)(u32)H("special_s");
    case ULT_PK_ATTACK_S4: return (s32)(u32)H("attack_s4_s");
    case ULT_PK_HI4: return (s32)(u32)H("attack_hi4");
    case ULT_PK_LW4: return (s32)(u32)H("attack_lw4");
    case ULT_PK_ATTACK_AIR: return air >= 1 && air <= 5 ? (s32)(u32)ult_h40(kOlmAirMot[air - 1]) : 0;
    default: return 0;
    }
}
s32 ult_pikmin_stale_move(const Entity *e) { return olm_stale_move_of(ult_cart(e)->status, ult_cart(e)->pkw[5]); }
static void olm_stale_start(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    s32 mv = olm_stale_move_of(status, a->pkw[5]);
    a->stale_fix = own && own->kind == SM_KIND_FIGHTER && own->game == SM_GAME_ULTIMATE && mv ? ult_stale_peek(w, own, mv) : 0.0F;
}

static f32 olm_ptc(World *w, Entity *e, const char *name)
{
    return ult_vl_at(w, e, "param_pikmin_particular", (u32)ult_art(e)->pkw[0], name);
}

// ref: the colour is the boxes' collision attribute and, for the yellow one, its reach: sp_pikmin_hit 649 (1002, yellow) lists the flight boxes at 6.75 against the red one's 4.5 and the attribute
// collision_attr_elec against collision_attr_fire (claim ult.pikmin.colours; blue water, white poison and purple "purple" are the colour names' attributes, unrecorded). The search reaches 1.5 x as far
static const char *const kOlmAttr[5] = { "collision_attr_fire", "collision_attr_elec", "collision_attr_normal", "collision_attr_purple", "collision_attr_normal" };   // (wave 36e: the attributes of the throw scripts' ATTACK_ABS and sp_pikmin_colors 549: the blue and the purple Pikmin hit with the plain attribute, the white one with "purple"; claim ult.pikmin.attrs)
static const f32 kOlmReach[5] = { 1.0F, 1.5F, 1.0F, 1.0F, 1.0F };
static const f32 kOlmSmashPower[5] = { 1.0F, 0.714286F, 0.714286F, 1.0F, 1.0F };   // (applied to the boxes themselves in olm_boxes: the trace lists the scaled damage and the knockback growth x 1.2656)   // (the yellow one's up smash hits 13.0 and 10.0 where the red one's hit 18.2 and 14.0, claim ult.pikmin.smash-power)

// ref: the weapon's scripts exist per colour (claim ult.pikmin.colour-scripts): game_spsthrown, _y, _b, _w, _v (the flight boxes: red 9.1 / 80, yellow and blue 6.5 / 100, white 5.2 / 100 and purple a single 6.0 / 74 hit
// with no SEARCH), game_spsgrabattack, _y, _b, _w (the white one bites for 4.7 where the others bite for 2.0, shield damage -2.3; sp_pikmin_colors 882: 5.922 = 4.7 x 1.26), the Chain's catch scripts. A colour
// without a script of its own (purple's bite) plays the base one
static const char *olm_csc(World *w, const Entity *e, const char *base)
{
    static char buf[64];
    static const char *const sfx[5] = { "", "_y", "_b", "_w", "_v" };
    s32 col = ult_cart(e)->pkw[0] % 5;
    if (col == 0) return base;
    snprintf(buf, sizeof buf, "%s%s", base, sfx[col]);
    return ult_article_script(ult_char(w, e), "pikmin_pikmin", buf) ? buf : base;
}

static void olm_boxes(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    s32 c = a->pkw[0] % 5;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) { a->path_hist[1 + i][0] = 0.0F; continue; }
        a->hb_attr[i] = H(kOlmAttr[c]);
        // (the flight boxes are the colour's own script's, olm_csc: the yellow one's lists 6.5 / 100 where the red one's 9.1 / 80, sp_pikmin_throw_away 489)
        if ((a->status == ULT_PK_HI4 || a->status == ULT_PK_LW4 || a->status == ULT_PK_ATTACK_AIR || a->status == ULT_PK_ATTACK_S4) && kOlmSmashPower[c] != 1.0F && hb->damage != a->path_hist[1 + i][0]) {   // (a script's new ATTACK on a live slot writes the raw values again)
            hb->radius *= kOlmReach[c];   // (the yellow one's boxes are half as big again in the smashes: sp_pikmin_usmash_hit 532)
            hb->damage = hb->damage * 5.0F / 7.0F;
            hb->kbg = (f32)(s32)(hb->kbg * 1.2657F);
            a->path_hist[1 + i][0] = hb->damage;
        }
    }
}

// the Pikmin of the queue (waiting, walking in, hopping about): the ones that get a queue place and can be taken in hand
static bool olm_in_party(const Entity *e)
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !olm_kind(e->art.kind)) return false;
    const UltArticle *a = ult_cart(e);
    if (a->ended) return false;
    return !(a->status >= ULT_PK_HOLD && a->status <= ULT_PK_COMP);
}

// ref: the troop manager counts every live Pikmin of Olimar's, thrown or clinging ones too: a Pluck finds no free place while one clings (sp_pikmin_hit 481: three out, the Pluck plays the
// 32-record failure) and one again once a thrown one is gone (sp_pikmin_throw_away 641) (claim ult.pikmin.party-full)
bool ult_pikmin_party_full(const World *w, const Entity *owner)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && olm_kind(o->art.kind) && !ult_cart(o)->ended && world_entity((World *)w, o->art.spawner) == owner) n++;
    }
    return n >= OLM_MAX_PARTY;
}

static void olm_motion(World *w, Entity *e, u64 motion, const char *script)
{
    UltArticle *a = ult_art(e);
    const UltChar *c = ult_char(w, e);
    a->motion = motion;
    a->frame = 0.0F;
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    ScriptId s = script ? ult_article_script(c, "pikmin_pikmin", script) : 0;
    if (s) {
        script_start(&e->scripts[0], s, a->rate, 0.0F, false);
        script_step(w, e, &e->scripts[0], a->rate, -a->rate);
    }
    olm_boxes(w, e);
}

static u32 olm_next_id(Entity *owner)
{
    s32 n = 0;
    (void)ult_wk_get_int(ult_cext(owner), OLM_ID_ID, &n);
    (void)ult_wk_set_int(ult_cext(owner), OLM_ID_ID, n + 1);
    return 1001u + (u32)n;
}

// ref: the Pluck's game script (generate_article PIKMIN at the first frame of special_n_start) and the entrance's: a Pikmin at the owner's place + param_special_n special_n_offset_x forward, pulled out of the ground
static void olm_make(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    UltArticle *a = ult_art(e);
    (void)d;
    ult_world(w)->items_spawned--;
    e->art.id = olm_next_id(owner);
    ult_art(e)->path_hist[0][0] = (f32)e->art.id;
    a->reflected = 1;   // (its hits enter no staleness queue: every cling hit of sp_pikmin_hit is 2.52, claim ult.pikmin.no-stale)
    // (listed from the record after the script's generate: the entrance's at 44 for a script frame of 43, sp_pikmin_art; a Pluck made by the status's first script frame is listed in that record, sp_pikmin_throw_away 641)
    a->pending = ult_cext(owner)->status_frame > 0 ? 1 : 0;
    a->born = w->tick;
    s32 col = 0;
    (void)ult_wk_get_int(ult_cext(owner), OLM_COL_ID, &col);
    (void)ult_wk_set_int(ult_cext(owner), OLM_COL_ID, col + 1);
    a->pkw[0] = col % 5;
    a->power_mul = 1.0F;
    f32 lr = (f32)owner->posture.facing;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_n", "special_n_offset_x"), owner->posture.pos.y, owner->posture.pos.z);
    e->situation = SM_GROUND;
    a->init_life = a->life = 0;
    a->status = -1;
    set_status(w, e, ULT_PK_PULL_START);
}

void ult_pikmin_link(World *w, Entity *owner, int which)
{
}

// the aerial the owner plays (0 n, 1 f, 2 b, 3 hi, 4 lw), read off its motion kind
static s32 olm_air_kind(World *w, Entity *own)
{
    static const char *const kMot[5] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
    const UltMotionDef *md = own ? ult_motion_def(w, own, ult_cext(own)->motion) : NULL;
    for (s32 k = 0; md && k < 5; k++)
        if (md->kind == ult_h40(kMot[k])) return k;
    return own ? (s32)ult_cext(own)->air_kind : 0;
}

// the Pikmin of the queue (not held, flying, clinging or already sent out)
static bool olm_queue_state(s32 st) { return st <= ULT_PK_TURN_WAIT || (st >= ULT_PK_FOLLOW && st <= ULT_PK_JUMP); }

// ref: ult_change_status: Olimar's SPECIAL_HI (478) takes the whole queue into WING_IN on the record it begins (sp_pikmin_uphit 346; claim ult.pikmin.wing-in)
static Entity *olm_front(World *w, Entity *owner, const Entity *not_this)
{
    Entity *best = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == not_this || o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || !olm_kind(o->art.kind) || world_entity(w, o->art.spawner) != owner || ult_art(o)->ended) continue;
        if (!olm_queue_state(ult_art(o)->status)) continue;
        if (!best || olm_key(o) < olm_key(best)) best = o;
    }
    return best;
}

// ref: FighterSpecializer_Pikmin::hold_pikmin / the troop's link events at the up / down smash and air attack starts: the front Pikmin (the up smash and the air attack) or the front two (the down smash:
// the first to the facing side, the second behind) leave the queue on the record the status begins (claims ult.pikmin.hi4-start, lw4-start, air)
void ult_pikmin_status_entered(World *w, Entity *owner, s32 status)
{
    if (owner->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, owner)->base.name, "pikmin")) return;
    ult_pikmin_chain_owner(w, owner, status);   // (the Chain: ult_ft_pikmin_art_chain.inc)
    if (status == 51 || status == 48 || status == 54) {
        Entity *a1 = olm_front(w, owner, NULL);
        Entity *a2 = status == 48 && a1 ? olm_front(w, owner, a1) : NULL;
        if (a1) {
            a1->posture.facing = owner->posture.facing;
            olm_left_queue(w, a1);
            ult_art(a1)->pkw[2] = 1;
            if (status == 54) a1->posture.pos = a1->posture.pos_prev = owner->posture.pos;
            set_status(w, a1, status == 51 ? ULT_PK_HI4_START : status == 48 ? ULT_PK_LW4_START : ULT_PK_ATTACK_AIR);
        }
        if (a2) {
            a2->posture.facing = -owner->posture.facing;
            olm_left_queue(w, a2);
            ult_art(a2)->pkw[2] = -1;
            set_status(w, a2, ULT_PK_LW4_START);
        }
        return;
    }
    if (status != 478) return;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && olm_kind(o->art.kind) && world_entity(w, o->art.spawner) == owner && !ult_art(o)->ended && olm_queue_state(ult_art(o)->status))
            set_status(w, o, ULT_PK_WING_IN);
    }
}

static Entity *olm_held(World *w, Entity *owner)
{
    s32 hid = 0;
    (void)ult_wk_get_int(ult_cext(owner), OLM_HOLD_ID, &hid);
    if (!hid) return NULL;
        for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && olm_kind(o->art.kind) && world_entity((World *)w, o->art.spawner) == owner && o->art.id == (u32)hid && !ult_art(o)->ended) return o;
    }
    return NULL;
}

// the queue place of a waiting Pikmin: its rank among the party's (by id)
static s32 olm_rank(World *w, Entity *e)
{
    s32 r = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o != e && olm_in_party(o) && o->art.spawner == e->art.spawner && (olm_key(o) < olm_key(e) || (olm_key(o) == olm_key(e) && o->art.id < e->art.id))) r++;
    }
    return r < OLM_MAX_PARTY ? r : OLM_MAX_PARTY - 1;
}

// ref: FighterSpecializer_Pikmin::hold_pikmin(1): the front Pikmin of the queue (the lowest id waiting) goes to his hand (SPECIAL_S) or to his smash's place (ATTACK_S4_START: the forward smash)
void ult_pikmin_hold(World *w, Entity *owner)
{
    s32 st = ult_cext(owner)->status;
    bool fs = st == 0x2D;   // FIGHTER_STATUS_KIND_ATTACK_S4_START
    if (!fs && st != ULT_PIKMIN_SPECIAL_S_STATUS) return;   // (only the throw and the forward smash are modelled; the up and down smashes' Pikmin stay in the queue, ult.pikmin.smash-open)
    if (olm_held(w, owner)) return;
        Entity *best = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (!olm_in_party(o) || world_entity((World *)w, o->art.spawner) != owner || !olm_queue_state(ult_art(o)->status) || (ult_art(o)->status > ULT_PK_FOLLOW && ult_art(o)->status != ULT_PK_AIR_FOLLOW && ult_art(o)->status != ULT_PK_JUMP)) continue;   // (the queue's walking ones too since the queue follows him, w39e: sp_pikmin_hit 327)
        if (!best || olm_key(o) < olm_key(best)) best = o;
    }
    if (!best) return;
    olm_left_queue(w, best);
    (void)ult_wk_set_int(ult_cext(owner), OLM_HOLD_ID, (s32)best->art.id);
    ult_art(best)->fresh = 1;
    set_status(w, best, fs ? ULT_PK_ATTACK_S4_START : ULT_PK_HOLD);
}

// ref: fn_107c0 of the smash statuses (the script's SHOOT_PIKMIN flag, FIGHTER_PIKMIN_STATUS_SMASH_ATTACK_FLAG_SHOOT_PIKMIN): the held Pikmin goes off as ATTACK_S4
void ult_pikmin_shoot_s4(World *w, Entity *owner)
{
    Entity *e = olm_held(w, owner);
    if (!e) return;
    UltArticle *a = ult_art(e);
    e->posture.facing = owner->posture.facing;
    (void)ult_wk_set_int(ult_cext(owner), OLM_HOLD_ID, 0);
    a->fresh = 1;
    set_status(w, e, ULT_PK_ATTACK_S4);
}

// ref: the up / down smash statuses' SHOOT call (update_hold_pikmin_param at ATTACK_HI4 frame 7, ATTACK_LW4 frame 3): the waiting Pikmin go off
void ult_pikmin_shoot_smash(World *w, Entity *owner)
{
    s32 st = ult_cext(owner)->status;
    s32 fr = (s32)ult_cext(owner)->status_frame;
    s32 from = st == 53 && fr >= 7 ? ULT_PK_HI4_START : st == 50 && fr >= 3 ? ULT_PK_LW4_START : -1;
    if (from < 0) return;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_ARTICLE || o->game != SM_GAME_ULTIMATE || !olm_kind(o->art.kind) || world_entity(w, o->art.spawner) != owner || ult_art(o)->ended || ult_art(o)->status != from) continue;
        ult_art(o)->fresh = 1;
        set_status(w, o, from == ULT_PK_HI4_START ? ULT_PK_HI4 : ULT_PK_LW4);
    }
}

// the hand: the joint the Pikmin rides (claim ult.pikmin.hand)
static bool olm_hand(World *w, Entity *e, Vec3 *out)
{
    Entity *own = world_entity(w, e->art.spawner);
    if (!own) return false;
    return ult_joint_world(w, own, H("haver"), out);
}

void ult_pikmin_throw(World *w, Entity *owner)
{
    Entity *e = olm_held(w, owner);
    if (!e) return;
    UltArticle *a = ult_art(e);
    f32 lr = (f32)owner->posture.facing;
    bool flick = false;
    (void)ult_wk_get_flag(ult_cext(owner), 0x2100000Du, &flick);
    a->pkw[3] = flick;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(owner->posture.pos.x + lr * ult_vl(w, owner, "param_special_s", "special_s_offset_x"), owner->posture.pos.y + ult_vl(w, owner, "param_special_s", "special_s_offset_y"), owner->posture.pos.z);
    (void)ult_wk_set_int(ult_cext(owner), OLM_HOLD_ID, 0);
    a->fresh = 1;
    set_status(w, e, ULT_PK_FLY);
}

void ult_pikmin_release(World *w, Entity *owner)
{
    Entity *e = olm_held(w, owner);
    if (!e) return;
    (void)ult_wk_set_int(ult_cext(owner), OLM_HOLD_ID, 0);
    ult_art(e)->fresh = 1;
    set_status(w, e, ULT_PK_WAIT);
}

static void olm_status(World *w, Entity *e, s32 status)
{
    UltArticle *a = ult_art(e);
    hitbox_clear_all(&e->hit);
    a->prev_status = a->status;
    a->pkw[4] = 0;
    a->pkw[5] = 0;
    a->speed[0] = a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    f32 lr = (f32)e->posture.facing;
    if (status != ULT_PK_TURN && status != ULT_PK_FOLLOW) a->path_hist[30][0] = 0.0F;   // (the queue's follow turning, w39e)
    switch (status) {
    case ULT_PK_WAIT:
        e->situation = SM_GROUND;
        a->pkf[1] = 0.0F;   // (the follow countdown, w39e)
        olm_motion(w, e, olm_wait_clip(w, e), NULL);   // (wait1 .. wait4, PB-U-OLIMAR: claim ult.pikmin.wait-clips)
        break;
    case ULT_PK_JUMP:   // (the queue's jump after him, PB-U-OLIMAR: claim ult.pikmin.air-follow)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x4a7b30616ULL, NULL);   // jump
        break;
    case ULT_PK_AIR_FOLLOW:
        e->situation = SM_AIR;
        olm_motion(w, e, 0x4a7b30616ULL, NULL);   // jump, then fall (olm_act)
        break;
    case ULT_PK_TURN:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x420201547ULL, NULL);
        break;
    case ULT_PK_FOLLOW:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x35076a4c0ULL, NULL);   // run
        a->pkf[5] = 0.0F;
        a->pkf[2] = 0.0F;   // (the queue's own follow, olm_follow_move, sets it after the status begins)
        break;
    case ULT_PK_PULL_START:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x1454195618ULL, NULL);
        break;
    case ULT_PK_PULL:
        // ref: param_pikmin pull_out_speed_x / _y: it leaps up and away from the plucker, the particular row's gravity pulls it down to the floor
        e->situation = SM_AIR;
        olm_motion(w, e, 0xe6a52e002ULL, NULL);
        a->speed[0] = -lr * ult_vl(w, e, "param_pikmin", "pull_out_speed_x");
        a->speed[1] = ult_vl(w, e, "param_pikmin", "pull_out_speed_y");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        break;
    case ULT_PK_PULL_LAND:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0xcf4cdb06aULL, NULL);
        break;
    case ULT_PK_HOLD: {
        // ref: kinetic type 42 for action_comp_frame (3) records: the speed that brings it to the hand in two moves (claim ult.pikmin.hold-lerp)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x1126e0e581ULL, "game_spsthrownstart");
        break;
    }
    case ULT_PK_FLY: {
        e->situation = SM_AIR;
        olm_motion(w, e, 0xbd19fb533ULL, olm_csc(w, e, "game_spsthrown"));
        f32 sx = olm_ptc(w, e, "throw_speed_x") * (a->pkw[3] ? ult_vl(w, e, "param_pikmin", "throw_flick_mul_x") : 1.0F);
        a->speed[0] = lr * sx;
        a->power_mul = 1.0F;
        olm_stale_start(w, e, ULT_PK_FLY);
        a->speed[1] = olm_ptc(w, e, "throw_speed_y");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        break;
    }
    case ULT_PK_CLING:
        e->situation = SM_AIR;
        a->pkf[6] = (f32)w->tick;
        olm_motion(w, e, 0x10551dcdb7ULL, olm_csc(w, e, "game_spsgrabattack"));
        a->power_mul = 1.0F;
        olm_stale_start(w, e, ULT_PK_CLING);
        {   // the cling enters his queue once, after its own power is taken (claim ult.pikmin.stale)
            Entity *own = world_entity(w, e->art.spawner);
            if (own && own->kind == SM_KIND_FIGHTER && own->game == SM_GAME_ULTIMATE) ult_stale_push_use(own, (s32)(u32)H("special_s"), false, ((u32)e->art.id << 16) ^ (u32)w->tick);
        }
        OLM_MASH(a) = 0.0F;
        OLM_MASH_AT(a) = -1000.0F;
        OLM_MASH_DIR(a) = 0.0F;
        OLM_LOCK(a) = 0.0F;
        OLM_HOLD(a) = 0.0F;
        e->hit.hurt[0].state = SM_HURT_NONE;
        break;
    case ULT_PK_DEATH:
        // ref: lua2cpp_pikmin pikmin_pikmin DEATH main: air_death in the air (kinetic DEATH_AIR); the probe: it leaves at (0.4 against its facing, 1.8) and falls by its gravity, and goes when the
        // motion ends (35 records: sp_pikmin_cling_dsmash 447 + 13 of stop -> gone at 495, sp_pikmin_cling_reflect 502 -> 537; claim ult.pikmin.cling-hp)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x9c5ff63caULL, NULL);
        a->speed[0] = lr * ult_vl(w, e, "param_pikmin", "special_s_cling_remove_speed_x");
        a->speed[1] = 1.8F;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        e->hit.hurt[0].state = SM_HURT_NONE;
        break;
    case ULT_PK_CLING_REMOVE:
        // ref: SPECIAL_S_CLING_REMOVE (motion sp_s_remved): it is shaken off with param_pikmin special_s_cling_remove_speed_x (against its facing) / _y and falls with the colour's gravity (claim ult.pikmin.cling-remove)
        e->situation = SM_AIR;
        olm_motion(w, e, 0xb7cfad464ULL, NULL);
        a->speed[0] = lr * ult_vl(w, e, "param_pikmin", "special_s_cling_remove_speed_x") * -1.0F * -1.0F;
        a->speed[1] = ult_vl(w, e, "param_pikmin", "special_s_cling_remove_speed_y");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        e->hit.hurt[0].state = SM_HURT_NONE;
        break;
    case ULT_PK_FLY_LAND:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0xca942154cULL, NULL);   // sp_s_landing
        break;
    case ULT_PK_ATTACK_S4_START:
        // ref: ATTACK_S4_START (kinetic type of the lerp to the smash place): the first moves bring it onto Olimar's place + attack_s4_offset_x forward, then it rides it (claim ult.pikmin.s4-start)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x10c559e50dULL, NULL);
        break;
    case ULT_PK_ATTACK_S4: {
        // ref: param_pikmin attack_s4_speed_x / _y: it flies off ahead, braking by attack_s4_speed_brake_x down to attack_s4_speed_stable_x, falling by attack_s4_accel_y (claim ult.pikmin.s4)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x101f0460feULL, "game_attacks4sjump");
        a->speed[0] = lr * ult_vl(w, e, "param_pikmin", "attack_s4_speed_x");
        a->speed[1] = ult_vl(w, e, "param_pikmin", "attack_s4_speed_y");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        break;
    }
    case ULT_PK_ATTACK_S4_LAND:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x132e69a5bbULL, NULL);
        break;
    case ULT_PK_RESPOND:
        e->situation = SM_AIR;
        olm_motion(w, e, 0xd10f05f4bULL, NULL);   // sp_lw_respond
        break;
    case ULT_PK_COMP: {
        // ref: SPECIAL_LW_COMP main (+0x315b0): the flight to the owner takes special_lw_comp_frame_min + (max - min) x r records, r the horizontal distance over height_max_greater_dist x 10 (fn_46050);
        // the gravity energy starts at speed_y_min + (max - min) r (+ the climb to the target x speed_y_mul when above it), accel_y_min + (max - min) r down, the general energy carries x
        // (claims ult.pikmin.comp-*: sp_pikmin_art 640 .. 670, vy0 4.6553 and accel 0.3355 for r = 66.61 / 600)
        e->situation = SM_AIR;
        olm_motion(w, e, 0xa886d8786ULL, NULL);   // sp_lw_comp
        Entity *own = world_entity(w, e->art.spawner);
        f32 tx = own ? own->posture.pos.x : e->posture.pos.x, ty = own ? own->posture.pos.y : e->posture.pos.y;
        f32 dx = tx - e->posture.pos.x, adx = dx < 0.0F ? -dx : dx, dmax = ult_vl(w, e, "param_pikmin", "special_lw_comp_height_max_greater_dist") * 10.0F;
        f32 r = (adx > dmax ? dmax : adx) / dmax;
        f32 fmin = ult_vl(w, e, "param_pikmin", "special_lw_comp_frame_min"), fmax = ult_vl(w, e, "param_pikmin", "special_lw_comp_frame_max");
        a->pkw[6] = (s32)(fmin + (fmax - fmin) * r);
        f32 vmin = ult_vl(w, e, "param_pikmin", "special_lw_comp_speed_y_min"), vmax = ult_vl(w, e, "param_pikmin", "special_lw_comp_speed_y_max");
        f32 up = (ty - e->posture.pos.y) * ult_vl(w, e, "param_pikmin", "special_lw_comp_speed_y_mul");
        a->pkf[2] = vmin + (vmax - vmin) * r + (up > 0.0F ? up : 0.0F);
        f32 amin = ult_vl(w, e, "param_pikmin", "special_lw_comp_accel_y_min"), amax = ult_vl(w, e, "param_pikmin", "special_lw_comp_accel_y_max");
        a->pkf[3] = amin + (amax - amin) * r;
        f32 lmin = ult_vl(w, e, "param_pikmin", "special_lw_comp_limit_speed_y_min"), lmax = ult_vl(w, e, "param_pikmin", "special_lw_comp_limit_speed_y_max");
        a->pkf[4] = lmin + (lmax - lmin) * r;
        a->pkf[0] = e->posture.pos.x;
        a->pkf[1] = e->posture.pos.y;
        a->pkw[1] = 0;
        a->speed[0] = 1.0F;
        a->speed[1] = a->pkf[2];
        break;
    }
    case ULT_PK_FALL:
        e->situation = SM_AIR;
        olm_motion(w, e, 0x4fb50df0cULL, NULL);
        break;
    case ULT_PK_LANDING:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x7ef3ace15ULL, NULL);
        break;
    case ULT_PK_HI4_START:
        // ref: ATTACK_HI4_START (hold_pikmin at the smash's start): the lerp to his place + (attack_hi4_offset_x, attack_hi4_offset_y), then it rides it (claim ult.pikmin.hi4-start)
        e->situation = SM_AIR;
        olm_motion(w, e, 0xf3f97e5beULL, NULL);
        break;
    case ULT_PK_LW4_START:
        e->situation = SM_AIR;
        olm_motion(w, e, 0xf8c3c0cd7ULL, NULL);
        break;
    case ULT_PK_HI4:
        // ref: param_pikmin attack_hi4_speed_y (2.8) / attack_hi4_accel_y (0.25): it flies up, braking, and falls the same way to the floor (claim ult.pikmin.hi4)
        e->situation = SM_AIR;
        olm_motion(w, e, 0xa5598d745ULL, "game_attackhi4");
        a->speed[1] = ult_vl(w, e, "param_pikmin", "attack_hi4_speed_y");
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        break;
    case ULT_PK_HI4_LANDING:
        e->situation = SM_GROUND;
        olm_motion(w, e, 0x1295ad0abfULL, NULL);
        break;
    case ULT_PK_LW4:
        // ref: the down smash's Pikmin fly out to either side on the clip's own steps; the game lists them on the ground (claim ult.pikmin.lw4)
        e->situation = SM_GROUND;
        olm_motion(w, e, 0xa86d04046ULL, "game_attacklw4");
        break;
    case ULT_PK_ATTACK_AIR: {
        // ref: ATTACK_AIR (the front Pikmin rides the owner's place, claim ult.pikmin.air): the motion and the script follow the aerial
        static const char *const kMot[5] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
        static const char *const kScr[5] = { "game_attackairn", "game_attackairf", "game_attackairb", "game_attackairhi", "game_attackairlw" };
        Entity *own = world_entity(w, e->art.spawner);
        s32 k = olm_air_kind(w, own);
        e->situation = SM_AIR;
        olm_motion(w, e, ult_h40(kMot[k]), kScr[k]);
        break;
    }
    case ULT_PK_WING_IN:
        // ref: the up special (SPECIAL_HI 478) takes the party into the air to lift him: WING_IN (9 records), WING (14), WING_OUT until he is low (claims ult.pikmin.wing-*)
        e->situation = SM_AIR;
        olm_motion(w, e, 0x9ac549841ULL, NULL);
        break;
    case ULT_PK_WING:
        e->situation = SM_AIR;
        olm_motion(w, e, 0x10c1409600ULL, NULL);
        break;
    case ULT_PK_WING_OUT:
        e->situation = SM_AIR;
        olm_motion(w, e, 0xa309fbc71ULL, NULL);
        break;
    default:
        if (olc_state(status)) olc_status(w, e, status);   // (the Chain's states, wave 36e)
        break;
    }
    if (status == ULT_PK_ATTACK_S4 || status == ULT_PK_HI4 || status == ULT_PK_LW4) olm_stale_start(w, e, status);   // (claim ult.pikmin.stale)
}

static void olm_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (olc_state(a->status)) { olc_act(w, e); return; }   // (the Chain's states, wave 36e)
    {   // ref: SPECIAL_LW's script raises FIGHTER_PIKMIN_STATUS_SPECIAL_LW_FLAG_SORT (0x2100000C) at its frame 2: the Pikmin out of the party (a cling) answer in that record, before their own frame advances
        Entity *own = world_entity(w, e->art.spawner);
        bool sort = false;
        if (own && ult_wk_get_flag(ult_cext(own), 0x2100000Cu, &sort) && sort && ult_cext(own)->status != ULT_PIKMIN_SPECIAL_S_STATUS && a->pkw[7] != (s32)ult_cext(own)->status_serial) {
            a->pkw[7] = (s32)ult_cext(own)->status_serial;
            a->pkf[7] = (f32)(w->tick + 1);   // (the sim's script runs a record ahead of the trace's frame count: the game's Pikmin answers the next record, sp_pikmin_art 623)
        }
        if (a->pkf[7] > 0.0F && (f32)w->tick >= a->pkf[7]) {
            a->pkf[7] = 0.0F;
            if (a->status == ULT_PK_CLING) {
                // ref: SPECIAL_S_CLING exit: the constraint is removed and it is put where its model's trans joint stood: (+2.77, +0.24) from the cling place in sp_pikmin_art 622 -> 623 (claim ult.pikmin.cling-release, one sample)
                e->posture.pos.x += 2.7656F;
                e->posture.pos.y += 0.2376F;
                set_status(w, e, ULT_PK_RESPOND);
            }
        }
    }
    if (a->status == ULT_PK_WAIT || a->status == ULT_PK_FOLLOW || a->status == ULT_PK_TURN || a->status == ULT_PK_JUMP || a->status == ULT_PK_AIR_FOLLOW) olm_air_decide(w, e);   // (the queue's jump after him, PB-U-OLIMAR)
    if (a->status == ULT_PK_WAIT || a->status == ULT_PK_FOLLOW) olm_queue_decide(w, e);   // (the queue follows him, wave 39e)
    if (a->status == ULT_PK_CLING) {   // a Pikmin on a fighter stands in that fighter's hit stop too (sp_pikmin_hit 682: its bite comes 2 records late after the other Pikmin's hit stopped Fox for 2)
        Entity *v = a->pkw[1] >= 0 && a->pkw[1] < w->nentities ? &w->entities[a->pkw[1]] : NULL;
        if ((v && ult_cext(v)->stopped) || (f32)w->tick <= OLM_HOLD(a)) { a->frozen = 1; return; }
    }
    if (a->status == ULT_PK_ATTACK_AIR && a->pkw[4] == 0) {   // (the aerial's kind is set after the status begins)
        static const char *const kMot[5] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
        static const char *const kScr[5] = { "game_attackairn", "game_attackairf", "game_attackairb", "game_attackairhi", "game_attackairlw" };
        Entity *own = world_entity(w, e->art.spawner);
        s32 k = olm_air_kind(w, own);
        a->pkw[5] = k + 1;
        olm_stale_start(w, e, ULT_PK_ATTACK_AIR);   // (claim ult.pikmin.stale)
        a->power_mul = own && ult_cext(own)->dmg_mul > 0.0F ? ult_cext(own)->dmg_mul : 1.0F;   // (a short hop's aerial: mini_jump_attack_mul 0.85 on the Pikmin's hit too, sp_pikmin_dair_hit 371: 13.49 for 15.88)
        if (a->motion != ult_h40(kMot[k])) olm_motion(w, e, ult_h40(kMot[k]), kScr[k]);
    }
    f32 was = a->frame;
    a->frame += a->rate;
    a->pkw[4]++;
    f32 len = 0.0F;
    switch (a->status) {
    case ULT_PK_WAIT: len = olm_wait_len(a->motion); break;
    case ULT_PK_JUMP:
    case ULT_PK_AIR_FOLLOW:
        if (a->motion == 0x4a7b30616ULL && a->frame >= 32.0F) { a->motion = 0x4fb50df0cULL; a->frame -= 32.0F; }   // (jump's 32 records, then fall's loop of 12: sp_pikmin_follow_jump 350)
        if (a->motion == 0x4fb50df0cULL) len = 12.0F;
        break;
    case ULT_PK_ATTACK_S4_START:
        if (a->motion == 0x10c559e50dULL && a->frame >= 8.0F) { a->motion = 0x12671da10aULL; a->frame -= 8.0F; }   // (the 8-record clip gives way to the second at 335)
        break;
    case ULT_PK_HI4_START:
        if (a->motion == 0xf3f97e5beULL && a->frame >= 8.0F) { a->motion = 0x11a8f5a6bfULL; a->frame -= 8.0F; }
        break;
    case ULT_PK_LW4_START:
        if (a->motion == 0xf8c3c0cd7ULL && a->frame >= 8.0F) { a->motion = 0x11c51c9f26ULL; a->frame -= 8.0F; }
        break;
    case ULT_PK_PULL: len = 20.0F; break;
    case ULT_PK_FOLLOW: len = 24.0F; break;   // (the walk clip is 24 records: frame 23 then 0, sp_pikmin_follow_walk 336, w40e)
    case ULT_PK_CLING: len = 30.0F; break;   // (the script's loop 0 .. wait_loop_sync_mot)
    case ULT_PK_DEATH: {   // DEATH main's loop: the motion's end tells the owner, and the Pikmin goes (claim ult.pikmin.cling-hp)
        f32 dl = 35.0F;
        (void)ult_wpath_motion(ult_char(w, e), H("pikmin"), a->motion, NULL, NULL, &dl);
        if (a->frame >= dl) { remove_weapon(w, e); return; }
        break;
    }
    default: break;
    }
    if (len > 0.0F && a->frame >= len) {
        a->frame -= len;
        if (a->status == ULT_PK_WAIT) {   // the clip that ended draws the next (claim ult.pikmin.wait-clips)
            f32 rest = a->frame;
            olm_motion(w, e, olm_wait_clip(w, e), NULL);
            a->frame = rest;
        }
        if (a->status == ULT_PK_CLING) {   // the script's loop 0 .. wait_loop_sync_mot: the motion's end starts it over
            olm_motion(w, e, a->motion, olm_csc(w, e, "game_spsgrabattack"));
            return;
        }
    }
    if (e->scripts[0].script) script_step(w, e, &e->scripts[0], a->rate, was);
    olm_boxes(w, e);
}

static void olm_move(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (olc_state(a->status)) { olc_move(w, e); return; }   // (the Chain's states, wave 36e)
    switch (a->status) {
    case ULT_PK_HOLD: {
        s32 f = (s32)a->frame;
        if (f == 1 || f == 2) {
            if (f == 1) {   // the speed is made on the first move from the hand of that record: the two moves reach it (claim ult.pikmin.hold-lerp, sp_pikmin_art 482: the hand of 482 is the place of 483)
                Vec3 hh;
                if (olm_hand(w, e, &hh)) {
                    a->pkf[0] = (hh.x - e->posture.pos.x) * 0.5F;
                    a->pkf[1] = (hh.y - e->posture.pos.y) * 0.5F;
                }
            }
            e->posture.pos.x += a->pkf[0];
            e->posture.pos.y += a->pkf[1];
            a->speed[0] = a->pkf[0];
            a->speed[1] = a->pkf[1];
        } else {
            Vec3 h;
            a->speed[0] = a->speed[1] = 0.0F;
            if (olm_hand(w, e, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        }
        return;
    }
    case ULT_PK_FLY:
    case ULT_PK_CLING_REMOVE:
    case ULT_PK_DEATH:
    case ULT_PK_PULL: {
        f32 g = olm_ptc(w, e, "gravity_accel"), lim = olm_ptc(w, e, "gravity_limit_speed");
        a->speed[1] -= g;
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    case ULT_PK_ATTACK_S4_START: {
        Entity *own = world_entity(w, e->art.spawner);
        if (!own) return;
        f32 lr = (f32)own->posture.facing, tx = own->posture.pos.x + lr * ult_vl(w, e, "param_private", "attack_s4_offset_x"), was = e->posture.pos.x;
        s32 f = a->pkw[4];   // (the frames in the status: 1 and 2 are the lerp, from 3 on it rides the place)
        if (f == 1) e->posture.pos.x += (tx - e->posture.pos.x) * 0.5F;
        else e->posture.pos.x = tx;
        e->posture.pos.y = own->posture.pos.y;
        a->speed[0] = e->posture.pos.x - was;
        a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    case ULT_PK_ATTACK_S4: {
        f32 br = ult_vl(w, e, "param_pikmin", "attack_s4_speed_brake_x"), st = ult_vl(w, e, "param_pikmin", "attack_s4_speed_stable_x"), lim = ult_vl(w, e, "param_pikmin", "attack_s4_speed_limit_x");
        f32 ax = a->speed[0] < 0.0F ? -a->speed[0] : a->speed[0], sg = a->speed[0] < 0.0F ? -1.0F : 1.0F;
        ax -= br;
        if (ax > lim) ax = lim;
        if (ax < st) ax = st;
        a->speed[0] = sg * ax;
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];   // (the fall moves by the speed of the record before: 0.7 at 337, the record at 338 moves 0.7 and shows 0.64)
        a->speed[1] -= ult_vl(w, e, "param_pikmin", "attack_s4_accel_y");
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    case ULT_PK_COMP: {
        // ref: SPECIAL_LW_COMP exec (fn_44ad0): the records left count down; from force_move_frame on the gravity is off and the whole step runs to the target from where it stands, before that the x
        // step is (target - base) / left along the base line, the base moving by the step; the gravity energy adds the climb and fall (claim ult.pikmin.comp-step)
        Entity *own = world_entity(w, e->art.spawner);
        f32 tx = own ? own->posture.pos.x : e->posture.pos.x, ty = own ? own->posture.pos.y : e->posture.pos.y;
        s32 left = --a->pkw[6];
        if (left <= (s32)ult_vl(w, e, "param_pikmin", "special_lw_comp_force_move_frame")) {
            a->pkw[1] = 1;
            a->pkf[2] = 0.0F;
            a->pkf[3] = 0.0F;
        }
        f32 cx = a->pkw[1] ? e->posture.pos.x : a->pkf[0], cy = a->pkw[1] ? e->posture.pos.y : a->pkf[1];
        f32 dx = tx - cx, dy = ty - cy, len = sm_sqrtf(dx * dx + dy * dy), sx = 0.0F, sy = 0.0F;
        if (left > 1 && len > 0.0F) sx = dx / len * (len / (f32)left), sy = dy / len * (len / (f32)left);
        a->pkf[2] -= a->pkf[3];
        if (a->pkf[2] < -a->pkf[4]) a->pkf[2] = -a->pkf[4];
        if (a->pkw[1]) a->speed[1] = sy;
        else a->speed[1] = a->pkf[2];
        a->speed[0] = sx;
        if (!a->pkw[1]) {
            a->pkf[0] = cx + sx;
            a->pkf[1] = cy + sy;
        }
        e->posture.pos.x += a->speed[0];
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], a->speed[1], 0.0F);
        return;
    }
    case ULT_PK_HI4_START:
    case ULT_PK_LW4_START: {
        Entity *own = world_entity(w, e->art.spawner);
        if (!own) return;
        bool hi = a->status == ULT_PK_HI4_START;
        f32 lr = (f32)own->posture.facing;
        f32 ox = hi ? ult_vl(w, e, "param_private", "attack_hi4_offset_x") : ult_vl(w, e, "param_private", "attack_lw4_offset_x") * (f32)a->pkw[2];
        f32 oy = hi ? ult_vl(w, e, "param_private", "attack_hi4_offset_y") : ult_vl(w, e, "param_private", "attack_lw4_offset_y");
        f32 tx = own->posture.pos.x + lr * ox, ty = own->posture.pos.y + oy, was = e->posture.pos.x;
        if (a->pkw[4] == 1) {   // the first move is half way, the second reaches it, then it rides the place (as the forward smash's)
            e->posture.pos.x += (tx - e->posture.pos.x) * 0.5F;
            e->posture.pos.y += (ty - e->posture.pos.y) * 0.5F;
        } else {
            e->posture.pos.x = tx;
            e->posture.pos.y = ty;
        }
        a->speed[0] = e->posture.pos.x - was;
        a->speed[1] = 0.0F;
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    case ULT_PK_HI4: {
        f32 st = ult_vl(w, e, "param_pikmin", "attack_hi4_accel_y"), lim = ult_vl(w, e, "param_pikmin", "attack_hi4_speed_y");
        a->speed[1] -= st;
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos.y += a->speed[1];
        f32 dr = 0.0F, fdl = 0.0F;
        bool lands = a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fdl) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fdl + 0.01F;
        if (a->frame >= 13.0F && !lands) dr = -(f32)e->posture.facing * 0.1F;   // (the clip drifts it a tenth a record from its 13th frame; not on the landing record)
        e->posture.pos.x += dr;
        a->speed[0] = dr;
        e->kin.ch[KIN_SELF] = v3(dr, a->speed[1], 0.0F);
        return;
    }
    case ULT_PK_HI4_LANDING: {
        static const f32 kDx[9] = { 0.0F, 0.25F, 0.244F, 0.233F, 0.221F, 0.176F, 0.131F, 0.086F, 0.041F };
        s32 f = (s32)a->frame;
        if (f > 0 && f < 9) e->posture.pos.x -= (f32)e->posture.facing * kDx[f];
        return;
    }
    case ULT_PK_LW4: {
        static const f32 kDx[15] = { 0.0F, 2.991F, 1.648F, 1.625F, 1.486F, 1.231F, 1.082F, 0.891F, 0.72F, 0.379F, 0.246F, 0.143F, 0.124F, 0.088F, 0.033F };
        s32 f = (s32)a->frame;
        a->speed[0] = f > 0 && f < 15 ? (f32)e->posture.facing * kDx[f] : 0.0F;
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    case ULT_PK_ATTACK_AIR: {
        Entity *own = world_entity(w, e->art.spawner);
        if (own) e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y;
        return;
    }
    case ULT_PK_WING:
    case ULT_PK_WING_OUT: {
        // ref: the winged Pikmin hang on the owner's left hand joint (havel; the mean residual is 0.04 over 60 records, claim ult.pikmin.wing-joint)
        Entity *own = world_entity(w, e->art.spawner);
        Vec3 h;
        if (own && ult_joint_world(w, own, H("havel"), &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        return;
    }
    case ULT_PK_FALL: {
        f32 g = olm_ptc(w, e, "gravity_accel"), lim = olm_ptc(w, e, "gravity_limit_speed");
        a->speed[1] -= g;
        if (a->speed[1] < -lim) a->speed[1] = -lim;
        e->posture.pos.y += a->speed[1];
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        return;
    }
    case ULT_PK_JUMP:
    case ULT_PK_AIR_FOLLOW:
        olm_air_move(w, e);
        return;
    case ULT_PK_FOLLOW: {
        if (a->pkf[2] > 0.5F) { olm_follow_move(w, e); return; }
        // the walk to the queue place (a fit: the game's follow AI accelerates by 0.135 a record, ult.pikmin.follow)
        Entity *own = world_entity(w, e->art.spawner);
        if (!own) return;
        f32 tx = own->posture.pos.x - (f32)own->posture.facing * kOlmSlot[olm_rank(w, e)], dx = tx - e->posture.pos.x;
        f32 dir = dx >= 0.0F ? 1.0F : -1.0F, adx = dx * dir;
        f32 v = a->pkf[5] + 0.135F;
        f32 lim = 0.54F;
        if (v > lim) v = lim;
        if (v > adx) v = adx;
        a->pkf[5] = v;
        a->speed[0] = dir * v;
        e->posture.pos.x += a->speed[0];
        e->kin.ch[KIN_SELF] = v3(a->speed[0], 0.0F, 0.0F);
        return;
    }
    default:
        return;
    }
}

// ref: the thrown Pikmin's SEARCH box (game_spsthrown: macros::SEARCH, id 0, 7.0 radius at the node + 3 up, COLLISION_KIND_MASK_HSR): a fighter's hurtbox in it is what the flight clings to
// (claim ult.pikmin.search): sp_pikmin_art 513 is the first record the sphere reaches Fox (a hair under touching: the overlap is -0.038 on the trace's own hurtboxes, so the test is lenient by 0.05)
static bool olm_search(World *w, Entity *e, s32 *victim, s32 *hurt)
{
    Entity *own = world_entity(w, e->art.spawner);
    f32 R = 7.0F * kOlmReach[ult_art(e)->pkw[0] % 5];
    Vec3 c = v3(e->posture.pos.x, e->posture.pos.y + 3.0F, e->posture.pos.z);
    f32 best = -0.05F;
    bool found = false;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *v = &w->entities[i];
        if (v == own || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE) continue;
        if (ult_cext(v)->status < 0) continue;
        for (u32 k = 0; k < v->hit.body.nhurt; k++) {
            const Hurtbox *hu = &v->hit.hurt[k];
            if (hu->state != SM_HURT_NORMAL) continue;
            f32 d2 = hit_capsule_dist2(c, c, hu->wa, hu->wb);
            f32 d = sm_sqrtf(d2);
            f32 ov = R + hu->radius - d;
            if (ov > best && !found) { *victim = i; *hurt = (s32)k; found = true; }   // (the lowest hurtbox index that reaches: ult.hit.hurtbox-pick, 28e; Fox's 7 and 9 both do at 513, the clinging Pikmin keeps to 7)
        }
        if (found) break;
    }
    return found;
}

// the constraint of SPECIAL_S_CLING main (set_model_constraint_pos_ort on the target node from frame 3) follows the victim's joint every record, in its hit stop too. The Pikmin sits on the
// joint plus a fixed offset in the joint's frame, (1.4, 0.3, -1.0) (claim ult.pikmin.cling-offset: least squares over the 99 cling records of sp_pikmin_art against Fox's hurtbox 7 joint, the
// lowest hurtbox that reached: residual 1e-5), and its z stays the stage's
static void olm_cling_follow(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *v = a->pkw[1] >= 0 && a->pkw[1] < w->nentities ? &w->entities[a->pkw[1]] : NULL;
    if (!v) return;
    if (a->frame >= 3.0F) a->pkw[5] = 1;   // (the lua sets the constraint once, from motion frame 3; it holds through the loops)
    if (!a->pkw[5]) return;
    const UltChar *vc = ult_char(w, v);
    if (a->pkw[2] < 0 || (u32)a->pkw[2] >= vc->nhurt) return;
    s32 bone = vc->hurt[a->pkw[2]].bone;
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, v, m);
    if (bone < 0 || (u32)bone >= nb) return;
    const Mat43 *q = &m[bone];
    static const f32 L[3] = { 1.4F, 0.3F, -1.0F };
    e->posture.pos.x = q->m[3][0] + L[0] * q->m[0][0] + L[1] * q->m[1][0] + L[2] * q->m[2][0];
    e->posture.pos.y = q->m[3][1] + L[0] * q->m[0][1] + L[1] * q->m[1][1] + L[2] * q->m[2][1];
    // ref: the clinging Pikmin's hurtbox (HitModule of pikmin_pikmin: one capsule of radius 2 and length 2 on its Hip, normal through the cling; the probe's item hurtboxes, PT1219 round 4):
    // its Hip over the bite's clip, in the frame of the victim's joint. The fit (claim ult.pikmin.cling-hurt, sp_pikmin_cling_dsmash 343 .. 446): the capsule's end on the Hip at
    // (1.809, 0.246, -0.691) + (hip y, -hip z, -hip x) in the joint's frame (0.06 rms; 0.1 .. 0.15 over the mash, reflect and up-tilt takes), the other end 2 along the Hip's own turn (0.9 rms)
    {
        f32 h[12];
        Hurtbox *hu = &e->hit.hurt[0];
        if (ult_wpath_get(ult_char(w, e), H("pikmin"), H("hip"), a->motion, a->frame, h)) {
            static const f32 Lb[3] = { 1.809F, 0.246F, -0.691F }, D[3] = { 0.116F, 1.193F, 1.193F };
            f32 lb[3] = { Lb[0] + h[1], Lb[1] - h[2], Lb[2] - h[0] }, u[3];
            for (int r = 0; r < 3; r++) u[r] = h[3 + 3 * r] * D[0] + h[4 + 3 * r] * D[1] + h[5 + 3 * r] * D[2];
            f32 la[3] = { lb[0] + u[1], lb[1] - u[2], lb[2] - u[0] };
            hu->wb = v3(q->m[3][0] + lb[0] * q->m[0][0] + lb[1] * q->m[1][0] + lb[2] * q->m[2][0], q->m[3][1] + lb[0] * q->m[0][1] + lb[1] * q->m[1][1] + lb[2] * q->m[2][1],
                        q->m[3][2] + lb[0] * q->m[0][2] + lb[1] * q->m[1][2] + lb[2] * q->m[2][2]);
            hu->wa = v3(q->m[3][0] + la[0] * q->m[0][0] + la[1] * q->m[1][0] + la[2] * q->m[2][0], q->m[3][1] + la[0] * q->m[0][1] + la[1] * q->m[1][1] + la[2] * q->m[2][1],
                        q->m[3][2] + la[0] * q->m[0][2] + la[1] * q->m[1][2] + la[2] * q->m[2][2]);
            hu->radius = 2.0F;
            hu->state = SM_HURT_NORMAL;
        }
    }
}

static void olm_collide(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    {   // a Pikmin past the blast zone is gone (a throw away from the foe sails off the stage: sp_pikmin_throw_away 349 -> gone at 440 at x 241.56, FD's right blast line 240; claim ult.pikmin.blast)
        const Stage *bst = world_stage(w);
        if (bst && (e->posture.pos.y > bst->blast.top || e->posture.pos.y < bst->blast.bottom || e->posture.pos.x < bst->blast.left || e->posture.pos.x > bst->blast.right)) { remove_weapon(w, e); return; }
    }
    if (a->status == ULT_PK_CLING) {
        olm_cling_follow(w, e);
        // ref: SPECIAL_S_CLING main's loop: the cling lasts while ControlModule::clatter_time is above 0. It starts at param_pikmin special_s_cling_frame (300) + special_s_cling_frame_add (80) and
        // drains one a record, hit stops counted (sp_pikmin_hit 339 -> 719); the victim's mashing takes more off: a stick flick special_s_lever_clatter_frame (7), a press of B, jump, guard or
        // grab 1.8 times that (12.6; A never counts, a record with a flick counts the flick only), a flick only the way the last counted one did not go (the up tilt's flick
        // counts, the up smashes after it do not: sp_pikmin_cling_utilt 380 / 430 / 500; the Reflector's second press counts its button: sp_pikmin_cling_reflect 440), one input in 7 records (claim ult.pikmin.cling-mash: the probe's clatter in
        // sp_pikmin_cling_mash / _dodge / _dsmash)
        const Entity *v = a->pkw[1] >= 0 && a->pkw[1] < w->nentities ? &w->entities[a->pkw[1]] : NULL;
        f32 lever = ult_vl(w, e, "param_pikmin", "special_s_lever_clatter_frame");
        if (v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_ULTIMATE) {
            const UltPad *pd = &ult_cext(v)->pad;
            const f32 dir = pd->flick[1] == 0 ? (pd->stick[1] < 0.0F ? 1.0F : 2.0F) : pd->flick[0] == 0 ? (pd->stick[0] < 0.0F ? 3.0F : 4.0F) : 0.0F;
            const bool flick = dir > 0.0F && dir != OLM_MASH_DIR(a), press = (pd->trigger & 0x1Eu) != 0;
            if ((flick || press) && (f32)w->tick - OLM_MASH_AT(a) >= lever) {
                OLM_MASH(a) += flick ? lever : 1.8F * lever;
                OLM_MASH_AT(a) = (f32)w->tick;
                if (flick) OLM_MASH_DIR(a) = dir;
            }
        }
        if ((f32)w->tick - a->pkf[6] + OLM_MASH(a) >= ult_vl(w, e, "param_pikmin", "special_s_cling_frame") + ult_vl(w, e, "param_pikmin", "special_s_cling_frame_add")) { set_status(w, e, ULT_PK_CLING_REMOVE); return; }
    }
    if (a->frozen) return;
    switch (a->status) {
    case ULT_PK_PULL_START:
        if (a->pkw[4] >= 1) e->situation = SM_AIR;   // (the game's ground flag of the pull-out start drops after its first record: sp_pikmin_art 44 -> 45)
        if (a->pkw[4] >= 4) set_status(w, e, ULT_PK_PULL);
        break;
    case ULT_PK_PULL: {
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + fd + 0.01F;
            if (e->posture.pos.y <= floor_y) {
                e->posture.pos.y = floor_y;
                set_status(w, e, ULT_PK_PULL_LAND);
            }
        }
        break;
    }
    case ULT_PK_HI4_START:
    case ULT_PK_LW4_START:
        break;   // (the smash's script ends it: ult_pikmin_shoot)
    case ULT_PK_HI4: {
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.01F) {
            e->posture.pos.y = e->posture.pos_prev.y + fd + 0.01F;
            set_status(w, e, ULT_PK_HI4_LANDING);
        }
        break;
    }
    case ULT_PK_HI4_LANDING:
        if (a->pkw[4] >= 13) set_status(w, e, ULT_PK_WAIT);   // (sp_pikmin_usmash_hit 393 .. 405)
        break;
    case ULT_PK_LW4:
        if (a->pkw[4] >= 32) set_status(w, e, ULT_PK_TURN);   // (the clip's 32 records: sp_pikmin_dsmash_hit 348 .. 379)
        break;
    case ULT_PK_ATTACK_AIR: {
        Entity *own = world_entity(w, e->art.spawner);
        if (!own || ult_cext(own)->status != 54) set_status(w, e, ULT_PK_WAIT);
        break;
    }
    case ULT_PK_WING_IN:
        if (a->pkw[4] >= 9) set_status(w, e, ULT_PK_WING);
        break;
    case ULT_PK_WING:
        if (a->pkw[4] >= 14) set_status(w, e, ULT_PK_WING_OUT);
        break;
    case ULT_PK_WING_OUT: {
        // ref: they let go when he is low: his y over the floor under 8.5, the second Pikmin first, one record apart (sp_pikmin_uphit 417, sp_pikmin_air 1058, sp_pikmin_art 812; claim ult.pikmin.wing-out)
        Entity *own = world_entity(w, e->art.spawner);
        f32 fd = 0.0F;
        s32 rk = olm_rank(w, e);
        if (own && env_floor_below(w, (Vec2){ own->posture.pos.x, own->posture.pos_prev.y }, &fd) >= 0 && -fd <= 8.5F + 0.8F * (f32)(rk == 1 ? 1 : rk == 0 ? 0 : -2)) {
            f32 lr = (f32)own->posture.facing;
            e->posture.pos.x = own->posture.pos.x - lr * kOlmSlot[rk];
            e->posture.pos.y = own->posture.pos.y + fd + 0.01F;
            set_status(w, e, ULT_PK_WAIT);
        }
        break;
    }
    case ULT_PK_PULL_LAND:
        if (a->pkw[4] >= 24) {
            // R3-ULT-LOOKS (claim ult.pikmin.pull-land-turn): it turns round only when its queue place is behind it; one already on its place waits. The entrance's
            // second Pikmin, 0.01 from its place, waits from 182 in the game (gfx_entry_pacman_pikmin) where ours turned (182 .. 189) and stepped a record the wrong way;
            // the third, 4.8 short behind, turns (199 .. 206) in both. SM_ULT_PIK_LANDTURN=1: always turned as before
            Entity *own = world_entity(w, e->art.spawner);
            const f32 tx = own ? own->posture.pos.x - (f32)own->posture.facing * kOlmSlot[olm_rank(w, e)] : e->posture.pos.x;
            // (one short of it ahead walks straight on: the first, 4.1 short, is in GROUND_FOLLOW from 164 with no turn)
            const f32 ahead = (tx - e->posture.pos.x) * (f32)e->posture.facing;
            if (!own || getenv("SM_ULT_PIK_LANDTURN") || ahead < -0.5F) set_status(w, e, ULT_PK_TURN);
            else if (ahead > 0.5F) set_status(w, e, ULT_PK_FOLLOW);
            else set_status(w, e, ULT_PK_WAIT);
        }
        break;
    case ULT_PK_CLING_REMOVE: {
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0) {
            f32 floor_y = e->posture.pos_prev.y + fd + 0.01F;
            if (e->posture.pos.y <= floor_y) {
                e->posture.pos.y = floor_y;
                set_status(w, e, ULT_PK_FLY_LAND);
            }
        }
        break;
    }
    case ULT_PK_JUMP:
    case ULT_PK_AIR_FOLLOW:
        olm_air_collide(w, e);
        break;
    case ULT_PK_FLY_LAND:
        if (a->pkw[4] >= 30) set_status(w, e, ULT_PK_TURN);   // (sp_s_landing: 763 .. 792, sp_pikmin_hit)
        break;
    case ULT_PK_ATTACK_S4_START:
        break;   // (the forward smash's script ends it: ult_pikmin_shoot_s4)
    case ULT_PK_ATTACK_S4: {
        f32 fd = 0.0F;
        if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.01F) {
            e->posture.pos.y = e->posture.pos_prev.y + fd + 0.01F;
            set_status(w, e, ULT_PK_ATTACK_S4_LAND);
        }
        break;
    }
    case ULT_PK_ATTACK_S4_LAND:
        if (a->pkw[4] >= 89) set_status(w, e, ULT_PK_TURN);   // (sp_pikmin_smash 375 .. 463)
        break;
    case ULT_PK_RESPOND:
        if (a->pkw[4] >= 18) set_status(w, e, ULT_PK_COMP);   // (sp_lw_respond runs 17 records: 623 .. 639, sp_pikmin_art)
        break;
    case ULT_PK_COMP:
        if (a->pkw[6] <= 0) {   // the records are used up: it is put on the owner and falls
            Entity *own = world_entity(w, e->art.spawner);
            if (own) e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y;
            set_status(w, e, ULT_PK_FALL);
        }
        break;
    case ULT_PK_FALL: {
        f32 fd = 0.0F;
        if (a->pkw[4] >= 1 && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos.y + 1.0F + fd + 0.01F) {
            e->posture.pos.y = e->posture.pos.y + 1.0F + fd + 0.01F;
            set_status(w, e, ULT_PK_LANDING);
        }
        break;
    }
    case ULT_PK_LANDING:
        if (a->pkw[4] >= 1) set_status(w, e, ULT_PK_TURN);
        break;
    case ULT_PK_TURN: {
        if (a->pkw[4] >= 8 && a->path_hist[30][0] > 1.5F) {   // (the turn on its place: it waits facing him, R3-ULT-LOOKS)
            Entity *own = world_entity(w, e->art.spawner);
            if (own) e->posture.facing = own->posture.pos.x >= e->posture.pos.x ? 1 : -1;
            a->path_hist[30][0] = 0.0F;
            set_status(w, e, ULT_PK_WAIT);
            break;
        }
        if (a->pkw[4] >= 8 && a->path_hist[30][0] > 0.5F) { olm_follow_resume(w, e); break; }   // (a turn of the queue's follow: it goes on in the same model, w39e)
        if (a->pkw[4] >= 8) {
            Entity *own = world_entity(w, e->art.spawner);
            if (own) {
                f32 tx = own->posture.pos.x - (f32)own->posture.facing * kOlmSlot[olm_rank(w, e)];
                e->posture.facing = tx >= e->posture.pos.x ? 1 : -1;
            }
            set_status(w, e, ULT_PK_FOLLOW);
        }
        break;
    }
    case ULT_PK_FOLLOW: {
        if (a->pkf[2] > 0.5F) break;   // (the queue's own follow stops in olm_queue_decide)
        Entity *own = world_entity(w, e->art.spawner);
        if (own) {
            f32 tx = own->posture.pos.x - (f32)own->posture.facing * kOlmSlot[olm_rank(w, e)];
            if ((tx > e->posture.pos.x ? tx - e->posture.pos.x : e->posture.pos.x - tx) < 0.01F) {
                const s32 face = own->posture.pos.x >= e->posture.pos.x ? 1 : -1;
                // R3-ULT-LOOKS (claim ult.pikmin.pull-land-turn): on its place facing away from him it turns round first (TURN, 8 records), then waits facing him:
                // the entrance's third Pikmin, walked back to its place, turns 219 .. 226 in the game and waits facing him from 227; ours snapped round at 218
                // and the walk's last records showed its back to him. SM_ULT_PIK_LANDTURN=1: as before
                if (face != e->posture.facing && !getenv("SM_ULT_PIK_LANDTURN")) {
                    set_status(w, e, ULT_PK_TURN);
                    a->path_hist[30][0] = 2.0F;   // (the turn ends in WAIT facing him: case ULT_PK_TURN)
                } else {
                    e->posture.facing = face;   // (it waits facing him)
                    set_status(w, e, ULT_PK_WAIT);
                }
            }
        }
        break;
    }
    case ULT_PK_FLY: {
        s32 vi = -1, hi = -1;
        if (a->pkw[0] % 5 != 4 && olm_search(w, e, &vi, &hi)) {   // (the purple one's script has no SEARCH box: it hits and sends, claim ult.pikmin.colour-scripts)
            Entity *v = &w->entities[vi];
            const UltChar *vc = ult_char(w, v);
            Vec3 j;
            a->pkw[1] = vi;
            a->pkw[2] = hi;
            a->pkf[2] = a->pkf[3] = a->pkf[4] = 0.0F;
            if (hi >= 0 && (u32)hi < vc->nhurt && ult_joint_world(w, v, vc->hurt[hi].node, &j)) {
                a->pkf[2] = e->posture.pos.x - j.x;
                a->pkf[3] = e->posture.pos.y - j.y;
                a->pkf[4] = e->posture.pos.z - j.z;
            }
            set_status(w, e, ULT_PK_CLING);
        } else {
            f32 fd = 0.0F;
            if (a->speed[1] < 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &fd) >= 0 && e->posture.pos.y <= e->posture.pos_prev.y + fd + 0.01F) {
                e->posture.pos.y = e->posture.pos_prev.y + fd + 0.01F;
                set_status(w, e, ULT_PK_FLY_LAND);
            } else if (a->pkw[4] >= 300) {
                set_status(w, e, ULT_PK_FLY_LAND);
            }
        }
        break;
    }
    default:
        break;
    }
}

// a hit on a fighter (the late phase): the cling's own hits go on (its box is the game's ATTACK)
static void olm_hit(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (olc_state(a->status)) { olc_hit(w, e); return; }   // (the Chain's throw box, wave 36e)
    if (a->status != ULT_PK_FLY && a->status != ULT_PK_ATTACK_S4 && a->status != ULT_PK_HI4 && a->status != ULT_PK_LW4 && a->status != ULT_PK_ATTACK_AIR) return;
    // the smash's hit stops the Pikmin for the victim's stop frames - 1 (the event's hitlag_attacker: 14 for 17.64, sp_pikmin_smash 342)
    if (a->hit_victim >= 0 && a->hit_victim < w->nentities && w->entities[a->hit_victim].kind == SM_KIND_FIGHTER && w->entities[a->hit_victim].game == SM_GAME_ULTIMATE) {
        const UltDamageLog *l = &ult_cext(&w->entities[a->hit_victim])->dlog;
        if (l->attacker == (s8)entity_index(w, e) && l->hitstop > 0) {
            a->hitlag = l->hitstop - 1;
            Entity *own = world_entity(w, e->art.spawner);
            if (a->status == ULT_PK_ATTACK_AIR && own && own->kind == SM_KIND_FIGHTER && a->hitlag > ult_cext(own)->stop_hit) {   // (claim ult.pikmin.air-owner-stop: the aerial's Pikmin stops Olimar for the same frames, sp_pikmin_dair_hit 371)
                UltExt *x = ult_ext(own);
                x->stop_hit = a->hitlag;
                x->stop_hit_total = 0;
                x->stop_frame0 = x->frame;
                x->stop_age = 0;
            }
        }
    }
}

bool ult_pikmin_cling_box(const Entity *e)
{
    return e->kind == SM_KIND_ARTICLE && e->art.kind == ULT_WK_PIKMIN && ult_cart(e)->status == ULT_PK_CLING;
}

// ref: param_pikmin special_s_cling_damage_hit_stop_dec (5): the victim of a clinging Pikmin's hit stops that many frames less than the formula's (hitstop 7 for 2.52: Fox 2, the Pikmin 6)
s32 ult_pikmin_cling_stop_dec(const World *w, const Entity *e)
{
    return (s32)ult_vl(w, e, "param_pikmin", "special_s_cling_damage_hit_stop_dec");
}

// the victim's stop of a bite whose formula stop is n: n - dec, and never more than 2 (the white one's bite, formula stop 9: Fox 2 where n - dec is 4, sp_pikmin_colors 882; claim ult.pikmin.cling-stop-cap)
s32 ult_pikmin_cling_victim_stop(const World *w, const Entity *e, s32 n)
{
    s32 dec = ult_pikmin_cling_stop_dec(w, e), s = n > dec ? n - dec : 0;
    return s > 2 ? 2 : s;
}

// ref: game_attacks4sjump's ATTACK sits on a bone of the Pikmin model (hash 0x057ac2c32e = 23534420782 in the trace, not the top node): its place relative to the Pikmin over the motion's
// records, read off sp_pikmin_smash 337 .. 358 (claim ult.pikmin.s4-box; z against the facing, the last record is held)
static Vec3 olm_hb_place(const World *w, const Entity *e, const Hitbox *hb, Vec3 p)
{
    if (olc_state(ult_cart(e)->status)) return olc_hb_place(e, hb, p);   // (the Chain's throw boxes, wave 36e)
    (void)hb;
    const UltArticle *a = ult_cart(e);
    if (a->status == ULT_PK_FLY && a->pkw[0] % 5 == 4) {   // ref: the purple Pikmin's flight box (game_spsthrown_v) is on the Hip node of its model: the node's place over the clip, in the facing's frame (world x = facing x model z, y = y, z = facing x model x; claim ult.pikmin.box-bone)
        f32 n[12];
        if (ult_wpath_get(ult_char(w, e), H("pikmin"), H("hip"), a->motion, a->frame, n)) {
            f32 lr = (f32)e->posture.facing;
            return v3(e->posture.pos.x + lr * n[2], e->posture.pos.y + n[1], e->posture.pos.z + lr * n[0]);
        }
    }
    {   // ref: the down smash's and air attack's boxes ride a bone of the Pikmin model: their places relative to it over the clip, read off sp_pikmin_dsmash_hit / sp_pikmin_dair_hit / sp_pikmin_fair_hit
        // (x and z along its facing; claims ult.pikmin.lw4-box, ult.pikmin.air-box)
        f32 lr = (f32)e->posture.facing;
        s32 i = (s32)a->frame;
        if (a->status == ULT_PK_ATTACK_AIR) {   // (the forward air's box swings down in front, the down air's hangs under: claim ult.pikmin.air-box; the other aerials keep the script's place)
            static const f32 kFx[3] = { 10.851F, 12.185F, 11.233F }, kFy[3] = { 7.829F, 4.409F, -0.152F }, kFz[3] = { 1.527F, -0.523F, -0.032F };
            static const f32 kD0x[8] = { 0.780F, 0.099F, -0.264F, -0.339F, -0.198F, -0.211F, -0.414F, -0.471F }, kD0y[8] = { -7.578F, -7.998F, -7.775F, -7.861F, -7.623F, -7.433F, -7.612F, -7.727F };
            static const f32 kD0z[8] = { 0.066F, -0.066F, -0.154F, -0.282F, -0.291F, -0.331F, -0.540F, -0.649F };
            static const f32 kD1x[2] = { 0.789F, 0.102F }, kD1y[2] = { -6.583F, -7.002F }, kD1z[2] = { -0.028F, 0.016F };
            s32 hi = (s32)(hb - e->hit.hb);
            if (a->pkw[5] == 2 && i >= 6 && i <= 8) return v3(e->posture.pos.x + lr * kFx[i - 6], e->posture.pos.y + kFy[i - 6], e->posture.pos.z + lr * kFz[i - 6]);
            if (a->pkw[5] == 5 && hi == 0 && i >= 8 && i <= 15) return v3(e->posture.pos.x + lr * kD0x[i - 8], e->posture.pos.y + kD0y[i - 8], e->posture.pos.z + lr * kD0z[i - 8]);
            if (a->pkw[5] == 5 && hi == 1 && i >= 8 && i <= 9) return v3(e->posture.pos.x + lr * kD1x[i - 8], e->posture.pos.y + kD1y[i - 8], e->posture.pos.z + lr * kD1z[i - 8]);
        }
        if (a->status == ULT_PK_LW4) {   // ref: the box rides the model's Head1 node, relative to the Trans node's travel (the sampled node replaces the old tables; claim ult.pikmin.lw4-box, wave 38e)
            f32 h[12], t[12], fr = (f32)(i < 0 ? 0 : i > 8 ? 8 : i);
            if (ult_wpath_get(ult_char(w, e), H("pikmin"), H("head1"), a->motion, fr, h) && ult_wpath_get(ult_char(w, e), H("pikmin"), H("trans"), a->motion, fr, t))
                return v3(e->posture.pos.x + lr * (h[2] - t[2]), e->posture.pos.y + h[1], e->posture.pos.z + lr * (f32)(a->pkw[2] < 0 ? -1 : 1) * (h[0] - t[0]));   // (z follows the owner's facing, not the Pikmin's)
        }
    }
    if (a->status == ULT_PK_HI4) p.x = e->posture.pos.x + (f32)e->posture.facing * hb->offset.z;   // (the script's z is forward; the node's x is not the world's here)
    if (a->status != ULT_PK_ATTACK_S4) return p;
    f32 h[12], fr = a->frame < 0.0F ? 0.0F : (f32)((s32)a->frame % 10);   // ref: Head1 of the model over the clip, a 10-record loop (wave 38e; claim ult.pikmin.s4-box; sp_pikmin_smash 359: frame 8 is the sample, not a held 7)
    if (!ult_wpath_get(ult_char(w, e), H("pikmin"), H("head1"), a->motion, fr, h)) return p;
    f32 lr = (f32)e->posture.facing;
    return v3(e->posture.pos.x + lr * h[2], e->posture.pos.y + h[1], e->posture.pos.z + lr * h[0]);
}

// --- a hit on the clinging Pikmin (PT1219 round 4; claim ult.pikmin.cling-hp) ---------------------------------------------------------------------------------------------------------------
// ref: the probe's item hp and state (sp_pikmin_cling_dsmash, _mash, _reflect, _jabs): a fighter's box on its hurtbox (ult_hit.c strike_items) takes the box's damage, cut to a whole number, off its
// HP (jab 1.8 -> 1, down smash 12 -> 12, Reflector 2 -> 2), and the fighter and the Pikmin stop for the hit. At 0 or below it goes to DEATH (no draw); else one draw of the weapon stream
// (sv_math randf 100) knocks it off (SPECIAL_S_CLING_REMOVE) when it is below param_pikmin special_s_damage_remove_rate (36) x the share of its HP lost: sp_pikmin_cling_mash 481 (hp 2 -> 1,
// draw 4.0) came off; nine other hits stayed with draws of 24.3 .. 98.2 against 6 .. 30 (the rule is one fit of a single knock-off: claim ult.pikmin.cling-remove-roll)
static bool olm_strikable(const World *w, const Entity *art, f32 *r)
{
    (void)w;
    const UltArticle *a = ult_cart(art);
    if (a->ended || a->status != ULT_PK_CLING || art->hit.hurt[0].state != SM_HURT_NORMAL) return false;
    *r = art->hit.hurt[0].radius;
    return true;
}

static void olm_strike_seg(const Entity *art, Vec3 *p0, Vec3 *p1)
{
    *p0 = art->hit.hurt[0].wa;
    *p1 = art->hit.hurt[0].wb;
}

// Another weapon's box on a clinging Pikmin (PT1219 round 5): Fox's laser takes its 3 off the Pikmin's HP and is spent (sp_pikmin_cling_mash 440: hp 5 -> 2, the bullet gone in the
// record it was shot); the knock-off draw follows as for a fighter's hit (the weapon stream's 98.2 there: it stays). Neither side stops for it (the Pikmin's 6 at 440 is its own bite's on Fox).
// A weapon of the Pikmin's own side passes. Claim ult.pikmin.cling-weapon-hit
static bool olm_cling_damage(World *w, Entity *art, f32 dmg)
{
    UltArticle *a = ult_art(art);
    f32 hpmax = (f32)(s32)(olm_ptc(w, art, "hp") * ult_vl(w, art, "param_pikmin", "hp_mul"));
    OLM_LOST(a) += (f32)(s32)dmg;
    f32 hp = hpmax - OLM_LOST(a);
    if (hp <= 0.0F) {
        set_status(w, art, ULT_PK_DEATH);
        return true;
    }
    u32 word = 0;
    f32 roll = ult_game_rand(w, ult_h40("weapon"), &word) ? (f32)word * (100.0F / 4294967296.0F) : 100.0F;
    f32 chance = hpmax > 0.0F ? ult_vl(w, art, "param_pikmin", "special_s_damage_remove_rate") * (hpmax - hp) / hpmax : 0.0F;
    if (roll < chance) set_status(w, art, ULT_PK_CLING_REMOVE);
    return false;
}

static bool olm_struck_weapon(World *w, Entity *art, Entity *wp, u32 hbi)
{
    UltArticle *a = ult_art(art);
    if (wp->art.spawner == art->art.spawner || wp->art.kind == ULT_WK_PIKMIN) return false;   // (his own side's weapons, and the Pikmin themselves)
    f32 inst = -1.0F - (f32)(wp->art.id & 0x7FFFFF);
    if (OLM_LOCK(a) == inst) return false;
    OLM_LOCK(a) = inst;
    (void)olm_cling_damage(w, art, wp->hit.hb[hbi].damage);
    wp->art.outcome |= SM_AOUT_HIT;
    return true;
}

static bool olm_struck(World *w, Entity *art, Entity *atk, u32 hbi)
{
    UltArticle *a = ult_art(art);
    if (world_entity(w, art->art.spawner) == atk) return false;   // (his own boxes pass his Pikmin)
    const Hitbox *hb = &atk->hit.hb[hbi];
    f32 inst = (f32)((((u32)ult_cext(atk)->attack_instance * 4096u + (ult_cext(atk)->status_serial & 4095u)) & 0x7FFFFFu) + 1u);   // (one hit of an attack, as the tree's)
    if (OLM_LOCK(a) == inst) return false;
    OLM_LOCK(a) = inst;
    UltExt *x = ult_ext(atk);
    // (the fighter's motion stops 3 records less than the hit's stop the probe shows, creeping one frame over it, and runs on through the last 3: sp_pikmin_cling_jabs2 446 .. 455 for 12,
    // sp_pikmin_cling_dsmash 447 .. 457 for 13, sp_pikmin_cling_reflect 382 .. 389 for 10; the sim's creep is a quarter of that, claim ult.pikmin.cling-hit-stop)
    s32 n = ult_hitstop_frames(w, atk, ult_stale_damage(w, atk, hb, false), hb->hitlag_mul * ult_attr_stop_mul(w, atk, ult_cext(atk)->hb_attr[hbi]));
    if (n - 5 > x->stop_hit) {
        x->stop_hit = n - 5;
        x->stop_hit_total = n - 5;
        x->stop_frame0 = x->frame;
        x->stop_age = 0;
    }
    x->jostle_ignore = (s32)ult_cp(w, atk, "hit_stop_invalid_jostle_frame");
    // (an electric box does not stop the Pikmin itself (its hitlag 0): killed, it flies at once (sp_pikmin_cling_reflect 502), else its cling's motion holds for the n - 1 records
    //  the fighter's stop shows (383 .. 392); the jab's and the down smash's stop it n - 1 (sp_pikmin_cling_jabs2 446, _dsmash 447 dead). Claim ult.pikmin.cling-hit-stop)
    const bool elec = ult_cext(atk)->hb_attr[hbi] == ult_h40("collision_attr_elec");
    (void)olm_cling_damage(w, art, hb->damage);
    if (elec) OLM_HOLD(a) = a->status == ULT_PK_CLING ? (f32)(w->tick + (u32)(n - 1)) : 0.0F;
    else a->hitlag = n - 1;
    return true;
}
