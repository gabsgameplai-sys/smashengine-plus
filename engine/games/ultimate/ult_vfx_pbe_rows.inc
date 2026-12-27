// ult_vfx_pbe_rows.inc — more rows of kWeapons (ult_vfx.c, PB-E-SHZ); included inside its initializer. Claim ult.vfx.weapon-effects.
    // Sheik's Burst Grenade (an item the side special throws on a wire, ported by hand: its status code's requests are not run). The game's request log of
    // sp_sheik_art (PB-E-SHZ, eden1; our records are the log's + 1): 491 SHEIK_SAKURETU_PIN_BOMB follows it (0.66 up) as it is thrown (status 5), 518 again as
    // the wire pulls back (status 7), 525 the pin bomb killed and SHEIK_SAKURETU_BOMB_SPARK (0.66 up) and SHEIK_SAKURETU_PIN follow, 545 the spark killed,
    // 546 SHEIK_SAKURETU_WIND follows, 566 SYS_BOMB_A where it goes off. Claim ult.sheik.grenade-fx.
    { .kind = ULT_WK_SHEIK_BURSTGRENADE, .start_status = -1,
      .kill = { "sheik_sakuretu_pin_bomb", "sheik_sakuretu_bomb_spark", "sheik_sakuretu_pin", "sheik_sakuretu_wind" },
      .step = { { 5, 0, NULL, { "sheik_sakuretu_pin_bomb", UB_TOP, 0, 0.66F, 0, 1.0F, 1 } },
                { 7, 0, "sheik_sakuretu_pin_bomb", { "sheik_sakuretu_pin_bomb", UB_TOP, 0, 0.66F, 0, 1.0F, 1 } },
                { 7, 7, "sheik_sakuretu_pin_bomb", { "sheik_sakuretu_bomb_spark", UB_TOP, 0, 0.66F, 0, 1.0F, 1 } },
                { 7, 7, NULL, { "sheik_sakuretu_pin", UB_TOP, 0, 0, 0, 1.0F, 1 } },
                { 7, 27, "sheik_sakuretu_bomb_spark", { NULL, 0, 0, 0, 0, 0, 0 } },
                { 7, 28, NULL, { "sheik_sakuretu_wind", UB_TOP, 0, 0, 0, 1.0F, 1 } },
                { 7, 48, NULL, { "sys_bomb_a", UB_TOP, 0, 0, 0, 1.0F, 0 } } } },
    // PB-E3-SI: Simon's and Richter's Holy Water (an item ported by hand, ult_ft_simon_art.inc). Its effect script is compiled Lua in the item's own animcmd
    // folder (item/<simon|richter>holywater/script/animcmd/body/effect.lc, tools/ult/ultlc.py): EFFECT_FOLLOW(<f>_bottle_fire, its node, size 1.2) as the fire
    // starts; the game's log has the req_follow on the record BURN (65) starts (sp_simon_water 412, port -1) and kill_all at its end. Claim ult.simon.holywater-fx.
    { .kind = ULT_WK_SIMON_HOLYWATER, .start_status = -1, .kill = { "simon_bottle_fire" },
      .step = { { 65, 0, NULL, { "simon_bottle_fire", UB_TOP, 0, 0, 0, 1.2F, 1 } } } },
    { .kind = ULT_WK_RICHTER_HOLYWATER, .start_status = -1, .kill = { "richter_bottle_fire" },
      .step = { { 65, 0, NULL, { "richter_bottle_fire", UB_TOP, 0, 0, 0, 1.2F, 1 } } } },
    // PB-E3-SI: Simon's and Richter's axe, removed by its status code where its flight ends (off the bottom of the stage: sp_simon_art 437, _air, _hit,
    // sp_richter_art): req_on_joint SYS_ERACE_SMOKE (sic, ef_common's spelling) on its Axe joint at its last place, port -1; no other weapon in 217 session logs
    // asks it. Its own effect scripts still run (keep_scripts). Claim ult.simon.axe-erase-fx.
    { .kind = ULT_WK_SIMON_AXE, .start_status = -1, .keep_scripts = true, .end = { { "sys_erace_smoke", 0, 0, 0, 0, 1.0F, 0 } } },
    { .kind = ULT_WK_RICHTER_AXE, .start_status = -1, .keep_scripts = true, .end = { { "sys_erace_smoke", 0, 0, 0, 0, 1.0F, 0 } } },
