// ult_ft_tantan_art_grab.inc — Min Min's grab arms (research/ultimate/status_interpreter.md section 56f). Included by ult_article.c after ult_ft_tantan_art.inc.
//
// The catch's pull (CATCH_PULL 0x38) shows four articles from the record the arm connects: the two ropes (tantan_spiralleft 534, tantan_spiralright 535) and the fists they carry (tantan_punch1 536,
// tantan_punch3 538), listed in that order (ids 0 .. 3: rope L, fist L, rope R, fist R) and gone with the status (sp_tantan_grab 350 .. 355). They have no box. The ropes play the catch motions
// (0xc8a96ffd5 / 0xc7099c2b6, the hashes CATCH_PULL's main hands fn_204c0) from frame 60 - t at the rate t / pull frames (t = IW_FLOAT_CATCH_FRAME: the spiral's motion frame when the reach ended,
// 10 in the recording; the pull lasts catch_pull_frame = 6 records, 1 when the victim is within catch_pull_imm_distance); the fists play catch_wait (0xa02480224) from frame 1 at rate 1.
// The dash grab's pull (CATCH_DASH_PULL 0x3A, one record) lists them the same way (wave 44c). Claim ult.tantan.catch-arms.
#define TM_CATCH 5   // the regime of a grab arm (TM_REGIME)
static void tm_catch_place(World *w, Entity *e, const Entity *own, const Entity *vic);

static void tm_catch_make(World *w, Entity *owner, Entity *victim)
{
    s32 rk = 2;   // (the right arm's kind: its fist is the weapon PUNCH1 + kind, claim ult.tantan.arm-swap; sp_tantan_w48c_grab1: punch2 after one swap)
    (void)ult_wk_get_int(ult_cext(owner), 0x100000D0u, &rk);
    const s32 kOrder[4] = { ULT_WK_TANTAN_SPIRALLEFT, ULT_WK_TANTAN_PUNCH1, ULT_WK_TANTAN_SPIRALRIGHT, ULT_WK_TANTAN_PUNCH1 + (rk >= 0 && rk <= 2 ? rk : 2) };
    static const u64 kMotion[4] = { 0xc8a96ffd5ULL, 0xa02480224ULL, 0xc7099c2b6ULL, 0xa02480224ULL };
    f32 pull = ult_vl(w, owner, "param_catch", "catch_pull_frame");
    f32 imm = ult_vl(w, owner, "param_catch", "catch_pull_imm_distance");
    f32 t = 10.0F;   // (IW_FLOAT_CATCH_FRAME)
    if (victim) {
        f32 dx = victim->posture.pos.x - owner->posture.pos.x, dy = victim->posture.pos.y - owner->posture.pos.y;
        if (sm_sqrtf(dx * dx + dy * dy) <= imm) pull = 1.0F;
    }
    for (int i = 0; i < 4; i++) {
        const UltWeaponDef *d = weapon_def(kOrder[i]);
        if (!d) continue;
        Entity *e = article_spawn(w, entity_game(w, owner), owner, kOrder[i], 0, d->flags);
        if (!e) continue;
        e->art.id = next_item_id(w);
        e->fighter.chr = owner->fighter.chr;
        e->fighter.port = -1;
        UltArticle *a = ult_art(e);
        a->hit_victim = a->shield_victim = a->clank_other = -1;
        a->power_mul = a->speed_mul = 1.0F;
        a->visible = 1;
        a->pending = 0;
        a->fresh = 0;   // (its first update is the next record's)
        a->born = w->tick;
        a->init_life = a->life = 0;
        e->art.life = 0.0F;
        e->posture.facing = owner->posture.facing;
        e->posture.pos = e->posture.pos_prev = victim ? victim->posture.pos : owner->posture.pos;
        ult_art(e)->pkw[4] = victim ? (s32)w->tick : -1;
        ult_art(e)->pkw[3] = i;   // (the slot: rope L, fist L, rope R, fist R; the right fist of the Ram Ram arm is a punch1 like the left one)
        tm_catch_place(w, e, owner, victim);
        e->situation = SM_AIR;
        a->speed[0] = a->speed[1] = 0.0F;
        a->motion = kMotion[i];
        bool rope = tms_kind(kOrder[i]);
        a->frame = victim ? (rope ? 60.0F - t : 1.0F) : (rope ? 10.0F : 1.0F);   // (the reach: the ropes' motion frame 10 a record, the fists' 1 a record)
        a->rate = victim ? (rope ? t / (pull > 0.0F ? pull : 1.0F) : 1.0F) : (rope ? 10.0F : 1.0F);
        a->pkw[4] = victim ? (s32)w->tick : -1;   // (the tick the pull began; -1 while the arm reaches)
        TM_REGIME(a) = TM_CATCH;
        set_status(w, e, 0);
    }
}

