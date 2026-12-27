// ult_vfx_pkrail.inc — Steve's minecart rails, drawn by the presentation (included by ult_vfx.c). PB-U-STEVE3.
//
// The game's rails are weapons (WEAPON_KIND_PICKEL_RAIL, traced as cosmetic items 562 from id 1004) with no model: what shows on the floor is each
// rail's effect script, PICKEL_RAIL_A twice at (+-1.4, 0.4, 0) turned (0, 90, 0) on its top (PICKEL_RAIL_B on a powered rail), and its break script,
// EFFECT_OFF_KIND of its own RAIL_A and PICKEL_RAIL_A_BREAK. Nothing in the match reads them back in our sim (the cart's brake asks "on a rail" by its
// rider, ult_pickel_obj.c cart_move), so they live here, derived from the cart's state each tick, and the sim keeps its 32 entities for the fighters'
// articles (ten rails a cart would not fit them). Claim ult.pickel.rail-lay; divergence ult.pickel.rail-life.
//
// The lays (pickel.lst pickel_trolley START main / fn_af080 / DRIVE loop, fn_b4150 / fn_b5c10; param_trolley):
// - START's main: rail_parts_num (2) parts, one rail_parts_distance (5.6) behind the cart and one at it (fn_b4150 with a6 true), the generate place the
//   one at the cart; then rail_num_on_start - 1 (1) more lays, rail_interval_on_start (10) records apart counted from START's first record, each from
//   the generate place onward (5.6, 11.2 along the facing) while the cart is in START (DRIVE's main clears the count);
// - DRIVE's loop, on the ground and moving: when the cart is within rail_distance_to_next (10) of the rail farthest along its way, first, with
//   (rail_num_limit - 1) x parts (8) rails or more, the farthest from the cart go (PickelTrolley::remove_most_farest_rail: rails - 8 of them), then a lay
//   from that rail onward.
// - A rail that breaks takes its lay's other part with it (RemoveRailByGeneration): one PICKEL_RAIL_A_BREAK a lay. Rails break past
//   rail_distance_to_destroy (100) from the cart, and at the end of their rail_lifetime (180; 5x faster once the cart is gone).
// sp_pickel_cart_flat's trace: rails 1004 .. 1013 at 335, 344, 353, 359, 367, the cart's x within 10 of the far rail each time; 1004 / 1005 laid again
// at -30.2 / -35.8 at 379; the game's log: RAIL_A x4 at each of those records, one break at 379.

#define PKR_CARTS 4
#define PKR_RAILS 10

typedef struct PkRail {
    u8 on, powered;
    s8 lr;                    // the cart's facing when it was laid (the rail weapon's)
    u16 gen;                  // the lay it came with (both parts break together)
    f32 x, y, rz;             // its place and its turn about z (the floor's slope, degrees)
    s32 life;                 // records left
    s16 inst[2];              // its two RAIL_A instances (-1 none)
    u32 iser[2];              // their seeds: the slot is still ours while they match
} PkRail;

typedef struct PkCart {
    u8 on;
    s32 ent;                  // the cart's entity index
    u32 handle;               // its entity handle (a new cart in the same slot is a new one)
    u64 last;                 // the last record stepped
    s32 start_left, interval; // START's lays to come and the records to the next
    f32 gx, gy;               // the generate place (the last part laid)
    u16 gen;
    u8 was_drive;             // DRIVE seen: the dash effect asked
    u8 air;                   // made in the air: START's lays have no floor
    s16 dash;                 // PICKEL_RAIL_DASH's instance (-1 none) and its seed
    u32 dash_ser;
    PkRail r[PKR_RAILS];
} PkCart;


static void pkr_kill(UltVfx *u, PkRail *rl)
{
    for (int k = 0; k < 2; k++) {
        const s16 i = rl->inst[k];
        if (i >= 0 && i < UV_INST && u->inst[i].used && u->inst[i].seed == rl->iser[k]) u->inst[i].used = false;
        rl->inst[k] = -1;
    }
}

