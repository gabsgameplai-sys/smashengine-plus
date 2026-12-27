// rf_games.c — the rhythm fight's games (rhythmfight_game.h): one line per game, in MGAME order. Adding a game: its rf_<game>.c, its line
// here, its tests (research/ui/rhythm_fight.md §16).
#include "rhythmfight_game.h"

static const RfGameOps *const kGames[] = {
    &rf_game_ssb64,
    &rf_game_melee,
    &rf_game_brawl,
    &rf_game_sm4sh,
    &rf_game_ultimate,
};

const RfGameOps *const *rf_game_list(u32 *n)
{
    *n = (u32)(sizeof kGames / sizeof kGames[0]);
    return kGames;
}

const RfGameOps *rf_game_ops(u32 sm_game)
{
    for (size_t i = 0; i < sizeof kGames / sizeof kGames[0]; i++)
        if (kGames[i]->game == sm_game) return kGames[i];
    return NULL;
}

const RfGameOps *rf_game_ops_mgame(s32 mgame)
{
    for (size_t i = 0; i < sizeof kGames / sizeof kGames[0]; i++)
        if ((s32)kGames[i]->mgame == mgame) return kGames[i];
    return NULL;
}
