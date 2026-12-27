# Ultimate: wave 51d (the KO hip family)

No new recordings. Compared with `tools/ult/ultdiff SCENARIO --open` (the suite's windows removed) before and after; baseline suite 2631 pass / 0 fail.

| Item | Scenario | Before (open ticks differing / window) | After |
|---|---|---|---|
| Fox's KO and the turn to the revived Fox (stale window, ult.ryu.ko-hip) | sp_ryu_nrm_usmash_dsmash, sp_ken_nrm_usmash_dsmash | player windows 719-853 / 781-853 (Ken 744-878 / 806-878) | 0 open (Ken: the jostle tick 574 stays) |
| The blown dummy's KO (ult.w48f.ko-hip) | sp_trail_nrm_dashatk | 14 field windows from 538 | 0 open |
| KO tick (ult.simon.ko-late, ult.dedede.fsmash-ko and the lines naming the hip pose) | sp_lucina_ctr_ftilt, sp_simon_m_smash_ud, sp_richter_m_smash_ud, sp_cloud_m_fsmash, sp_dedede_nrm_fsmash, sp_dolly_nrm_usmash_dsmash, sp_plizardon_flare, sp_pzenigame_ground, sp_bayonetta_hshit | to-tick / player windows at the KO | 0 open |
| KO of the sword fighters' down smash | sp_chrom_nrm_smash, sp_roy_nrm_smash | to 882 / 917 | to 1338 / 1372 (Fox's next reaction motion, facing) |
| Ledge catch out of a blending damage fall (claim ult.w51d.adjust-displayed-pose) | sp_demon_nhit, sp_dolly_nrm_dashatk | to 421 (2) / to 487 (79) | 0 open |
| The same catch, a fall 18 frames old | sp_buddy_nrm_dashatk | pos 485-492, vel 493 | pos 491-492, vel 493 (ult.w46e.ko-place, rewritten) |

Windows left and what they hide: sp_buddy_nrm_dashatk hides Fox's first two catch records (0.74 / 0.37 in x) and one velocity record; sp_chrom / sp_roy_nrm_smash hide Fox's reaction motion and facing after the KO (1339 / 1373 on); sp_snake_nrm_usmash_dsmash_ftilt's state / motion windows from 907 are the reaction-motion variant, not a KO (ult.w48f.rehit-motion). Open and not touched: ult.pikachu.ko-damage (the 1.2 percent before 7 of about 600 KOs).

Proposed specials level: unchanged (no fighter's moves changed). **NETPLAY_BUILD_ID: needed** (the first catch place after a damage fall). UltExt unchanged.
