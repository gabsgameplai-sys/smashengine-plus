// melee_ucf.c — the Universal Controller Fix, as Slippi plays it (UCF 0.84, research/ui/controls_plan.md §4.2.1): a per-player
// sim option (SmInputOpts SM_INF_UCF, on by default; the trace harnesses pin it off, sm_inopts_pin_recorded).
//
// UCF is a set of Gecko codes over NTSC 1.02. Its rules come from its published source (AltimorTASDK/ucf, read as a
// specification: the repository has no licence, so nothing of it is copied) and from the vanilla / UCF 0.84 trace pairs of
// tests/melee/ucf/ (claims melee.input.ucf084-*). Each rule lives where the game's own check is; this file holds what they
// share. The hooks, by Slippi's injection address:
//   0x8006B460 Fighter_procInput     the pad buffer, 1.0 cardinals, the extended shield drop's band count (melee_ucf_pad)
//   0x800C9A44 ftCo_Turn_IASA        the dashback out of a tilt turn (melee_ucf_dashback)
//   0x800998A4 ftCo_80099894         the Axe / Sung shield drop: no spot dodge on a platform (melee_ucf_no_spotdodge)
//   0x8009A0B8 ftCo_8009A080         the extended shield drop band (melee_ucf_sdrop_extended)
//   0x800908F4 ftCo_DamageFall_IASA  the tumble wiggle's tilt intent (melee_ucf_wiggle)
//   0x8008E54C ftCo_Damage_OnEveryHitlag, 0x80093294 ftCo_80093240: SDI and shield SDI's first frame (melee_ucf_sdi)
//   0x800D65EC ftCo_SquatRv_CheckInput  the dash out of crouch from the rim (melee_ucf_squatrv_threshold)
// (0x802662D0, the on-screen "UCF" text, is presentation.)
//
// The pad buffer is the player's (UCF keeps one per port and skips CPU fighters, Nana among them): a partner reads its
// leader's, as the game's per-port data makes it. UCF's "tilt intent" test (by tauKhan) compares the raw stick of this
// frame with the one two polls before.
#include "melee_game.h"
#include "melee_specials.h"
#include "sm_inopts.h"
#include "sm_player.h"

#define IN(e) (&melee_ext(e)->in)
#define CIN(e) (&melee_cext(e)->in)

bool melee_ucf_on(const World *w, const Entity *e) { return sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_UCF, true); }

// The pad buffer the fighter's UCF rules read: its own, a partner's leader's.
static const MeleeInput *ucf_buffer(const World *w, const Entity *e)
{
    if (melee_follows(e)) {
        const Entity *lead = player_active_c(w, e->fighter.port);
        if (lead && lead != e && lead->kind == SM_KIND_FIGHTER) return CIN(lead);
    }
    return CIN(e);
}

// The squared move of the raw stick over the last two polls (x, y, or both).
static s32 raw_delta2(const MeleeInput *b, bool x, bool y)
{
    s32 dx = (s32)b->ucf_raw[0][0] - b->ucf_raw[2][0], dy = (s32)b->ucf_raw[0][1] - b->ucf_raw[2][1];
    return (x ? dx * dx : 0) + (y ? dy * dy : 0);
}

// ref: UCF util/melee/pad.h is_rim_coord: the coordinate back to its integer notch (a small bias makes Nana's coordinates
// round to the same one) is on the stick's rim: (|x| + 1)^2 + (|y| + 1)^2 > 80^2 in notches.
static s32 notch(f32 v) { return (s32)(sm_absf(v) * 80.0F - 0.0001F) + 1; }
static bool rim(f32 x, f32 y)
{
    s32 a = notch(x) + 1, b = notch(y) + 1;
    return a * a + b * b > 80 * 80;
}

