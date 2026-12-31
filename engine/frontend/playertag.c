// playertag.c — when the player's tag shows over a fighter (playertag.h).
#include "playertag.h"
#include "brawl_game.h"
#include "melee_game.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"
#include "sm_player.h"
#include "sm_split.h"
#include "sm_start.h"
#include "sm_xhit.h"
#include "ssb64_game.h"
#include "ult_game.h"
#include "ult_status.h"
#include "ult_vfx_pbn2.h"

// The fighter's body is not drawn now (each game's own hide, as models.c reads it): SSB64's fp->is_invisible (Yoshi's egg,
// Kirby's mouth), Melee's Fighter.invisible (Farore's Wind, Vanish), Brawl's script hide (0B 02: Meta Knight's Dimensional
// Cape), Smash 4's Visibility(0) and Sheik's Vanish (S4_HIDE_BODY) or an inhale's victim, Ultimate's VisibilityModule::
// set_whole(false) (Sheik's Vanish, Farore's Wind, Dimensional Cape; not Kirby's Stone, whose stone shows in his place) or
// its unseen bodies (Yoshi's egg, a form change's limbo, an Inhale's victim), and another game's Inhale holding it.
bool player_body_hidden(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    if (xg_hold_hidden(w, e)) return true;
    switch (e->game) {
    case SM_GAME_SSB64: return ((const SSB64Ext *)e->game_ext)->is_invisible != 0;
    case SM_GAME_MELEE: return melee_cext(e)->invisible != 0;
    case SM_GAME_BRAWL: return brawl_cext(e)->hidden != 0;
    case SM_GAME_SM4SH: return (sm4sh_cext(e)->item_hide & S4_HIDE_BODY) || sm4sh_inhale_hidden(w, e);
    case SM_GAME_ULTIMATE: {
        if (ult_body_unseen(e)) return true;
        const UltChar *c = ult_char(w, e);
        const bool stone = c && c->base.name && !strcmp(c->base.name, "kirby") && ult_kirby_stone_shown(w, e) >= 0;
        return ult_cext(e)->vis_off && !stone;
    }
    default: return false;
    }
}

bool player_tag_shown(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || sm_entry_pending(w, e)) return false;
    if (!player_is_active(w, e)) return false;   // (a companion or a second body: Nana, Luma, a partner)
    // a Brawl fighter whose script turned its tag off (0C 25 Tag Display false: the arrivals by Arwing, pipe or bike)
    if (e->game == SM_GAME_BRAWL && brawl_cext(e)->tag_off) return false;
    if (player_body_hidden(w, e)) return false;
    const u8 c = split_class(w, e);
    return c != SM_SC_ENTRY && c != SM_SC_DEAD;
}
