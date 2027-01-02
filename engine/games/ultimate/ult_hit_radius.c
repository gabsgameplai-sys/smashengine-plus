// ult_hit_radius.c: the scale the game's hit loop puts on a weapon's hitbox size (research/ultimate/status_interpreter.md section 60a).
//
// The loop of the game (main+0x3E65D0) tests a sphere or capsule whose radius is the script's size times the scale of the node the box rides on. The probe's trace carries the script's
// size, so the engine's radius is `hb->radius * scale`; the box's offsets are scaled the same way (the weapon's own placement code does that: Greninja's shuriken, ult_article.c). The
// scales below are read from the loop's own shapes (run_probe.py --pair T0-T1-2: a `cp` line gives the radius in `qa0`, a capsule's axis in `vb0`), not fitted against hits.
// ref: lua2cpp_gekkouga gekkouga_shuriken (param_shuriken scale_min / scale_max, the model's scale), the item pacman_key.
#include "ult_game.h"
#include "ult_article.h"

// The multiple of the traced size the loop uses for this weapon's hitbox; 1 for every weapon not listed (every other box of the 50 logged recordings of wave 43b and the ones of wave 44a).
f32 ult_article_radius_scale(World *w, const Entity *e, const Hitbox *hb)
{
    if (e->kind != SM_KIND_ARTICLE) return 1.0F;
    switch (e->art.kind) {
    case ULT_WK_GEK_SHURIKEN: {
        // Greninja's Water Shuriken: the model's scale, scale_min .. scale_max by the charge ratio (the same factor that places the box's offsets); 3.0 -> 3.6 and 6.5 -> 7.8 at the full
        // charge (sp_gekkouga_charge 385, _half 565 / 584, _shuriken 625 / 644, _airshot 666 / 688). Claim ult.gekkouga.shuriken-scale
        const UltArticle *a = ult_cart(e);
        f32 lo = ult_vl(w, e, "param_shuriken", "scale_min"), hi = ult_vl(w, e, "param_shuriken", "scale_max");
        return lo + (hi - lo) * a->lerp;
    }
    case ULT_WK_PACMAN_KEY: case ULT_WK_PACMAN_CHERRY: case ULT_WK_PACMAN_STRAWBERRY: case ULT_WK_PACMAN_ORANGE: case ULT_WK_PACMAN_APPLE:
    case ULT_WK_PACMAN_MELON: case ULT_WK_PACMAN_BOSS: case ULT_WK_PACMAN_BELL:   // (PT1219: every Bonus Fruit item has the item scale 1.25, as its floor touch shows: ult_ft_pacman_art_fruit.inc)
        // the Key fruit (the item thrown by Pac-Man's Bonus Fruit): its 3.5 sphere is 4.375 in the loop (sp_pacman_hold 564, sp_pacman_art 502); the cause (the item's model scale) is not found.
        // Claim ult.pacman.key-scale
        return 1.25F;
    case ULT_WK_BRAVE_EXPLOSION: {
        // Hero's Explosion (the Kaboom family): its burst capsules (script sizes 8 and 10) are whole size in the loop (sp_brave_airzoom 1027: the first shape tried is box 0, a capsule of
        // radius 8.0 for its size 8, whose damage 14 is the hit's; the third wave's 0.35 / 0.8 curve was box 1's size read for box 0). The record that lists the burst is not tested with it:
        // the loop runs before the script makes the boxes, so a hit of that record is the flight sphere's (size 3.5; sp_brave_airzoom 1026, sp_brave_buffwpn 1414), which the burst's boxes
        // must not pre-empt: they reach nothing on their first record. Claim ult.brave.explosion-scale
        if (hb->shape != SM_SHAPE_CAPSULE) return 1.0F;
        f32 fr = ult_cart(e)->frame;
        return fr < 0.5F ? 0.0F : 1.0F;
    }
    case ULT_WK_PACKUN_POISONBREATH:
        // Piranha Plant's poison cloud: its model scale (START grows it from 0.3, SHOOT shrinks it over its last 25 frames: ult_article_simple.inc PB_SCALE); the loop's radii 2.54, 2.8, 3.06 ..
        // for the full charge's size 5 (sp_packun_s_breath 781 ..), 5.08 / 10.16 for the tap's in SHOOT, 4.5472 .. 1.8832 as it ends (489 .. 509). Claim ult.packun.poison-breath
        return ult_cart(e)->pkf[6] > 0.0F ? ult_cart(e)->pkf[6] : 1.0F;
    default: return 1.0F;
    }
}
