// ult_ft_snake_art.inc — wave 11c of the weapons (research/ultimate/status_interpreter.md section 27c); included by ult_article_tier4.inc before its dispatch.

// --- Snake's C4 and Cypher (claims ult.snake.c4-*, ult.snake.cypher-*; sp_snake_art) ----------------------------------------------------------------------------------------------
// ref: lua2cpp_snake snake_c4 (START 0 -> ESTABLISH_WALL 2 by the fighter's ArticleModule::change_status(C4, 2) at the start of SPECIAL_LW_ESTABLISH_*; the weapon then drops: FALL 1 with
// param_c4 drop_start_speed_y, gravity_accel to gravity_speed_limit; the floor makes it LAND 6) and snake_cypher (ATTACH 0 until the fighter's SPECIAL_HI_CUT script says ArticleModule::shoot,
// then DETACH 2: param_cypher cut_init_speed_y, cut_accel_y up to cut_stable_y, the game_detach script's two hitboxes on the "top" node).
// Both ride the fighter's right hand joint (HaveR) until they are let go: the place is a fixed offset in the joint's own frame, fitted to the traced places of sp_snake_art to 1e-4 over the whole
// toss (C4 622 .. 639, (-0.2069, -0.1976, 0)) and the whole hang (Cypher 764 .. 866, (4.7779, 0.1077, -0.0691); the Cypher is a rod 4.78 long along the bone); claims ult.snake.c4-hand, ult.snake.cypher-hand.
#define SC_AGE(a) ((a)->pkw[0])   // updates since the status began
#define SC_SET(a) ((a)->pkw[2])   // the tick the status was set (a status set by the fighter's update shows its first record unmoved and its motion at frame 0)

#define C4_BLAST_DELAY_ADJ 0
static bool sc_kind(s32 kind) { return kind == ULT_WK_SNAKE_CYPHER || kind == ULT_WK_SNAKE_C4 || kind == ULT_WK_SNAKE_NIKITA || kind == ULT_WK_SNAKE_C4_SWITCH; }

// The point at `off` in the owner's HaveR joint frame (the pose the owner shows this tick)
static bool sc_hand(World *w, Entity *owner, const f32 off[3], Vec3 *out)
{
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, owner, m);
    s16 b = ult_bone_find(ult_char(w, owner), H("haver"));
    if (b < 0 || (u32)b >= n) return false;
    const Mat43 *j = &m[b];
    *out = v3(j->m[3][0] + off[0] * j->m[0][0] + off[1] * j->m[1][0] + off[2] * j->m[2][0], j->m[3][1] + off[0] * j->m[0][1] + off[1] * j->m[1][1] + off[2] * j->m[2][1], 0.0F);
    return true;
}

static const f32 kC4Hand[3] = { -0.2069F, -0.1976F, 0.0F };
static const f32 kCypHand[3] = { 4.7779F, 0.1077F, -0.0691F };
static const f32 kSwHand[3] = { 0.0F, -0.9775F, -2.3F };   // the detonator in the HaveR frame (1e-5 over sp_snake_c4_self 433 .. 453; claim ult.snake.c4-switch)
static const f32 kNikHand[3] = { 0.0F, 0.3307F, 0.4623F };

// The Nikita launcher (FIGHTER_SNAKE_GENERATE_ARTICLE_NIKITA 5; sp_snake_art 487 .. 580): carried on the same hand joint at (0, 0.3307, 0.4623) of its frame (1e-4 over the whole
// flight of the record but one tick, 559, where the fighter's motion changes in the tick: claim ult.snake.nikita-launcher). Motion 0x59f79558f plays from the generate; the SHOOT flag
// puts it on 0x57044fcbe (frame 0, holding its last frame 2); the fighter's remove_exist ends it.
static void nk_generate(World *w, Entity *owner, Entity *e)
{
    UltArticle *a = ult_art(e);
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    e->posture.facing = owner->posture.facing;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    Vec3 h;
    if (sc_hand(w, owner, kNikHand, &h)) e->posture.pos = e->posture.pos_prev = h;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->no_stale = 1;
    a->power_mul = 0.0F;
    e->situation = owner->situation;
    set_status(w, e, 0);
}

