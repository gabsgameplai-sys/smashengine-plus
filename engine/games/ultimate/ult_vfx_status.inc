// Ultimate effects: status effects the game's status code starts (shield break, Hocus Pocus' flower), derived from the sim's state.
// Included by ult_vfx.c (it uses its emit_fx / UvEmitter); presentation only, nothing here touches the sim.
// ref: the requests are read off the game's per-tick effect log (run_probe --fxlog), claims ult.vfx.w30b-*.

// The shield break (claim ult.vfx.shield-break-flash): the tick the shield breaks, the game requests SYS_HIT_ELEC (the electric hit's
// white star and green-blue glow, size 1.0, no follow) on the shield joint, together with the SYS_PIYOPIYO stars the status script starts
// (shield_break_fox_donkey 532: req_on_joint 0x0cab2f76a1 on 0x054f934137).
// Hocus Pocus' flower (claim ult.vfx.hero-flower, sp_brave_vk_flower 499): on START's first tick the game asks for SYS_FLASH (follow the hip, .95)
// and SYS_ITEM_GET (follow the sword hand, 1.0); the outcome is ACTIVE_VARIOUS_KIND 2.
static void vstatus_fx(const UvEmitter *c, const UltExt *x, s32 st, bool entered)
{
    if (st == 0x5C && entered) {
        // (the request's size is 1.0, as the game logs it: PB-X-HITFX dropped the old 2.5, a by-eye draw-size fit of round 30b that the owner's playtest saw as
        // a burst 2.5 x too big; the draw layer's own sizing is PB-X-DRAW's. SM_W30B_SB=2.5 brings the old size back)
        emit_fx(c, UC_EFFECT, 0, ult_hash40("sys_hit_elec"), UB_SHIELD, 0, 0, 0, getenv("SM_W30B_SB") ? (f32)atof(getenv("SM_W30B_SB")) : 1.0F);
    }
    if (st == 497 && entered) {
        s32 vk = -1;
        (void)ult_wk_get_int(x, 0x11000006u, &vk);
        if (vk == 2) {
            emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_flash"), UB_HIP, 0, 0, 0, 0.95F);
            emit_fx(c, UC_EFFECT, UF_FOLLOW, ult_hash40("sys_item_get"), UB_HAND, 0, 0, 0, 1.0F);
        }
    }
}
