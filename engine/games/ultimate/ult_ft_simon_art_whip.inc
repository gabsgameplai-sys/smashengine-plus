// ult_ft_simon_art_whip.inc — Simon's and Richter's held jab: the whip that dangles from the hand while A is held (WEAPON_KIND_SIMON_WHIP 0x1AD,
// WEAPON_KIND_RICHTER_WHIP 0x1BE; article 0 of both fighters, FIGHTER_<SIMON|RICHTER>_GENERATE_ARTICLE_WHIP). Included by ult_ft_simon_art.inc; its hooks are the
// rc_* dispatch lines, ult_article_change_status and the hitbox placement. Claims ult.simon.whip-hold-*, divergence ult.simon.whip-hold-rope.
//
// ref: lua2cpp_simon ATTACK_HOLD_START / ATTACK_HOLD (0x1E3 / 0x1E4) main: Article.change_status_exist(WHIP, WEAPON_SIMON_WHIP_STATUS_KIND_HOLD_START 1 / HOLD 2,
// HOLD_END 3, NORMAL 0). The game's whip is always out (its other statuses only follow the owner's motion: drawn by the motion-follow rule, claim
// ult.model.motion-follow-article); the sim makes an entity for the hold only, from HOLD_START to HOLD_END or the owner's leaving the two statuses.
// ref: lua2cpp_simon simon_whip HOLD main loop (lifted): a stick push (|stick| > 0.75 and its change over hold_stick_move 0.3) sets MOVE_STICK_COUNT to hold_stick_move_frame (13)
// and calls SimonWhip.add_speed(node 27, d.x * hold_stick_sub_speed_x_mul * hold_stick_move_mul, d.y * (d.y < 0 ? _y_mul_minus : _y_mul) * hold_stick_move_mul), unless the
// tip is slower than 0x249923a120 (2) and the stick has not turned by more than 0x22738a587f (40 degrees) since the last push within 0x22c6f321bb (30) frames; the game script
// game_attackhold (the whip's, 0x0fc5eb6384) issues at frame 2 the four boxes of script 0x1a8d88057e (below), and WeaponSpecializer_SimonWhip::sleep_attack_by_speed (native)
// wakes a box while its node has moved faster than hold_attack_threshold_speed (1.5) for hold_attack_threshold_speed_frame (5) frames in a row, else sleeps it.
//
// The rope itself is the game's native physics (28 joints, the last hold_active_node_num 7 free: Hookshot21 .. 27, joint_length 1.8; the integrator was not read). The sim
// replaces it with a heavy tip fitted to sp_simon_jabhold (divergence ult.simon.whip-hold-rope): the tip is a point mass at most SHW_R from a point fixed to the fighter
// (SHW_AX forward, SHW_AY up), falling at SHW_G a frame and slowed by SHW_DAMP (both SHW_GM / SHW_DM times while a push is running), its speed along the rope dropped when it is
// taut, held over the floor; a push reaches it SHW_LAG frames late at SHW_IMP of the script's speed. The seven nodes lie along a curve from the anchor to the tip that
// sags by the rope's slack. Fitted over 860 records: the boxes' places to about 7 units RMS, their awake frames to about 300 box-frames of 1,900, the lag chosen so the first
// flick's boxes wake on the game's frame (a three-frame lag placed them closer, 4.9 units, but woke them five frames late; tools of the fit: not committed).

#define SHW_AX 10.6174F
#define SHW_AY 12.1011F
#define SHW_R 12.5444F
#define SHW_G 0.1107F
#define SHW_DAMP 0.0199F
#define SHW_IMP 0.7F
#define SHW_FLOOR_FR 0.3004F
#define SHW_GM 0.8F
#define SHW_DM 2.5F
#define SHW_LAG 0
#define SHW_FLOOR_OVER 0.45F   // (the nodes' collision_size of physics_data_whip: they rest this far over the floor)
#define SHW_NODES 7
#define SHW_SAG 0.9F