static void nk_status(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    SC_SET(a) = (s32)w->tick;
    a->motion = 0x59f79558fULL;
    a->frame = 0.0F;
}

// the owner's SHOOT flag: the launcher fires (its motion changes to the shot's)
static void sc_nikita_shoot(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->art.kind != ULT_WK_SNAKE_NIKITA || world_entity(w, e->art.spawner) != owner) continue;
        UltArticle *a = ult_art(e);
        a->motion = 0x57044fcbeULL;
        a->frame = 0.0F;
        SC_SET(a) = (s32)w->tick;
    }
}

// the owner's AWAY flag (SPECIAL_S_AWAY_END's script, frame 2): the launcher leaves his hand, stands at his feet and plays its away motion (29 frames, then the fighter's remove_exist);
// claim ult.snake.nikita-away (sp_snake_nikita_steer 476 .. 506)
static void sc_nikita_away(World *w, Entity *owner)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->art.kind != ULT_WK_SNAKE_NIKITA || world_entity(w, e->art.spawner) != owner) continue;
        UltArticle *a = ult_art(e);
        a->pkw[4] = 1;
        a->frame = 0.0F;
        SC_SET(a) = (s32)w->tick;
        e->posture.pos.x = owner->posture.pos.x, e->posture.pos.y = owner->posture.pos.y;
    }
}

static void nk_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    if (SC_SET(a) != (s32)w->tick) a->frame += a->rate;
    if (a->motion == 0x57044fcbeULL && a->frame > 2.0F && !a->pkw[4]) a->frame = 2.0F;   // (the shot's motion is three frames and holds the last)
    if (w->tick != a->born) e->situation = SM_AIR;
}

