// ult_vfx_kamui.inc — Corrin's transform effects (included by ult_vfx.c). Presentation only.
//
// PB-W-UFX-WEAPONS (claim ult.kamui.transform-scripts). Corrin's motion scripts raise FIGHTER_KAMUI_INSTANCE_WORK_ID_FLAG_REQ_EFEECT_TRANSFORM_WIND (0x200000E7)
// where a limb turns into its dragon form and _OFF_EFEECT_TRANSFORM_WIND (0x200000E8) where it turns back. His frame code (main 13.0.2, the function holding
// 0xb5d3b8 .. 0xb5e0bc) answers REQ, unless METAL / GOLD / MASTERCORE is on, with MotionAnimcmdModule::call_script_single of an effect script picked by the
// motion kind (the table below, read off its compare tree), keeps EffectModule::get_last_handle in INT_TRANSFORM_WIND_EFFECT_HANDLE (0x100000BE), and for
// attack_hi4 runs a second script whose last handle goes to _HANDLE_2 (0x100000BF). OFF kills both handles (EffectModule::kill) and zeroes them. The scripts
// are Corrin's own unnamed effect scripts (KAMUI_TRANSFORM_WIND / _WIND_S / _DRAGON / _SPLASH ... on the limb's joints, no waits), kept by ult_match.c
// with the fighter's other scripts no motion plays. SM_ULTFX_NOKAMUITF=1 turns it off.
static const struct { u64 motion, script; u8 slot; } kKamuiTfScript[] = {
    { 0x0a5ae1e07eull, 0x14332d1832ull, 0 },   // attack_100
    { 0x0ea34e5703ull, 0x17ff373aebull, 0 },   // attack_100_end
    { 0x1003559f46ull, 0x1986efc99dull, 0 },   // attack_100_start
    { 0x099c52257eull, 0x133835437bull, 0 },   // attack_11
    { 0x0c3495ada5ull, 0x15e1d2e456ull, 0 },   // attack_air_f
    { 0x0d40042152ull, 0x16f63fd77aull, 0 },   // attack_air_lw
    { 0x0c3a4e2597ull, 0x15d1a2af97ull, 0 },   // attack_air_n
    { 0x0a5598d745ull, 0x1db8cb9e18ull, 0 },   // attack_hi4
    { 0x0a5598d745ull, 0x1d5de2a0faull, 1 },   // attack_hi4 (the second script, _HANDLE_2)
    { 0x0a86d04046ull, 0x1496f20c51ull, 0 },   // attack_lw4
    { 0x0c27ffd62eull, 0x15bd53ec5bull, 0 },   // attack_s4_hi
    { 0x0cb99c2e49ull, 0x15f91287aeull, 0 },   // attack_s4_lw
    { 0x0b78983dd2ull, 0x13b245676cull, 0 },   // attack_s4_s
    { 0x07997fc339ull, 0x1139ab15e5ull, 0 },   // entry_l
    { 0x076370fe5aull, 0x11e67b3c06ull, 0 },   // entry_r
    { 0x12f0de089dull, 0x1a06875107ull, 0 },   // special_air_lw_hit
    { 0x13c1a0d9f5ull, 0x1a59b2be0aull, 0 },   // special_air_n_end_1
    { 0x1358a9884full, 0x1a1e12c4daull, 0 },   // special_air_n_end_2
    { 0x14656ab80bull, 0x1c6bf53b9bull, 0 },   // special_air_s_attack
    { 0x0eb28cfd52ull, 0x1760532e55ull, 0 },   // special_lw_hit
    { 0x0fca395421ull, 0x173f66c158ull, 0 },   // special_n_end_1
    { 0x0f5330059bull, 0x1778c6bb88ull, 0 },   // special_n_end_2
    { 0x0f3a6aace3ull, 0x181e375693ull, 0 },   // special_n_start
    { 0x10e4df374bull, 0x1923c20e34ull, 0 },   // special_s_attack
    { 0x0eb5f1f994ull, 0x1786efabd6ull, 0 },   // special_s_wall
    { 0x1777b84d05ull, 0x1ee296cd2dull, 0 },   // special_s_wall_attack_b
    { 0x1770d5891cull, 0x1e17166bedull, 0 },   // special_s_wall_attack_f
    { 0x12730c8318ull, 0x21b15dfc28ull, 0 },   // special_s_wall_end
    { 0x1308caedeaull, 0x1b177eed5aull, 0 },   // special_s_wall_jump
    { 0x074e9acdb1ull, 0x11c781ad21ull, 0 },   // throw_b
    { 0x0749f709a8ull, 0x1132010be1ull, 0 },   // throw_f
    { 0x08a0abc72cull, 0x12e7a8494full, 0 },   // throw_hi
    { 0x083ec83f4bull, 0x12a3e922baull, 0 },   // throw_lw
    { 0x050b44b5ecull, 0x10dde48fbbull, 0 },   // win_3
    { 0x06d809051full, 0x109a44f56bull, 0 },   // (a motion kind the list does not name)
};