enum { SHW_NORMAL = 0, SHW_HOLD_START = 1, SHW_HOLD = 2, SHW_HOLD_END = 3 };
// the state: pkf[0..1] the tip, pkf[2..3] its speed, pkf[4..5] the stick of the last frame, pkf[6..7] the stick of the last push (the reinput's);
// pkw[0] MOVE_STICK_COUNT, pkw[1] the reinput counter, pkw[2] the nodes of the last frame are set;
// path_hist[0..6] the nodes (Hookshot21 .. 27), [7] the anchor, [8..14] the nodes of the last frame, [15..21][0] each node's fast-frame count,
// [22..25] the pushes on their way (x, y), [26..29][0] their frames to go (-1 none)
#define SHW_TX(a) ((a)->pkf[0])
#define SHW_TY(a) ((a)->pkf[1])
#define SHW_VX(a) ((a)->pkf[2])
#define SHW_VY(a) ((a)->pkf[3])
#define SHW_MOVE(a) ((a)->pkw[0])
#define SHW_REIN(a) ((a)->pkw[1])
#define SHW_PREV(a) ((a)->pkw[2])

static bool shw_kind(s32 kind) { return kind == ULT_WK_SIMON_WHIP || kind == ULT_WK_RICHTER_WHIP; }

// the boxes of script 0x1a8d88057e: node (Hookshot24 / 26 / 27), offset back along the rope, size, damage, angle, kbg, bkb (hitlag 0, sdi 1, SETOFF_THRU, LR_CHECK_SPEED,
// COLLISION_SOUND_ATTR_SIMON_WHIP, level S; the trace's attr 84074690302 on all four)
static const struct { u8 node; f32 off, size, dmg; s16 angle; f32 kbg, bkb; } kShwBox[4] = {
    { 24, 4.0F, 2.2F, 1.0F, 80, 35.0F, 40.0F },
    { 24, 1.5F, 2.4F, 1.0F, 83, 35.0F, 40.0F },
    { 26, 2.5F, 2.5F, 1.0F, 85, 35.0F, 40.0F },
    { 27, 1.2F, 2.5F, 1.5F, 45, 85.0F, 73.0F },
};
#define SHW_ATTR 84074690302ULL
#define SHW_SOUND 0x61u   // COLLISION_SOUND_ATTR_SIMON_WHIP, ATTACK_SOUND_LEVEL_S (the game's play_damage_se 0x61 on each hit, sp_simon_jabhold 425)

static void shw_anchor(const Entity *own, f32 *ax, f32 *ay)
{
    *ax = own->posture.pos.x + (f32)own->posture.facing * SHW_AX;
    *ay = own->posture.pos.y + SHW_AY;
}

// the nodes along the curve anchor -> tip (straight when taut, a quadratic that sags by the slack), each held over the floor
static void shw_nodes(World *w, UltArticle *a, f32 ax, f32 ay)
{
    const f32 tx = SHW_TX(a), ty = SHW_TY(a), dx = tx - ax, dy = ty - ay;
    const f32 d = sm_sqrtf(dx * dx + dy * dy), slack = SHW_R - d > 0.0F ? SHW_R - d : 0.0F;
    const f32 cx = (ax + tx) * 0.5F, cy = (ay + ty) * 0.5F - slack * SHW_SAG;
    for (u32 k = 0; k < SHW_NODES; k++) {
        const f32 u = (f32)(k + 1) / (f32)SHW_NODES, v = 1.0F - u;
        f32 x = v * v * ax + 2.0F * v * u * cx + u * u * tx, y = v * v * ay + 2.0F * v * u * cy + u * u * ty, fd = 0.0F;
        if (env_floor_below(w, (Vec2){ x, ay }, &fd) >= 0 && y < ay + fd + SHW_FLOOR_OVER) y = ay + fd + SHW_FLOOR_OVER;
        a->path_hist[k][0] = x, a->path_hist[k][1] = y;
    }
    a->path_hist[7][0] = ax, a->path_hist[7][1] = ay;
}

static void shw_box(Entity *e, u32 i)
{
    Hitbox *hb = &e->hit.hb[i];
    hb->group = 0;
    hb->bone = ULT_BONE_TOP;
    hb->damage = kShwBox[i].dmg, hb->angle = kShwBox[i].angle, hb->kbg = kShwBox[i].kbg, hb->bkb = kShwBox[i].bkb, hb->wkb = 0.0F, hb->radius = kShwBox[i].size;
    hb->offset = v3(-kShwBox[i].off, 0.0F, 0.0F), hb->offset2 = v3(0.0F, 0.0F, 0.0F);
    hb->shape = SM_SHAPE_SPHERE;
    hb->hitlag_mul = 0.0F, hb->sdi_mul = 1.0F;
    hb->flags = SM_HBF_GROUND | SM_HBF_AIR;
    hb->game = 2u;   // (ATTACK_SETOFF_KIND_THRU; the side of the launch is the tip's speed: ult_article_lr_speed)
    hb->rehit = 0;
    hb->move = -1;
    hb->instance = 0;
    hb->sound = SHW_SOUND;
    ult_art(e)->hb_attr[i] = SHW_ATTR;
}