static void nk_move(World *w, Entity *e)
{
    Entity *own = world_entity(w, e->art.spawner);
    Vec3 h;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (ult_art(e)->pkw[4]) { if (own) e->posture.pos.x = own->posture.pos.x, e->posture.pos.y = own->posture.pos.y; return; }   // (the away end: at his feet)
    if (own && sc_hand(w, own, kNikHand, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
}

static void sc_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    if (d->kind == ULT_WK_SNAKE_NIKITA) { nk_generate(w, owner, e); return; }
    if (d->kind == ULT_WK_SNAKE_C4_SWITCH) {   // the detonator: in his hand (HaveR) for the blast's motion, no hitbox, situation air from its first record (sp_snake_c4_self 432)
        UltArticle *sa = ult_art(e);
        sa->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
        sa->born = w->tick;
        e->posture.facing = 0;
        e->posture.pos = e->posture.pos_prev = owner->posture.pos;
        Vec3 sh;
        if (sc_hand(w, owner, kSwHand, &sh)) e->posture.pos = e->posture.pos_prev = sh;
        sa->pending = 0;
        sa->fresh = 1;
        sa->init_life = sa->life = 0;
        sa->no_stale = 1;
        sa->power_mul = 0.0F;
        e->situation = SM_AIR;
        set_status(w, e, 0);
        return;
    }
    UltArticle *a = ult_art(e);
    bool c4 = d->kind == ULT_WK_SNAKE_C4;
    a->use = ult_cext(owner)->attack_instance * 4096u + (ult_cext(owner)->status_serial & 4095u) + 1u;
    a->air = owner->situation != SM_GROUND;
    a->born = w->tick;
    a->pkf[0] = (f32)owner->posture.facing;   // (the side it was made facing: the Cypher's record shows facing 0, the hitbox places need the side)
    e->posture.facing = c4 ? owner->posture.facing : 0;
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    Vec3 h;
    if (sc_hand(w, owner, c4 ? kC4Hand : kCypHand, &h)) e->posture.pos = e->posture.pos_prev = h;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->no_stale = 1;
    a->power_mul = 1.05F;   // (the C4 record shows 1.05 from its first record, as the Cypher: sp_snake_c4_self 434)
    e->situation = owner->situation;   // (the first record shows the maker's situation: sp_snake_art 622 and 764 are on the ground)
    a->speed[0] = a->speed[1] = 0.0F;
    set_status(w, e, c4 ? ULT_WS_C4_START : ULT_WS_CYP_ATTACH);
}

static void sc_status(World *w, Entity *e, s32 status)
{
    if (e->art.kind == ULT_WK_SNAKE_NIKITA) { nk_status(w, e); return; }
    UltArticle *a = ult_art(e);
    SC_AGE(a) = 0;
    SC_SET(a) = (s32)w->tick;
    if (e->art.kind == ULT_WK_SNAKE_CYPHER) {
        if (status == ULT_WS_CYP_ATTACH) {
            xart_motion(w, e, "attach", "game_attach");
        } else {   // DETACH: the game_detach script's capsule and sphere; it rises from the speed it had on the hand (none)
            xart_motion(w, e, "detach", "game_detach");
            a->speed[1] = ult_vl(w, e, "param_cypher", "cut_init_speed_y");
        }
    } else if (status == ULT_WS_C4_START) {
        a->motion = 0x7fb997a80ULL;   // (held at frame 0 while the fighter throws it)
        a->frame = 0.0F;
    } else if (status == ULT_WS_C4_ESTABLISH) {
        a->motion = 0x1022f1b2cdULL;
        a->frame = 0.0F;
    } else if (e->art.kind == ULT_WK_SNAKE_C4_SWITCH) {
        a->motion = 0x7fb997a80ULL;
        a->frame = 0.0F;
    } else if (status == ULT_WS_C4_EXPLOSION) {   // the blast: the motion's game script makes the 17 damage sphere (3.0, 17.0 from its second frame) for three frames; claim ult.snake.c4-explosion
        xart_motion(w, e, "explosion", "game_explosion");
        a->speed[0] = a->speed[1] = 0.0F;
    } else if (status == ULT_WS_C4_LAND) {
        a->pkw[6] = 1;   // (INSTANCE_WORK_ID_FLAG_GROUND)
        a->motion = 0xb3652505bULL;
        a->frame = 0.0F;
        a->speed[0] = a->speed[1] = 0.0F;
    }
}

// ArticleModule::shoot on the Cypher: cut loose from the hand
static bool sc_shoot(World *w, Entity *owner, Entity *e)
{
    if (e->art.kind == ULT_WK_SNAKE_NIKITA) return true;
    (void)owner;
    if (e->art.kind == ULT_WK_SNAKE_CYPHER && ult_art(e)->status == ULT_WS_CYP_ATTACH) set_status(w, e, ULT_WS_CYP_DETACH);
    return true;
}

static void sc_act(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_SNAKE_NIKITA) { nk_act(w, e); return; }
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_SNAKE_C4_SWITCH) { e->situation = SM_AIR; return; }
    if (e->art.kind == ULT_WK_SNAKE_C4 && a->status != ULT_WS_C4_START && a->status != ULT_WS_C4_ESTABLISH && a->status != ULT_WS_C4_EXPLOSION) {
        // the detonation: the fighter's blast motion raises FLAG_C4_STARTUP (frame 27 of the motion, which a 2x rate from frame 8 to 22 brings to the 20th record), the blast follows startup_explosion_frame
        // records later (sp_snake_c4_det: press 421, EXPLOSION 445; claim ult.snake.c4-explosion)
        Entity *own = world_entity(w, e->art.spawner);
        bool ok, fv = false;
        u32 fl = ult_lua_cval("FIGHTER_SNAKE_STATUS_SPECIAL_LW_EXPLODING_FLAG_C4_STARTUP", &ok);
        bool okst;
        u32 exst = ult_lua_cval("FIGHTER_SNAKE_STATUS_KIND_SPECIAL_LW_EXPLODING", &okst);   // (the flag ids are the status' own: 0x2100000x means other things in the other statuses)
        if (!a->pkw[5] && own && ok && okst && (u32)ult_cext(own)->status == exst && ult_wk_get_flag(ult_ext(own), fl, &fv) && fv) a->pkw[5] = (s32)w->tick + (s32)ult_vl(w, e, "param_c4", "startup_explosion_frame") + C4_BLAST_DELAY_ADJ;
        if (a->pkw[5] && (s32)w->tick >= a->pkw[5]) { a->pkw[5] = 0; set_status(w, e, ULT_WS_C4_EXPLOSION); return; }   // (the entry record holds the script's frame 0 only)
    }
    bool set_now = SC_SET(a) == (s32)w->tick;
    f32 was = a->frame;
    bool c4 = e->art.kind == ULT_WK_SNAKE_C4;
    if (!set_now && !(c4 && a->status == ULT_WS_C4_START)) a->frame += a->rate;
    if (!c4 && a->status == ULT_WS_CYP_ATTACH && a->frame > 60.0F) a->frame = 60.0F;   // (the motion holds its last frame)
    if (c4 && a->status == ULT_WS_C4_LAND && a->frame > 60.0F) a->frame = 60.0F;
    if (w->tick != a->born && a->status != ULT_WS_C4_LAND) e->situation = SM_AIR;
    SC_AGE(a)++;
    if (c4 && a->status == ULT_WS_C4_EXPLOSION && SC_AGE(a) >= 6) { remove_weapon(w, e); return; }   // (six records: sp_snake_c4_det 445 .. 450; DISAPPEAR's loop ends past status frame 5)
    if (c4 && a->status == ULT_WS_C4_ESTABLISH && SC_AGE(a) >= 11) {   // the fighter's throw is over: C4 comes off the hand and drops (ESTABLISH lasts 11 updates; no stick to a wall is modelled)
        set_status(w, e, ULT_WS_C4_FALL);
        a->motion = 0x1022f1b2cdULL;   // (the same motion goes on: frames 11, 12, ..)
        a->frame = was + a->rate;
        a->speed[0] = 0.0F;
        a->speed[1] = ult_vl(w, e, "param_c4", "drop_start_speed_y");
        Entity *own = world_entity(w, e->art.spawner);
        Vec3 h;
        if (own && sc_hand(w, own, kC4Hand, &h)) {   // the drop starts 5.2648 in front of him, at the hand's height (sp_snake_art 640: (30.7352, 2.0061) from (36, 0.0103) and a hand at 1.9926)
            e->posture.pos.x = own->posture.pos.x + (f32)own->posture.facing * 5.2648F;
            e->posture.pos.y = h.y + 0.0135F;
        }
        SC_SET(a) = (s32)w->tick;   // (no step on the record of the change)
    }
    script_step(w, e, &e->scripts[0], a->rate, was);
    if (!c4 && a->status == ULT_WS_CYP_DETACH && a->frame >= 46.0F) remove_weapon(w, e);   // (the detach motion is 46 frames: sp_snake_art, listed 866 .. 911, gone at 912; claim ult.snake.cypher-detach)
}

