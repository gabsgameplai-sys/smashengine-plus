# Charged smash articles and the spawn record's pos_prev (wave 51, task 51b)

| Item | Scenario | Differing ticks before -> now | What stays |
|---|---|---|---|
| Link's sword beam at charge 0.35 / 1 (ult.w51b.beam-charge) | sp_link_w51b_fsmash_c30 / _c60 | 217 -> 0 / 217 -> 0 | the z step 0.4 -> 0.3 is a two-sample fit |
| Snake's Trench Mortar shell at charge (ult.w51b.shell-charge) | sp_snake_w51b_usmash_c30 / _c60 | 83 -> 0 / 140 -> 0 | none |
| first-record hitbox pos_prev (ult.article.spawn-pos-prev) | 30 suite lines | unchanged | the weapon's creation posture is unread (see divergences.toml) |

Windows: hurtboxes ignored as for every sp_ scenario. Recordings: 9 scripts in one session plus two gdb sessions (the second a breakpoint that hung the game).
