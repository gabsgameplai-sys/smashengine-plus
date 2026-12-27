// ult_ft_murabito_art_pocket.inc — the Pocket of Villager and Isabelle (neutral special) (research/ultimate/status_interpreter.md section 49e).
//
// The fighter's statuses are the game's lua (SPECIAL_N 476 -> SEARCH -> POCKET / FAILURE, TAKE_OUT); what the lua asks of the C++ is modelled here, in the order the lua asks it:
//  - SEARCH issues a search sphere on `top` (param_special_n search_offset_x / _y / search_radius) at its INT_SEARCH_STEP 2, kept until the lua clears it, against the objects that
//    carry the reflect property (the reflectable weapons). The first whose hitbox meets it is CAUGHT: its hitboxes and speed go, its animation and life stand (the absorber's
//    capture, ult_absorber.c), the fighter's INT_TARGET_OBJECT_ID is its object id.
//  - The lua then pulls it with notify_event_msc_cmd 0x2720155b0b (joint havel, mode 2 in SEARCH: a lerp by PULL_SPEED 0.3 a tick toward the joint, the answer true once it is near; mode 0
//    in POCKET: the lerp 0.8, riding the joint), shrinks it with 0x2d44edd0f8 (true once gone: param_special_n pocket_frame ticks), and stores it with 0x29660ac06a(true): the weapon
//    leaves the world and INT_SPECIAL_N_OBJECT_CATEGORY (0xC3) stops being INVALID, so the next neutral special is TAKE_OUT.
//  - TAKE_OUT asks 0x35079c1fd8 (the trait of the stored thing) and fires it with 0x2b487c1001(false) on its script's frame: a stored blaster bullet comes out again as the fighter's own
//    (the same bullet, owner = the pocketing fighter, fresh life), flying the way the fighter faces.
// Claims ult.murabito.pocket-*; scenarios sp_murabito_pocket, sp_shizue_pocket.
#define PK_STEP 0x1100000Cu       // STATUS_SPECIAL_N_INT_SEARCH_STEP
#define PK_TARGET 0x100000CCu     // IW_INT_TARGET_OBJECT_ID
#define PK_CAT 0x100000C3u        // IW_INT_SPECIAL_N_OBJECT_CATEGORY (BATTLE_OBJECT_CATEGORY_INVALID = 6 when nothing is stored)
#define PK_NOBJ 0x50000000u       // BATTLE_OBJECT_ID_INVALID

static bool pk_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    const char *nm = ult_char(w, e)->base.name;
    return !strcmp(nm, "murabito") || !strcmp(nm, "shizue");
}

// (Isabelle's lua uses Villager's constants: MURABITO_STATUS_SPECIAL_N_*, her own statuses are the same numbers)
static s32 pk_status(const World *w, const Entity *f, const char *which)
{
    (void)w, (void)f;
    char full[96];
    snprintf(full, sizeof full, "FIGHTER_MURABITO_STATUS_KIND_SPECIAL_N_%s", which);
    bool ok;
    u32 v = ult_lua_cval(full, &ok);
    return ok ? (s32)v : -1;
}

// the article the fighter's INT_TARGET_OBJECT_ID names, while it is caught by him
static Entity *pk_target(World *w, Entity *f)
{
    s32 t = 0;
    if (!ult_wk_get_int(ult_ext(f), PK_TARGET, &t) || (u32)t < LUA_OBJID(0)) return NULL;
    u32 idx = (u32)t - LUA_OBJID(0);
    if (idx >= (u32)w->nentities) return NULL;
    Entity *a = &w->entities[idx];
    if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_ULTIMATE || ult_cart(a)->ended || !ult_cart(a)->abs_age || ult_cart(a)->abs_heal >= 0.0F) return NULL;
    if (ult_cart(a)->abs_by != entity_index(w, f)) return NULL;
    return a;
}