static void pkr_event(SimEvent *ev, s32 ent, u64 tick)
{
    memset(ev, 0, sizeof *ev);
    ev->tick = (u32)tick;
    ev->entity = ent;
    ev->game = SM_GAME_ULTIMATE;
}

// One effect of Steve's package at a world place, turned (degrees, Rz Ry Rx as a request's), size 1; the instance index, -1 none.
static s16 pkr_start(UltVfx *u, s32 ent, u64 tick, const char *name, Vec3 p, const f32 rot[3], u32 *seed)
{
    const s32 pk = pkg_find(u, "pickel");
    const u64 h = ult_hash40(name);
    const s32 hi = pk >= 0 && u->pkg[pk].eff ? ult_eff_find(u->pkg[pk].eff, h) : -1;
    SimEvent ev;
    pkr_event(&ev, ent, tick);
    const f32 po[3] = { p.x, p.y, p.z };
    life_line(u, &ev, "start", "pkrail", hi >= 0 ? u->pkg[pk].eff->h[hi].name : name, h, 0, po, rot, 1.0F);
    UvInst *in = hi >= 0 ? inst_start(u, pk, hi) : NULL;
    if (!in) return -1;
    in->pos = p;
    in->scale = u->unit;
    in->key = (u32)h;
    fxreq_set_rot(in, rot);
    if (u->pkg[pk].eff->h[hi].flags & 0x100) in->end = 0x7FFFFFFFu, in->loopk = 1, in->nocull = true;   // (a looping set, the rails': it stands until its rail kills it, claim ult.vfx.loop-handle; not `keep`, which ends with a fighter)
    *seed = in->seed;
    return (s16)(in - u->inst);
}

// The rail's two RAIL_A (RAIL_B when powered): on its top at (+-1.4, 0.4, 0) in its own frame (x along the track, turned by the floor's slope), turned
// (0, 90, 0) on top of the slope: the model p_pickelraila_rail1 (14 x 1 x 4 at the record's 0.7) then lies with its 9.8 across the track (the world's z)
// and its 2.8 along it, two of them one 5.6 part.
static void pkr_show(UltVfx *u, s32 ent, u64 tick, PkRail *rl)
{
    const f32 a = rl->rz * 0.01745329F, ca = cosf(a), sa = sinf(a);
    for (int k = 0; k < 2; k++) {
        const f32 ox = k ? 1.4F : -1.4F, oy = 0.4F;
        const Vec3 p = { rl->x + ox * ca - oy * sa, rl->y + ox * sa + oy * ca, 0.0F };
        const f32 rot[3] = { 0.0F, (rl->lr < 0 ? -90.0F : 90.0F), rl->rz };
        rl->inst[k] = pkr_start(u, ent, tick, rl->powered ? "pickel_rail_b" : "pickel_rail_a", p, rot, &rl->iser[k]);
    }
}

static void pkr_break(UltVfx *u, PkCart *c, u64 tick, PkRail *rl, bool fx)
{
    const u16 g = rl->gen;
    if (fx) {
        SimEvent ev;
        pkr_event(&ev, c->ent, tick);
        const u64 ka = ult_hash40(rl->powered ? "pickel_rail_b" : "pickel_rail_a");
        const f32 z[3] = { 0, 0, 0 }, po[3] = { rl->x, rl->y, 0.0F };
        life_line(u, &ev, "kill_kind", "pkrail", "", ka, 0, z, z, 0.0F);
        u32 sd;
        (void)pkr_start(u, c->ent, tick, rl->powered ? "pickel_rail_b_break" : "pickel_rail_a_break", (Vec3){ po[0], po[1], 0.0F }, z, &sd);
    }
    for (int k = 0; k < PKR_RAILS; k++)
        if (c->r[k].on && c->r[k].gen == g) pkr_kill(u, &c->r[k]), c->r[k].on = 0;
}