static bool tm_catch_ends(const World *w, const Entity *own)
{
    const UltExt *x = ult_cext(own);
    const UltMotionDef *m = ult_motion_def(w, own, x->motion);
    return x->motion_ended || (m && x->frame + 0.001F >= m->end);   // (the articles update after the fighter's motion step: its status changes in this tick, after them)
}

// The arms' places over the six records of the pull (claim ult.tantan.catch-arms, fitted on sp_tantan_grab 350 .. 355 and sp_tantan_w45b_grab_r321 / _r318: owner-relative by the age of the arm at the catch): the fists stand in front of the owner at the height of his
// chest (a chain simulated by the game), the ropes' roots at the owner's feet. Offsets from the victim (fists) and the owner (ropes), in order rope L, fist L, rope R, fist R; x is along the
// facing of the owner as the recording stands (he faces left, lr -1, the victim is on his left): a world offset is the table's times -lr. y is above the floor (0.0103). The fists' x is from the victim's place of the PREVIOUS record (the articles step before the fighters).
static const f32 kTmPull[4][6][4][2] = {   // [the catch record's age 0, 1, 2, 3 (frames 17 .. 20; 18 is the mean of 17 and 19, no sample)][pull record][rope L, fist L, rope R, fist R] = the offset in front of the owner and above his place
    {
        { { 2.046F, 0.521F }, { 15.523F, 10.929F }, { 3.012F, 0.481F }, { 16.325F, 9.069F } },
        { { 1.213F, 0.543F }, { 13.986F, 10.967F }, { 2.077F, 0.289F }, { 14.681F, 8.875F } },
        { { 0.749F, 0.365F }, { 12.833F, 10.785F }, { 1.481F, 0.101F }, { 13.412F, 8.652F } },
        { { 0.437F, 0.222F }, { 11.841F, 10.632F }, { 1.050F, 0.061F }, { 12.285F, 8.589F } },
        { { 0.200F, 0.121F }, { 10.912F, 10.532F }, { 0.658F, 0.109F }, { 11.200F, 8.622F } },
        { { 0.067F, 0.038F }, { 10.088F, 10.444F }, { 0.409F, 0.190F }, { 10.262F, 8.691F } },
    },
    {
        { { 2.046F, 0.521F }, { 19.667F, 10.929F }, { 2.938F, 0.419F }, { 20.450F, 9.027F } },
        { { 1.213F, 0.543F }, { 17.440F, 10.971F }, { 2.016F, 0.238F }, { 18.118F, 8.865F } },
        { { 0.749F, 0.365F }, { 15.596F, 10.787F }, { 1.436F, 0.064F }, { 16.163F, 8.654F } },
        { { 0.437F, 0.222F }, { 13.913F, 10.632F }, { 1.021F, 0.036F }, { 14.347F, 8.606F } },
        { { 0.200F, 0.121F }, { 12.294F, 10.532F }, { 0.643F, 0.097F }, { 12.573F, 8.643F } },
        { { 0.067F, 0.038F }, { 10.779F, 10.444F }, { 0.405F, 0.187F }, { 10.949F, 8.706F } },
    },
    {
        { { 2.046F, 0.521F }, { 23.811F, 10.929F }, { 2.863F, 0.358F }, { 24.576F, 8.986F } },
        { { 1.213F, 0.543F }, { 20.894F, 10.975F }, { 1.956F, 0.188F }, { 21.555F, 8.855F } },
        { { 0.749F, 0.365F }, { 18.358F, 10.789F }, { 1.391F, 0.026F }, { 18.913F, 8.657F } },
        { { 0.437F, 0.222F }, { 15.985F, 10.632F }, { 0.992F, 0.012F }, { 16.408F, 8.623F } },
        { { 0.200F, 0.121F }, { 13.675F, 10.533F }, { 0.629F, 0.084F }, { 13.947F, 8.665F } },
        { { 0.067F, 0.038F }, { 11.470F, 10.444F }, { 0.401F, 0.184F }, { 11.636F, 8.721F } },
    },
    {
        { { 2.046F, 0.521F }, { 27.954F, 10.929F }, { 2.802F, 0.309F }, { 28.701F, 8.889F } },
        { { 1.213F, 0.543F }, { 24.347F, 10.981F }, { 1.896F, 0.140F }, { 24.994F, 8.780F } },
        { { 0.749F, 0.365F }, { 21.121F, 10.792F }, { 1.339F, -0.017F }, { 21.662F, 8.609F } },
        { { 0.437F, 0.222F }, { 18.057F, 10.631F }, { 0.953F, -0.020F }, { 18.471F, 8.610F } },
        { { 0.200F, 0.121F }, { 15.056F, 10.531F }, { 0.607F, 0.066F }, { 15.330F, 8.654F } },
        { { 0.067F, 0.038F }, { 12.160F, 10.444F }, { 0.395F, 0.178F }, { 12.322F, 8.734F } },
    },
};