static void shw_generate(World *w, Entity *owner, Entity *e, const UltWeaponDef *d)
{
    (void)d;
    UltArticle *a = ult_art(e);
    f32 ax, ay;
    shw_anchor(owner, &ax, &ay);
    e->posture.pos = e->posture.pos_prev = owner->posture.pos;
    e->posture.facing = owner->posture.facing;
    a->pending = 0;
    a->fresh = 1;
    a->init_life = a->life = 0;
    a->born = w->tick;
    a->visible = 0;   // (drawn with the owner's whip: ult_draw_follow_wmodel lays its free joints on the nodes)
    // the boxes take the owner's staleness of the jab as the whip's power (the article's power_mul 0.91 after one jab hit, sp_simon_jabhold 360; claim ult.simon.whip-hold-box)
    a->no_stale = 1;
    a->power_mul = ult_stale_mul(w, owner, (s32)(u32)ult_h40("attack_11"), 0x7FFFFFF0u);
    SHW_TX(a) = ax + (f32)owner->posture.facing * SHW_R, SHW_TY(a) = ay - 0.3F * SHW_R;
    SHW_VX(a) = SHW_VY(a) = 0.0F;
    a->pkf[4] = ult_cext(owner)->pad.stick[0], a->pkf[5] = ult_cext(owner)->pad.stick[1];
    SHW_MOVE(a) = SHW_REIN(a) = SHW_PREV(a) = 0;
    for (u32 k = 0; k < 4; k++) a->path_hist[26 + k][0] = -1.0F;
    for (u32 k = 0; k < SHW_NODES; k++) a->path_hist[15 + k][0] = 0.0F;
    for (u32 i = 0; i < 4; i++) shw_box(e, i), e->hit.hb[i].state = SM_HB_OFF;
    shw_nodes(w, a, ax, ay);
    set_status(w, e, SHW_HOLD_START);
}

static void shw_status(World *w, Entity *e, s32 status)
{
    (void)w;
    UltArticle *a = ult_art(e);
    a->frame = 0.0F;
    a->rate = 1.0F;
    a->motion = status == SHW_HOLD_START ? 0x11b762dbc9ULL : status == SHW_HOLD ? 0xbe8d1cceaULL : 0xf5a127a27ULL;   // (attack_hold_start / attack_hold / attack_hold_end)
}

// HOLD_START / HOLD keep it (a change of status keeps the rope); HOLD_END and NORMAL end it
static bool shw_change_status(World *w, Entity *owner, s32 article_id, s32 status)
{
    if (article_id != 0 || owner->kind != SM_KIND_FIGHTER) return false;
    const char *n = ult_char(w, owner)->base.name;
    if (strcmp(n, "simon") && strcmp(n, "richter")) return false;
    Entity *e = NULL;
    for (s32 i = 0; i < w->nentities && !e; i++)
        if (shw_kind(w->entities[i].art.kind) && article_is(w, owner, &w->entities[i], 0)) e = &w->entities[i];
    if (status == SHW_HOLD_START || status == SHW_HOLD) {
        if (!e) {
            shw_allow = true;
            e = ult_article_generate(w, owner, 0);
            shw_allow = false;
            if (!e) return true;
        }
        if (ult_art(e)->status != status) set_status(w, e, status);
        return true;
    }
    if (e) remove_weapon(w, e);
    return true;
}

