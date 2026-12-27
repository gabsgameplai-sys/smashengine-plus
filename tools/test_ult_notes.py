#!/usr/bin/env python3
"""test_ult_notes.py ULTIMATESIM: the Ultimate playtest fixes of PB-NOTES (2026-11-21) that live in the presentation, checked on the sim's own
sound and effect logs (ultimatesim --sfx-out / --fx-out) for recorded scenarios: a sound or effect that must start (or stop, or not start)
in a tick window. Each row names the claim it guards.

Needs the user's extracted game data (ULTX, the arc cache) and the traces (SM_TRACES, default <repo>/build-sim/ultimate); exits 77 (skipped)
without them."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (scenario, log, op, name (upper-cased match on the sound / effect name), first tick, last tick, claim)
#   log "se": --sfx-out rows (op "play" / "stop"); "fx": --fx-out rows (op "start" / "kill" ...); op "none": no such row in the window; "once": exactly one play
CHECKS = [
    # Zero Suit Samus's Paralyzer (PB-U-BUG-LOOK): the charged shot (373) follows SZERO_BULLET_L, the tap (581) SZERO_BULLET_S, never the long L laser
    ("sp_szerosuit_para_hit", "fx", "start", "SZERO_BULLET_L", 373, 373, "ult.vfx.para-bullet"),
    ("sp_szerosuit_para_hit", "fx", "start", "SZERO_BULLET_S", 581, 581, "ult.vfx.para-bullet"),
    ("sp_szerosuit_para_hit", "fx", "none", "SZERO_BULLET_L", 560, 600, "ult.vfx.para-bullet"),
    # Mario's F.L.U.D.D. full charge (fn_5a80: call_script_single of sound_ / effect_speciallwchargemax, 80 frames after the charge starts at 400)
    ("sp_mario_down", "se", "play", "SE_MARIO_SPECIAL_L04", 480, 480, "ult.acmd.call-script-single-categories"),
    ("sp_mario_down", "fx", "start", "MARIO_PUMP_MAX", 480, 480, "ult.acmd.call-script-single-categories"),
    # Link's bomb: the fuse hiss (a loop) starts in the hand, the explosion at 532, the removal two records later stops the bomb's loops (op "stop_loops": a stop
    # row with USTOP_LOOPS (4) for the weapon's entity, named by the entity's first sound)
    ("sp_link_bomb_up", "se", "play", "SE_LINK_SPECIAL_L02", 366, 366, "ult.audio.weapon-loop-end"),
    ("sp_link_bomb_up", "se", "play", "SE_LINK_SPECIAL_L03", 532, 532, "ult.audio.weapon-loop-end"),
    ("sp_link_bomb_up", "se", "stop_loops", "SE_LINK_SPECIAL_L02", 532, 536, "ult.audio.weapon-loop-end"),
    # the buried Fox of Donkey Kong's Headbutt: the soil as the bury starts, killed as it jumps out; the struggle's smoke and its sound (the game's log + 1: our ticks)
    ("sp_donkey_side", "fx", "start", "SYS_MERIKOMI", 346, 346, "ult.vfx.bury"),
    ("sp_donkey_side", "fx", "kill_kind", "", 484, 484, "ult.vfx.bury"),
    ("sp_donkey_side", "fx", "start", "SYS_MERIKOMI_SMOKE", 388, 388, "ult.vfx.bury"),
    ("sp_donkey_side", "fx", "start", "SYS_MERIKOMI_SMOKE", 430, 430, "ult.vfx.bury"),
    ("sp_donkey_side", "fx", "start", "SYS_MERIKOMI_SMOKE2", 428, 428, "ult.vfx.bury"),
    ("sp_donkey_side", "fx", "none", "SYS_MERIKOMI_SMOKE", 389, 399, "ult.vfx.bury"),
    ("sp_donkey_side", "se", "play", "SE_COMMON_PITIN_MOVE_00", 388, 388, "ult.vfx.bury"),
    ("sp_donkey_side", "se", "play", "SE_COMMON_PITIN_MOVE_00", 478, 478, "ult.vfx.bury"),
    # Mario's up special: the coin on every hit (drawn as its model, size 1.0: ult_vfx_pbnd.inc), the coin sound, the last hit's h02 (the game's log + 1)
    ("sp_mario_up", "fx", "start", "SYS_S_JUMP", 383, 383, "ult.vfx.coin"),
    ("sp_mario_up", "fx", "start", "SYS_S_JUMP", 430, 430, "ult.vfx.coin"),
    ("sp_mario_up", "se", "hit", "SE_COMMON_COIN", 383, 383, "ult.vfx.coin"),
    ("sp_mario_up", "se", "hit", "SE_MARIO_SPECIAL_H02", 430, 430, "ult.vfx.coin"),
    ("sp_mario_up", "se", "none", "SE_COMMON_PUNCH_HIT_M", 380, 432, "ult.vfx.coin"),
    # PB-U-PRESENT: one blowaway for the whole Super Jump Punch (the first hit's _m), none for the later hits on the tumbling victim (PB-W-UFX-HITSND: once the flight has gone damage_fly_se_dist, 394, not on the stop's last frame 391: the fx sweep's mario/ub plays it 2 frames past the stop, claim ult.audio.blowaway-dist)
    ("sp_mario_up", "se", "play", "SE_COMMON_BLOWAWAY_M", 394, 394, "ult.audio.blowaway-dist"),
    ("sp_mario_up", "se", "none", "SE_COMMON_BLOWAWAY_L", 380, 450, "ult.audio.blowaway-once"),
    ("sp_mario_up", "se", "none", "SE_COMMON_BLOWAWAY_S", 380, 450, "ult.audio.blowaway-once"),
    # PB-U-PRESENT: Sheik's Needle Storm charge script loops on its own through the hold motion's wraps (the game's request log: 360, 371, 382; not 364 / 375)
    ("sp_sheik_air", "fx", "start", "SHEIK_SHIKOMIBARI", 371, 371, "ult.vfx.loop-script-clock"),
    ("sp_sheik_air", "fx", "none", "SHEIK_SHIKOMIBARI", 361, 370, "ult.vfx.loop-script-clock"),
    # Link's bomb: each floor touch's effects and sound, the summon once (not again at the throw), the explosion put in the world (it outlives the bomb)
    ("sp_link_bomb_up", "fx", "start", "LINK_BOMB_BOUND", 474, 474, "ult.link.bomb-bound"),
    ("sp_link_bomb_up", "fx", "start", "SYS_BOUND_SMOKE", 519, 519, "ult.link.bomb-bound"),
    ("sp_link_bomb_up", "se", "play", "SE_LINK_SPECIAL_L04", 474, 474, "ult.link.bomb-bound"),
    ("sp_link_bomb_up", "se", "play", "SE_LINK_SPECIAL_L04", 519, 519, "ult.link.bomb-bound"),
    ("sp_link_bomb_up", "fx", "none", "LINK_BOMB_SUMMON", 380, 400, "ult.link.bomb-bound"),
    ("sp_link_bomb_up", "fx", "start", "LINK_BOMB", 532, 532, "ult.link.bomb-blast-fx"),
    # PB-E-SHZ (2026-11-21; the game's request log of eden1 + 1): a weapon's own effect script (Din's Fire's effect_move), the air-first branch of
    # EFFECT_BRANCH_SITUATION (the grounded Phantom's SYS_ATK_SMOKE), the Burst Grenade's status-frame rows, a status-code request kept with --sfx-out,
    # and Sheik's Vanish hiding the model (the hide / show rows of --fx-out)
    ("sp_zelda_art", "fx", "start", "ZELDA_DIN_BULLET", 493, 493, "ult.vfx.weapon-scripts"),
    ("sp_zelda_art", "fx", "start", "ZELDA_DIN_BOMB", 524, 524, "ult.vfx.weapon-scripts"),
    ("sp_zelda_art", "fx", "start", "SYS_ATK_SMOKE", 741, 741, "ult.vfx.branch-situation-order"),
    ("sp_sheik_art", "fx", "start", "SHEIK_SAKURETU_BOMB_SPARK", 526, 526, "ult.sheik.grenade-fx"),
    ("sp_sheik_art", "fx", "start", "SHEIK_SAKURETU_LINE_T", 482, 482, "ult.sheik.grenade-fx"),
    ("sp_sheik_vanish_dir", "fx", "hide", "", 376, 376, "ult.model.visibility-whole"),
    ("sp_sheik_vanish_dir", "fx", "show", "", 396, 396, "ult.model.visibility-whole"),
    # PB-E2-CL (the game's request log + 1): EFFECT_FOLLOW_WORK names Cloud's sword flare by a work (Cross Slash's first swing); the Blade Beam made in the air
    # follows wave2 with no smoke, a ground beam that runs off the ledge turns to wave2, and its end lets the wave play out (detach)
    ("sp_cloud_hit", "fx", "start", "CLOUD_SWORD_FLARE", 332, 332, "ult.vfx.work-effect-kind"),
    ("sp_cloud_air", "fx", "start", "CLOUD_HAKOGEKI_WAVE2", 344, 344, "ult.cloud.wave-air-fx"),
    ("sp_cloud_air", "fx", "none", "CLOUD_HAKOGEKI_SMOKE", 340, 380, "ult.cloud.wave-air-fx"),
    ("sp_cloud_limit_hit", "fx", "start", "CLOUD_HAKOGEKI_WAVE2", 634, 634, "ult.cloud.wave-air-fx"),
    ("sp_cloud_ground", "fx", "detach", "", 386, 386, "ult.cloud.wave-air-fx"),
    # PB-E2-LU (Lucario): the hand aura from the first record, its large kind at 100 % (the game's log + 1: our ticks)
    ("sp_lucario_moves_fx", "fx", "start", "LUCARIO_HADOU", 0, 0, "ult.lucario.aura-effect"),
    ("sp_lucario_aura100", "fx", "start", "LUCARIO_HADOU_L_L", 1, 1, "ult.lucario.aura-effect"),
    # the Aura Sphere: its body at its birth, its unlisted charge_max motion's script, the hands' flash at SPECIAL_N_MAX, the stored charge's common effect kind
    ("sp_lucario_aurasphere", "fx", "start", "LUCARIO_HADOUDAN", 321, 321, "ult.vfx.weapon-birth-fx"),
    ("sp_lucario_aurasphere", "fx", "start", "LUCARIO_HADOUDAN_MAX_SIGN", 419, 419, "ult.vfx.weapon-unlisted-motion"),
    ("sp_lucario_aurasphere", "fx", "start", "LUCARIO_HADOUDAN_MAX_L", 419, 419, "ult.lucario.max-hand-flash"),
    ("sp_lucario_ground", "fx", "req_common", "", 481, 481, "ult.vfx.req-common"),
    # the aura-picked sounds and the shot's voice by the charge (sound-script work values), no replay on an inherited motion change
    ("sp_lucario_aurasphere", "se", "play", "SE_LUCARIO_SPECIAL_N01_S", 331, 331, "ult.lucario.se-aura"),
    ("sp_lucario_aurasphere", "se", "none", "SE_LUCARIO_SPECIAL_N01_L", 300, 480, "ult.lucario.se-aura"),
    ("sp_lucario_aurasphere", "se", "play", "VC_LUCARIO_013", 479, 479, "ult.audio.sound-work-values"),
    ("sp_lucario_uphit", "se", "none", "SE_LUCARIO_SPECIAL_H01", 340, 350, "ult.audio.inherit-catchup"),
    # PB-E2-GR (Greninja; the game's request log + 1 unless noted): the sword trails of raw effect!(MA_MSC_CMD_EFFECT_AFTER_IMAGE3_ON) calls (forward / up smash,
    # forward air); the status code's set_pos / set_rot of the Hydro Pump arrow; the shadow the side special's native asks for; the hand-ported weapons'
    # own status-code requests (the shuriken's ball as it is made, the full charge's burst, the water's splash: game 346, ours 346)
    ("sp_gekkouga_moves_fx", "fx", "trail_on", "AFTER_IMAGE", 601, 601, "ult.vfx.raw-effect-cmd"),
    ("sp_gekkouga_moves_fx", "fx", "trail_on", "AFTER_IMAGE", 677, 677, "ult.vfx.raw-effect-cmd"),
    ("sp_gekkouga_moves_fx", "fx", "trail_on", "AFTER_IMAGE", 971, 971, "ult.vfx.raw-effect-cmd"),
    # PB-U-FLASH: a held smash's tint (req_common smash_hold) sets its FLASH through the hold, none once remove_common has ended it (released on a
    # tick the flash loop sets one: the FLASH came after the remove and the tint stood); Shulk's air Back Slash trail (bool true) ends with its status
    ("hits_smash_hold_f", "fx", "flash", "FLASH", 397, 420, "ult.vfx.req-common"),
    ("hits_smash_hold_f", "fx", "none", "FLASH#0X0AF2735DBB", 423, 560, "ult.vfx.req-common"),
    ("hits_smash_hold_d", "fx", "none", "FLASH#0X0AF2735DBB", 423, 560, "ult.vfx.req-common"),
    ("sp_shulk_air", "fx", "trail_on", "AFTER_IMAGE", 347, 347, "ult.vfx.trail-status-end"),
    ("sp_shulk_air", "fx", "trail_status_end", "AFTER_IMAGE", 349, 349, "ult.vfx.trail-status-end"),
    ("sp_gekkouga_hydro", "fx", "set_rot", "SYS_DIRECTION2", 327, 327, "ult.lua.fx-handle-ops"),
    ("sp_gekkouga_hydro", "fx", "set_pos", "SYS_DIRECTION2", 328, 328, "ult.lua.fx-handle-ops"),
    # PB-U-FXNAT (2026-11-28, claim ult.lua.fx-last-ops): the natives that adjust the last request, end one by name and start the screen's post lines. The Smash's victim
    # (hits_smash_100) asks the damage_fly line (0x0a6d37292a, size 2.4) at the launch (405) and removes it at 439, ends sys_vector twice (remove_time, then kill_kind), and
    # marks the flyroll smoke's first request synced (419); Cloud's script offsets his sword flare 0.2 toward the camera (554), his limit gauge has no render offset (992)
    ("hits_smash_100", "fx", "post_line", "0X0A6D37292A", 405, 405, "ult.lua.fx-last-ops", 2.4),
    ("hits_smash_100", "fx", "remove_post_line", "0X0A6D37292A", 439, 439, "ult.lua.fx-last-ops"),
    ("hits_smash_100", "fx", "count", "0X0AFF1AC5B6", 405, 405, "ult.lua.fx-last-ops", 2),
    ("hits_smash_100", "fx", "sync_init", "SYS_FLYROLL_SMOKE", 419, 419, "ult.lua.fx-last-ops"),
    ("sp_cloud_air", "fx", "zoff", "CLOUD_SWORD_FLARE", 554, 554, "ult.lua.fx-last-ops", 0.2),
    ("sp_cloud_air", "fx", "no_render_offset", "CLOUD_LIMITGAUGE", 992, 992, "ult.lua.fx-last-ops"),
    ("sp_gekkouga_shadow", "fx", "start", "GEKKOUGA_KAGEUCHI_SHADOW", 327, 327, "ult.gekkouga.shadow-effect"),
    ("sp_gekkouga_shadow", "fx", "set_pos", "GEKKOUGA_KAGEUCHI_SHADOW", 340, 340, "ult.gekkouga.shadow-effect"),
    ("sp_gekkouga_shadow", "fx", "start", "GEKKOUGA_KAGEUCHI_SHADOWFLASH", 357, 357, "ult.gekkouga.shadow-effect"),
    ("sp_gekkouga_shuriken", "fx", "start", "GEKKOUGA_MIZUSYURIKEN_S", 336, 336, "ult.vfx.hand-weapon-requests"),
    ("sp_gekkouga_shuriken", "fx", "start", "GEKKOUGA_WATER_IMPACT2", 645, 645, "ult.vfx.hand-weapon-requests"),
    ("sp_gekkouga_hydro", "fx", "start", "GEKKOUGA_PUMP_HIT2", 346, 346, "ult.vfx.hand-weapon-requests"),
    # PB-X-HITFX (2026-11-21): the hit sets' frame from the game's rule (op "rot": the --fx-out row's rotation in degrees within 2 of the game's logged one, pb_e2_cl/eden/s1 + 1:
    # Cloud's Cross Slash on his sword joint, both the cut and its shock), the request size from the game's tables (op "size", within 0.01), Cloud's Blade Beam with no
    # ef_common hit set (only its own CLOUD_HAKOGEKI_HIT), the run's FOOT_EFFECT once per lap at the game's ticks
    ("sp_cloud_hit", "fx", "rot", "SYS_HIT_CUT", 334, 334, "ult.vfx.hit-dir", (-68.34, -54.75, 86.52)),
    ("sp_cloud_hit", "fx", "rot", "SYS_HIT_CUT_SHOCK", 334, 334, "ult.vfx.hit-dir", (-68.34, -54.75, 86.52)),
    ("sp_cloud_hit", "fx", "rot", "SYS_HIT_CUT", 346, 346, "ult.vfx.hit-dir", (118.36, -41.71, -97.74)),
    ("sp_cloud_hit", "fx", "size", "SYS_HIT_CUT", 390, 390, "ult.vfx.hit-size-table", 0.7531),
    ("sp_zelda_nrm_dair_bair", "fx", "rot", "SYS_HIT_NORMAL_SHOCK", 602, 602, "ult.vfx.hit-dir", (0.0, 90.0, 0.0)),
    ("sp_cloud_air", "fx", "none", "SYS_HIT_CUT", 370, 400, "ult.vfx.weapon-no-hit-set"),
    ("sp_cloud_air", "fx", "start", "CLOUD_HAKOGEKI_HIT", 380, 381, "ult.vfx.weapon-no-hit-set"),
    ("sp_sheik_nrm_nair", "fx", "start", "SYS_RUN_SMOKE", 391, 391, "ult.vfx.sync-loop-frame"),
    ("sp_sheik_nrm_nair", "fx", "start", "SYS_RUN_SMOKE", 405, 405, "ult.vfx.sync-loop-frame"),
    ("sp_sheik_nrm_nair", "fx", "none", "SYS_RUN_SMOKE", 390, 390, "ult.vfx.sync-loop-frame"),
    ("sp_zelda_nrm_dair_bair", "fx", "start", "SYS_RUN_SMOKE", 404, 404, "ult.vfx.sync-loop-frame"),
    # PB-E3-SW (Sephiroth, 2026-11-22; the game's request log of pb_e3_sw/sess1 + 1): Shadow Flare's flame that hurt Fox ends in its motion "hit" (effect_hit: the
    # beam's hit effect), Gigaflare's floor smoke from the weapon's status code, Scintilla's shield shows no guard glow, a disable_hitlag box asks no hit set
    # (Sephiroth's pummel; Ken's down throw), one set per pummel (Zelda's magic, no extra normal spark), the sting_flash attr takes the sting set
    ("sp_edge_scin_hit", "fx", "start", "EDGE_SHADOWFLARE_BEAM_HIT", 344, 344, "ult.edge.flare1-hit-motion"),
    ("sp_edge_flare_charge", "fx", "start", "EDGE_FIRE3_SMOKE", 760, 760, "ult.edge.fire3-smoke"),
    ("sp_edge_ctr_d", "fx", "none", "SYS_SHIELD_DAMAGE", 345, 360, "ult.vfx.special-shield-sets"),
    ("sp_edge_ctr_d", "fx", "start", "SYS_GUARD_MARK", 351, 351, "ult.vfx.special-shield-sets"),
    ("sp_edge_grab", "fx", "none", "SYS_HIT_PURPLE_S", 425, 500, "ult.vfx.no-hitlag-no-set"),
    ("sp_edge_grab", "fx", "none", "SYS_HIT_NORMAL_S", 425, 500, "ult.vfx.pummel-one-set"),
    ("sp_ken_nrm_grab_d", "fx", "none", "SYS_HIT_NORMAL_S", 540, 560, "ult.vfx.no-hitlag-no-set"),
    ("sp_ken_nrm_grab_d", "fx", "none", "SYS_HIT_NORMAL", 540, 560, "ult.vfx.no-hitlag-no-set"),
    ("sp_zelda_nrm_grab_f", "fx", "none", "SYS_HIT_NORMAL_S", 490, 494, "ult.vfx.pummel-one-set"),
    ("sp_zelda_nrm_grab_f", "fx", "start", "SYS_HIT_MAGIC_S", 492, 493, "ult.vfx.pummel-one-set"),
    ("sp_edge_octa_hit", "fx", "start", "SYS_HIT_STING", 366, 366, "ult.vfx.attr-variant-sets"),
    # PB-E3-SI (2026-11-22): a motion-follow article's effect scripts (Simon's whip, which the sim does not make: its agent's effect script of the owner's motion
    # kind), the whip's own hit sound, the hand-ported Holy Water's effect.lc and box sounds, the axe's erase smoke at its end (the game's log + 1)
    ("sp_simon_moves_fx", "fx", "start", "SIMON_WHIP_FLASH_TOP", 431, 431, "ult.vfx.follow-article-scripts"),
    ("sp_simon_moves_fx", "fx", "start", "SIMON_WHIP_TOP_TRACE", 509, 509, "ult.vfx.follow-article-scripts"),
    ("sp_simon_moves_fx", "fx", "start", "SIMON_WHIP_ROLLING", 1023, 1023, "ult.vfx.follow-article-scripts"),
    ("sp_simon_moves_fx", "fx", "none", "SIMON_WHIP_LIGHT", 576, 640, "ult.vfx.follow-article-scripts"),   # (the down tilt: the whip hidden, no script)
    ("sp_richter_moves_fx", "fx", "start", "RICHTER_WHIP_FLASH_TOP", 431, 431, "ult.vfx.follow-article-scripts"),
    ("sp_simon_moves_fx", "se", "hit", "SE_SIMON_WHIP_HIT", 674, 674, "ult.audio.whip-hit-se"),
    ("sp_simon_water", "fx", "start", "SIMON_BOTTLE_FIRE", 413, 413, "ult.simon.holywater-fx"),
    ("sp_simon_water", "se", "hit", "SE_COMMON_FIRE_S", 413, 413, "ult.simon.holywater-fx"),
    ("sp_simon_art", "fx", "start", "SYS_ERACE_SMOKE", 438, 438, "ult.simon.axe-erase-fx"),
    # PB-U-WFX (2026-11-22): the weapons' own status-code requests (ult_vfx_wfx.inc; the game's fxlog, port -1, + 1): detach_all at a status end or the removal
    # (op "detach_all": a --fx-out row with no name), a follower detached by name, a status end's burst at the weapon's place, no vanish smoke after a hit
    ("sp_ryu_hadohit", "fx", "detach_all", "", 351, 351, "ult.vfx.weapon-status-requests"),        # fireball: the Hadoken's removal (C++)
    ("sp_fox_blaster", "fx", "detach_all", "", 359, 359, "ult.vfx.weapon-status-requests"),        # beam: the blaster bolt's removal (C++)
    ("sp_samus_cshot", "fx", "detach_all", "", 408, 408, "ult.vfx.weapon-status-requests"),        # beam: the charge shot's SHOOT end
    ("sp_link_arrow", "fx", "detach_all", "", 357, 357, "ult.vfx.weapon-status-requests"),         # arrow: FLY end
    ("sp_pit_arrow", "fx", "detach", "", 352, 352, "ult.vfx.weapon-status-requests"),              # arrow: FLY end's detach_kind pit_pa_fly_arrow
    ("sp_inkling_splashbomb", "fx", "detach_all", "", 419, 419, "ult.vfx.weapon-status-requests"), # bomb: EXPLODE main
    ("sp_trail_airmagic", "fx", "start", "TRAIL_THUNDER_BULLET_END", 553, 553, "ult.vfx.weapon-status-requests"),
    ("sp_trail_airmagic", "fx", "start", "TRAIL_ICE_BULLET_END", 774, 774, "ult.vfx.weapon-status-requests"),
    ("sp_mariod_neutral", "fx", "none", "SYS_ERACE_SMOKE", 370, 450, "ult.vfx.weapon-status-requests"),   # both capsules hit: no vanish smoke
    # PB-U-WFX: the hit sets' random place offset (claim ult.vfx.hit-rand-ofs): a cut keeps the contact; a normal set is moved, at most (2, 2, 0) from it
    # PB-W-UFX-SPARK: the contact is the game's pair rule (claim ult.vfx.hit-contact), the same point as the rule gives on the recording's own boxes
    ("sp_cloud_hit", "fx", "near", "SYS_HIT_CUT", 334, 334, "ult.vfx.hit-contact", (-34.0527, 6.2743, -0.432, 0.01)),
    ("sp_zelda_nrm_dair_bair", "fx", "away", "SYS_HIT_NORMAL_S", 602, 602, "ult.vfx.hit-rand-ofs", (-55.543, 14.031, -0.120, 0.01, 2.83)),
    ("sp_zelda_nrm_dair_bair", "fx", "near", "SYS_HIT_NORMAL_SHOCK", 602, 602, "ult.vfx.hit-rand-ofs", (-56.704, 15.002, -0.120, 0.01)),   # (the shock at the set's own place)
    # PB-E3-JK (2026-11-22): Arsene's aura (his agent's effect_aura, run at his birth; the game's 217 + 1), the Gun's own hit sound on the victim, Joker's voice
    # through the .nus3bank's random tone (seq_jack_rnd_special_h01 -> VC_JACK_RND_SPECIAL_H01 -> a vc_jack_attack0N, no longer a silent empty entry)
    ("sp_jack_arsene_appear", "fx", "start", "JACK_DOYLE_AURA", 218, 218, "ult.vfx.weapon-birth-script"),
    ("sp_jack_arsene_appear", "fx", "none", "JACK_DOYLE_AURA", 219, 1300, "ult.vfx.weapon-birth-script"),
    ("sp_jack_gun_hit", "se", "hit", "SE_JACK_GUN_HIT", 332, 332, "ult.audio.hit-se"),
    ("sp_jack_ground", "se", "play", "VC_JACK_ATTACK07", 775, 775, "ult.audio.nus3bank-containers"),
    # PB-U-KO (2026-11-22): a blast-zone KO sets IW_FLAG_DEAD_AREA_OUT, so the Dead init asks SYS_DEAD on the blast line at the exit point (the game's log + 1:
    # bottom 525 at (116.09, -140.01, 0.13), left side 427 at (-240.01, 128.26, -0.83)), never SYS_DEAD2, and plays the stage fall and the cry once each
    # (op "once": exactly one start / play row of that name in the window)
    ("sp_simon_tether", "fx", "near", "SYS_DEAD", 526, 526, "ult.dead.area-out", (116.09, -140.01, 0.13, 0.02)),
    ("sp_simon_tether", "fx", "once", "SYS_DEAD", 500, 560, "ult.dead.area-out"),
    ("sp_simon_tether", "fx", "none", "SYS_DEAD2", 500, 560, "ult.dead.area-out"),
    ("sp_simon_tether", "se", "once", "SE_COMMON_STAGE_FALL", 500, 560, "ult.dead.area-out"),
    ("sp_simon_tether", "se", "once", "VC_SIMON_MISSFOOT01", 500, 560, "ult.dead.area-out"),
    ("hits_smash_150", "fx", "near", "SYS_DEAD", 428, 428, "ult.dead.area-out", (-240.01, 128.26, -0.83, 0.02)),
    ("hits_smash_150", "fx", "none", "SYS_DEAD2", 400, 480, "ult.dead.area-out"),
    ("hits_smash_150", "se", "once", "SE_COMMON_STAGE_FALL", 400, 480, "ult.dead.area-out"),
    # the top: the plain blast on the top line (every recorded top KO is DEAD_MODE_NORMAL, claim ult.dead.up-normal)
    ("sp_captain_ko_us110", "fx", "once", "SYS_DEAD", 380, 440, "ult.dead.up-normal"),
    ("sp_captain_ko_us110", "fx", "none", "SYS_DEAD2", 380, 440, "ult.dead.up-normal"),
    ("sp_captain_ko_us110", "se", "once", "SE_COMMON_STAGE_FALL", 380, 440, "ult.dead.up-normal"),
    # PB-U-WSND (2026-11-22): the weapons' own sound scripts (the game's log + 1). Arsene's entry script (his sound and Joker's call voice through play_se_jack),
    # his leave script's frame(20) (the weapon clock: frame(N) N ticks after the motion starts), Simon's axe frame(1), the Phantom's frame(5) .. frame(55),
    # and one play each where a hand-made row used to double the script (op "once": exactly one play row in the window)
    ("sp_jack_arsene_appear", "se", "play", "SE_JACK_DOYLE_ENTRY02", 218, 218, "ult.audio.weapon-sound-scripts"),
    ("sp_jack_arsene_appear", "se", "play", "VC_JACK_DOYLE_CALL02", 218, 218, "ult.audio.specializer-owner-se"),
    ("sp_jack_arsene_end", "se", "play", "SE_JACK_DOYLE_EXIT02", 1982, 1982, "ult.audio.weapon-sound-scripts"),
    ("sp_simon_art", "se", "play", "SE_SIMON_SPECIAL_N02", 371, 371, "ult.audio.weapon-sound-scripts"),
    ("sp_zelda_art", "se", "play", "SE_ZELDA_SPECIAL_L10", 626, 626, "ult.audio.weapon-sound-scripts"),
    ("sp_link_boomerang_hit", "se", "once", "SE_LINK_SPECIAL_S04", 380, 420, "ult.audio.weapon-sound-scripts"),
    ("sp_samus_missile", "se", "once", "SE_SAMUS_SPECIAL_S04", 360, 380, "ult.audio.weapon-sound-scripts"),
    # PB-E4-PM (2026-11-22): a box's AttackModule::set_optional_hit_effect asks its effect beside the hit set (Pyra's forward smash explosion; the game's 476 + 1 in
    # the session recording, 477 in this one)
    ("sp_eflame_nrm_fsmash", "fx", "start", "EFLAME_ATTACK_S4S_EXPLOSION", 477, 477, "ult.vfx.optional-hit-effect"),
    ("sp_eflame_nrm_fsmash", "fx", "start", "SYS_HIT_FIRE", 477, 477, "ult.vfx.optional-hit-effect"),   # (the set is still asked)
    # PB-E4-PM: a hand-ported weapon started by its game script's name runs the effect script of that name (Pyra's pillar: game_specialhi -> effect_specialhi)
    ("sp_eflame_uphit", "fx", "start", "EFLAME_PROMREVOLT_FIREPILLAR", 405, 405, "ult.vfx.weapon-game-motion"),
    ("sp_eflame_uphit", "fx", "start", "EFLAME_PROMREVOLT_FIREPILLAR_GROUND", 405, 405, "ult.vfx.weapon-game-motion"),
    # PB-E6-INK (the game's log of the session recordings + 1; sp_inkling_moves_fx is that session's trace, the others build-sim's own recordings):
    # the ink bullet's hit plays its own attribute's label (INKLING_HIT: se_inkling_hit, whose bank entry is se_inkling_hit_hit), not the punch set
    ("sp_inkling_ink_hit", "se", "hit", "SE_INKLING_HIT_HIT", 392, 392, "ult.audio.own-hit-attr"),
    ("sp_inkling_ink_hit", "se", "none", "SE_COMMON_PUNCH_HIT_S", 380, 420, "ult.audio.own-hit-attr"),
    # is_exist_effect: the charge asks its marker once per kind of gauge (the game: 902 and 1001), not every frame
    ("sp_inkling_ink_empty", "fx", "once", "INKLING_GAUGE_MARKER", 895, 1000, "ult.lua.fx-is-exist"),
    ("sp_inkling_ink_empty", "fx", "once", "INKLING_GAUGE_MAX", 1000, 1080, "ult.lua.fx-is-exist"),
    # the held articles' own effect scripts: the brush's splash in the forward smash, the blaster's muzzle in the up smash
    ("sp_inkling_moves_fx", "fx", "start", "INKLING_PABLO_SPLASH2", 664, 664, "ult.vfx.held-article-scripts"),
    ("sp_inkling_moves_fx", "fx", "start", "INKLING_BLASTER_MUZZLE", 756, 756, "ult.vfx.held-article-scripts"),
    # PB-U-WLUA (2026-11-22): the weapons' main-loop / exec requests under work conditions, read from the weapon work-value table (the game's log + 1: our ticks)
    # Ridley's breath: the bound effect on the floor and N05 at each bounce (BOUND_NUM raised; the game's 385 / 408 at x -5.026, -40.51)
    ("sp_ridley_away", "fx", "near", "RIDLEY_BLEATH_BOUND", 386, 386, "ult.wpn.work-table", [-5.026, 0.0, 0.0, 0.1]),
    ("sp_ridley_away", "fx", "start", "RIDLEY_BLEATH_BOUND", 409, 409, "ult.wpn.work-table"),
    ("sp_ridley_away", "se", "play", "SE_RIDLEY_SPECIAL_N05", 386, 386, "ult.wpn.work-table"),
    # ... its sound script by FLOAT_CHARGE_RATE: the held breath's full charge plays n03, not n02
    ("sp_ridley_nhold", "se", "play", "SE_RIDLEY_SPECIAL_N03", 437, 437, "ult.wpn.work-table"),
    ("sp_ridley_nhold", "se", "none", "SE_RIDLEY_SPECIAL_N02", 420, 460, "ult.wpn.work-table"),
    # the ink bullet: the ripple one step past its last record on the floor and N02 where it meets the stage (the game's 347 at x -15.308); the hit effect after a hit
    ("sp_inkling_ink", "fx", "near", "INKLING_SPLASHOOTER_RIPPLE", 348, 348, "ult.wpn.work-table", [-15.308, 0.0, 0.0, 0.1]),
    ("sp_inkling_ink", "se", "play", "SE_INKLING_SPECIAL_N02_01", 348, 348, "ult.wpn.work-table"),
    ("sp_inkling_ink_hit", "fx", "start", "INKLING_SPLASHOOTER_HIT", 397, 397, "ult.wpn.work-table"),
    ("sp_inkling_ink_hit", "fx", "none", "INKLING_SPLASHOOTER_RIPPLE", 380, 520, "ult.wpn.work-table"),
    # the Splat Bomb: the sign and L03 at life 30, the bound smoke at its first bound only, L02 at each bound (the game's 387 / 397, 627 / 637)
    ("sp_inkling_splashbomb", "fx", "start", "INKLING_SPLASHBOMB_SIGN", 388, 388, "ult.wpn.work-table"),
    ("sp_inkling_splashbomb", "se", "play", "SE_INKLING_SPECIAL_L03", 388, 388, "ult.wpn.work-table"),
    ("sp_inkling_splashbomb", "fx", "once", "INKLING_SPLASHBOMB_BOUNDSMOKE", 390, 600, "ult.wpn.work-table"),
    ("sp_inkling_splashbomb", "se", "play", "SE_INKLING_SPECIAL_L02", 398, 398, "ult.wpn.work-table"),
    # Wii Fit Trainer's sun: SHOOT's own wiifit_taiyo_shot (size 1) beside its script's (0.8); the full charge's shot sound n04 (FLOAT_CHARGE_LEVEL_RATIO 1)
    ("sp_wiifit_sun_shot_air", "fx", "size", "WIIFIT_TAIYO_SHOT", 521, 521, "ult.wpn.work-table", 1.0),
    ("sp_wiifit_sun_shot_air", "se", "play", "SE_WIIFIT_SPECIAL_N04", 522, 522, "ult.wpn.work-table"),
    # Terry: Power Geyser's four followers detached at its life's end (the game's 398), Power Wave's detach_all at its life's end (426)
    ("sp_dolly_w47f_geyser", "fx", "detach", "", 399, 399, "ult.wpn.work-table"),
    ("sp_dolly_wlua_away", "fx", "detach_all", "", 427, 427, "ult.wpn.work-table"),
    # PB-E5-RYU (2026-11-22; the game's log + 1). A frame(N) behind the callscript's waits does not wait: the Hadoken's run smoke in SHOT's tick
    ("sp_ryu_hadohit", "fx", "start", "SYS_RUN_SMOKE", 332, 332, "ult.vfx.wait-abs-past"),
    ("sp_ryu_hadohit", "fx", "start", "RYU_HADOKEN_SHOT", 332, 332, "ult.vfx.wait-abs-past"),
    # the Tatsumaki's wind: effect!(REQUEST_FOLLOW) through sv_module_access::effect, _L by MotionModule::is_flip (Ryu faces left)
    ("sp_ryu_hit", "fx", "start", "RYU_TATSUMAKI_WIND_L", 335, 335, "ult.lua.sv-effect"),
    ("sp_ryu_hit", "fx", "none", "RYU_TATSUMAKI_WIND_R", 300, 400, "ult.motion.is-flip"),
    # the Hadoken's own effect scripts read its work: the command one's BULLET2, the Shakunetsu's own bullet and hit burst
    ("sp_ryu_cmd", "fx", "start", "RYU_HADOKEN_BULLET2", 358, 358, "ult.vfx.weapon-hand-work"),
    ("sp_ryu_w47a_b41236", "fx", "start", "RYU_SYAKUNETSU_BULLET", 364, 364, "ult.vfx.weapon-hand-work"),
    ("sp_ryu_w47a_b41236", "fx", "start", "RYU_SYAKUNETSU_HIT", 433, 433, "ult.vfx.weapon-hand-work"),
    ("sp_ryu_w47a_b41236", "fx", "none", "RYU_HADOKEN_HIT", 400, 700, "ult.vfx.weapon-hand-work"),
    # COLLISION_SOUND_ATTR_RYU_PUNCH (0x3B) level 2: se_ryu_hit_punch_l
    ("sp_ryu_hadohit", "se", "hit", "SE_RYU_HIT_PUNCH_L", 350, 350, "ult.audio.hit-se-own"),
    # PB-U-KIRBY (2026-11-22): a copying Kirby's weapon runs the donor's sound script (Samus's charge shot made by Kirby: its own sound script's N03 at the game's 602 + 1, port -1)
    ("sp_kirby_copy_samus", "se", "play", "SE_SAMUS_SPECIAL_N03", 603, 603, "ult.kirby.copy-weapon-scripts"),
    # the copy's own sound at the copy set-up (the game's 432 + 1 in every donor's log)
    ("sp_kirby_copy_fox", "se", "play", "SE_KIRBY_SPECIAL_N04", 433, 433, "ult.kirby.copy-se"),
    # PB-E9-PIKACHU: Thunder's cloud (the game's req_on_joint at 621 + 1, port -1: effect_regular of the motionless cloud article), the first bolt's KAMINARI_START and
    # both bolts' KAMINARI_END (632 / 640 + 1, the cloud's C++), and Quick Attack's dummy article carrying its motion (the start's PIKACHU_CHEEK_SPAIRHI, the game's 774 + 1)
    ("sp_pikachu_ground", "fx", "start", "PIKACHU_KAMINARI_CLOUD", 622, 622, "ult.vfx.weapon-regular-fallback"),
    ("sp_pikachu_ground", "fx", "start", "PIKACHU_KAMINARI_START", 633, 633, "ult.pikachu.thunder-cloud-fx"),
    ("sp_pikachu_ground", "fx", "start", "PIKACHU_KAMINARI_END", 633, 633, "ult.pikachu.thunder-cloud-fx"),
    ("sp_pikachu_ground", "fx", "start", "PIKACHU_KAMINARI_END", 641, 641, "ult.pikachu.thunder-cloud-fx"),
    ("sp_pikachu_ground", "fx", "none", "PIKACHU_KAMINARI_START", 634, 700, "ult.pikachu.thunder-cloud-fx"),
    ("sp_pikachu_ground", "fx", "start", "PIKACHU_CHEEK_SPAIRHI", 775, 775, "ult.pikachu.quick-dummy-fx"),
    # PB-E10-LINK (the game's log of the Eden session + 1: sp_link_nrm_fsmash 482, sp_link_bomb 337 / 339 / 341 / 386 / 408 / 487, sp_link_bomb_hold 606, sp_link_bomb_up 390):
    ("sp_link_nrm_fsmash", "fx", "start", "LINK_SWORDBEAM_HIT", 483, 483, "ult.vfx.weapon-status-requests"),
    ("sp_link_bomb", "fx", "start", "LINK_BOMB_SUMMON", 337, 337, "ult.link.bomb-boomerang-fx"),
    ("sp_link_bomb", "fx", "start", "LINK_BOMB_AURA", 340, 340, "ult.link.bomb-boomerang-fx"),
    ("sp_link_bomb", "se", "play", "SE_LINK_SPECIAL_L01", 342, 342, "ult.audio.sound-have-item-kind"),
    ("sp_link_bomb", "se", "play", "SE_ITEM_ITEM_THROW", 387, 387, "ult.link.bomb-throw-fx"),
    ("sp_link_bomb", "fx", "start", "SYS_H_SMOKE_B", 387, 387, "ult.link.bomb-throw-fx"),
    ("sp_link_bomb", "fx", "start", "SYS_SMASH_FLASH", 387, 387, "ult.link.bomb-throw-fx"),
    ("sp_link_bomb", "fx", "start", "LINK_BOMB_BOUND", 409, 409, "ult.link.bomb-bound"),
    ("sp_link_bomb", "fx", "none", "LINK_BOMB_BOUND", 480, 520, "ult.link.bomb-bound"),
    ("sp_link_bomb_hold", "fx", "start", "SYS_H_SMOKE_A", 607, 607, "ult.link.bomb-throw-fx"),
    ("sp_link_bomb_hold", "fx", "none", "SYS_SMASH_FLASH", 605, 608, "ult.link.bomb-throw-fx"),
    ("sp_link_bomb_up", "fx", "start", "SYS_V_SMOKE_B", 391, 391, "ult.link.bomb-throw-fx"),

    # PB-E11-DK: the dash grab's pull asks sys_catch as the standing grab's does (the game's log 371 + 1)
    ("sp_donkey_cargo_bthrow", "fx", "start", "SYS_CATCH", 372, 372, "ult.vfx.dash-catch"),

    # PB-E12-SAMUS (the game's request log + 1): EFFECT_FOLLOW_LIGHT is EFFECT_FOLLOW (the charge shot's hold, the Screw Attack's ball), ...
    ("sp_samus_cshot", "fx", "start", "SAMUS_CSHOT_HOLD", 334, 334, "ult.vfx.follow-light"),
    ("sp_samus_screw_hit", "fx", "start", "SAMUS_SCREWATTACK", 370, 370, "ult.vfx.follow-light"),
    # ... the grapple beam's own effect scripts run by the owner's motion inside the beam's life (a standing catch: the beam at its frame 7, the lightning on four joints at 11, the
    # catch flash at 12, sys_catch with the pull; none in the owner's wait that follows: the beam's list holds scripts for motions it never plays there) ...
    ("sp_samus_grapple_s30", "fx", "start", "SAMUS_GBEAM", 408, 408, "ult.vfx.follow-fx-only"),
    ("sp_samus_grapple_s30", "fx", "start", "SAMUS_GBEAM_LIGHTNING", 412, 412, "ult.vfx.follow-fx-only"),
    ("sp_samus_grapple_s30", "fx", "start", "SAMUS_GBEAM_CATCH", 413, 413, "ult.vfx.follow-fx-only"),
    ("sp_samus_grapple_s30", "fx", "none", "SAMUS_GBEAM_LIGHTNING", 377, 399, "ult.vfx.follow-fx-only"),
    ("sp_samus_grapple", "fx", "start", "SAMUS_GBEAM_CATCH", 373, 373, "ult.vfx.follow-fx-only"),
    ("sp_samus_grapple", "fx", "start", "SYS_CATCH", 377, 377, "ult.vfx.catch-dash-pull"),
    ("sp_samus_pummel_throw_u", "fx", "none", "SAMUS_GBEAM_FLASH", 500, 520, "ult.vfx.follow-fx-only"),
    # ... the full charge's second sub effect and the floor flame every eight records, Dark Samus's own set, and the missile's sound scripts reading GENERATE_SUCCESS
    ("sp_samus_cshot_store", "fx", "start", "SAMUS_CSHOT_BULLET_SUB_B", 556, 556, "ult.samus.cshot-full-fx"),
    ("sp_samus_cshot_store", "fx", "start", "SAMUS_CSHOT_GROUND", 556, 556, "ult.samus.cshot-full-fx"),
    ("sp_samus_cshot_store", "fx", "start", "SAMUS_CSHOT_GROUND", 563, 563, "ult.samus.cshot-full-fx"),
    ("sp_samus_cshot_store", "fx", "start", "SAMUS_CSHOT_GROUND", 571, 571, "ult.samus.cshot-full-fx"),
    ("sp_samus_cshot_store", "fx", "none", "SAMUS_CSHOT_BULLET_SUB_A", 550, 600, "ult.samus.cshot-full-fx"),
    ("sp_samusd_charge", "fx", "start", "SAMUSD_CSHOT_GROUND", 747, 747, "ult.samus.cshot-full-fx"),
    ("sp_samusd_charge", "fx", "start", "SAMUSD_CSHOT_BULLET", 714, 714, "ult.samus.cshot-full-fx"),
    ("sp_samus_missile", "se", "play", "SE_SAMUS_SPECIAL_S01", 341, 341, "ult.samus.generate-success"),
    ("sp_samus_missile_n", "se", "none", "SE_SAMUS_SPECIAL_S03", 330, 350, "ult.samus.generate-success"),
    # Kirby's Hammer Flip start: change_motion then change_motion_inherit_frame of the same motion in one frame plays its frame-0 sound once (the game's log: one s02)
    ("sp_kirby_hammer_charge", "se", "once", "SE_KIRBY_SPECIAL_S02", 370, 385, "ult.audio.same-motion-once"),
    # Olimar's Hocotate Rocket: h06 (a loop nothing stops) ends with the special, at the landing's change to a common status
    ("sp_pikmin_ground", "se", "play", "SE_PIKMIN_SPECIAL_H06", 763, 763, "ult.audio.special-end-loops"),
    ("sp_pikmin_ground", "se", "stop_loops", "SE_PIKMIN_SPECIAL_H06", 838, 845, "ult.audio.special-end-loops"),
]

# the env a scenario needs, as tools/suite.sh runs it (the replayed forced draw of Joker's gauge, claim ult.jack.rebel-fill)
ENV = {"hits_smash_hold_": {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}, "sp_shulk_": {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}, "sp_jack_":{"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}, "sp_jack_arsene_": {"ULT_REBEL_FILL": "218"}, "sp_kirby_copy_": {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}, "sp_ryu_": {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}, "sp_inkling_": {"ULT_LUA": "all"}, "sp_kirby_hammer_": {"ULT_LUA": "all", "ULT_LUA_SPECIALS": "all"}}


def named(r, name):
    """a row is `name`'s: by its name, or by its hash (upper-cased, 0X...) where the row has no name (the post lines, the by-kind ends)"""
    n = str(r.get("name", "")).upper()
    if "#" in name:   # NAME#HASH: that name with that hash (a common kind's FLASH rows carry the kind's id: FLASH#0X0AF2735DBB is smash_hold's)
        nm, h = name.split("#", 1)
        return n == nm and str(r.get("hash", "")).upper() == h
    return n == name or (not n and str(r.get("hash", r.get("label", ""))).upper() == name)   # (a sound row with no name: its label)


