// ult_ft_jack_art.h — Joker's Arsene (research/ultimate/status_interpreter.md section 48b). Included at the end of ult_article.h.
#pragma once

// WEAPON_KIND_JACK_DOYLE 0x1EC, made by the summon (FighterSpecializer_Jack::check_doyle_summon_dispatch: Article.generate(0, ..); FIGHTER_JACK_GENERATE_ARTICLE_DOYLE 0).
// WEAPON_JACK_DOYLE_STATUS_KIND_ENTRY 0 / LEAVE 1 / DISAPPEAR 2 / FOLLOW 3 (the others: the specials' stances, 4 .. 11)
enum { ULT_WK_JACK_DOYLE = 0x1EC, ULT_JACK_ARTICLE_DOYLE = 0, ULT_WS_DOYLE_ENTRY = 0, ULT_WS_DOYLE_LEAVE = 1, ULT_WS_DOYLE_DISAPPEAR = 2, ULT_WS_DOYLE_FOLLOW = 3,
       ULT_WS_DOYLE_SPECIAL_S = 4, ULT_WS_DOYLE_SPECIAL_LW = 5, ULT_WS_DOYLE_SPECIAL_LW_COUNTER = 6, ULT_WS_DOYLE_SPECIAL_LW_REFLECTOR = 7, ULT_WS_DOYLE_SPECIAL_HI = 8, ULT_WS_DOYLE_SPECIAL_HI_END = 9 };

// FIGHTER_JACK_STATUS_KIND_SUMMON (native in the game, the sim's own status: motion `summon`, then the wait; claim ult.jack.summon-status)
enum { ULT_ST_JACK_SUMMON = 0x1E1 };
// ult_ft_jack.c: Joker's Rebellion Gauge and the summon (the per-frame step of the fighter, the natives' bodies)
void ult_jack_frame(World *w, Entity *e);
void ult_jack_setup(World *w, Entity *e);
// the article's side: his life ran out, the fighter's flag END goes up
void ult_jack_doyle_end(World *w, Entity *owner);
// the damage he takes fills the gauge (claim ult.jack.rebel-damage-fill); a KO restarts it (claim ult.jack.rebel-rebirth)
void ult_jack_damage_taken(World *w, Entity *e, const Entity *atk, f32 taken);
void ult_jack_ko(World *w, Entity *e);
void ult_jack_after_main(World *w, Entity *e);   // the passive gain, after the status's main
// the motion the game plays for the one a special asks for while Arsene is out (claim ult.jack.doyle-motion)
u64 ult_jack_arsene_motion(World *w, Entity *e, u64 h);
// the status a lua change_status(to) really goes to for Joker with Arsene out (claim ult.jack.doyle-hi2)
s32 ult_jack_status_redirect(World *w, Entity *e, s32 to);
bool ult_jack_guard(World *w, Entity *e);
bool ult_jack_reflecting(World *w, Entity *e);   // (SPECIAL_LW2_REFLECTOR with Arsene out: ult.jack.guard-reflect)
bool ult_jack_guard_is_end(World *w, Entity *e);   // (Tetrakarn leaves at the motion's cancel frame: ult.jack.guard-end)   // (Tetrakarn / Makarakarn: SPECIAL_LW with Arsene out)
