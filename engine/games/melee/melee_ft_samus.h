// melee_ft_samus.h — what Samus's two files share (melee_ft_samus.c: her specials; melee_ft_samus_grapple.c: her
// Grapple Beam, the grab and the air tether).
#pragma once
#include "melee_specials.h"

// Fighter.u.ss (ref: ftSamus/types.h ftSamus_FighterVars) in sm.inst: the item references are entity handles + 1 (0 none)
typedef struct SamusVars {
    s32 x222C;   // the Charge Shot in her hand
    s32 x2230;   // the stored charge (0..x18)
    u32 x2238;   // missiles fired: a homing missile two behind the newest blows up
    s32 x223C;   // the Grapple Beam item
    u8 used_tether;   // Fighter.used_tether: the air catch is spent until she lands
} SamusVars;
_Static_assert(sizeof(SamusVars) <= sizeof(((Entity *)0)->sm.inst), "SamusVars");
static inline SamusVars *melee_ss_vars(Entity *e) { return (SamusVars *)e->sm.inst; }

extern const MeleeItemDef kMeleeSamusGBeam;
// The beam's links for the renderer: matrices and which model each wears (0..2 the links by index, 3 the tip), returns the count
s32 melee_gbeam_view(const World *w, const Entity *it, MeleeMtx *out, s32 *type, f32 *frame, s32 max);

// --- the Grapple Beam (melee_ft_samus_grapple.c) ---
// ref: fn_800D9558 / fn_800D9930 (ftCo_Catch_Anim / ftCo_CatchDash_Anim for Samus, ftCo_0D95.c): the beam's frames. True if she left
// the state.
bool melee_ss_catch_anim(World *w, Entity *e);
// ref: ftCo_CatchPull.c:fn_800D9CE8 (her branch): the beam starts pulling in what it caught; the victim follows the tip (the joint
// returned: 0x8B, MeleeSpecials.virtual_joint)
s32 melee_ss_catch_pull(World *w, Entity *e);
// ref: ftCo_CatchPull_Anim: the pull is over (no beam, or it is in)
bool melee_ss_pull_done(World *w, Entity *e);
// The air catch (ftCo_AirCatch.c): the gate every air state's interrupts run, and the two states' frames
bool melee_ss_gate_aircatch(World *w, Entity *e);
void melee_ss_aircatch_anim(World *w, Entity *e);
void melee_ss_aircatch_phys(World *w, Entity *e);
void melee_ss_aircatch_coll(World *w, Entity *e);
void melee_ss_aircatchhit_phys(World *w, Entity *e);
void melee_ss_aircatchhit_coll(World *w, Entity *e);
void melee_ss_ground_motion(World *w, Entity *e);
// ref: ftCo_CaptureWait.c:fn_800DB6C8: a victim entering its wait puts her beam in the pull state again (it_802BAA94)
void melee_ss_pull_again(World *w, Entity *e);
// ref: it_802BAC3C: she lets go of the beam (a pummel, a throw)
void melee_ss_grapple_drop(World *w, Entity *e);
// A joint number past her skeleton: 0x8B is the beam's tip (fp->parts[0x8B]); false if she has no beam
bool melee_ss_virtual_joint(const World *w, const Entity *e, s32 joint, Vec3 *pos);
// ref: fp->accessory2_cb / accessory3_cb (it_802BAC80, it_802BACC4): the beam's per-frame work
void melee_ss_accessory(World *w, Entity *e, bool in_hitlag);