def rows(path):
    out = []
    if os.path.exists(path):
        for line in open(path):
            line = line.strip()
            if line.startswith("{"):
                try:
                    out.append(json.loads(line))
                except ValueError:
                    pass
    return out


def main():
    if len(sys.argv) < 2:
        print("usage: test_ult_notes.py ULTIMATESIM", file=sys.stderr)
        return 2
    sim = sys.argv[1]
    traces = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
    if os.path.basename(traces.rstrip("/")) != "ultimate":
        traces = os.path.join(traces, "ultimate")
    if not os.environ.get("ULTX") or not os.path.isdir(traces):
        print("SKIP: needs ULTX and the Ultimate traces (SM_TRACES)")
        return 77
    fails = 0
    ran = {}
    with tempfile.TemporaryDirectory() as tmp:
        for row in CHECKS:
            scen, log, op, name, t0, t1, claim = row[:7]
            want = row[7] if len(row) > 7 else None
            trace = os.path.join(traces, scen + ".jsonl")
            if scen.startswith("hits_") and not os.path.exists(trace):   # (the hits_* recordings live under hits/b, as tools/suite.sh finds them)
                trace = os.path.join(traces, "hits", "b", scen + ".jsonl")
            inputs = os.path.join(ROOT, "tests", "ultimate", scen + ".txt")
            if not os.path.exists(trace) or not os.path.exists(inputs):
                print(f"SKIP {scen}: no trace or inputs")
                continue
            if scen not in ran:
                se, fx = os.path.join(tmp, scen + ".se"), os.path.join(tmp, scen + ".fx")
                env = dict(os.environ)
                for pre, kv in ENV.items():
                    if scen.startswith(pre):
                        env.update(kv)
                r = subprocess.run([sim, "--inputs", inputs, "--trace", trace, "--sfx-out", se, "--fx-out", fx, "--out", os.devnull],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, env=env)
                if r.returncode != 0 and not os.path.exists(se):
                    print(f"FAIL {scen}: ultimatesim exited {r.returncode}: {r.stderr[-300:]}")
                    fails += 1
                    continue
                ran[scen] = (rows(se), rows(fx))
            se_rows, fx_rows = ran[scen]
            src = se_rows if log == "se" else fx_rows
            tkey = "tick" if log == "se" else "t"
            if op == "stop_loops":   # the stop of the entity that played `name`
                ents = {r.get("entity") for r in src if str(r.get("name", "")).upper() == name}
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and r.get("type") == "stop" and (r.get("flags", 0) & 4) and r.get("entity") in ents]
            elif op in ("rot", "size"):   # a start row whose rotation (degrees, within 2) or size (within 0.01) is the expected one
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and str(r.get("name", "")).upper() == name and r.get("op") == "start" and
                       (all(abs(a - b) <= 2.0 for a, b in zip(r.get("rot", []), want)) if op == "rot" else abs(r.get("size", -1.0) - want) <= 0.01)]
            elif op == "count":   # exactly `want` rows of that name (or hash, for an unnamed one) in the window, of any op
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and named(r, name)]
                if len(hit) != want:
                    hit = []
            elif op in ("zoff", "post_line"):   # the row's place z (zoff) or size (post_line) is the expected one
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and named(r, name) and r.get("op") == op and
                       abs((r.get("pos", [0, 0, 1e9])[2] if op == "zoff" else r.get("size", 1e9)) - want) <= 0.001]
            elif op in ("near", "away"):   # a start row whose place is within want[3] of want[:3] (near), or within want[4] but further than want[3] (away: moved, not far)
                def dist(r):
                    p = r.get("pos", [1e9, 1e9, 1e9])
                    return sum((a - b) ** 2 for a, b in zip(p, want[:3])) ** 0.5
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and str(r.get("name", "")).upper() == name and r.get("op") == "start" and
                       (dist(r) <= want[3] if op == "near" else want[3] < dist(r) <= want[4])]
            elif op == "once":
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and str(r.get("name", "")).upper() == name and r.get("op", r.get("type")) in ("start", "play")]
            else:
                hit = [r for r in src if t0 <= r.get(tkey, -1) <= t1 and named(r, name) and (op == "none" or r.get("op", r.get("type")) == ("play" if op == "once" else op))]
            ok = not hit if op == "none" else len(hit) == 1 if op == "once" else bool(hit)
            print(f"{'ok  ' if ok else 'FAIL'} {scen} {log} {op} {name} {t0}..{t1} ({claim})")
            if not ok:
                near = [r for r in src if str(r.get("name", "")).upper() == name][:4]
                print("     rows of that name:", [(r.get(tkey), r.get("op", r.get("type")), r.get("rot"), r.get("size")) for r in near])
                fails += 1
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