// ref: the SEARCH status' sphere (SEARCH_SEARCH on `top`, the offsets of param_special_n; SET_OPPONENT: the objects with the reflect property). Called in the victim's hit phase.
void ult_pocket_detect(World *w, Entity *vic)
{
    if (!pk_fighter(w, vic)) return;
    UltExt *x = ult_ext(vic);
    s32 step = 0, tgt = 0;
    if (x->status != pk_status(w, vic, "SEARCH")) return;
    if (!ult_wk_get_int(x, PK_STEP, &step) || step < 3) return;   // (issued at step 2, the lua sets 3 after)
    if (ult_wk_get_int(x, PK_TARGET, &tgt) && (u32)tgt != PK_NOBJ) return;   // (one catch)
    f32 sc = ult_fp(w, vic, "scale"), lr = (f32)vic->posture.facing;
    Vec3 c = v3(vic->posture.pos.x + lr * ult_vl(w, vic, "param_special_n", "search_offset_x") * sc, vic->posture.pos.y + ult_vl(w, vic, "param_special_n", "search_offset_y") * sc, 0.0F);
    f32 rad = ult_vl(w, vic, "param_special_n", "search_radius") * sc;
    s8 vi = (s8)entity_index(w, vic);
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_ULTIMATE || ult_cart(e)->ended || ult_cart(e)->pending || ult_cart(e)->abs_age) continue;
        if (!(e->art.flags & SM_ARTF_REFLECTABLE) || article_credit(w, i) == vi) continue;
        for (u32 k = 0; k < SM_HITBOXES; k++) {
            Hitbox *hb = &e->hit.hb[k];
            if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW) continue;
            Vec3 a0, a1;
            hb_segment(hb, &a0, &a1);
            if (!hit_test_capsules(a0, a1, hb->radius, c, c, rad)) continue;
            UltArticle *a = ult_art(e);
            hitbox_clear_all(&e->hit);
            a->speed[0] = a->speed[1] = 0.0F;
            a->abs_age = 1;
            a->abs_heal = -1.0F;   // (the Pocket's catch: ult_pocket_step; the absorber's heal is never negative)
            a->abs_by = vi;
            a->abs_ang = 1.0F;     // ... its scale, shrunk by the lua's 0x2d44edd0f8
            a->abs_cx = 0.0F;      // ... the pulls so far
            (void)ult_wk_set_int(x, PK_TARGET, (s32)LUA_OBJID(i));
                return;
        }
    }
}

// The caught weapon's own tick (from ult_absorber_step): it stays where the lua's pull puts it; it is let go (gone) when the fighter leaves the Pocket's statuses.
bool ult_pocket_step(World *w, Entity *e)
{
    UltArticle *a = ult_art(e);
    Entity *f = a->abs_by >= 0 && a->abs_by < w->nentities ? &w->entities[a->abs_by] : NULL;
    if (!f || !pk_fighter(w, f)) {
        a->ended = 1;
        return true;
    }
    s32 st = ult_ext(f)->status;
    if (st != pk_status(w, f, "SEARCH") && st != pk_status(w, f, "POCKET")) {   // (let go: hit out of the Pocket, or the statuses' end cancelled it)
        a->ended = 1;
        return true;
    }
    a->speed[0] = a->speed[1] = 0.0F;
    e->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    return true;
}

// the joint the weapon is pulled to (the left hand), else the place the trace shows it ends at
static Vec3 pk_joint(World *w, Entity *f, u64 jh)
{
    const UltChar *oc = ult_char(w, f);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, f, m);
    for (u32 b = 0; b < nb && b < oc->skel.njoints; b++)
        if (oc->bone_hash[b] == jh) return v3(m[b].m[3][0], m[b].m[3][1], m[b].m[3][2]);
    return v3(f->posture.pos.x + (f32)f->posture.facing * 9.35F, f->posture.pos.y + 6.45F, 0.0F);
}

// the stored thing, as INT_SPECIAL_N_OBJECT_CATEGORY: category WEAPON (the low byte), the weapon kind (bits 8 .. 23) and the character whose params it flies by (bits 24 ..)
static s32 pk_encode(const Entity *e)
{
    bool ok;
    u32 wc = ult_lua_cval("BATTLE_OBJECT_CATEGORY_WEAPON", &ok);
    return (s32)(((u32)e->fighter.chr << 24) | ((u32)(e->art.kind & 0xFFFF) << 8) | (ok ? wc : 1u));
}