static void shw_act(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *own = world_entity(w, e->art.spawner);
    if (!own || own->kind != SM_KIND_FIGHTER || (ult_cext(own)->status != 0x1E3 && ult_cext(own)->status != 0x1E4)) { remove_weapon(w, e); return; }
    a->frame += a->rate;
    f32 ax, ay;
    shw_anchor(own, &ax, &ay);
    e->posture.pos_prev = e->posture.pos;
    e->posture.pos = own->posture.pos;
    e->posture.facing = own->posture.facing;
    // the stick's push
    const f32 sx = ult_cext(own)->pad.stick[0], sy = ult_cext(own)->pad.stick[1];
    const f32 dx = sx - a->pkf[4], dy = sy - a->pkf[5];
    const f32 mag = sm_sqrtf(sx * sx + sy * sy), dmag = sm_sqrtf(dx * dx + dy * dy), sp = sm_sqrtf(SHW_VX(a) * SHW_VX(a) + SHW_VY(a) * SHW_VY(a));
    if (SHW_MOVE(a) > 0) SHW_MOVE(a)--;
    if (SHW_REIN(a) > 0) SHW_REIN(a)--;
    if (mag > 0.75F && dmag > ult_vl(w, e, "param_whip", "hold_stick_move")) {
        SHW_MOVE(a) = (s32)ult_vl(w, e, "param_whip", "hold_stick_move_frame");
        bool skip = sp >= ult_vl(w, e, "param_whip", "0x249923a120");   // (a tip this fast takes no push: fitted, the lua's own test is the reinput's)
        if (!skip) {
            bool turned = true;
            if (SHW_REIN(a) > 0) {   // the angle from the last push's stick: |angle| > 40 degrees is cos < cos 40
                f32 sn, cs;
                ult_sincos(ult_vl(w, e, "param_whip", "0x22738a587f") * (ULT_PI / 180.0F), &sn, &cs);
                const f32 rx = a->pkf[6], ry = a->pkf[7], dot = rx * sx + ry * sy, l = sm_sqrtf(rx * rx + ry * ry) * mag;
                turned = dot < cs * l;
            }
            if (turned) {
                a->pkf[6] = sx, a->pkf[7] = sy;
                SHW_REIN(a) = (s32)ult_vl(w, e, "param_whip", "0x22c6f321bb");
                const f32 mm = ult_vl(w, e, "param_whip", "hold_stick_move_mul") * SHW_IMP;
                const f32 ym = ult_vl(w, e, "param_whip", dy < 0.0F ? "hold_stick_sub_speed_y_mul_minus" : "hold_stick_sub_speed_y_mul");
                for (u32 k = 0; k < 4; k++)
                    if (a->path_hist[26 + k][0] < 0.0F) {
                        a->path_hist[22 + k][0] = dx * ult_vl(w, e, "param_whip", "hold_stick_sub_speed_x_mul") * mm;
                        a->path_hist[22 + k][1] = dy * ym * mm;
                        a->path_hist[26 + k][0] = (f32)SHW_LAG;
                        break;
                    }
            }
        }
    }
    a->pkf[4] = sx, a->pkf[5] = sy;
    for (u32 k = 0; k < 4; k++) {   // the pushes on their way
        if (a->path_hist[26 + k][0] < 0.0F) continue;
        if (a->path_hist[26 + k][0] <= 0.0F) SHW_VX(a) += a->path_hist[22 + k][0], SHW_VY(a) += a->path_hist[22 + k][1];
        a->path_hist[26 + k][0] -= 1.0F;
    }
    // the tip's step
    const bool moving = mag > 0.75F && SHW_MOVE(a) > 0;
    const f32 g = SHW_G * (moving ? SHW_GM : 1.0F), dm = SHW_DAMP * (moving ? SHW_DM : 1.0F);
    SHW_VY(a) -= g;
    SHW_VX(a) *= 1.0F - dm, SHW_VY(a) *= 1.0F - dm;
    SHW_TX(a) += SHW_VX(a), SHW_TY(a) += SHW_VY(a);
    f32 rx = SHW_TX(a) - ax, ry = SHW_TY(a) - ay, rl = sm_sqrtf(rx * rx + ry * ry);
    if (rl > SHW_R) {   // taut: on the circle, the outward speed dropped
        const f32 ux = rx / rl, uy = ry / rl, vr = SHW_VX(a) * ux + SHW_VY(a) * uy;
        SHW_TX(a) = ax + ux * SHW_R, SHW_TY(a) = ay + uy * SHW_R;
        if (vr > 0.0F) SHW_VX(a) -= vr * ux, SHW_VY(a) -= vr * uy;
    }
    f32 fd = 0.0F;
    if (env_floor_below(w, (Vec2){ SHW_TX(a), ay }, &fd) >= 0 && SHW_TY(a) < ay + fd + SHW_FLOOR_OVER) {
        SHW_TY(a) = ay + fd + SHW_FLOOR_OVER;
        if (SHW_VY(a) < 0.0F) SHW_VY(a) = 0.0F;
        SHW_VX(a) *= 1.0F - SHW_FLOOR_FR;
    }
    a->speed[0] = SHW_VX(a), a->speed[1] = SHW_VY(a);
    // the nodes, and sleep_attack_by_speed: a box is awake after its node has been fast for 5 frames in a row
    shw_nodes(w, a, ax, ay);
    const f32 thr = ult_vl(w, e, "param_whip", "hold_attack_threshold_speed");
    for (u32 k = 0; k < SHW_NODES; k++) {
        if (SHW_PREV(a)) {
            const f32 mx = a->path_hist[k][0] - a->path_hist[8 + k][0], my = a->path_hist[k][1] - a->path_hist[8 + k][1];
            a->path_hist[15 + k][0] = sm_sqrtf(mx * mx + my * my) > thr ? a->path_hist[15 + k][0] + 1.0F : 0.0F;
        }
        a->path_hist[8 + k][0] = a->path_hist[k][0], a->path_hist[8 + k][1] = a->path_hist[k][1];
    }
    SHW_PREV(a) = 1;
    const f32 need = ult_vl(w, e, "param_whip", "hold_attack_threshold_speed_frame");
    // a box waking sets HOLD_ATTACK_SLEEP: the loop issues the script again (new boxes, no records) and wakes them all, and the speed rule sleeps the slow ones again
    // (Fox hit by box 0 on 425 as boxes 0 and 1 wake, and again on 426 as 2 and 3 wake; none on 427, sp_simon_jabhold)
    bool awake[4], woke = false;
    for (u32 i = 0; i < 4; i++) {
        awake[i] = a->status == SHW_HOLD && a->path_hist[15 + kShwBox[i].node - 21][0] >= need;
        woke |= awake[i] && e->hit.hb[i].state == SM_HB_OFF;
    }
    for (u32 i = 0; i < 4; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (woke) hitbox_clear_records(hb);
        if (awake[i] && hb->state == SM_HB_OFF) shw_box(e, i), hb->state = SM_HB_NEW;
        else if (!awake[i]) hb->state = SM_HB_OFF;
    }
}

