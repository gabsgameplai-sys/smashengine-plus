// melee_entry.c — Melee's match-start entrance (sm_start.h, GameModule.entry): a fighter waits unseen, then grows
// out of a trophy stand that rises under it (EntryStart) and sinks back (EntryEnd), then stands (Wait) or falls,
// all during the countdown's "Ready" (ref: melee src/melee/ft/ft_0C31.c; claim melee.entry.flow).
//   Entry       (322) ftCo_800C61B0: invisible, out of play (x2219_b1), its Y scale at ftCommonData.x6C4 (0.01),
//               for Player_GetUnk4C frames: the scene gives each entering player 5 more than the last, in slot
//               order (gm/gmvs.c:fn_8016D8AC);
//   EntryStart  (323) ftCo_800C6408: x6BC (30) frames; the stand (PlCo's pData[16], the fighter's accessory,
//               trophy_scale × its scale) grows to its height 1.497345 × that scale and lifts the fighter with
//               it, the fighter's Y scale growing back to 1; sound 0x8B, effect 0x43E, colour animation 0x75;
//   EntryEnd    (324) ftCo_800C6B6C: x6C0 (30) frames; the stand sinks back, then ftCommon_8007D92C (Wait or Fall).
// The second fighter of a player (Nana: is_sub_fighter) has no stand of its own and rides its leader's height.
// Presentation reads the scale (melee_entry_scale_y), the visibility (melee_entry_hidden) and the stand
// (melee_entry_stand, drawn by melee_vfx.c); the effect and colour animation go out as cosmetic events. Not modelled:
// the entrance's own ECB and the hurtboxes the root's Y scale squashes (out of play; divergence
// melee.entry.out-of-play) and the post-entry invincibility of Player flag bit 4 (not set in VS: the decomp's
// gm_SetupPlayerDefaults leaves it clear). Traced: tests/melee/entry_battle.txt.
#include "melee_game.h"
#include "melee_specials.h"
#include "melee_effect.h"
#include "melee_sound.h"

#define X(e) melee_ext(e)

// mv.co.entry (Fighter.mv at 0x2340): x0 the timer, x4 the height it started at (mv.co.common.x4.x), x20 the
// stand's full height, x24 the stand's scale, x28 its height now
enum { MV_TIMER = 0x0, MV_Y0 = 0x4, MV_FULL = 0x20, MV_STAND = 0x24, MV_HEIGHT = 0x28 };
enum { SM_ENTRYSTART = 238 };   // ftCo_SM_EntryStart (kinds/ftCommon/forward.h)
#define STAND_HEIGHT 1.497345F  // the stand model's height at scale 1 (ftCo_800C6408)

static bool sub_fighter(const World *w, const Entity *e) { return !player_is_active(w, e) && e->fighter.role == SM_BODY_PARTNER; }

static const Entity *leader(const World *w, const Entity *e) { return player_active_c(w, e->fighter.port); }

// Player_GetUnk4C: 5 more frames per entering player before it, in slot order (fn_8016D8AC)
static s32 entry_delay(const World *w, const Entity *e)
{
    if (w->entry_together) return 5;   // (a mixed match brings every fighter in at once: the first slot's wait for all)
    s32 n = 1;
    for (s32 p = 0; p < e->fighter.port && p < SM_MAX_PORTS; p++)
        if (w->players[p].n) n++;
    return 5 * n;
}

static void entrystart_enter(World *w, Entity *e);
static void entryend_enter(World *w, Entity *e);

void melee_entry_begin(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->boss) return;   // the boss makes its own entrance (ftMh_MS_343_801510B0: the Entry state from its spawn)
    melee_stop_velocities(e);
    MV_I(e, MV_TIMER) = entry_delay(w, e);
    MV_F(e, MV_Y0) = e->posture.pos.y;
    melee_change_motion(w, e, MS_ENTRY, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(e)->h.dead = 1;   // x2219_b1 (invisible, x221E_b1/b2, x221F_b1: presentation)
}

// ftCo_Entry_Anim
static void entry_anim(World *w, Entity *e)
{
    if (MV_I(e, MV_TIMER) == 0) entrystart_enter(w, e);
    --MV_I(e, MV_TIMER);
}

static void entrystart_enter(World *w, Entity *e)
{
    MV_I(e, MV_TIMER) = CD(w, x6BC);
    melee_change_motion(w, e, MS_ENTRYSTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    X(e)->h.dead = 1;
    if (!sub_fighter(w, e)) {
        f32 s = ATTR(w, e, trophy_scale);   // x34_scale.y (1) × trophy_scale
        MV_F(e, MV_STAND) = s;
        MV_F(e, MV_FULL) = MV_F(e, MV_HEIGHT) = STAND_HEIGHT * s;
    }
    // efAsync_Spawn(gobj, &fp->x60C, 3, 0x43E, its root JObj, &mv.co.entry.x8): the light column (model effect 0x24) on
    // the root's position, scaled by the root's scale at the entry; then the sound and colour animation 0x75 (the glow)
    melee_gfx_joint(w, e, 0x43E, MEK_ATTACH_PARAM, 0, v3(0.0F, 0.0F, 0.0F), e->pose.bone[0].s.x, 0.0F, 0);
    melee_sfx_play(w, e, 0x8B, 0x7F, 0x40);   // lbAudioAx_80024304(0x8B)
    melee_gfx_colanim(w, e, 0x75, 0);         // ftCo_800BFFD0(fp, 0x75, 0)
}

// ftCo_EntryStart_Anim
static void entrystart_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_TIMER) == 0) entryend_enter(w, e);
}

