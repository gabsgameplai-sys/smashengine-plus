// ult_vfx_pbnotes.inc — status effects from the owner's playtest notes of 2026-11-21 (PB-NOTES), included by ult_vfx.c before status_fx.

// A buried fighter (claim ult.vfx.bury; the game's log of sp_donkey_side, a native request, not read): SYS_MERIKOMI (the soil and the debris round the pit) world-placed at its
// place as the bury starts (size 0.9), standing until it leaves the bury (the jump out kills it); in BURY_WAIT the struggle's SYS_MERIKOMI_SMOKE / SMOKE2 at the times of
// ult_bury_smoke_due (ult_catch_special.c, the sound's rule too), each turned about y by an angle the game draws at random (here a hash of the tick and the entity).
// The game's own requests have these sizes and places; every fighter buried by any move (Donkey Kong's Headbutt, K. Rool's, Inkling's roller, the Pitfall item ...) takes it.
static bool pbn_bury(s32 st) { return st == 200 || st == 201; }   // FIGHTER_STATUS_KIND_BURY, _BURY_WAIT (the trace's 200, 201)
static void pbn_bury_fx(UltVfx *u, const UvEmitter *c, const World *w, const Entity *e, const UltExt *x, s32 st, bool entered, s32 p1, const UvHist *pv)
{
    // PB-W-UFX-ENDS (claim ult.vfx.bury-effect-data): where the interpreter runs BURY, its status code asks SYS_MERIKOMI itself (0.95 for Mario: the fighter's effect_scale),
    // and this copy doubled it. The struggle's smokes stay here: BURY_WAIT's status code asks them only while GroundModule::is_touch(DOWN), which the engine answers false
    // for a buried fighter (ult_lua_nat.c n_g_is_touch) and whose touch point would be the fighter's sunk place. SM_ULTFX_BURYHAND=1: the copy always.
    const bool lua_bury = ult_lua_common_has(w, e, 200) && !getenv("SM_ULTFX_BURYHAND");
    // (the requests stand on the floor the fighter is sunk into: y 0.0103 on Final Destination while the buried fighter's place is 5.04 under it)
    f32 px = e->posture.pos.x, py = e->posture.pos.y, pz = e->posture.pos.z, d = 0.0F;
    if (env_floor_below(w, (Vec2){ px, py + 20.0F }, &d) >= 0 && d <= 0.0F && d >= -40.0F) py = py + 20.0F + d;   // (dist: the floor's y less the point's)
    if (entered && st == 200 && !pbn_bury(p1) && !lua_bury) emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_merikomi"), 0, px, py, pz, 0.9F);
    if (entered && pbn_bury(p1) && !pbn_bury(st)) emit_fx(c, UC_OFF_KIND, 0, ult_hash40("sys_merikomi"), 0, 0, 0, 0, 0);
    if (st != 201) return;
    f32 sz = 0.0F, sz2 = 0.0F;
    // PB-W-UFX-ENDS (claim ult.vfx.bury-effect-data): the status code's own clock (sub_update_bury_effect): each frame out of the stop a counter per smoke goes up, and the
    // smoke comes when it reaches the row's effect_interval (the row by the mash-out time left against STATUS_BURY_WORK_FLOAT_START_CLATTER_TIME, 0x100000A), the counter
    // back to 0. The fitted r schedule (ult_bury_smoke_due) had the recorded bury's phase only: Mr. Game & Watch's down smash buries 3 ticks off it. SM_ULTFX_BURYFIT=1: that.
    const UltChar *bc = ult_char(w, e);
    f32 start = 0.0F;
    const s32 ei = c->ent;
    UvHist *r = &u->hist[c->tick % UV_HIST];
    if (bc && bc->bury_fx[0][1][1] > 0.0F && ult_wk_get_float(x, 0x100000Au, &start) && start > 0.0F && ei >= 0 && ei < SM_MAX_ENTITIES && r->tick == c->tick && !getenv("SM_ULTFX_BURYFIT")) {
        // (the counters live in the tick's history record, from the tick before's: a resimulated tick counts the same)
        r->bcnt[ei][0] = entered || !pv ? 0 : pv->bcnt[ei][0];
        // (FITTED: the game's first SMOKE2 comes 0 .. 2 frames after the first SMOKE on the five recorded buries (donkey/sb, gamewatch/dsmash, krool/dtilt, murabito/dsmash,
        // sp_donkey_side), so its counter does not start at 0; it starts here at row 1's two intervals' difference (40 - 12), which puts it with the first SMOKE)
        const u16 s2_0 = (u16)(bc->bury_fx[1][1][1] > bc->bury_fx[0][1][1] ? bc->bury_fx[1][1][1] - bc->bury_fx[0][1][1] : 0.0F);
        r->bcnt[ei][1] = entered || !pv ? s2_0 : pv->bcnt[ei][1];
        if (x->stopped) return;
        const f32 ratio = x->catch_clatter / start * 100.0F, es = ult_fp(w, e, "effect_scale");
        for (u32 k = 0; k < 2; k++) {
            const f32 (*t)[4] = bc->bury_fx[k];
            const u32 row = ratio <= t[2][0] ? 2 : ratio <= t[1][0] ? 1 : 0;
            if ((f32)++r->bcnt[ei][k] >= t[row][1]) {
                r->bcnt[ei][k] = 0;
                if (k == 0) sz = es * t[row][2];
                else sz2 = es * t[row][2];
            }
        }
        if (sz <= 0.0F && sz2 <= 0.0F) return;
    } else {
        if (!ult_bury_smoke_due(x->catch_clatter, &sz, &sz2)) return;
    // (the sizes: the fighter's effect_scale x the row's of effect.prc bury_effect_data / bury_effect2_data, FighterUtil::get_bury_effect_data: row 1 for the slow
    // smokes (0.8 / 0.4), row 2 below (1.4 / 1.2). The fitted 0.72 / 1.26 / 0.36 / 1.08 were Mario's 0.95 read as 0.9. SM_ULTFX_BURYFIT=1: those.)
    if (bc && bc->bury_fx[0][1][2] > 0.0F && !getenv("SM_ULTFX_BURYFIT")) {
        const f32 es = ult_fp(w, e, "effect_scale");
        if (sz > 0.0F) sz = es * bc->bury_fx[0][sz < 1.0F ? 1 : 2][2];
        if (sz2 > 0.0F) sz2 = es * bc->bury_fx[1][sz2 < 0.5F ? 1 : 2][2];
    }
    }
    // (the turn about y: the game's requests carry an angle over the whole circle; ours is the request's random range, 360 about y, drawn by the instance as a
    // script EFFECT's range is, so the --fx-out row keeps the range and the sweep compares by it.)
    s_force_rr[4] = 360.0F;
    if (sz > 0.0F) emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_merikomi_smoke"), 0, px, py, pz, sz);
    if (sz2 > 0.0F) emit_fx(c, UC_EFFECT, UF_WORLD, ult_hash40("sys_merikomi_smoke2"), 0, px, py, pz, sz2);
    s_force_rr[4] = 0.0F;
}
