// ult_article_safe_pos.inc — the first record of a weapon's sphere hitbox shows pos_prev away from its place (claim ult.w52b.spawn-pos-prev; research/ultimate/status_interpreter.md 68b).
//
// ref: main+0x3DE9A0 (the AttackModule's per-hitbox update) with AttackModule::enable_safe_pos on (+0xC0, the flag a weapon's creation sets): on the first update of a
// hitbox the point it sweeps from, "last", is not the hitbox's previous place but P + normalize(centre - P) x size, P the weapon's GroundModule safe position
// (x, y; z the ground z) and size the box's radius; the shown pos_prev is that point. P is the shape position the weapon's creation (main+0x33A0A20) sets from its
// founder's GroundModule::center_pos: the founder's base position plus the rhombus's side height (x unchanged), i.e. the founder's rhombus centre of that update
// (the rhombus of ult.ecb.rhombus: top / 2 above the place, the nodes of vl.prc map_coll_data), read when the hitbox is first updated, not when the weapon was made
// (Link's arrow is made 15 ticks before its first box). A weapon that never enables the safe position (Fox's and Wolf's lasers, most others) shows pos_prev = pos.
// The game's flag is a per-weapon property set by native code that is not read; the kinds below are the weapons whose first record shows the point in the traces
// (build-sim, every Ultimate scenario: P.x equals the founder's x in every sample of the 42 weapons below; the others' P stands elsewhere (a joint link) or the flag is off).

static const char *const kSafePosKinds[] = {
    "gekkouga_shuriken", "kamui_ryusensya", "link_bomb", "yoshi_tamago",   // (wave 53e: their sweep radius is the box size times the weapon's own scale, safepos_sweep_radius)
    "bayonetta_specialn_bullet", "brave_explosion", "brave_fireball", "brave_flash", "buddy_bomb", "buddy_bullet", "daisydaikon", "diddy_peanuts_item", "duckhunt_clay", "edge_fire",
    "explosionbomb", "falco_blaster_bullet", "inkling_inkbullet", "krool_ironball", "link_boomerang", "link_bowarrow", "luigi_fireball", "mario_fireball",
    "master_arrow1", "murabito_bullet", "peachdaikon", "pfushigisou_leafcutter", "pickel_fire", "pickel_melt", "pit_bowarrow", "pitb_bowarrow", "pzenigame_water", "reflet_thunder",
    "rockman_metalblade", "samus_missile", "samus_supermissile", "samusd_missile", "samusd_supermissile", "snake_grenade", "szerosuit_paralyzer_bullet", "tantan_punch1", "tantan_punch2", "tantan_punch3",
    "toonlink_boomerang", "toonlink_bowarrow", "trail_fire", "younglink_boomerang", "younglink_bowarrow",
    "koopa_breath", "koopag_breath", "plizardon_breath",   // (wave 54f: with Robin's thunder and Banjo's egg above, their P is the founder's rhombus centre plus a per-weapon offset, safepos_centre_offset)
};

// Wave 54f (claim ult.w54f.spawn-centre-offset): the safe position a few weapons start from is the founder's rhombus centre (side height) plus a constant of their own, measured from the
// first record's pos_prev (P.y less the founder's traced ecb side height of the same tick): Bowser's breath 0.2, Giga Bowser's 0.6 (three times), Charizard's 3.0, Robin's thunder 1.5, Banjo's
// egg 1.035, each equal at every sample (4 / 9 / 8 / 8 / 8 first records). The constants are weapon data of native code (not read); P.x is the founder's x as for every other weapon.
static f32 safepos_centre_offset(s32 kind)
{
    switch (kind) {
    case ULT_WK_KOOPA_BREATH: return 0.2F;
    case ULT_WK_KOOPAG_BREATH: return 0.6F;
    case ULT_WK_PLIZARDON_BREATH: return 3.0F;
    case ULT_WK_REFLET_THUNDER: return 1.5F;
    case ULT_WK_BUDDY_BULLET: return 1.035F;
    default: return 0.0F;
    }
}

// the weapon's flag, set when it is made (UltArticle.sp_flag: 1 = the safe position is enabled)
static void safepos_flag(UltArticle *a, const char *name)
{
    a->sp_flag = 0;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kSafePosKinds); i++)
        if (!strcmp(kSafePosKinds[i], name)) a->sp_flag = 1;
}

