// Ultimate effects: the effect-script walk's backward frame wait. Included by ult_vfx.c just before scan_script; presentation only.
//
// claim ult.vfx.wait-abs-back (tier 4: Mewtwo's Disable, sp_mewtwo_disable_hit: the game requests MEWTWO_KANASIBARI_EYE at the script's `frame 10`, the extracted
// script has `wait 1 ... wait 2` (summing to 10) and then WAIT_ABS 9). An absolute wait that lies BEHIND the time the relative waits reached does not wait at all
// and sets the time back to its value (the frame counter of ACMD is the motion's, the relative waits only add up to about it), so a command after it still
// runs at that frame. scan_script stopped at the relative wait whenever the sum passed the window's end and never saw the commands after the absolute one.
// Returns true when the first wait after `pc` (looking past guards and game ops) is a WAIT_ABS whose time lies inside the window (<= hi).
static bool vstun_abs_follows(const Script *sc, u32 pc, f32 hi)
{
    static int off = -1;
    if (off < 0) off = getenv("SM_ULTFX_NOWAITBACK") ? 1 : 0;   // (calibration: the old walk)
    if (off) return false;
    for (u32 guard = 0; pc < sc->nwords && guard < 64; guard++) {
        u32 w0 = sc->words[pc], op = SM_SCRIPT_OP(w0), na = SM_SCRIPT_NARGS(w0);
        if (op == SOP_WAIT_ABS) return na >= 1 && pc + 1 < sc->nwords && fbits(sc->words[pc + 1]) <= hi;
        if (op != SOP_IF_EXEC && op != SOP_GAME) return false;
        pc += 1 + na;
    }
    return false;
}
