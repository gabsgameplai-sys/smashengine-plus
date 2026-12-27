// ult_ft_snake_art_defs.inc — the UltWeaponDef rows of wave 11c (research/ultimate/status_interpreter.md section 27c). Included by ult_article.c after the kWeaponsPtrainer table.
static const UltWeaponDef kWeaponsSnake[] = {
    // Snake's Cypher and C4 (claims ult.snake.c4-*, ult.snake.cypher-*; sp_snake_art): both ride his hand joint
    { ULT_WK_SNAKE_CYPHER, "snake", ULT_SNAKE_ARTICLE_CYPHER, "snake_cypher", "snake_cypher", SM_ARTF_PIERCE, "param_cypher", 0.0F },
    { ULT_WK_SNAKE_C4, "snake", ULT_SNAKE_ARTICLE_C4, "snake_c4", "snake_c4", 0, "param_c4", 0.0F },
    // the C4 detonator in his hand during the explosion (claim ult.snake.c4-switch)
    { ULT_WK_SNAKE_C4_SWITCH, "snake", ULT_SNAKE_ARTICLE_C4_SWITCH, "snake_c4_switch", "snake_c4_switch", 0, NULL, 0.0F },
    // the Nikita launcher on his shoulder (claim ult.snake.nikita-launcher; the missile is the wave 5 article)
    { ULT_WK_SNAKE_NIKITA, "snake", ULT_SNAKE_ARTICLE_NIKITA_LAUNCHER, "snake_nikita", "snake_nikita", 0, NULL, 0.0F },
};
