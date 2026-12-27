// ult_vfx_wfx.inc — the weapons' own status-code effect requests (PB-U-WFX). Included by ult_vfx.c after derive_art_birth.
//
// A weapon agent's lua asks EffectModule itself at its status edges (detach_all in a status's end, a vanish's smoke before it removes itself,
// a burst on entering EXPLODE ...): 259 calls in 113 weapon agents' lifted lua, none of them run for the hand-ported weapons (only Wario's
// bike runs its lua). This table carries the calls whose arguments are constants and whose moment is a status edge, per agent and status
// (names resolved to the agent's WEAPON_<AGENT>_STATUS_KIND_* values), on top of the hand-made kWeapons rows and the weapons' effect scripts.
// The edges are read off the history ring like kWeapons': entering a status (or made in it), leaving it (or the weapon's last record while in
// it), the last record alone. Presentation only (ARCHITECTURE §2.1 rule 3): nothing goes back to the sim.
// Claim ult.vfx.weapon-status-requests (the moments and arguments: the agents' lua, ref: lua2cpp_<fighter> <agent> <STATUS> end / main;
// the C++-side detach_all of the blasters, the Luigi fireball and PK Thunder: the game's fxlog, port -1, detach_all just before the
// removal's kill_all).

enum { WFX_ENTER, WFX_END, WFX_GONE, WFX_EACH };   // when: entering the status; leaving it or the last record in it; the last record in it (status NULL: in any);
                                                   // EACH: every record in it whose condition holds (a call in a main loop or exec; PB-U-WLUA)
enum { WFXO_DETACH_ALL, WFXO_DETACH, WFXO_KILL, WFXO_REQ, WFXO_FOLLOW };   // EffectModule::detach_all (n = its frames), detach_kind, kill_kind, req at the weapon's place
                                                                           // + (ox, oy), req_follow on the weapon's joint (the row's `joint`)
enum { WFXF_NOHIT = 1, WFXF_FLOOR = 2, WFXF_STEP = 4, WFXF_INK = 8 };   // INK (PB-E6-INK): the request takes the owner's ink (wfx_ink)
   // NOHIT: only when the weapon did not hit this record or the one before (the status code's own vanish, not a
                                                         // hit's removal); FLOOR: the req stands on the floor under the weapon (Ground.touch_pos(GT_DOWN): a bounce's or
                                                         // a splash's place); STEP: placed one step on from its last record (the record before's step again: a weapon the
                                                         // port removes within the tick of its touch is last seen a step short of it)

typedef struct UvWfxRow {
    const char *agent, *status;
    u8 when, op, flags;
    const char *eff;
    f32 ox, oy, size, n;
    const char *pre;   // the status constants' prefix when it is not WEAPON_<AGENT> (the Links' shared WN_LINK_*, Dark Pit's arrow on Pit's, Giga Bowser's breath on Bowser's)
} UvWfxRow;