// The floor under x near y (the rail's Ground::correct) and its slope: false when there is none within 4 below.
static bool pkr_floor(const World *w, f32 x, f32 y, f32 *fy, f32 *rz)
{
    if (!pk_floor_below((World *)w, x, y + 1.0F, 5.0F, -1, fy)) return false;
    f32 y0 = *fy, y1 = *fy;
    (void)pk_floor_below((World *)w, x - 1.0F, *fy + 1.0F, 3.0F, -1, &y0);
    (void)pk_floor_below((World *)w, x + 1.0F, *fy + 1.0F, 3.0F, -1, &y1);
    *rz = atan2f(y1 - y0, 2.0F) * 57.29578F;
    return true;
}

// A lay of `n` parts from (x, y) along `dir` (+-1), the first `first` x 5.6 from it (fn_b5c10): the generate place becomes the last part's.
// `air`: a cart in the air lays its parts where it is told (Ground::down_pos), with no floor under them (sp_pickel_steve_cart_edge 401, 410: y -0.99).
static void pkr_lay(UltVfx *u, const World *w, PkCart *c, u64 tick, f32 x, f32 y, f32 dir, s32 first, s32 n, f32 dist, bool powered, bool air, s8 lr)
{
    c->gen++;
    for (s32 i = 0; i < n; i++) {
        const f32 px = x + dir * dist * (f32)(first + i);
        f32 fy = y, rz = 0.0F;
        if (!air && !pkr_floor(w, px, y, &fy, &rz)) continue;   // (no floor there: the game's rail lands in the air and breaks; not laid here)
        s32 k = 0;
        while (k < PKR_RAILS && c->r[k].on) k++;
        if (k == PKR_RAILS) break;
        PkRail *rl = &c->r[k];
        memset(rl, 0, sizeof *rl);
        rl->on = 1, rl->powered = powered, rl->lr = lr, rl->gen = c->gen, rl->x = px, rl->y = fy, rl->rz = rz;
        rl->inst[0] = rl->inst[1] = -1;
        rl->life = 180;
        pkr_show(u, c->ent, tick, rl);
        c->gx = px, c->gy = fy;
    }
}

