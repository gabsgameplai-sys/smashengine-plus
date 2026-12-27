# Corrin wall lunge, Lucas PK Fire pillar, Giga Bowser breath (wave 46, task d)

| Move | Scenarios | Whole-run compare | Windows and what they hide |
|---|---|---|---|
| Corrin Dragon Lunge at a wall (487 entry, hang, end), wall attack 489, wall jump 491 | sp_kamui_w46d_wall_b414 .. b428 (10), _b420 / _b422 _atkf / _atkb / _jump (6) | whole (600 / 700 ticks) | items 92 / 373 / 374 / 375 (the fighter's own article ids) and hurtboxes (pose family) as the floor scenarios |
| Corrin lunge at a platform edge, ground lunge at a wall, ceiling | none | not recorded | Final Destination has no platform; the ground lunge never reached a wall |
| Lucas PK Fire pillar (hit sphere 7.0, node scale) | sp_lucas_w46d_pkfire_far / _near, sp_lucas_hit | whole with windows | hurtboxes, pos_prev at 343, anim_rate in the first stop (ult.lucas.w46d-pkfire-pose); the pillar's decay is not measured (one launching hit) |
| Giga Bowser Fire Breath at a far Fox (cap 1.4 - 0.002 u) | sp_koopag_w46d_nhold0 | to 458 | hurtboxes, pos_prev; from 459 the flinch hurtbox pick (ult.koopag.w46d-nhold0-flinch) |

Proposed specials levels (data/ is not edited): Corrin stays `approximate` (the lance's hit on a fighter is not made by the sim); Lucas stays `approximate`; Giga Bowser unchanged. Corrin's `status` can stay `unverified`; the wall variants are no longer a blocker.
