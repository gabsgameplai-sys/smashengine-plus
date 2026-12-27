// The critical hit's cut-in (wave 38a, claim ult.hit.critical-cutin): included by ult_damage.c.
//
// Some moves (Falcon Punch, Warlock Punch, the Master's down hit, Hero's critical smash, Luigi's sweet spot, the full Jet Hammer ...) ask the camera for a "critical" cut-in when they
// hit: the request carries the move's own critical_frame and critical_slow_rate (its param group), and a counter that starts at critical_frame - 1 and drops by
// the slow rate each tick (by 1 once it is not above the rate) ends the cut-in at 0: that tick the victim's stop is cut short and the
// attacker's motion runs on. Elapsed ticks: Falcon Punch (40, rate 2) 20, Warlock Punch and the Master's down hit (40, rate 4) 12, Luigi (35, 4) 10, Kirby's full hammer (30, 2) 15.
// The request is made for every hit of the move whatever the knockback (a knock-out is not needed: wave 55b). The game's own gate (main+0x696720): the hit record is a fighter hit
// (or kind 2 with the 8th argument), HitModule::get_status of the hit part is NORMAL, the victim is not guarding (status 28) unless the 8th argument says so; the manager must not be
// running a cut-in already.
// ref: Eden write watch on the cut-in manager (FighterCutInManager, +0xF4 slow rate, +0xF8 frames, +0x1D0 the counter); the probe's @cutin logs every call of the request.

// One row per caller of the request (main+0x696720, claim ult.hit.critical-cutin lists the sites): the fighter, the status range its hit callback tests (0 / 0: any), the
// param group it names, and the work flags (status 0x21.., instance 0x20..) and the playing motion it also requires (0 / NULL: none).
typedef struct CriticalMove { const char *fighter; s32 lo, hi; const char *group; u32 flag, flag2; const char *motion; } CriticalMove;
static const CriticalMove kCriticalMoves[] = {
    { "captain", 476, 476, "param_special_n", 0, 0, NULL },
    { "captain", 54, 54, "param_attack_air_f", 0x2100000F, 0, "attack_air_f" },   // (the Knee of Justice's sweet spot)
    { "ganon", 476, 476, "param_special_n", 0, 0, NULL },
    { "ganon", 481, 481, "param_special_n", 0, 0, NULL },
    { "master", 479, 479, "param_special_lw", 0, 0, NULL },
    { "brave", 0, 0, "param_critical", 0x200000E6, 0, NULL },   // (any status: the critical smash's flag from lot_critical)
    { "purin", 479, 479, "param_special_lw", 0, 0, NULL },
    { "luigi", 478, 478, "param_special_hi", 0x21000012, 0, NULL },
    { "ness", 485, 488, "param_special_hi", 0x21000012, 0, NULL },
    { "lucas", 485, 488, "param_special_hi", 0x21000014, 0, NULL },
    { "kirby", 507, 507, "param_special_s", 0x2100000F, 0, NULL },
    { "dedede", 515, 515, "param_special_lw", 0x2100000E, 0, NULL },
    { "wario", 479, 479, "param_special_lw", 0x2100000F, 0, NULL },
    { "gamewatch", 487, 487, "param_special_lw", 0, 0, NULL },
    { "ike", 484, 484, "param_special_n", 0, 0, NULL },
    { "gaogaen", 47, 47, "param_special_lw", 0x200000E8, 0, NULL },   // (Revenge: the smashes and three specials)
    { "gaogaen", 50, 50, "param_special_lw", 0x200000E8, 0, NULL },
    { "gaogaen", 53, 53, "param_special_lw", 0x200000E8, 0, NULL },
    { "gaogaen", 483, 483, "param_special_s", 0x200000E8, 0, NULL },
    { "gaogaen", 490, 490, "param_special_hi", 0x200000E8, 0, NULL },
    { "littlemac", 47, 47, "param_attack4", 0x200000EC, 0, NULL },
    { "littlemac", 50, 50, "param_attack4", 0x200000EC, 0, NULL },
    { "littlemac", 53, 53, "param_attack4", 0x200000EC, 0, NULL },
    { "roy", 485, 486, "param_special_n", 0, 0, NULL },
    { "chrom", 485, 486, "param_special_n", 0, 0, NULL },
    { "cloud", 478, 478, "param_special_hi", 0x21000019, 0x200000E2, NULL },   // (Limit Break)
    { "cloud", 482, 482, "param_special_s", 0x21000011, 0x200000E2, NULL },
    { "cloud", 479, 479, "param_special_lw", 0x2100000C, 0x200000E2, NULL },
};

