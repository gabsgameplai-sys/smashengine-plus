// ult_vfx_demon_blaster.inc — Kazuya's Devil Blaster beam (PT1230b, the playtest's kazuya-fox note 1: "missing the laser beam that fires from his eyes").
// Included by ult_vfx.c after emit_wfx; presentation only.
//
// Claim ult.demon.blaster-fx: the weapon's own status code asks, on the record it is made (the game's fx sweep, demon.jsonl.log ticks 2288 / 3496 / 5265,
// port -1): DEMON_BLASTER_BEAM placed where it is made, turned (a, 0, 0); DEMON_BLASTER_SHOT at the same place, turned (a, -90, 0); DEMON_BLASTER_HEAD
// following its top joint. a is the shot's angle (0, 15 and -45 degrees in the sweep). When its life runs out (17 records later) the two followers
// are killed and DEMON_BLASTER_BEAM_END is placed where the beam started. The weapon's model draws nothing: these sets are the whole beam.
// Ours turns them about x by the flight's own angle (atan2 of its speed; the sign and the game's own angles are not compared: every shot of the
// scenarios flies level) and about y by the facing: 180 degrees facing right (the 2026-12-30 replay), -90 facing left (sp_demon_nhit 369 .. 387,
// the beam running left from his head as the game's), both found against frames, their cause in our placed-request frame not known; the beam
// stretches with the flight (ult_vfx_pbnd.inc). The end's place is where it was made, worked back from its place and speed (it flies straight).
// SM_ULTFX_NODBLFX=1: off; SM_ULTFX_DBLRYL: the left-facing turn.
static f32 dbl_turn(s8 facing) { return facing < 0 ? envf("SM_ULTFX_DBLRYL", -90.0F) : 180.0F; }

static bool derive_demon_blaster(const UvEmitter *em, const UvHist *r, const UvHist *pv, s32 i, bool now, bool was, bool same, u64 tick)
{
    const bool is_now = now && r->akind[i] == ULT_WK_DEMON_BLASTER, is_was = was && pv->akind[i] == ULT_WK_DEMON_BLASTER;
    if ((!is_now && !is_was) || getenv("SM_ULTFX_NODBLFX")) return false;
    static const u64 kBeam = 0x12b775055aull, kShot = 0x12ade023bdull, kHead = 0x12a1145d9aull, kEnd = 0x16e8a1acfaull, kTop = 0x031ed91fcaull;
    if (is_was && !same) {   // (its last record was the previous one)
        const f32 vx = pv->avx[i], vy = pv->avy[i];
        const f32 age = (f32)pv->astf[i];   // (its frame in FLY: it flies straight from where it was made)
        const f32 x0 = pv->apos[i][0] - vx * age, y0 = pv->apos[i][1] - vy * age;
        emit_fx(em, UC_DETACH, 0, kBeam, 0, 0, 0, 0, 0);
        emit_fx(em, UC_OFF_KIND, 0, kHead, 0, 0, 0, 0, 0);
        emit_fx(em, UC_OFF_KIND, 0, kShot, 0, 0, 0, 0, 0);
        s_force_rot[1] = dbl_turn(pv->afac[i]);
        emit_fx(em, UC_EFFECT, UF_WORLD, kEnd, 0, x0, y0, 0, 1.0F);
        s_force_rot[1] = 0.0F;
    }
    if (is_now && !same) {   // (made this record)
        const f32 vx = r->avx[i], vy = r->avy[i];
        const f32 a = (vx != 0.0F || vy != 0.0F) ? atan2f(vy, fabsf(vx)) * 57.29578F : 0.0F;
        s_force_rot[0] = -a, s_force_rot[1] = dbl_turn(r->afac[i]), s_force_rot[2] = 0.0F;
        emit_fx(em, UC_EFFECT, UF_WORLD, kBeam, 0, r->apos[i][0], r->apos[i][1], 0, 1.0F);
        s_force_rot[1] = dbl_turn(r->afac[i]) - 90.0F;   // (the shot's burst: the game's -90 about y on the beam's turn)
        emit_fx(em, UC_EFFECT, UF_WORLD, kShot, 0, r->apos[i][0], r->apos[i][1], 0, 1.0F);
        s_force_rot[0] = s_force_rot[1] = 0.0F;
        emit_fx(em, UC_EFFECT, UF_FOLLOW | UF_ART, kHead, kTop, 0, 0, 0, 1.0F);
    }
    return true;
}
