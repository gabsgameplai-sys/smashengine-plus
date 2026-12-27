// ult_ft_edge_art.h — Sephiroth's Flare 2. Included at the end of ult_article.h (research/ultimate/status_interpreter.md section 51b).
//
// WEAPON_KIND_EDGE_FLAREDUMMY (586): made on the fighter a Flare (the flame of the side special, kind 584) hits, follows the victim's waist and counts the orbit out;
// WEAPON_KIND_EDGE_FLARE2 (585): the ball that circles the dummy (claim ult.edge.flare2).
// WEAPON_EDGE_FLAREDUMMY_STATUS_KIND_FLY 0 / TRY 1; WEAPON_EDGE_FLARE2_STATUS_KIND_PRE 0 / FLY 1 / REF 2 / TRY 3 / EXP 4 / END 5.
enum {
    ULT_WK_EDGE_FLAREDUMMY = 586, ULT_WK_EDGE_FLARE2 = 585,
    ULT_WS_FDUM_FLY = 0, ULT_WS_FDUM_TRY = 1,
    ULT_WS_FL2_PRE = 0, ULT_WS_FL2_FLY = 1, ULT_WS_FL2_REF = 2, ULT_WS_FL2_TRY = 3, ULT_WS_FL2_EXP = 4, ULT_WS_FL2_END = 5,
};
