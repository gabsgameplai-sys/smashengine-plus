// ult_vfx_weapon_rows.inc — more rows of kWeapons (ult_vfx.c, effects round 30a); included inside its initializer. Claim ult.vfx.weapon-effects, rows read off the
// game's request logs (`run_probe --fxlog`: sp_pit_arrow, sp_mariod_neutral, sp_falco_blaster, sp_murabito_art).
    // Pit's / Dark Pit's arrow (sp_pit_arrow: 326 SYS_SMASH_FLASH_S on the weapon's joint when it is made; 335 PA_FLY_ARROW follows it as it flies and 351 is detached where it hits:
    // not drawn, its shaft is a sprite that needs the flight direction, which the emitter code does not give: ours drew the glyph's own "down arrow" unturned)
    { .kind = ULT_WK_PIT_BOWARROW, .made = { { "sys_smash_flash_s", UB_MARIO_FB, 0, 0, 0, 1.0F, 0 } }, .go = { { "pit_pa_fly_arrow", UB_MARIO_FB, 0, 0, 0, 1.0F, 1 } }, .kill = { "pit_pa_fly_arrow" }, .start_status = ULT_WS_ARROW_FLY },
    { .kind = ULT_WK_PITB_BOWARROW, .made = { { "sys_smash_flash_s", UB_MARIO_FB, 0, 0, 0, 1.0F, 0 } }, .go = { { "pitb_pa_fly_arrow", UB_MARIO_FB, 0, 0, 0, 1.0F, 1 } }, .kill = { "pitb_pa_fly_arrow" }, .start_status = ULT_WS_ARROW_FLY },
    // Dr. Mario's capsule (sp_mariod_neutral: the weapon's own requests are a run smoke under it at each bounce, 343 and 375)
    { .kind = ULT_WK_MARIOD_DRCAPSULE, .bounce = { { "sys_run_smoke", UB_TOP, 0, -3.5F, 0, 1.2F, 0 } }, .start_status = -1 },
    // Falco's blaster bullet (sp_falco_blaster: 327 FALCO_BLASTER_BULLET follows it, 341 FALCO_BLASTER_HIT where it hits) and Wolf's (the same agent code; his hit set has no handle)
    { .kind = ULT_WK_FALCO_BLASTER_BULLET, .made = { { "falco_blaster_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .end = { { "falco_blaster_hit", 0, 0, 0, 0, 1.0F, 0 } }, .kill = { "falco_blaster_bullet" }, .end_hit_only = true, .start_status = -1 },
    { .kind = ULT_WK_WOLF_BLASTER_BULLET, .made = { { "wolf_blaster_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .kill = { "wolf_blaster_bullet" }, .start_status = -1 },
    // Villager's Lloid rocket (sp_murabito_art: 480 MURABITO_ERASE_SMOKE under it when it is made; the jet at 525 and the burst at 583 are not derived)
    { .kind = ULT_WK_MURABITO_CLAYROCKET, .made = { { "murabito_erase_smoke", UB_TOP, 0, -4.0F, 0, 0.85F, 0 } }, .start_status = -1 },
    // PB-MARIO-B: F.L.U.D.D. (pbmb_fx2 on Dream Land, the request log 579 .. 613): MARIO_PUMP_SHOOT follows the pump's "mouth" (size 1.3) from the first record of its SHOOT
    // (status 1) and is killed when SHOOT ends; each water drop is followed by MARIO_PUMP_BULLET from its first record and asks MARIO_PUMP_HIT where it clashes (status 1).
    // The pump's followers ride Mario's placement (uv_spawn: the sim's pump keeps the place it was made at); the nozzle offset (3.9 forward, 4.5 up) is the drops'
    // nozzle place of ult_ft_mario_art_pump.inc at the middle angle, not the joint's (the pump's joints are not posed in the sim).
    { .kind = ULT_WK_MARIO_PUMP, .go = { { "mario_pump_shoot", 0, 3.9F, 4.5F, 0, 1.3F, 1 } }, .kill = { "mario_pump_shoot" }, .start_status = 1 },
    { .kind = ULT_WK_MARIO_PUMP_WATER, .made = { { "mario_pump_bullet", 0, 0, 0, 0, 1.0F, 1 } }, .go = { { "mario_pump_hit", 0, 0, 0, 0, 1.0F, 0 } }, .kill = { "mario_pump_bullet" },
      .start_status = 1 },
    // PB-NOTES-E: Link's Remote Bomb (pbne on Dream Land, the request log: 356 LINK_BOMB_SUMMON and 358 LINK_BOMB_AURA follow its top 0.5 up when it is pulled
    // out; 430 LINK_BOMB (0.85) where it goes off, its followers killed 2 ticks later; the three "null" requests beside the burst draw nothing) and boomerang
    // (484 LINK_BOOMERANG and LINK_BOOMERANG_T follow its "all" joint from FLY's first record through TURN, killed at the catch 577 / when it is taken away).
    // Claim ult.link.bomb-boomerang-fx. The aura follows the summon by two ticks (`late`; PB-E10-LINK: sp_link_bomb 337 / 339).
    // PB-NOTES (claim ult.link.bomb-bound): each touch of the floor (sp_link_bomb_up 473 / 518 in the game's log, the records whose fall the floor stops) asks for LINK_BOMB_BOUND
    // and SYS_BOUND_SMOKE (0.6) at its place, with se_link_special_l04 (the sim's, ult_article.c)
    { .kind = ULT_WK_LINK_BOMB, .made = { { "link_bomb_summon", UB_TOP, 0, 0.5F, 0, 1.0F, 1 } }, .late = { { "link_bomb_aura", UB_TOP, 0, 0.5F, 0, 1.0F, 1 } }, .late_by = 1,
      .go = { { "link_bomb", UB_TOP, 0, 0, 0, 0.85F, 0 } }, .bounce = { { "link_bomb_bound", UB_TOP, 0, 0, 0, 1.0F, 0 }, { "sys_bound_smoke", UB_TOP, 0, 0, 0, 0.6F, 0 } },
      .kill = { "link_bomb_summon", "link_bomb_aura" }, .start_status = ULT_WS_BOMB_EXPLODE, .bounce_touch = true, .made_held = true,
      .scale_group = "param_linkbomb", .scale_name = "linkbomb_scale_mul" },
    // PB-U-MODELS-A: Toon Link's and Young Link's bombs (claim ult.toonlink.bomb-fx), from the items' own effect scripts (item/<kind>/script/animcmd/body/effect.lc):
    // effect_Appear (the pull-out) asks the fuse's spark at its frame 10 (Toon Link: TOONLINK_BOMB_SPARK) / 12 (Young Link: YOUNGLINK_BOMB_SPARK, 0.5 down and 1
    // forward), following the fuse's FireA joint; effect_Born (the explosion) TOONLINK_BOMB (0.7) / SYS_BOMB_A (0.8; SYS_BOMB_B in the air, not told apart here)
    // at the item. The spark had never been drawn (the playtest of 2026-12-05: "not animated at all"; sp_toonlink_bomb 350 .. 380 of the game). ULT-LINKBOMB (claim
    // ult.link.bomb-fx-scale): the game's set blocks carry the sparks at size 0.6 (sp_toonlink_bomb 348 .. 372, sp_younglink_bomb 369 .. 386), the items' scale; ours at 1
    // stood 1.4 .. 2 x the game's extent. Which param holds the 0.6 is not found.
    { .kind = ULT_WK_TOONLINK_BOMB, .late = { { "toonlink_bomb_spark", 0x05e334bf6bull, 0, 0, 0, 1.0F, 1 } }, .late_by = 10,
      .go = { { "toonlink_bomb", UB_TOP, 0, 0, 0, 0.7F, 0 } }, .kill = { "toonlink_bomb_spark" }, .start_status = ULT_WS_BOMB_EXPLODE, .made_held = true,
      .scale_k = 0.6F },
    { .kind = ULT_WK_YOUNGLINK_BOMB, .late = { { "younglink_bomb_spark", 0x05e334bf6bull, 0, -0.5F, 1.0F, 1.0F, 1 } }, .late_by = 12,
      .go = { { "sys_bomb_a", UB_TOP, 0, 0, 0, 0.8F, 0 } }, .kill = { "younglink_bomb_spark" }, .start_status = ULT_WS_BOMB_EXPLODE, .made_held = true,
      .scale_k = 0.6F },
    { .kind = ULT_WK_LINK_BOOMERANG, .go = { { "link_boomerang", 0x033b1871ddull, 0, 0, 0, 1.0F, 1 }, { "link_boomerang_t", 0x033b1871ddull, 0, 0, 0, 1.0F, 1 } },
      .kill = { "link_boomerang", "link_boomerang_t" }, .start_status = ULT_WS_BOOM_FLY, .start_after = true },
// ult_vfx_weapon_rows.inc — rows of kWeapons (ult_vfx.c, effects round 33d); included inside its initializer.
    // Zero Suit Samus's Paralyzer shot (sp_szerosuit_para_hit 372, request log ult33d/para): the bullet article follows itself (size 1.0, 0.7 up its joint) from the tick it is
    // made and detaches it where it hits or ends (377); SZERO_BULLET_L for the charged shot, SZERO_BULLET_S for the tap (PB-U-BUG-LOOK, the request log of a tap, 400 .. 422:
    // the long L laser on a tap stood out past the shot; claim ult.vfx.para-bullet)
    { .kind = ULT_WK_SZEROSUIT_PARALYZER_BULLET, .made = { { "szero_bullet_s", 0, 0, 0.7F, 0, 1.0F, 1 } }, .made_full = { { "szero_bullet_l", 0, 0, 0.7F, 0, 1.0F, 1 } }, .start_status = -1 },