// the arm's place at the pull's record k (k = records since it was made)
static void tm_catch_place(World *w, Entity *e, const Entity *own, const Entity *vic)
{
    const s32 slot = ult_art(e)->pkw[3];
    s32 kr = (s32)w->tick - (s32)ult_art(e)->born;   // (records since it was made: the reach's)
    if (kr < 0) kr = 0;
    s32 k = ult_art(e)->pkw[4] < 0 ? 0 : (s32)w->tick - ult_art(e)->pkw[4];   // (records since the pull began)
    if (k < 0) k = 0;
    if (k > 5) k = 5;
    {   // the reach (the grab's frames 17 .. 20: sp_tantan_w45b_grab_r318 364 .. 366, claim ult.tantan.catch-reach): the ropes at the owner's feet, the fists out at 15.59 / 16.32 and 4.05 a record
        // in front of him; the pull's first record stands where the reach was
        bool fl = slot == 1, fr = slot == 3;
        f32 lr0 = (f32)own->posture.facing;
        if (ult_art(e)->pkw[4] < 0) {
            if (fl || fr) {
                e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + lr0 * ((fl ? 15.59F : 16.32F) + 4.05F * (f32)kr), own->posture.pos.y + (fl ? 10.659F : 9.018F), 0.0F);
                return;
            }
            if (ult_art(e)->pkw[4] < 0) { e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x, own->posture.pos.y, 0.0F); return; }
        }
    }
    for (s32 s = slot; s >= 0 && s < 4; s++) {   // (the arm's own slot only)
        s32 age = ult_art(e)->pkw[4] - (s32)ult_art(e)->born;   // (the record of the catch, from the arm's first: the box stands for four records)
        if (age < 0) age = 0;
        if (age > 3) age = 3;
        f32 lr = (f32)own->posture.facing;
        e->posture.pos = e->posture.pos_prev = v3(own->posture.pos.x + lr * kTmPull[age][k][s][0], own->posture.pos.y + kTmPull[age][k][s][1], 0.0F);
        return;
    }
}