// ref: UCF pad_buffer.cpp apply_cardinals: one axis at 80 or more raw with the other within 6 reads 1.0 on that axis
static void cardinal(s8 rx, s8 ry, f32 *out)
{
    if ((rx <= -80 || rx >= 80) && ry >= -6 && ry <= 6) out[0] = rx < 0 ? -1.0F : 1.0F, out[1] = 0.0F;
    else if ((ry <= -80 || ry >= 80) && rx >= -6 && rx <= 6) out[0] = 0.0F, out[1] = ry < 0 ? -1.0F : 1.0F;
}

// The extended shield drop's band (UCF pad_buffer.cpp check_sdrop_up): the stick at y -0.6125 or below (as Nana's coordinate
// gives it: -78/128) on the rim, which on its first frame must have come fast: under 2 frames since the y axis left the
// deadzone and more than 44 raw units over the last two polls.
static bool sdrop_band(const MeleeInput *in)
{
    if (in->lstick[0][1] > -78.0F / 128.0F || !rim(in->lstick[0][0], in->lstick[0][1])) return false;
    if (in->ucf_sdrop) return true;
    return in->timer_ly < 2 && raw_delta2(in, false, true) > 44 * 44;
}

// ref: UCF pad_buffer.cpp (Fighter_procInput + 0x750, after the stick timers): the player's raw stick into the buffer, the
// 1.0 cardinals (not in Zelda's grounded up special start: edge-cancel setups need its 0.9875), the band count.
void melee_ucf_pad(const World *w, Entity *e)
{
    if (melee_follows(e) || !melee_ucf_on(w, e)) return;
    MeleeInput *in = IN(e);
    const InputRaw *raw = &e->input.raw;
    in->ucf_raw[2][0] = in->ucf_raw[1][0], in->ucf_raw[2][1] = in->ucf_raw[1][1];
    in->ucf_raw[1][0] = in->ucf_raw[0][0], in->ucf_raw[1][1] = in->ucf_raw[0][1];
    in->ucf_raw[0][0] = (s8)raw->stick_x, in->ucf_raw[0][1] = (s8)raw->stick_y;
    if (!(melee_char(w, e)->base.kind == MELEE_FT_ZELDA && e->sm.id == 349)) {   // AS_Zelda_SpecialHiStart
        cardinal((s8)raw->stick_x, (s8)raw->stick_y, in->lstick[0]);
        cardinal((s8)raw->cstick_x, (s8)raw->cstick_y, in->cstick[0]);
    }
    if (sdrop_band(in)) { if (in->ucf_sdrop < 255) in->ucf_sdrop++; }
    else in->ucf_sdrop = 0;
}

// ref: UCF dashback.cpp (ftCo_Turn_IASA + 0x4C, after the turn's first facing flip): on a tilt turn's second frame, a stick
// past the dash threshold toward the new facing that left the deadzone under 2 frames ago and moved more than 75 raw units
// over the last two polls turns at once and may dash (the dashback). Not for a partner; the leader's partner is handed the
// matching input: the newest queued frame's facing and a full stick that way.
bool melee_ucf_dashback(World *w, Entity *e, s32 *has_turned, s32 *just_turned)
{
    if (melee_follows(e) || !melee_ucf_on(w, e)) return false;
    const MeleeInput *in = CIN(e);
    if (melee_cext(e)->anim_frame != 2.0F) return false;
    if (in->lstick[0][0] * (f32)e->posture.facing < CD(w, dash_smash_stick_threshold) || in->timer_lx >= 2) return false;
    if (raw_delta2(in, true, false) <= 75 * 75) return false;
    *has_turned = 1;
    *just_turned = 1;
    if (player_partner(w, e->fighter.port)) {
        PlayerBodies *pb = &w->players[e->fighter.port];
        FollowFrame *f = &pb->follow[pb->follow_head];
        f->facing = (f32)e->posture.facing;
        f->in.stick_x = e->posture.facing < 0 ? -128 : 127;
    }
    return true;
}