static bool ult_critical_flag(const UltExt *x, u32 id)
{
    bool b = false;
    return id == 0 || (ult_wk_get_flag(x, id, &b) && b);
}

static void ult_critical_cutin_start(World *w, Entity *e, s32 ai, s32 source, f32 kb, bool crouch)
{
    UltExt *x = ult_ext(e);
    x->ko_cut = 0;
    x->ko_atk = 0;
    if (source != SM_HSRC_HIT || ai < 0 || ai >= w->nentities) return;
    bool by_article = w->entities[ai].kind == SM_KIND_ARTICLE;
    if (by_article) ai = article_credit(w, ai);   // (the Master's axe hits for its owner)
    if (ai < 0 || ai >= w->nentities || w->entities[ai].kind != SM_KIND_FIGHTER) return;
    Entity *a = &w->entities[ai];
    UltExt *ax = ult_ext(a);
    const char *name = ult_char(w, a)->base.name;
    if (by_article && strcmp(name, "master")) return;   // (the other callers belong to the fighter's own hit callback; only the Master's axe asks through its owner, sp_master_dhit)
    for (size_t i = 0; i < sizeof kCriticalMoves / sizeof kCriticalMoves[0]; i++) {
        const CriticalMove *m = &kCriticalMoves[i];
        if (strcmp(name, m->fighter) || (m->hi && (ax->status < m->lo || ax->status > m->hi))) continue;
        if (!ult_critical_flag(ax, m->flag) || !ult_critical_flag(ax, m->flag2) || (m->motion && ax->motion != H(m->motion))) continue;
        s32 frames = (s32)ult_param_hash(w, a, H(m->group), H("critical_frame"));
        s32 rate = (s32)ult_param_hash(w, a, H(m->group), H("critical_slow_rate"));
        // (the request is made for every hit of the move that passes the gate, a knock-out or not: a Falcon Punch at 129 knockback on Bowser and the Super Jump Punch's sweet spot at 116 on Fox are cut
        // as the 137 and 165 ones are, Hero's critical up smash at 80; a crouch cancel's stop of 19 ends before the cut-in's 20th tick, sp_captain_ko_punchcr)
        (void)kb;
        (void)crouch;
        if (frames <= 1 || rate <= 0 || x->stop_damage <= 0) return;
        s32 c = frames - 1, n = 0;
        while (c > 0 && n < 250) { c = c > rate ? c - rate : c - 1; n++; }
        x->ko_cut = (u8)n;
        if (by_article) x->ko_atk = (u8)(ai + 1);   // (an article's hit: the owner's stop is cut with the victim's, not released earlier)
        else ax->ko_cut = (u8)(0x80 | (n > rate - 2 ? n - (rate > 2 ? rate - 2 : 0) : 0));   // (the attacker counts the cut-in down on its own, whichever of the two the tick reaches first)
        return;
    }
}

// ko_cut of the attacker: 0x80 | k counts k ticks to its release (the cut-in's end less rate - 2 ticks); 0xFE the release tick (its status runs, the motion takes half a step; the next tick the motion resumes
// from where the stop began), 0xFF the rest of its stop's count
static void ult_critical_cutin_tick(World *w, Entity *e)
{
    (void)w;
    UltExt *x = ult_ext(e);
    if (x->ko_cut == 0 || x->ko_cut == 255) return;
    if (x->ko_cut == 0xFE) { x->stop_resume = 1; x->ko_cut = 255; return; }
    if (x->ko_cut & 0x80) {
        if (x->stop_hit <= 0) { x->ko_cut = 0; return; }
        if (--x->ko_cut > 0x80) return;
        x->ko_cut = 0xFE;
        x->stop_hit_total = 0;
        x->nana_slow_last = 0.5F * x->rate;
        return;
    }
    if (x->stop_damage <= 0) { x->ko_cut = 0; return; }
    if (--x->ko_cut > 0) return;
    x->stop_damage = 1;   // the cut-in ends: this tick's count takes the victim's stop to 0
    if (x->ko_atk > 0 && x->ko_atk <= w->nentities) {
        UltExt *ax = ult_ext(&w->entities[x->ko_atk - 1]);
        ax->stop_hit = 0;
        ax->stop_hit_total = 0;
    }
}