static void emit_script_cmds(const UltVfx *u, const World *w, UvEmit emit, void *ectx, const Entity *e, s32 i, u32 *seq, u64 tick, const UvCmd *cmds, u32 n, s32 pk);

// A LASTOP event of entity i: sub-operation `sub`, slot `slot` (the kept handles: spawn_script)
static void kamui_tf_lastop(UvEmit emit, void *ectx, s32 i, u32 *seq, u64 tick, u32 sub, u32 slot)
{
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)tick, ev.entity = i, ev.seq = UVFX_SEQ0 + seq[i]++, ev.game = SM_GAME_ULTIMATE, ev.kind = UVFX_EV_EFFECT, ev.nargs = 13;
    ev.args[0] = UC_LASTOP | (u32)UF_SCRIPT << 8;
    ev.args[4] = sub, ev.args[5] = slot;
    emit(ectx, &ev);
}

static void kamui_transform(const UltVfx *u, const World *w, UvEmit emit, void *ectx, const Entity *e, s32 i, u32 *seq, u64 tick, s32 pk, bool off)
{
    const UltChar *c = ult_char(w, e);
    if (e->kind != SM_KIND_FIGHTER || !c || !c->base.name || strcmp(c->base.name, "kamui") || i >= 32) return;
    if (off) {
        kamui_tf_lastop(emit, ectx, i, seq, tick, LO_KILL_KEPT, 0);
        kamui_tf_lastop(emit, ectx, i, seq, tick, LO_KILL_KEPT, 1);
        return;
    }
    const UltExt *x = ult_cext(e);
    static const u32 kSkip[3] = { 0x2000001Eu, 0x20000020u, 0x2000006Au };   // METAL, GOLD, MASTERCORE
    for (u32 k = 0; k < 3; k++) {
        bool v = false;
        if (ult_wk_get_flag(x, kSkip[k], &v) && v) return;
    }
    if (x->motion < 0 || (u32)x->motion >= c->nmotions) return;
    const u64 mk = c->motions[x->motion].kind;
    for (u32 k = 0; k < sizeof kKamuiTfScript / sizeof *kKamuiTfScript; k++) {
        if (kKamuiTfScript[k].motion != mk) continue;
        const ScriptId sid = ult_article_script_h(c, "kamui", kKamuiTfScript[k].script);
        const Script *sc = sid ? world_script(w, sid) : NULL;
        if (!sc) continue;
        UvCmd cmds[24];
        ult_vcond_begin(w, e);
        const u32 n = scan_script(sc, -1.0F, 1.0e9F, cmds, 24);
        emit_script_cmds(u, w, emit, ectx, e, i, seq, tick, cmds, n, pk);
        kamui_tf_lastop(emit, ectx, i, seq, tick, LO_KEEP_LAST, kKamuiTfScript[k].slot);
    }
}