static void pkrail_step(UltVfx *u, const World *w, u64 tick)
{
    static int off = -1;
    if (off < 0) off = getenv("SM_ULTFX_NORAILS") != NULL;
    if (off || !w) return;
    if (!u->pkr) {   // (made on the first cart seen)
        bool any = false;
        for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES && !any; i++)
            any = w->entities[i].kind == SM_KIND_ARTICLE && w->entities[i].game == SM_GAME_ULTIMATE && w->entities[i].art.kind == ULT_WK_PICKEL_TROLLEY;
        if (!any || !(u->pkr = calloc(PKR_CARTS, sizeof(PkCart)))) return;
    }
    PkCart *s_pkr = u->pkr;
    // the carts on the field, each to its slot
    bool seen[PKR_CARTS] = { false };
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || e->art.kind != ULT_WK_PICKEL_TROLLEY || ult_cart(e)->ended) continue;
        const u32 hd = (u32)entity_handle((World *)w, e);
        s32 s = -1;
        for (s32 k = 0; k < PKR_CARTS && s < 0; k++)
            if (s_pkr[k].on && s_pkr[k].ent == i && s_pkr[k].handle == hd) s = k;
        const Entity *o = world_entity((World *)w, e->art.spawner);
        if (!o) continue;
        const UltArticle *a = ult_cart(e);
        const f32 lr = e->posture.facing < 0 ? -1.0F : 1.0F;
        const f32 dist = ult_vl(w, o, "param_trolley", "rail_parts_distance");
        const s32 parts = (s32)ult_vl(w, o, "param_trolley", "rail_parts_num");
        if (s < 0) {   // a new cart: START's main lays one part behind it and one at it
            for (s32 k = 0; k < PKR_CARTS && s < 0; k++)
                if (!s_pkr[k].on) s = k;
            if (s < 0) continue;
            PkCart *c = &s_pkr[s];
            for (s32 k = 0; k < PKR_RAILS; k++)
                if (c->r[k].on) pkr_kill(u, &c->r[k]);
            memset(c, 0, sizeof *c);
            c->on = 1, c->ent = i, c->handle = hd, c->last = tick - 1;
            c->start_left = (s32)ult_vl(w, o, "param_trolley", "rail_num_on_start") - 1;
            c->interval = (s32)ult_vl(w, o, "param_trolley", "rail_interval_on_start");
            c->dash = -1;
            if (a->pkw[7] & 1) {
                pkr_lay(u, w, c, tick, e->posture.pos.x, e->posture.pos.y, -lr, 1, 1, dist, false, false, (s8)(e->posture.facing < 0 ? -1 : 1));
                pkr_lay(u, w, c, tick, e->posture.pos.x, e->posture.pos.y, lr, 0, parts > 1 ? parts - 1 : 1, dist, false, false, (s8)(e->posture.facing < 0 ? -1 : 1));
                c->gen--;   // (the two calls are one lay: the part behind and the one at the cart)
            } else {   // (made in the air: the part at the cart alone, at its down place: sp_pickel_steve_cart_edge 401)
                c->air = 1;
                pkr_lay(u, w, c, tick, e->posture.pos.x, e->posture.pos.y - 1.0F, lr, 0, 1, dist, false, true, (s8)(e->posture.facing < 0 ? -1 : 1));
            }
            for (s32 k = 0; k < PKR_RAILS; k++)
                if (c->r[k].on) c->r[k].gen = c->gen;
        }
        PkCart *c = &s_pkr[s];
        seen[s] = true;
        if (tick <= c->last) continue;   // (a record stepped already: a rewind is not undone, the rails are presentation)
        c->last = tick;
        if (a->status == 0) {   // START: the interval lays (fn_af080)
            if (c->start_left > 0 && --c->interval <= 0) {
                c->interval = (s32)ult_vl(w, o, "param_trolley", "rail_interval_on_start");
                c->start_left--;
                pkr_lay(u, w, c, tick, c->gx, c->gy, lr, 1, parts, dist, false, c->air, (s8)(e->posture.facing < 0 ? -1 : 1));
            }
        } else {
            c->start_left = 0;
            const f32 vx = a->pkf[0];
            // PICKEL_RAIL_DASH (the trolley's effect script 0x18bda3e781: EFFECT_FOLLOW on its top at (0, 3, 0)) as DRIVE starts ridden, ended (0x1b4bf38e6d /
            // 0x16a9605f19: EFFECT_OFF_KIND) once the stable brake has it down to speed_limit (10 records later at 2.0 -> 1.5: sp_pickel_cart_flat 352 / 363)
            if (!c->was_drive && a->pkw[0] != SM_NO_ENTITY && (a->pkw[7] & 1)) {   // (ridden, on the ground: a cart driven off in the air asks none, sp_pickel_steve_cart_edge)
                c->was_drive = 1;
                const f32 z[3] = { 0, 0, 0 };
                c->dash = pkr_start(u, i, tick, "pickel_rail_dash", (Vec3){ e->posture.pos.x, e->posture.pos.y + 3.0F, 0.0F }, z, &c->dash_ser);
            } else if (c->dash >= 0) {
                UvInst *in = &u->inst[c->dash];
                if (!in->used || in->seed != c->dash_ser) c->dash = -1;
                else if (sm_absf(vx) <= ult_vl(w, o, "param_trolley", "speed_limit")) {
                    SimEvent ev;
                    pkr_event(&ev, i, tick);
                    const f32 z[3] = { 0, 0, 0 };
                    life_line(u, &ev, "kill_kind", "pkrail", "", ult_hash40("pickel_rail_dash"), 0, z, z, 0.0F);
                    in->used = false, c->dash = -1;
                } else in->pos = (Vec3){ e->posture.pos.x, e->posture.pos.y + 3.0F, 0.0F };
            }
            if ((a->pkw[7] & 1) && vx != 0.0F) {   // (on the ground: CF_GROUND; moving)
                const f32 sg = vx > 0.0F ? 1.0F : -1.0F;
                s32 far = -1;
                for (s32 k = 0; k < PKR_RAILS; k++)
                    if (c->r[k].on && (far < 0 || c->r[k].x * sg > c->r[far].x * sg)) far = k;
                const f32 near = ult_vl(w, o, "param_trolley", "rail_distance_to_next");
                if (far >= 0) {
                    const f32 dx = c->r[far].x - e->posture.pos.x, dy = c->r[far].y - e->posture.pos.y;
                    if (dx * dx + dy * dy < near * near) {
                        const f32 fx = c->r[far].x, fyy = c->r[far].y;
                        s32 n = 0;
                        for (s32 k = 0; k < PKR_RAILS; k++) n += c->r[k].on;
                        const s32 lim = (s32)ult_vl(w, o, "param_trolley", "rail_num_limit");
                        for (s32 drop = n - (lim - 1) * parts; drop > 0;) {   // remove_most_farest_rail: the farthest from the cart, a lay at a time
                            s32 fk = -1;
                            f32 fd = -1.0F;
                            for (s32 k = 0; k < PKR_RAILS; k++) {
                                const f32 d = sm_absf(c->r[k].x - e->posture.pos.x);
                                if (c->r[k].on && d > fd) fd = d, fk = k;
                            }
                            if (fk < 0) break;
                            s32 m = 0;
                            for (s32 k = 0; k < PKR_RAILS; k++) m += c->r[k].on && c->r[k].gen == c->r[fk].gen;
                            pkr_break(u, c, tick, &c->r[fk], true);
                            drop -= m;
                        }
                        pkr_lay(u, w, c, tick, fx, fyy, sg, 1, parts, dist, a->pkf[3] > 0.0F, false, (s8)(e->posture.facing < 0 ? -1 : 1));
                    }
                }
            }
        }
        // the rails' own records: too far from the cart, or their lifetime out (divergence ult.pickel.rail-life)
        // (our reading of sp_pickel_cart_flat: the lay the cart stands on and every older one keep their lifetime; the newer ones count down from when the
        // cart was last on them: the parked cart on the 359 lay, the 344 / 353 lays never break, the 367 lay breaks 180 after the cart left it, 409 -> 589)
        const f32 dmax = ult_vl(w, o, "param_trolley", "rail_distance_to_destroy");
        s32 on_gen = -1;
        for (s32 k = 0; k < PKR_RAILS; k++) {
            const PkRail *rl = &c->r[k];
            if (rl->on && sm_absf(rl->x - e->posture.pos.x) <= dist * 0.5F && sm_absf(rl->y - e->posture.pos.y) < 4.0F && rl->gen > on_gen) on_gen = rl->gen;
        }
        for (s32 k = 0; k < PKR_RAILS; k++) {
            PkRail *rl = &c->r[k];
            if (!rl->on) continue;
            const f32 dx = rl->x - e->posture.pos.x, dy = rl->y - e->posture.pos.y;
            if (on_gen >= 0 && rl->gen <= on_gen) rl->life = 180;
            if (dx * dx + dy * dy > dmax * dmax || --rl->life <= 0) pkr_break(u, c, tick, rl, true);
        }
    }
    // a cart gone: its rails run out five times faster (rail_lifetime_mul_on_trolley_deactivated)
    for (s32 s = 0; s < PKR_CARTS; s++) {
        PkCart *c = &s_pkr[s];
        if (!c->on || seen[s]) continue;
        if (tick <= c->last) continue;
        c->last = tick;
        bool any = false;
        for (s32 k = 0; k < PKR_RAILS; k++) {
            PkRail *rl = &c->r[k];
            if (!rl->on) continue;
            rl->life -= 5;
            if (rl->life <= 0) pkr_break(u, c, tick, rl, true);
            any |= rl->on != 0;
        }
        if (!any) c->on = 0;
    }
}