// The radius the game's `last` is built with: the box's size times the weapon's own model scale, not the size the trace shows (claim ult.w53e.spawn-sweep-radius): Kamui's Dragon Fang Shot sweeps with
// 5 x 0.45 (the tap), Greninja's shuriken 5 x 0.4, Link's bomb 2 x 1.35 (the breaths sweep with their size times the breath's hit scale, wave 54f). The kinds of kSafePosKinds without a scale sweep with the size.
f32 ult_breath_hit_scale(const Entity *e);   // (ult_article_breath.inc)
static f32 safepos_sweep_radius(World *w, const Entity *e, const Hitbox *hb)
{
    if (e->art.kind == ULT_WK_KAMUI_RYUSENSYA) {
        f32 lo = ult_vl(w, e, "param_ryusensya", "scale_min"), hi = ult_vl(w, e, "param_ryusensya", "scale_max");
        return hb->radius * (lo + (hi - lo) * ult_cart(e)->lerp);
    }
    if (e->art.kind == ULT_WK_LINK_BOMB) return hb->radius * ult_vl(w, e, "param_linkbomb", "linkbomb_scale_mul");   // (1.35: sp_link_bomb 387 sweeps with 2.7)
    if (e->art.kind == ULT_WK_GEK_SHURIKEN) return hb->radius * ult_article_radius_scale(w, (Entity *)e, hb);
    if (e->art.kind == ULT_WK_KOOPA_BREATH || e->art.kind == ULT_WK_KOOPAG_BREATH || e->art.kind == ULT_WK_PLIZARDON_BREATH) return hb->radius * ult_breath_hit_scale(e);   // (the breath's growing scale at its first record, 0.379 for Bowser's: wave 54f)
    return hb->radius;
}

// A sphere hitbox placed for the first time (state NEW): the weapon's first set of boxes (every box of the tick that makes them) sweeps from `last`.
static void safepos_spawn_prev(World *w, Entity *e, Hitbox *hb)
{
    UltArticle *a = ult_art(e);
    if (!a->sp_flag || (a->sp_done && a->sp_done != w->tick + 1u)) return;
    // the full-charge weapons (Kamui's HOLD_RATE 1.0 shot, Greninja's MAX_SHOT shuriken) show pos_prev as the previous place of their box: the point is not used (sp_kamui_charge 667, sp_gekkouga_airshot 689)
    if ((e->art.kind == ULT_WK_KAMUI_RYUSENSYA && a->lerp >= 1.0F) || (e->art.kind == ULT_WK_GEK_SHURIKEN && a->status >= ULT_WS_SHUR_MAX_SHOT)) {
        a->sp_flag = 0;
        return;
    }
    const Entity *owner = world_entity(w, e->art.spawner);
    if (!owner || owner->kind != SM_KIND_FIGHTER) return;
    a->sp_done = w->tick + 1u;
    f32 side_y;
    if (e->art.kind == ULT_WK_INKLING_INKBULLET && ult_env_rhombus_prev(w, owner, &side_y)) {}   // (made and first updated inside one tick: the tick before's shape, claim ult.w54f.ink-lag)
    else if (!ult_env_rhombus_cached(w, owner, &side_y)) side_y = ult_air_rhombus(w, (Entity *)owner).side_y;
    side_y += safepos_centre_offset(e->art.kind);
    f32 px = owner->posture.pos.x, py = owner->posture.pos.y + side_y;
    f32 pz = 0.0F;   // (the weapon's ground z, GroundModule::get_z: the stage's plane, 0; not the founder's, which a jostle moves: sp_inkling_ink_hit 392, the founder 0.246 deep, the game's P z 0: wave 54f)
    f32 dx = hb->pos.x - px, dy = hb->pos.y - py, dz = hb->pos.z - pz;
    f32 len = sm_sqrtf(dx * dx + dy * dy + dz * dz);
    f32 sr = safepos_sweep_radius(w, e, hb);
    if (len > 0.0001F) {
        hb->pos_prev = v3(px + dx / len * sr, py + dy / len * sr, pz + dz / len * sr);
    } else {
        hb->pos_prev = v3(px, py, pz);
    }
}

bool ult_art_pending_safe_pos(const World *w, const Entity *owner)
{
    for (u32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && ult_cart(o)->sp_flag && !ult_cart(o)->sp_done && !ult_cart(o)->ended && world_entity((World *)w, o->art.spawner) == owner) return true;
    }
    return false;
}