// the pull's ropes and fists step with the status and go with it
static void tm_catch_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    bool reaching = own && own->kind == SM_KIND_FIGHTER && a->pkw[4] < 0 && (ult_cext(own)->status == UST_CATCH || ult_cext(own)->status == 0x39);
    if (!reaching && (!own || own->kind != SM_KIND_FIGHTER || (ult_cext(own)->status != UST_CATCH_PULL && ult_cext(own)->status != 0x3A) || tm_catch_ends(w, own))) {   // (the pull ends with its motion, in the record the fighter changes status)
        for (s32 i = 0; i < w->nentities; i++) {   // (the four go together)
            Entity *x = &w->entities[i];
            if (x->kind == SM_KIND_ARTICLE && x->game == SM_GAME_ULTIMATE && tm_kind(x->art.kind) && x->art.spawner == e->art.spawner && TM_REGIME(ult_art(x)) == TM_CATCH && !ult_cart(x)->ended)
                remove_weapon(w, x);
        }
        return;
    }
    a->frame += a->rate;
    tm_catch_place(w, e, own, !reaching && ult_cext(own)->catch_target >= 0 ? &w->entities[ult_cext(own)->catch_target] : NULL);
}

static bool tm_catch_set_exists(World *w, const Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind == SM_KIND_ARTICLE && x->game == SM_GAME_ULTIMATE && tm_kind(x->art.kind) && world_entity(w, x->art.spawner) == owner && TM_REGIME(ult_art(x)) == TM_CATCH && !ult_cart(x)->ended) return true;
    }
    return false;
}

// the grab's arms show from the record its box first stands (frame 17 of CATCH), reaching out; claim ult.tantan.catch-reach
void ult_tantan_reach_arms(World *w, Entity *owner)
{
    if (strcmp(ult_char(w, owner)->base.name, "tantan") || tm_catch_set_exists(w, owner)) return;
    tm_catch_make(w, owner, NULL);
}

void ult_tantan_catch_arms(World *w, Entity *owner, Entity *victim)
{
    if (strcmp(ult_char(w, owner)->base.name, "tantan")) return;
    if (!tm_catch_set_exists(w, owner)) { tm_catch_make(w, owner, victim); return; }
    // the arms already reach: the pull begins from where they are; the ropes' motion starts at 60 - t (t = the frame the reach had: 10 a record) at t / pull a record
    f32 pull = ult_vl(w, owner, "param_catch", "catch_pull_frame"), imm = ult_vl(w, owner, "param_catch", "catch_pull_imm_distance");
    f32 dx = victim->posture.pos.x - owner->posture.pos.x, dy = victim->posture.pos.y - owner->posture.pos.y;
    if (sm_sqrtf(dx * dx + dy * dy) <= imm) pull = 1.0F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *x = &w->entities[i];
        if (x->kind != SM_KIND_ARTICLE || x->game != SM_GAME_ULTIMATE || !tm_kind(x->art.kind) || world_entity(w, x->art.spawner) != owner || TM_REGIME(ult_art(x)) != TM_CATCH || ult_cart(x)->ended) continue;
        UltArticle *a = ult_art(x);
        f32 t = 10.0F * (f32)((s32)w->tick - (s32)a->born + 1);
        if (tms_kind(x->art.kind)) a->frame = 60.0F - t, a->rate = t / (pull > 0.0F ? pull : 1.0F);
        a->pkw[4] = (s32)w->tick;
        tm_catch_place(w, x, owner, victim);
    }
}

// A grab that catches nothing (PB-X-ULTSIM, divergence ult.tantan.catch-whiff-end): the game's CATCH / CATCH_DASH / CATCH_TURN exec (lua2cpp_tantan fn_1ead0) changes
// the fighter to catch_end (catch_dash_end, catch_turn_end, catch_air_end) when the rewinding rope's motion ends; the rope of the reach is not simulated (only the pull's
// arms are, above), so the lua never sees it end and the status held catch_return's last frame for good (fuzz softlock CATCH / 57, motion 342 / 343). Stand-in: the
// fighter's own *_return motion ending stands for the rope's.
void ult_tantan_catch_return(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_CATCH && x->status != 0x39 && x->status != 0x3B) return;
    if (strcmp(ult_char(w, e)->base.name, "tantan")) return;
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (!m || m->end <= 0.0F || x->frame < m->end) return;
    u64 k = m->kind, nk = k == H("catch_return") ? H("catch_end") : k == H("catch_dash_return") ? H("catch_dash_end") : k == H("catch_turn_return") ? H("catch_turn_end")
                      : k == H("catch_air_return") ? H("catch_air_end") : 0;
    if (nk) ult_change_motion(w, e, nk, 0.0F, 1.0F);
}