static void shw_move(World *w, Entity *e) { (void)w; e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F); }

static void shw_hit(World *w, Entity *e) { (void)w, (void)e; }   // (the boxes' records are the wake rule's, shw_act)

// a box on its node, the script's offset back along the rope (the node's x runs from the one before it)
static void shw_place(World *w, Entity *e)
{
    (void)w;
    UltArticle *a = ult_art(e);
    if (a->ended || a->pending) return;
    for (u32 i = 0; i < 4; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF) continue;
        const u32 k = kShwBox[i].node - 21u;
        const f32 bx = a->path_hist[k][0], by = a->path_hist[k][1], px = a->path_hist[k - 1][0], py = a->path_hist[k - 1][1];
        const f32 ex = bx - px, ey = by - py, el = sm_sqrtf(ex * ex + ey * ey);
        const f32 o = -hb->offset.x;
        const Vec3 p = el > 1e-6F ? v3(bx - ex / el * o, by - ey / el * o, 0.0F) : v3(bx, by, 0.0F);
        if (hb->state == SM_HB_NEW) {
            hb->pos = hb->pos_prev = p;
            hb->state = SM_HB_FIRST;
        } else {
            hb->pos_prev = hb->pos;
            hb->pos = p;
            hb->state = SM_HB_SWEPT;
        }
    }
}

// (the frontend's: the nodes of the owner's held whip, Hookshot21 .. 27, and the anchor; false when none)
bool ult_simon_whip_nodes(const World *w, const Entity *owner, f32 nodes[8][2])
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || !shw_kind(e->art.kind) || ult_cart(e)->ended || world_entity((World *)w, e->art.spawner) != owner) continue;
        for (u32 k = 0; k < 8; k++) nodes[k][0] = ult_cart(e)->path_hist[k][0], nodes[k][1] = ult_cart(e)->path_hist[k][1];
        return true;
    }
    return false;
}