static void sc_move(World *w, Entity *e)
{
    if (e->art.kind == ULT_WK_SNAKE_NIKITA) { nk_move(w, e); return; }
    UltArticle *a = ult_art(e);
    if (e->art.kind == ULT_WK_SNAKE_C4_SWITCH) {
        Entity *so = world_entity(w, e->art.spawner);
        Vec3 sh;
        e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        if (so && sc_hand(w, so, kSwHand, &sh)) e->posture.pos.x = sh.x, e->posture.pos.y = sh.y;
        return;
    }
    if (e->art.kind == ULT_WK_SNAKE_C4 && a->status == ULT_WS_C4_EXPLOSION) { e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); return; }
    bool c4 = e->art.kind == ULT_WK_SNAKE_C4;
    Entity *own = world_entity(w, e->art.spawner);
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    if (a->status == ULT_WS_C4_START && c4 && own) {   // (START and ESTABLISH ride the hand; the Cypher's ATTACH does too)
        Vec3 h;
        if (sc_hand(w, own, kC4Hand, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        return;
    }
    if (c4 && a->status == ULT_WS_C4_ESTABLISH && own) {
        Vec3 h;
        if (sc_hand(w, own, kC4Hand, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        return;
    }
    if (!c4 && a->status == ULT_WS_CYP_ATTACH && own) {
        Vec3 h;
        if (sc_hand(w, own, kCypHand, &h)) e->posture.pos.x = h.x, e->posture.pos.y = h.y;
        return;
    }
    bool set_now = SC_SET(a) == (s32)w->tick;
    if (!c4) {   // DETACH: rises, quickening cut_accel_y a tick up to cut_stable_y (the record of the shot shows no step)
        if (!set_now) {
            a->speed[1] += ult_vl(w, e, "param_cypher", "cut_accel_y");
            f32 st = ult_vl(w, e, "param_cypher", "cut_stable_y");
            if (a->speed[1] > st) a->speed[1] = st;
            e->posture.pos.y += a->speed[1];
        }
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
        return;
    }
    if (a->status == ULT_WS_C4_FALL) {
        if (!set_now) {
            a->speed[1] -= ult_vl(w, e, "param_c4", "gravity_accel");
            f32 lim = ult_vl(w, e, "param_c4", "gravity_speed_limit");
            if (a->speed[1] < -lim) a->speed[1] = -lim;
            f32 y;
            e->posture.pos.y += a->speed[1];
            if (t3_floor(w, e, 0.0F, &y)) {   // the floor under it: LAND, standing on the line
                e->posture.pos.y = y;
                e->situation = SM_GROUND;
                set_status(w, e, ULT_WS_C4_LAND);
                a->frame = 0.0F;
                return;
            }
        }
        e->kin.ch[KIN_SELF] = v3(0.0F, a->speed[1], 0.0F);
    }
}

static void sc_collide(World *w, Entity *e) { (void)w, (void)e; }
static void sc_hit(World *w, Entity *e) { (void)w, (void)e; }

// The Cypher's hitboxes (script offsets in the rod's frame: z along the rod's crosspiece): the model stands at a fixed angle to the screen, 85.05 degrees about the vertical axis
// (hb0 of sp_snake_art 866: offset (0, 1.5, -3.2) lands at (+3.188, 1.5, -0.2756) of the place; claim ult.snake.cypher-hitbox)
static void sc_place_hb(World *w, Entity *e, u32 slot, Vec3 *p)
{
    (void)w, (void)slot;
    if (e->art.kind == ULT_WK_SNAKE_C4) {   // the blast's sphere stands on the model's bone: 0.962 in front of the place and 0.3141 above it (sp_snake_c4_self 455: (29.773, 0.3241) from (30.7352, 0.0103), facing -1)
        *p = v3(e->posture.pos.x + (f32)e->posture.facing * 0.962F, e->posture.pos.y + 0.3141F, e->posture.pos.z);
        return;
    }
    if (e->art.kind != ULT_WK_SNAKE_CYPHER) return;
    const Hitbox *hb = &e->hit.hb[slot];
    f32 lr = ult_cart(e)->pkf[0], oz = hb->offset.z;
    *p = v3(e->posture.pos.x + lr * 0.99626F * oz, e->posture.pos.y + hb->offset.y, e->posture.pos.z + 0.086118F * oz);
}

static void sc_end2(const Entity *e, const Hitbox *hb, Vec3 *out)
{
    f32 lr = ult_cart(e)->pkf[0], oz = hb->offset2.z;
    *out = v3(e->posture.pos.x + lr * 0.99626F * oz, e->posture.pos.y + hb->offset2.y, e->posture.pos.z + 0.086118F * oz);
}