// The stored blaster bullet comes out of the Pocket: the same weapon, the pocketing fighter's own (credit, facing), fresh life and speed from its character's params.
// ref: Fox's blaster bullet (ult_article_generate's bullet branch), the TAKE_OUT script's shoot frame; place read off sp_murabito_pocket 409 (claim ult.murabito.pocket-takeout)
static void pk_release(World *w, Entity *f)
{
    UltExt *x = ult_ext(f);
    s32 cat = 6;
    if (!ult_wk_get_int(x, PK_CAT, &cat) || cat == 6) return;
    (void)ult_wk_set_int(x, PK_CAT, 6);
    s32 kind = (s32)(((u32)cat >> 8) & 0xFFFF);
    CharId chr = (CharId)((u32)cat >> 24);
    if (!bullet_kind(kind)) return;   // (the other weapons are kept in the game too, but only the bullets are modelled)
    const UltWeaponDef *d = NULL;
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWeapons); i++)
        if (kWeapons[i].kind == kind) d = &kWeapons[i];
    if (!d) return;
    Entity *e = article_spawn(w, entity_game(w, f), f, d->kind, 0, d->flags);
    if (!e) return;
    e->art.id = next_item_id(w);
    e->fighter.chr = chr;   // (the bullet's params stay its character's)
    e->fighter.port = -1;
    UltArticle *a = ult_art(e);
    a->hit_victim = a->shield_victim = a->clank_other = -1;
    a->power_mul = ult_vl(w, f, "param_special_n", "damage_mul");   // (1.9: the stored weapon hits harder, 3.3516 = 1.4 x 1.9 x 1.05 x 1.2 at sp_murabito_pocket 418)
    a->speed_mul = 1.0F;
    a->visible = 1;
    a->rate = 1.0F;
    f32 lr = (f32)f->posture.facing;
    e->posture.facing = f->posture.facing;
    e->situation = SM_AIR;
    e->posture.pos = e->posture.pos_prev = v3(f->posture.pos.x + lr * 0.94F, f->posture.pos.y + 6.4647613F, 0.0F);
    a->air = f->situation != SM_GROUND;
    a->speed[0] = lr * ult_vl(w, e, "param_special_n", "blaster_shoot_speed");
    a->speed[1] = 0.0F;
    a->init_life = a->life = (s32)ult_vl(w, e, "param_blaster_bullet", "life");
    e->art.life = (f32)a->life;
    a->pending = 0;
    a->fresh = 1;
    a->born = w->tick;
    set_status(w, e, ULT_WS_BULLET_FLY);
}

// The fighter's events (sv_battle_object::notify_event_msc_cmd): true when the command is the Pocket's and *ret holds its answer.
bool ult_pocket_msc(World *w, Entity *f, u64 h, u64 arg2, s64 arg3, s32 *ret)
{
    u64 joint = arg2;
    s32 mode = (s32)arg3;
    bool flag = arg2 != 0;
    if (!pk_fighter(w, f)) return false;
    *ret = 0;
    switch (h) {
    case 0x2720155b0bull: {   // pull the caught weapon toward a joint
        Entity *a = pk_target(w, f);
        if (!a) return true;
        Vec3 t = pk_joint(w, f, joint);
        UltArticle *pa = ult_art(a);
        f32 k = 0.8F;   // (PULL_SPEED: POCKET's 0.8)
        if (mode == 2) {   // SEARCH's 0.3, the share of the distance left that the trace shows growing 0.300, 0.311, 0.320, 0.331, 0.340, 0.354 over the six pulls (ult.murabito.pocket-pull)
            k = 0.3F + 0.0105F * pa->abs_cx;
            pa->abs_cx += 1.0F;
        }
        a->posture.pos.x += (t.x - a->posture.pos.x) * k;
        a->posture.pos.y += (t.y - a->posture.pos.y) * k;
        a->posture.pos.z += (t.z - a->posture.pos.z) * k;   // (the caught weapon follows the joint's depth too: -0.33 at the first pull of sp_murabito_pocket 321; claim ult.murabito.pocket-whole)
        f32 dx = t.x - a->posture.pos.x, dy = t.y - a->posture.pos.y;
        *ret = mode == 2 && dx * dx + dy * dy <= 1.6F * 1.6F;   // (near enough: the POCKET status begins; ult.murabito.pocket-arrive)
        return true;
    }
    case 0x2d44edd0f8ull: {   // the weapon shrinks into the Pocket: true when gone
        Entity *a = pk_target(w, f);
        if (!a) return true;
        UltArticle *ua = ult_art(a);
        f32 n = ult_vl(w, f, "param_special_n", "pocket_frame");
        ua->abs_ang -= n > 0.0F ? 1.0F / n : 1.0F;
        *ret = ua->abs_ang <= 0.0001F;
        return true;
    }
    case 0x29660ac06aull: {   // true: stored; false: let go
        Entity *a = pk_target(w, f);
        if (!a) return true;
        if (flag) (void)ult_wk_set_int(ult_ext(f), PK_CAT, pk_encode(a));
        ult_art(a)->ended = 1;
        if (!flag) (void)ult_wk_set_int(ult_ext(f), PK_TARGET, (s32)PK_NOBJ);
        return true;
    }
    case 0x35079c1fd8ull: {   // the trait of the stored thing (a shot weapon: SPECIAL_N_TRAIT_FIRE)
        bool ok;
        u32 v = ult_lua_cval("FIGHTER_MURABITO_SPECIAL_N_TRAIT_FIRE", &ok);
        *ret = ok ? (s32)v : 0;
        return true;
    }
    case 0x2b487c1001ull:   // false: fire the stored thing now (TAKE_OUT's script frame); true: the status' end, nothing to do
        if (!flag) pk_release(w, f);
        return true;
    default: return false;
    }
}