// ftCo_EntryStart_Phys: the stand (and the fighter on it) up over the frames
static void entrystart_phys(World *w, Entity *e)
{
    s32 n = CD(w, x6BC);
    f32 t = (f32)(n - MV_I(e, MV_TIMER)) / (f32)n;
    if (sub_fighter(w, e)) {
        const Entity *l = leader(w, e);
        if (l) e->posture.pos.y = l->posture.pos.y;
        return;
    }
    MV_F(e, MV_HEIGHT) = MV_F(e, MV_FULL) * t;
    e->posture.pos.y = MV_F(e, MV_Y0) + MV_F(e, MV_HEIGHT);
}

static void entryend_enter(World *w, Entity *e)
{
    MV_I(e, MV_TIMER) = CD(w, x6C0);
    if (!sub_fighter(w, e)) {
        e->posture.pos.y = MV_F(e, MV_Y0) + MV_F(e, MV_FULL);
    } else {
        const Entity *l = leader(w, e);
        if (l) e->posture.pos.y = l->posture.pos.y;
    }
    melee_change_motion(w, e, MS_ENTRYEND, 0x3000u, 0.0F, 1.0F, 0.0F);
    X(e)->h.dead = 1;
}

// ftCo_EntryEnd_Anim: then ftCommon_8007D92C (Wait on the ground, else Fall), from the height the last frame's Phys left
// (the stand's 1/30th: the trace's fall starts 0.04 above the spawn point)
static void entryend_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_TIMER) != 0) return;
    X(e)->h.dead = 0;
    melee_states_spawn(w, e);
}

// ftCo_EntryEnd_Phys: the stand down again (its timer over x6BC, as the game has it)
static void entryend_phys(World *w, Entity *e)
{
    if (sub_fighter(w, e)) {
        const Entity *l = leader(w, e);
        if (l) e->posture.pos.y = l->posture.pos.y;
        return;
    }
    f32 t = (f32)MV_I(e, MV_TIMER) / (f32)CD(w, x6BC);
    MV_F(e, MV_HEIGHT) = MV_F(e, MV_FULL) * t;
    e->posture.pos.y = MV_F(e, MV_Y0) + MV_F(e, MV_HEIGHT);
}

bool melee_entry_hidden(const Entity *e)
{
    // the entrance, or Fighter.invisible (Farore's Wind, Vanish)
    return e->game == SM_GAME_MELEE && (e->sm.id == MS_ENTRY || melee_cext(e)->invisible);
}

f32 melee_entry_scale_y(const World *w, const Entity *e)
{
    if (e->game != SM_GAME_MELEE || e->sm.id != MS_ENTRYSTART) return 1.0F;
    s32 n = CD(w, x6BC);
    f32 t = (f32)(n - MV_I((Entity *)e, MV_TIMER)) / (f32)n, s0 = CD(w, x6C4);
    return t * (1.0F - s0) + s0;   // x14.y = t × (x8.y - x6C4) + x6C4
}

// The trophy stand (Fighter.x20A0_accessory, PlCo pData[16]) as the game sets it each frame: scale (s, s × t, s) with s
// the entry's trophy_scale × the fighter's scale and t the rise (EntryStart_Phys) or the sinking (EntryEnd_Phys); turned
// a quarter about Y toward the facing; at the fighter's position less its x40 offset along the facing (fn_800C69F4,
// the accessory callback that follows the fighter up). The second fighter has none. False outside the entrance.
bool melee_entry_stand(const World *w, const Entity *e, Vec3 *pos, Vec3 *scale, f32 *rot_y)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE || (e->sm.id != MS_ENTRYSTART && e->sm.id != MS_ENTRYEND) ||
        sub_fighter(w, e))
        return false;
    Entity *m = (Entity *)e;
    f32 s = MV_F(m, MV_STAND), t;
    if (e->sm.id == MS_ENTRYSTART) {
        s32 n = CD(w, x6BC);
        t = (f32)(n - MV_I(m, MV_TIMER)) / (f32)n;
    } else {
        t = (f32)MV_I(m, MV_TIMER) / (f32)CD(w, x6BC);
    }
    *scale = v3(s, s * t, s);
    *rot_y = 1.5707963267948966F * (f32)e->posture.facing;
    *pos = v3(e->posture.pos.x - (f32)e->posture.facing * melee_spawn_x40(w, e), e->posture.pos.y, e->posture.pos.z);
    return true;
}

// The table's entries (ref: ftmotionstates.c 322-324): no collision of their own here (the position is set
// above; the game's own collision keeps the ECB's bottom at the stand's height: mv.co.entry.x2C)
#define S(id, name, sm, upd, phys) { { name, id, -1, upd, NULL, phys, NULL }, sm, MOVE_DEFAULT }
static const MeleeStateDef kEntry = S(MS_ENTRY, "Entry", -1, entry_anim, NULL);
static const MeleeStateDef kEntryStart = S(MS_ENTRYSTART, "EntryStart", SM_ENTRYSTART, entrystart_anim, entrystart_phys);
static const MeleeStateDef kEntryEnd = S(MS_ENTRYEND, "EntryEnd", -1, entryend_anim, entryend_phys);
#undef S

const MeleeStateDef *melee_entry_state_def(s32 msid)
{
    switch (msid) {
    case MS_ENTRY: return &kEntry;
    case MS_ENTRYSTART: return &kEntryStart;
    case MS_ENTRYEND: return &kEntryEnd;
    default: return NULL;
    }
}