static const UvWfxRow kWfxRows[] = {
    // detach_all in a status's end: the followers play out where they are instead of dying with the weapon
    { "brave_sleep", "START", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 8, NULL },
    { "captain_falconpunch", "SPECIAL_N", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "elight_exprosiveshot", "FLY", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "jack_fire", "FLY", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "kamui_ryusensya", "REGULAR", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "koopa_breath", "MOVE", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "koopag_breath", "MOVE", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WEAPON_KOOPA_BREATH" },
    { "link_bowarrow", "FLY", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WN_LINK_BOWARROW" },
    { "toonlink_bowarrow", "FLY", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WN_LINK_BOWARROW" },
    { "lucario_auraball", "CHARGE", WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (its end detaches only when the next status is NONE: the removal)
    { "lucario_auraball", "SHOOT", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "mewtwo_bindball", "SHOOT", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "samus_cshot", "SHOOT", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "samus_missile", "HOMING", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "samusd_cshot", "SHOOT", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WEAPON_SAMUS_CSHOT" },
    { "trail_fire", "FLY", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    // detach_all on entering the status that removes the weapon (main)
    { "link_swordbeam", "HIT", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "link_swordbeam", "HIT", WFX_ENTER, WFXO_REQ, 0, "link_swordbeam_hit", 0, 0, 0.7F, 0, NULL },   // (PB-E10-LINK: the status code asks the burst on entering HIT, the tick of the hit: sp_link_nrm_fsmash 482, the removal comes two records later)
    { "link_swordbeam", "VANISH", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "inkling_splashbomb", "EXPLODE", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "wiifit_sunbullet", "VANISH", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 1, NULL },
    // the boomerangs' HOP (the bounce off a hit): detach_all in main, then sys_erace_smoke at its place where its life runs out or it lands (exec, before the removal)
    { "link_boomerang", "HOP", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WN_LINK_BOOMERANG" },
    { "link_boomerang", "HOP", WFX_GONE, WFXO_REQ, 0, "sys_erace_smoke", 0, 0, 1.0F, 0, "WN_LINK_BOOMERANG" },
    { "toonlink_boomerang", "HOP", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WN_LINK_BOOMERANG" },
    { "toonlink_boomerang", "HOP", WFX_GONE, WFXO_REQ, 0, "sys_erace_smoke", 0, 0, 1.0F, 0, "WN_LINK_BOOMERANG" },
    { "younglink_boomerang", "HOP", WFX_ENTER, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, "WN_LINK_BOOMERANG" },
    { "younglink_boomerang", "HOP", WFX_GONE, WFXO_REQ, 0, "sys_erace_smoke", 0, 0, 1.0F, 0, "WN_LINK_BOOMERANG" },
    // a vanish's smoke where the status code removes the weapon itself (Effect.req(sys_erace_smoke, pos) then notify_event_msc_cmd(remove))
    { "mariod_drcapsule", "REGULAR", WFX_GONE, WFXO_REQ, WFXF_NOHIT, "sys_erace_smoke", 0, 0, 1.0F, 0, NULL },
    { "rockman_crashbomb", "STICK", WFX_GONE, WFXO_REQ, WFXF_NOHIT, "sys_erace_smoke", 0, 0, 1.0F, 0, NULL },
    { "duckhunt_can", "VANISHEND", WFX_ENTER, WFXO_REQ, 0, "sys_erace_smoke", 0, 0, 1.0F, 0, NULL },
    { "duckhunt_clay", "VANISHEND", WFX_ENTER, WFXO_REQ, 0, "sys_erace_smoke", 0, 0, 1.0F, 0, NULL },
    // bursts on entering a status (main)
    { "duckhunt_can", "EXPLODE", WFX_ENTER, WFXO_REQ, 0, "duckhunt_trick_bomb", 0, 0, 1.0F, 0, NULL },
    { "duckhunt_clay", "HIT", WFX_ENTER, WFXO_REQ, 0, "duckhunt_clay_break", 0, 0, 1.0F, 0, NULL },
    // a status's end: its follower detached or killed by name
    { "buddy_bullet", "FLY", WFX_END, WFXO_DETACH, 0, "buddy_missile_egg", 0, 0, 0, 5, NULL },
    { "buddy_bullet", "FLY", WFX_END, WFXO_DETACH, 0, "buddy_scope_egg", 0, 0, 0, 5, NULL },
    { "master_arrow1", "FLY!VANISH!STAY", WFX_END, WFXO_DETACH, 0, "master_bow_arrow1", 0, 0, 0, 5, NULL },
    { "master_arrow1", "STAY", WFX_END, WFXO_DETACH, 0, "master_bow_arrow1", 0, 0, 0, 5, NULL },
    { "master_arrow1", "VANISH", WFX_ENTER, WFXO_KILL, 0, "master_bow_arrow1", 0, 0, 0, 0, NULL },
    { "master_sword", "CONNECT", WFX_END, WFXO_DETACH, 0, "master_wire_wind2", 0, 0, 0, 5, NULL },
    { "pfushigisou_leafcutter", "MOVE!CLASH", WFX_END, WFXO_DETACH, 0, "pfushigisou_h_cutter", 0, 0, 0, 5, NULL },
    { "pfushigisou_leafcutter", "CLASH", WFX_END, WFXO_DETACH, 0, "pfushigisou_h_cutter", 0, 0, 0, 5, NULL },
    { "pfushigisou_seed", "MOVE!CLASH_GROUND!CLASH", WFX_END, WFXO_DETACH, 0, "pfushigisou_tanemg_tama", 0, 0, 0, 5, NULL },
    { "pfushigisou_seed", "CLASH", WFX_END, WFXO_DETACH, 0, "pfushigisou_tanemg_tama", 0, 0, 0, 5, NULL },
    { "pit_bowarrow", "FLY!STICK", WFX_END, WFXO_DETACH, 0, "pit_pa_fly_arrow", 0, 0, 0, 5, NULL },   // (the lua's effect is a constant: the log names it, sp_pit_arrow 351)
    { "pitb_bowarrow", "FLY!STICK", WFX_END, WFXO_DETACH, 0, "pitb_pa_fly_arrow", 0, 0, 0, 5, "WEAPON_PIT_BOWARROW" },
    { "szerosuit_paralyzer_bullet", "SHOOT", WFX_END, WFXO_DETACH, 0, "szero_bullet_s", 0, 0, 0, 5, NULL },
    { "szerosuit_paralyzer_bullet", "SHOOT", WFX_END, WFXO_DETACH, 0, "szero_bullet_l", 0, 0, 0, 5, NULL },
    { "inkling_squid", "SPECIAL_HI_JUMP", WFX_END, WFXO_DETACH, 0, "inkling_superjump_jet", 0, 0, 0, 5, NULL },
    { "inkling_squid", "SPECIAL_HI_ROT", WFX_END, WFXO_DETACH, 0, "inkling_superjump_splash", 0, 0, 0, 5, NULL },
    { "wiifit_sunbullet", "SHOOT", WFX_END, WFXO_DETACH, 0, "wiifit_taiyo_bullet", 0, 0, 0, 5, NULL },
    { "wiifit_sunbullet", "SHOOT", WFX_END, WFXO_KILL, 0, "wiifit_taiyo_lensflare", 0, 0, 0, 0, NULL },
    // Sora's Blizzaga and Thundaga: the bullet detached and killed, the end burst at its place (FLY / FALL end)
    { "trail_ice", "FLY", WFX_END, WFXO_DETACH, 0, "trail_ice_bullet", 0, 0, 0, -1, NULL },
    { "trail_ice", "FLY", WFX_END, WFXO_KILL, 0, "trail_ice_bullet", 0, 0, 0, 0, NULL },
    { "trail_ice", "FLY", WFX_END, WFXO_REQ, 0, "trail_ice_bullet_end", 0, 0, 1.0F, 0, NULL },
    { "trail_thunder", "FALL", WFX_END, WFXO_KILL, 0, "trail_thunder_bullet", 0, 0, 0, 0, NULL },
    { "trail_thunder", "FALL", WFX_END, WFXO_DETACH, 0, "trail_thunder_bullet_top", 0, 0, 0, 5, NULL },
    { "trail_thunder", "FALL", WFX_END, WFXO_REQ, 0, "trail_thunder_bullet_end", 0, 0, 1.0F, 0, NULL },   // (req_follow on top: the weapon is removed with it, placed here)
    // detach_all at the removal from the weapons' C++ (the fxlog, port -1: detach_all right before the removal's kill_all; no lua asks it)
    { "fox_blaster_bullet", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "falco_blaster_bullet", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "wolf_blaster_bullet", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "luigi_fireball", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "ness_pkthunder", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "ryu_hadoken", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "ken_hadoken", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_ken_hadohit: detach_all 5 at the removal, as Ryu's; PB-E5-RYU)
    { "jack_fire", "HIT", WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_jack_hook_hit 364: removed in HIT; FLY's end is the lua's, above)
    { "lucario_qigong", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_lucario_w43e_air 579, _palmhit 359)
    { "brave_deathball", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 8, NULL },   // (sp_brave_steel 500)
    { "brave_flash", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 8, NULL },   // (sp_brave_various 1462; its HIT1 / HIT2 exec's detach_all)
    { "gekkouga_shuriken", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_gekkouga_shuriken 345 / 439 / 658: its vanish loops' detach_all)
    { "gekkouga_water", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_gekkouga_hydro 346 / 377 / 637 ...)
    { "sheik_explosionbomb", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },   // (sp_sheik_air 637)
    // Simon's Holy Water: detach_all as the flask breaks (status 65 to 6) and at the removal (sp_simon_art 706 / 707, _water 467 / 468); the statuses are unnamed: "#N"
    { "simon_holywater", "#65", WFX_END, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
    { "simon_holywater", "#6", WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL },
};
#define WFX_NROWS (sizeof kWfxRows / sizeof *kWfxRows)

// PB-U-WLUA: the rows with a condition on the weapon's work or a joint (kept apart so the rows above stay as they were)
typedef struct UvWfxRowW {
    UvWfxRow r;
    // PB-U-WLUA: a condition on the weapon's work (the weapon work-value table, ult_wpn_work), read on the record the row fires on: "<WORK><op><number>" with op one of
    // == != <= >= < >, "<WORK>+" (it rose since the record before: an int raised, a flag set), "<WORK>" (nonzero) or "!<WORK>" (zero). WORK is LIFE
    // (WEAPON_INSTANCE_WORK_ID_INT_LIFE), TOUCH (Ground.is_touch), HIT (a hit, shield or clank this frame), STF (the status frame) or the agent's own work constant
    // WEAPON_<AGENT>_INSTANCE_WORK_ID_<WORK> (the prefix `pre` in place of WEAPON_<AGENT> when given). NULL: none.
    const char *cond;
    const char *joint;   // WFXO_FOLLOW: the weapon's joint
} UvWfxRowW;

static const UvWfxRowW kWfxRowsW[] = {
    // PB-U-WLUA: calls in main loops and exec under conditions on the weapon's work (the weapon work-value table, ult_wpn_work; claim ult.wpn.work-table)
    // Ridley's breath: FLY's loop asks ridley_bleath_bound at the floor's touch place on each bounce (BOUND_NUM raised; rotation -atan(normal): 0 on a flat floor);
    // VANISH's loop detaches every follower each frame until the removal (the first one is the one that counts)
    { { "ridley_breath", "FLY", WFX_EACH, WFXO_REQ, WFXF_FLOOR, "ridley_bleath_bound", 0, 0, 1.0F, 0, NULL }, "INT_BOUND_NUM+", NULL },
    { { "ridley_breath", "VANISH", WFX_EACH, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL }, NULL, NULL },
    // Palutena's Autoreticle bullet: SHOT's loops ask palutena_bullet_break where its life runs out and palutena_bullet_bound where it first meets the stage, then remove it
    // (a removal in the tick its life runs out leaves life 1 on its last record)
    { { "palutena_autoaimbullet", "SHOT", WFX_GONE, WFXO_REQ, 0, "palutena_bullet_break", 0, 0, 1.0F, 0, NULL }, "LIFE<=1", NULL },
    { { "palutena_autoaimbullet", "SHOT", WFX_EACH, WFXO_REQ, 0, "palutena_bullet_bound", 0, 0, 1.0F, 0, NULL }, "TOUCH+", NULL },
    // Wii Fit Trainer's sun: SHOOT's main asks wiifit_taiyo_shot on its top unless it is already touching the stage (MA_MSC_EFFECT_REQUEST_FOLLOW, size 1, beside its
    // effect script's 0.8 one; the end kills that handle); SHOOT's loop asks wiifit_taiyo_hit where it meets the stage and removes it (the sim's sun meets none)
    { { "wiifit_sunbullet", "SHOOT", WFX_ENTER, WFXO_FOLLOW, 0, "wiifit_taiyo_shot", 0, 0, 1.0F, 0, NULL }, "!FLAG_GROUND_TOUCH", "top" },
    { { "wiifit_sunbullet", "SHOOT", WFX_EACH, WFXO_REQ, 0, "wiifit_taiyo_hit", 0, 0, 1.0F, 0, NULL }, "TOUCH", NULL },
    // Inkling's ink bullet: every removal detaches its followers (FLY's life out, HIT's loop); HIT's loop asks inkling_splashooter_hit at its place after a hit
    // (FLAG_HIT), else inkling_splashooter_ripple at the stage's touch place (FLAG_HIT_WALL), both in the owner's ink (fn_368b0 = set_rgb_partial_last of its FLOAT_R .. B: WFXF_INK, PB-E6-INK). The touch removes
    // the port's bullet within its tick, so no record shows FLAG_HIT_WALL: a removal with life left (above 1 on its last record) and no hit is the touch's
    { { "inkling_inkbullet", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL }, NULL, NULL },
    { { "inkling_inkbullet", NULL, WFX_GONE, WFXO_REQ, WFXF_INK, "inkling_splashooter_hit", 0, 0, 1.0F, 0, NULL }, "FLAG_HIT", NULL },
    { { "inkling_inkbullet", NULL, WFX_GONE, WFXO_REQ, WFXF_FLOOR | WFXF_STEP | WFXF_INK, "inkling_splashooter_ripple", 0, 0, 1.0F, 0, NULL }, "!FLAG_HIT&LIFE>1", NULL },
    // the Splat Bomb: THROWN's loop asks inkling_splashbomb_sign on its rot joint when its life reaches param_splashbomb start_signal_frame
    { { "inkling_splashbomb", "THROWN", WFX_EACH, WFXO_FOLLOW, 0, "inkling_splashbomb_sign", 0, 0, 1.0F, 0, NULL }, "LIFE==30", "rot" },
    // ... and inkling_splashbomb_boundsmoke on the floor at its first bound (MA_MSC_CMD_EFFECT_FOOT_EFFECT on top, (0, -2, 0), while BOUND_NUM is still 0)
    { { "inkling_splashbomb", "THROWN", WFX_EACH, WFXO_REQ, WFXF_FLOOR, "inkling_splashbomb_boundsmoke", 0, 0, 1.0F, 0, NULL }, "INT_BOUND_NUM+&INT_BOUND_NUM==1", NULL },
    // Terry: where the life of Power Geyser's column runs out REGULAR's loop detaches its four followers and removes it; Power Wave's and the fire's exec detach every
    // follower at their life's end (a removal in that tick: life 1 on the last record; the wave's or the fire's removal in the air, from their HIT loop, is not kept)
    { { "dolly_burst", "REGULAR", WFX_GONE, WFXO_DETACH, 0, "dolly_volcano_ground", 0, 0, 0, -1, NULL }, "LIFE<=1", NULL },
    { { "dolly_burst", "REGULAR", WFX_GONE, WFXO_DETACH, 0, "dolly_volcano_base", 0, 0, 0, -1, NULL }, "LIFE<=1", NULL },
    { { "dolly_burst", "REGULAR", WFX_GONE, WFXO_DETACH, 0, "dolly_volcano", 0, 0, 0, -1, NULL }, "LIFE<=1", NULL },
    { { "dolly_burst", "REGULAR", WFX_GONE, WFXO_DETACH, 0, "dolly_volcano_flash", 0, 0, 0, -1, NULL }, "LIFE<=1", NULL },
    { { "dolly_wave", "NORMAL", WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL }, "LIFE<=1", NULL },
    { { "dolly_fire", NULL, WFX_GONE, WFXO_DETACH_ALL, 0, NULL, 0, 0, 0, 5, NULL }, "LIFE<=1", NULL },
    // PB-W-U-LUCAS: Lucas's PK Freeze and Ness's PK Flash (the same agent code): the ball follows its top while it grows (made in MOVE: the C++ start, its handle in
    // INT_EFFECT_HANDLE); MOVE's end kills that handle and asks the released ball (_bullet_ed) on its top; BANG's init asks the burst at its place (the effect script adds
    // the _bomb_max one only with FLAG_MAX). The game's fxlog of the sweep, lucas nb 2278 / 2297 / 2301, ness nb 2274 / 2288 / 2301; ref: lua2cpp_lucas pk_freeze MOVE end,
    // BANG init; claim ult.lucas.freeze-fx
    { { "lucas_pkfreeze", "MOVE", WFX_ENTER, WFXO_FOLLOW, 0, "lucas_pkfr_bullet", 0, 0, 1.0F, 0, "WEAPON_LUCAS_PK_FREEZE" }, NULL, "top" },
    { { "lucas_pkfreeze", "MOVE", WFX_END, WFXO_KILL, 0, "lucas_pkfr_bullet", 0, 0, 0, 0, "WEAPON_LUCAS_PK_FREEZE" }, NULL, NULL },
    { { "lucas_pkfreeze", "MOVE", WFX_END, WFXO_FOLLOW, 0, "lucas_pkfr_bullet_ed", 0, 0, 1.0F, 0, "WEAPON_LUCAS_PK_FREEZE" }, NULL, "top" },
    { { "lucas_pkfreeze", "BANG", WFX_ENTER, WFXO_REQ, 0, "lucas_pkfr_bomb", 0, 0, 1.0F, 0, "WEAPON_LUCAS_PK_FREEZE" }, NULL, NULL },
    { { "ness_pkflash", "MOVE", WFX_ENTER, WFXO_FOLLOW, 0, "ness_pkfl_bullet", 0, 0, 1.0F, 0, "WEAPON_NESS_PK_FLASH" }, NULL, "top" },
    { { "ness_pkflash", "MOVE", WFX_END, WFXO_KILL, 0, "ness_pkfl_bullet", 0, 0, 0, 0, "WEAPON_NESS_PK_FLASH" }, NULL, NULL },
    { { "ness_pkflash", "MOVE", WFX_END, WFXO_FOLLOW, 0, "ness_pkfl_bullet_ed", 0, 0, 1.0F, 0, "WEAPON_NESS_PK_FLASH" }, NULL, "top" },
    { { "ness_pkflash", "BANG", WFX_ENTER, WFXO_REQ, 0, "ness_pkfl_bomb", 0, 0, 1.0F, 0, "WEAPON_NESS_PK_FLASH" }, NULL, NULL },
};
#define WFX_NALL (WFX_NROWS + sizeof kWfxRowsW / sizeof *kWfxRowsW)

// Row k of both tables (kWfxRows, then kWfxRowsW), its condition and joint (NULL for the first table's)
static const UvWfxRow *wfx_row(u32 k) { return k < WFX_NROWS ? &kWfxRows[k] : &kWfxRowsW[k - WFX_NROWS].r; }
static const char *wfx_row_cond(u32 k) { return k < WFX_NROWS ? NULL : kWfxRowsW[k - WFX_NROWS].cond; }
static const char *wfx_row_joint(u32 k) { return k < WFX_NROWS ? NULL : kWfxRowsW[k - WFX_NROWS].joint; }

u32 ult_lua_cval(const char *name, bool *ok);


// A status name of the row's agent as its value (the agent's WEAPON_<AGENT>_STATUS_KIND_<NAME>, or the row's prefix), -2 when the constant is unknown
static s32 wfx_cval(const UvWfxRow *row, const char *name, size_t len)
{
    char nm[128];
    s32 n = row->pre ? snprintf(nm, sizeof nm, "%s_STATUS_KIND_%.*s", row->pre, (int)len, name)
                     : snprintf(nm, sizeof nm, "WEAPON_%s_STATUS_KIND_%.*s", row->agent, (int)len, name);
    for (s32 i = 0; i < n && i < (s32)sizeof nm; i++)
        if (nm[i] >= 'a' && nm[i] <= 'z') nm[i] = (char)(nm[i] - 32);
    bool ok = false;
    const u32 v = ult_lua_cval(nm, &ok);
    if (!ok && getenv("SM_ULTFX_WFXDBG")) fprintf(stderr, "wfx: %s unresolved\n", nm);
    return ok ? (s32)v : -2;
}

// The row's status ([0]; -1 any, -2 unresolved) and the next statuses its end skips ([1], [2]: "FLY!VANISH!STAY", the lua's `if STATUS_KIND != ...` around the call;
// -3 none); cached
#define WFX_NEXC 2
static const s32 *wfx_status(u32 k)
{
    static s32 cache[WFX_NALL][1 + WFX_NEXC];
    static bool done[WFX_NALL];
    s32 *c = cache[k];
    if (done[k]) return c;
    done[k] = true;
    c[0] = -1, c[1] = c[2] = -3;
    const char *s = wfx_row(k)->status;
    for (u32 j = 0; s && j < 1 + WFX_NEXC; j++) {
        const size_t len = strcspn(s, "!");
        c[j] = s[0] == '#' ? (s32)strtol(s + 1, NULL, 10) : wfx_cval(wfx_row(k), s, len);   // ("#N": a status the constants do not name, by its value)
        if (j > 0 && c[j] == -2) c[0] = -2;   // (an exception that can not be read: the row is off rather than wrong)
        s = s[len] ? s + len + 1 : NULL;
    }
    return c;
}

// --- the rows' work conditions (PB-U-WLUA) ---------------------------------------------------------------------------------------------
// A row's condition parsed once: up to two terms (joined by '&'), each a work id, a compare and a number; ok false when a term names a work constant that is not
// known (the row is then off)
enum { WCO_NONE, WCO_NZ, WCO_Z, WCO_RISE, WCO_EQ, WCO_NE, WCO_LE, WCO_GE, WCO_LT, WCO_GT };
#define WFX_NTERM 2
typedef struct { u32 id; u8 op; bool fl; f32 rhs; } WfxTerm;
typedef struct { WfxTerm t[WFX_NTERM]; u32 n; bool ok; } WfxCond;

// One term "<WORK><op><number>" of row `row` (len characters at s); false when its work constant is unknown
static bool wfx_term(const UvWfxRow *row, const char *s, size_t len, WfxTerm *t)
{
    bool neg = len && *s == '!';
    if (neg) s++, len--;
    size_t n = strcspn(s, "=!<>+&");
    if (n > len) n = len;
    char nm[128];
    nm[0] = 0;
    t->fl = false, t->rhs = 0.0F;
    if (n == 4 && !strncmp(s, "LIFE", 4)) snprintf(nm, sizeof nm, "WEAPON_INSTANCE_WORK_ID_INT_LIFE");
    else if (n == 5 && !strncmp(s, "TOUCH", 5)) t->id = ULT_AWK_TOUCH;
    else if (n == 3 && !strncmp(s, "HIT", 3)) t->id = ULT_AWK_HIT;
    else if (n == 3 && !strncmp(s, "STF", 3)) t->id = ULT_AWK_STATUS_FRAME;
    else {
        s32 m = row->pre ? snprintf(nm, sizeof nm, "%s_INSTANCE_WORK_ID_%.*s", row->pre, (int)n, s)
                         : snprintf(nm, sizeof nm, "WEAPON_%s_INSTANCE_WORK_ID_%.*s", row->agent, (int)n, s);
        for (s32 i = 0; i < m && i < (s32)sizeof nm; i++)
            if (nm[i] >= 'a' && nm[i] <= 'z') nm[i] = (char)(nm[i] - 32);
    }
    if (nm[0]) {
        bool ok = false;
        t->id = ult_lua_cval(nm, &ok);
        if (!ok) {
            if (getenv("SM_ULTFX_WFXDBG")) fprintf(stderr, "wfx: %s unresolved\n", nm);
            return false;
        }
        t->fl = strstr(nm, "_FLOAT_") != NULL;
    }
    const char *o = s + n;
    if (o >= s + len) t->op = neg ? WCO_Z : WCO_NZ;
    else if (*o == '+') t->op = WCO_RISE;
    else {
        static const struct { const char *t; u8 op; } ops[] = { { "==", WCO_EQ }, { "!=", WCO_NE }, { "<=", WCO_LE }, { ">=", WCO_GE }, { "<", WCO_LT }, { ">", WCO_GT } };
        t->op = WCO_NONE;
        for (u32 j = 0; j < sizeof ops / sizeof *ops; j++) {
            size_t l = strlen(ops[j].t);
            if (strncmp(o, ops[j].t, l)) continue;
            t->op = ops[j].op;
            t->rhs = strtof(o + l, NULL);
            break;
        }
    }
    return true;
}

static const WfxCond *wfx_cond(u32 k)
{
    static WfxCond cache[WFX_NALL];
    static bool done[WFX_NALL];
    WfxCond *c = &cache[k];
    if (done[k]) return c;
    const UvWfxRow *row = wfx_row(k);
    c->n = 0, c->ok = true;
    for (const char *s = wfx_row_cond(k); s && *s && c->n < WFX_NTERM;) {
        const size_t len = strcspn(s, "&");
        if (!wfx_term(row, s, len, &c->t[c->n])) { c->ok = false; return c; }   // (the constants load with the game data: asked again until they are there)
        c->n++;
        s = s[len] ? s + len + 1 : NULL;
    }
    done[k] = true;
    return c;
}

// The work ids the rows of a weapon kind's agent name (up to 4; the history keeps their values per record: UvHist.awv), cached per kind
#define WFX_KCACHE 64
static const u32 *wfx_kind_ids(s32 kind, u32 *n)
{
    static struct { s32 kind; u32 n; u32 id[4]; bool ok; } cache[WFX_KCACHE];
    static u32 ncache;
    for (u32 j = 0; j < ncache; j++)
        if (cache[j].kind == kind) {
            if (cache[j].ok) { *n = cache[j].n; return cache[j].id; }
            break;
        }
    const char *agent = ult_article_kind_agent(kind);
    u32 ids[4], m = 0;
    bool ok = true;
    for (u32 k = 0; agent && k < WFX_NALL; k++) {
        if (!wfx_row_cond(k) || strcmp(wfx_row(k)->agent, agent)) continue;
        const WfxCond *c = wfx_cond(k);
        if (!c->ok) { ok = false; continue; }
        for (u32 q = 0; q < c->n; q++) {
            u32 j = 0;
            while (j < m && ids[j] != c->t[q].id) j++;
            if (j == m && m < 4) ids[m++] = c->t[q].id;
        }
    }
    u32 slot = 0;
    while (slot < ncache && cache[slot].kind != kind) slot++;
    if (slot == ncache) {
        if (ncache >= WFX_KCACHE) { *n = 0; return NULL; }
        ncache++;
    }
    cache[slot].kind = kind, cache[slot].n = m, cache[slot].ok = ok;
    memcpy(cache[slot].id, ids, sizeof ids);
    *n = m;
    return cache[slot].id;
}

static void wfx_record(UvHist *r, const World *w, s32 i, const Entity *e)
{
    memset(r->awv[i], 0, sizeof r->awv[i]);
    if (!e) return;
    u32 n = 0;
    const u32 *ids = wfx_kind_ids(e->art.kind, &n);
    for (u32 j = 0; j < n; j++)
        if (!ult_wpn_work(w, e, ids[j], &r->awv[i][j])) r->awv[i][j] = 0;
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SM_ULTFX_WFXWORK") != NULL;
    if (dbg && n) {   // (the values the rows read, per record: "wfx: tick slot agent status id=value ...")
        fprintf(stderr, "wfx: %llu %d %s %d", (unsigned long long)r->tick, (int)i, ult_article_kind_agent(e->art.kind), (int)ult_cart(e)->status);
        for (u32 j = 0; j < n; j++) fprintf(stderr, " %08x=%d", ids[j], (int)r->awv[i][j]);
        fprintf(stderr, "\n");
    }
}

// Row k's condition on record h of weapon slot i (hp: the record before of the same weapon, NULL none: its values read 0)
static bool wfx_cond_holds(u32 k, const UvHist *h, const UvHist *hp, s32 i)
{
    const WfxCond *c = wfx_cond(k);
    if (!c->ok) return false;
    u32 n = 0;
    const u32 *ids = c->n ? wfx_kind_ids(h->akind[i], &n) : NULL;
    for (u32 q = 0; q < c->n; q++) {
        const WfxTerm *t = &c->t[q];
        u32 j = 0;
        while (j < n && ids[j] != t->id) j++;
        if (j == n) return false;
        f32 v, pv = 0.0F;
        if (t->fl) {
            memcpy(&v, &h->awv[i][j], 4);
            if (hp) memcpy(&pv, &hp->awv[i][j], 4);
        } else {
            v = (f32)(s32)h->awv[i][j];
            if (hp) pv = (f32)(s32)hp->awv[i][j];
        }
        bool ok;
        switch (t->op) {
        case WCO_NZ: ok = v != 0.0F; break;
        case WCO_Z: ok = v == 0.0F; break;
        case WCO_RISE: ok = v > pv; break;
        case WCO_EQ: ok = v == t->rhs; break;
        case WCO_NE: ok = v != t->rhs; break;
        case WCO_LE: ok = v <= t->rhs; break;
        case WCO_GE: ok = v >= t->rhs; break;
        case WCO_LT: ok = v < t->rhs; break;
        case WCO_GT: ok = v > t->rhs; break;
        default: ok = false; break;
        }
        if (!ok) return false;
    }
    return true;
}

// A row's request on weapon entity i: the place is the record's (r: the weapon's last / current record)
static void wfx_do(const UvEmitter *em, const World *w, u32 k, const UvHist *r, const UvHist *rp, s32 i)
{
    const UvWfxRow *row = wfx_row(k);
    const u64 eff = row->eff ? ult_hash40(row->eff) : 0;
    switch (row->op) {
    case WFXO_DETACH_ALL: emit_fx(em, UC_DETACH, 0, 0, 0, row->n, 0, 0, 0); break;   // (a[5]: the frames, read back by spawn_script's detach_all)
    case WFXO_DETACH: emit_fx(em, UC_DETACH, 0, eff, 0, row->n, 0, 0, 0); break;   // (a[5]: detach_kind's frames, as detach_all's)
    case WFXO_KILL: emit_fx(em, UC_OFF_KIND, 0, eff, 0, 0, 0, 0, 0); break;
    case WFXO_REQ: {
        const f32 fx = r->afac[i] < 0 ? -1.0F : 1.0F;
        f32 x = r->apos[i][0], y = r->apos[i][1], fd = 0.0F;
        if ((row->flags & WFXF_STEP) && rp) x += r->apos[i][0] - rp->apos[i][0], y += r->apos[i][1] - rp->apos[i][1];
        if ((row->flags & WFXF_FLOOR) && env_floor_below(w, (Vec2){ x, y > r->apos[i][1] ? y : r->apos[i][1] }, &fd) >= 0) y = (y > r->apos[i][1] ? y : r->apos[i][1]) + fd;   // (fd: the floor's height less the point's)
        emit_fx(em, UC_EFFECT, UF_WORLD, eff, 0, x + row->ox * fx, y + row->oy, 0.0F, row->size);
        break;
    }
    case WFXO_FOLLOW: emit_fx(em, UC_EFFECT, UF_FOLLOW | UF_ART, eff, wfx_row_joint(k) ? ult_hash40(wfx_row_joint(k)) : UB_TOP, row->ox, row->oy, 0.0F, row->size); break;
    }
}

// WFXF_INK (PB-E6-INK, claim ult.vfx.work-colour): the request just made takes its owner's ink (a LAST colour command on the weapon's entity, as the script
// form's). The owner is the fighter of the agent's module nearest the weapon's last place (the weapon itself may be gone already).
static const UltVfx *s_wfx_u;   // (derive_art_status's: the ink table)
static void wfx_ink(const UvEmitter *em, const World *w, const UvHist *h, s32 i, const char *agent)
{
    const UltVfx *u = s_wfx_u;
    const char *us = agent ? strchr(agent, '_') : NULL;
    if (!u || !us || !u->ink_n) return;
    char module[32];
    snprintf(module, sizeof module, "%.*s", (int)(us - agent), agent);
    s32 best = -1;
    f32 bd = 1e9F;
    for (s32 j = 0; j < w->nentities && j < SM_MAX_ENTITIES; j++) {
        const Entity *f = &w->entities[j];
        if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_ULTIMATE) continue;
        const UltChar *c = ult_char(w, f);
        if (!c || c->base.kind < 0 || c->base.kind >= ULT_NKINDS || strcmp(kUltKindNames[c->base.kind], module)) continue;
        const f32 d = fabsf(f->posture.pos.x - h->apos[i][0]) + fabsf(f->posture.pos.y - h->apos[i][1]);
        if (d < bd) bd = d, best = j;
    }
    if (best < 0) return;
    const s32 port = w->entities[best].fighter.port;
    const f32 *ink = u->ink[(u32)(port >= 0 && port < UV_PORTS ? u->costume[port] : 0) % u->ink_n];
    SimEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.tick = (u32)em->tick;
    ev.entity = em->ent;
    ev.seq = UVFX_SEQ0 + em->seq[em->ent]++;
    ev.game = SM_GAME_ULTIMATE;
    ev.kind = UVFX_EV_EFFECT;
    ev.nargs = 13;
    ev.args[0] = UC_SET_COLOR | (u32)UF_LIN << 8;
    for (u32 k = 0; k < 3; k++) ev.args[1 + k] = bitsf(ink[k]);
    ev.args[12] = (u32)em->pk;
    em->emit(em->ctx, &ev);
}

// The weapon in slot i hit something on record h or the one before (its hit flags), or a fighter near its place took damage on h or on nx, the record after h when
// the weapon is already gone there (the damage shows a record after the hit that removed it: Dr. Mario's capsule, sp_mariod_neutral 378 / 379), as derive_art's end does
static bool wfx_dmg(const World *w, const UvHist *a, const UvHist *b, const UvHist *h, s32 i)
{
    for (s32 j = 0; a && b && j < w->nentities && j < SM_MAX_ENTITIES; j++) {
        if (a->status[j] == -2 || b->status[j] == -2) continue;
        const f32 dx = h->apos[i][0] - w->entities[j].posture.pos.x;
        if ((b->pct[j] > a->pct[j] + 0.001F || b->lag[j] > a->lag[j]) && dx < 20.0F && dx > -20.0F) return true;
    }
    return false;
}
static bool wfx_hit(const World *w, const UvHist *h, const UvHist *hp, const UvHist *nx, s32 i)
{
    if (h->ahit[i] || (hp && hp->akind[i] == h->akind[i] && hp->aborn[i] == h->aborn[i] && hp->ahit[i])) return true;
    return wfx_dmg(w, hp, h, h, i) || wfx_dmg(w, h, nx, h, i);
}

// The rows of the agent of the weapon seen on record `h` (slot i) for one edge: enter (made in or changed to a status), last (its last record: the ended flag on h,
// or gone after h without one), left (h is the record before a change to `next`, the weapon still there), each (every record of the weapon: the EACH rows)
enum { WFXE_ENTER, WFXE_LAST, WFXE_LEFT, WFXE_EACH };
static void wfx_edge(const UvEmitter *em, const World *w, const UvHist *h, const UvHist *hp, const UvHist *nx, s32 i, u32 edge, s32 next)
{
    const char *agent = ult_article_kind_agent(h->akind[i]);
    if (!agent) return;
    const UvHist *hs = hp && hp->akind[i] == h->akind[i] && hp->aborn[i] == h->aborn[i] ? hp : NULL;   // (the record before, of this weapon: a condition's "rose")
    for (u32 k = 0; k < WFX_NALL; k++) {
        const UvWfxRow *row = wfx_row(k);
        if (strcmp(row->agent, agent)) continue;
        const s32 *st = wfx_status(k);
        if (st[0] == -2) continue;
        const bool in = st[0] < 0 || h->astatus[i] == st[0];
        bool fire;
        if (edge == WFXE_ENTER) fire = row->when == WFX_ENTER && in;
        else if (edge == WFXE_LAST) fire = (row->when == WFX_END || row->when == WFX_GONE) && in;   // (removed: the next status is NONE, which no exception names)
        else if (edge == WFXE_EACH) fire = row->when == WFX_EACH && in;
        else fire = row->when == WFX_END && in && next != st[1] && next != st[2];
        if (!fire || ((row->flags & WFXF_NOHIT) && wfx_hit(w, h, hp, nx, i)) || !wfx_cond_holds(k, h, hs, i)) continue;
        wfx_do(em, w, k, h, hs, i);
        if (row->flags & WFXF_INK) wfx_ink(em, w, h, i, agent);
    }
}

static void derive_art_status(UltVfx *u, UvEmit emit, void *ectx, const World *w, u64 tick, u32 *seq, const UvHist *r, const UvHist *pv)
{
    if (!pv) return;
    s_wfx_u = u;
    static bool checked;
    if (!checked && getenv("SM_ULTFX_WFXDBG")) {   // (every row's status resolved once: the unresolved ones are printed)
        checked = true;
        for (u32 k = 0; k < WFX_NALL; k++) fprintf(stderr, "wfx: %s %s -> %d\n", wfx_row(k)->agent, wfx_row(k)->status ? wfx_row(k)->status : "*", (int)wfx_status(k)[0]);
    }
    const UvHist *ppv = tick > 1 ? &u->hist[(tick - 2) % UV_HIST] : NULL;
    if (ppv && (!ppv->set || ppv->tick != tick - 2)) ppv = NULL;
    for (s32 i = 0; i < SM_MAX_ENTITIES; i++) {
        const bool was = pv->akind[i] >= 0 && !pv->aend[i];
        const bool now = r->akind[i] >= 0;
        const bool same = now && was && r->akind[i] == pv->akind[i];   // (not its birth tick: Lucario's ball is re-dated by its shot, still the same weapon; a removal shows its ended record first)
        if (now && !same && pv->akind[i] == r->akind[i] && pv->aborn[i] == r->aborn[i]) continue;   // (the record after its ended one: done)
        UvEmitter em = { emit, ectx, tick, i, seq, -1 };
        const Entity *own = now && i < w->nentities ? world_entity((World *)w, w->entities[i].art.spawner) : NULL;
        const UltChar *oc = own && own->kind == SM_KIND_FIGHTER && own->game == SM_GAME_ULTIMATE ? ult_char(w, own) : NULL;
        if (oc && oc->base.kind >= 0 && oc->base.kind < ULT_NKINDS) em.pk = pkg_find(u, kUltKindNames[oc->base.kind]);
        if (was && !same) wfx_edge(&em, w, pv, ppv, r, i, WFXE_LAST, -1);   // (gone without an ended record: placed by its last one)
        if (!now) continue;
        if (same && r->astatus[i] != pv->astatus[i]) wfx_edge(&em, w, pv, ppv, r, i, WFXE_LEFT, r->astatus[i]);
        if (!same || r->astatus[i] != pv->astatus[i]) wfx_edge(&em, w, r, pv, NULL, i, WFXE_ENTER, -1);
        wfx_edge(&em, w, r, same ? pv : NULL, NULL, i, WFXE_EACH, -1);
        if (r->aend[i]) wfx_edge(&em, w, r, pv, NULL, i, WFXE_LAST, -1);
    }
}