// ref: UCF tumble.cpp (ftCo_DamageFall_IASA + 0xCC): with the stick past the wiggle threshold, the timer test becomes: left
// the deadzone this frame, or the frame before with last frame's stick under the threshold and a tilt-intent move of more
// than 75 raw units.
bool melee_ucf_wiggle(const World *w, const Entity *e)
{
    const MeleeInput *in = CIN(e);
    if (in->timer_lx == 0) return true;
    return in->timer_lx == 1 && sm_absf(in->lstick[1][0]) < CD(w, x210) && raw_delta2(ucf_buffer(w, e), true, false) > 75 * 75;
}

// ref: UCF sdi.cpp / shield_sdi.cpp (ftCo_Damage_OnEveryHitlag + 0x5C, ftCo_80093240 + 0x54): when the vanilla timer test
// fails (the hit stamped the timers), an SDI still counts if the stick left the deadzone at most a frame ago (the timer no
// consumer stamps), last frame's stick was under the SDI magnitude and the raw stick moved more than 62 units over two
// polls. Shield SDI reads the x axis alone, and its "under the magnitude" is the signed x (as UCF 0.84 has it: a stick far
// to the left passes; trace ucf_shield_sdi takes a second shield SDI with it).
bool melee_ucf_sdi(const World *w, const Entity *e, bool shield)
{
    const MeleeInput *in = CIN(e);
    f32 m = CD(w, sdi_min_stick_mag);
    if (shield) {
        if (in->sticky_lx >= 2 || in->lstick[1][0] >= m) return false;
        return raw_delta2(ucf_buffer(w, e), true, false) > 62 * 62;
    }
    if (in->sticky_lx >= 2 && in->sticky_ly >= 2) return false;
    f32 lx = in->lstick[1][0], ly = in->lstick[1][1];
    if (lx * lx + ly * ly >= m * m) return false;
    return raw_delta2(ucf_buffer(w, e), true, true) > 62 * 62;
}

// ref: UCF shielddrop.S (ftCo_80099894 + 0x10, the spot dodge both shield checks start): the Axe / Sung shield drop. Not a
// spot dodge (the check fails, so the shield's later drop-through check runs) when the C-stick is not asking for one, the
// stick has been to the side long enough that rolling is off, is above y -0.8, on the rim and the floor is a platform.
// 0.84: platforms only; on solid ground the spot dodge stands.
bool melee_ucf_no_spotdodge(const World *w, const Entity *e)
{
    if (!melee_ucf_on(w, e)) return false;
    const MeleeInput *in = CIN(e);
    if (in->cstick[0][1] <= CD(w, x314)) return false;
    if ((s32)in->timer_lx < CD(w, x320)) return false;
    if (in->lstick[0][1] <= -0.8F) return false;
    if (!melee_on_platform(w, e)) return false;
    return rim(in->lstick[0][0], in->lstick[0][1]);
}

// ref: UCF shielddrop_extended.cpp (ftCo_8009A080 + 0x38, the shield drop's stick test): past the vanilla band, the stick
// held in UCF's band for 2 frames or more counts (the timer and platform tests stay).
bool melee_ucf_sdrop_extended(const World *w, const Entity *e)
{
    return melee_ucf_on(w, e) && ucf_buffer(w, e)->ucf_sdrop >= 2;
}

// ref: UCF dbooc.S (ftCo_SquatRv_CheckInput + 0x14): a stick that left the x deadzone this frame on the rim keeps the crouch
// down to y -0.59 (vanilla -x94, -0.625; 0.59 rather than 0.6 keeps Nana's coordinates the same), so the three rim notches
// (+-0.7875, -0.6), (+-0.7875, -0.6125) and (+-0.775, -0.6125) dash out of the crouch instead of standing up.
f32 melee_ucf_squatrv_threshold(const World *w, const Entity *e)
{
    const MeleeInput *in = CIN(e);
    if (melee_ucf_on(w, e) && in->timer_lx < 1 && rim(in->lstick[0][0], in->lstick[0][1])) return 0.59F;
    return CD(w, x94);
}
