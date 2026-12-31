// art_draw.c — which weapon model the draw layer picks (ult_vfx_models.h; no game data): the agent rule (claim ult.model.agent-folder), its
// exclusions, the joint links drawn as worn models (claim ult.model.link-turn), the Crash Bomber's turn and the owner's preload list (PB-U-ARTDRAW).
#include "../ult_vfx_models.h"

#include <stdio.h>
#include <string.h>

#include "../ult_article.h"
#include "../ult_article_tier1.h"
#include "../ult_ft_krool_art.h"
#include "../ult_ft_duckhunt_art_gunman.h"
#include "sm_world.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *agent(s32 kind, char *own)
{
    own[0] = 0;
    return ult_wmodel_agent_model(kind, own, 32);
}

int main(void)
{
    char own[32];
    const char *a;
    // the agent rule: <owner>_<article> -> fighter/<owner>/model/<article>
    a = agent(ULT_WK_ROCKMAN_CRASHBOMB, own);
    CHECK(a && !strcmp(a, "crashbomb") && !strcmp(own, "rockman"));
    a = agent(ULT_WK_KROOL_CROWN, own);
    CHECK(a && !strcmp(a, "crown") && !strcmp(own, "krool"));
    a = agent(ULT_WK_INKLING_ROLLER, own);
    CHECK(a && !strcmp(a, "roller") && !strcmp(own, "inkling"));
    a = agent(ULT_WK_SNAKE_C4, own);   // (no longer a held row: the weapon itself is drawn)
    CHECK(a && !strcmp(a, "c4"));
    // excluded kinds and kinds without a def
    a = agent(ULT_WK_DH_GUNMAN, own);   // (Duck Hunt's gunman: drawn since PB-U-GLOW, one figure and pose: below)
    CHECK(a && !strcmp(a, "gunman") && !strcmp(own, "duckhunt"));
    CHECK(agent(ULT_WK_MARIO_PUMP_WATER, own) == NULL);   // (drawn by the effect path)
    CHECK(!ult_wmodel_agent_drawn(-5) && agent(-5, own) == NULL);
    // a row of kModels keeps its own path (the rule is the fallback only: models.c asks ult_wmodel_model first)
    CHECK(ult_wmodel_model("samus", ULT_WK_SAMUS_MISSILE) && !strcmp(ult_wmodel_model("samus", ULT_WK_SAMUS_MISSILE), "missile"));
    // the Crash Bomber's drill along its facing
    CHECK(ult_wmodel_up_forward(ULT_WK_ROCKMAN_CRASHBOMB));
    CHECK(!ult_wmodel_up_forward(ULT_WK_KROOL_CROWN));
    {   // the Wild Gunman's figure by his kind, his pose by his status (claim ult.duckhunt.gunman-model); the thrown axe's / cross's turn (claim ult.simon.axe-roll)
        static Entity e;
        memset(&e, 0, sizeof e);
        UltArticle *pa = ult_art(&e);
        e.kind = SM_KIND_ARTICLE, e.art.kind = ULT_WK_DH_GUNMAN, pa->pkw[1] = 2, pa->status = ULT_WS_GUNMAN_READY;
        CHECK(ult_wmodel_vis_prefix(&e) && !strcmp(ult_wmodel_vis_prefix(&e), "Kurohuku_A"));
        pa->pkw[1] = 4, pa->status = ULT_WS_GUNMAN_SHOOT;
        CHECK(!strcmp(ult_wmodel_vis_prefix(&e), "Boss_B"));
        pa->pkw[1] = 0, pa->status = ULT_WS_GUNMAN_DEAD;
        CHECK(!strcmp(ult_wmodel_vis_prefix(&e), "Hige_C"));
        e.art.kind = ULT_WK_KROOL_CROWN;
        CHECK(ult_wmodel_vis_prefix(&e) == NULL);
        CHECK(ult_wmodel_ghost_alpha(&e) == 1.0F);
        {   // the items a special puts in the hand: on HaveR while HAVED (2), their own model after (claim ult.model.held-items)
            UltWmodelWorn wn;
            e.art.kind = ULT_WK_SIMON_HOLYWATER, pa->status = 2;
            CHECK(ult_wmodel_worn_now(&e, &wn) && !strcmp(wn.article, "item:simonholywater") && !strcmp(wn.joint, "haver") && wn.rest);
            e.art.kind = ULT_WK_SHEIK_BURSTGRENADE;
            CHECK(ult_wmodel_worn_now(&e, &wn) && !strcmp(wn.article, "item:explosionbomb"));
            pa->status = 5;   // (thrown)
            CHECK(!ult_wmodel_worn_now(&e, &wn) && !strcmp(ult_wmodel_model(NULL, ULT_WK_SHEIK_BURSTGRENADE), "item:explosionbomb"));
            CHECK(!strcmp(ult_wmodel_model(NULL, ULT_WK_RICHTER_HOLYWATER), "item:simonholywater"));
        }
        e.art.kind = ULT_WK_ELIGHT_BUNSHIN;   // (Photon Edge's clone: see-through, claim ult.elight.bunshin-model)
        CHECK(ult_wmodel_ghost_alpha(&e) > 0.0F && ult_wmodel_ghost_alpha(&e) < 1.0F);
        a = agent(ULT_WK_ELIGHT_BUNSHIN, own);
        CHECK(a && !strcmp(a, "bunshin") && !strcmp(own, "elight"));
        f32 deg = 0.0F, piv[3];
        e.art.kind = ULT_WK_RICHTER_AXE, pa->status = 1, pa->pkf[0] = -84.0F, e.posture.facing = -1, e.posture.pos.x = 10.0F, e.posture.pos.y = 20.0F;
        CHECK(ult_sx_roll(&e, &deg, piv) && deg == -84.0F && piv[0] == 8.5F && piv[1] == 27.0F);   // (the pivot 1.5 along the facing, 7 up)
        e.art.kind = ULT_WK_SIMON_CROSS;
        CHECK(ult_sx_roll(&e, &deg, piv) && piv[0] == 10.0F && piv[1] == 20.0F);   // (the cross about its centre)
        pa->status = 0;
        CHECK(!ult_sx_roll(&e, &deg, piv));   // (in the hand: HAVED)
    }
    // joint links: drawn as worn models on the owner's hand, by the link joint's rest place; the C4 only while in the hand (START)
    {
        static Entity e;
        memset(&e, 0, sizeof e);
        UltArticle *pa = ult_art(&e);
        UltWmodelWorn wn;
        e.art.kind = ULT_WK_SNAKE_NIKITA;
        CHECK(ult_wmodel_worn_now(&e, &wn) && !strcmp(wn.article, "nikita") && !strcmp(wn.joint, "haver") && !strcmp(wn.attach, "have") && wn.rest);
        e.art.kind = ULT_WK_SNAKE_CYPHER, pa->status = ULT_WS_CYP_ATTACH;
        CHECK(ult_wmodel_worn_now(&e, &wn) && !strcmp(wn.attach, "haverb"));
        pa->status = ULT_WS_CYP_DETACH;
        CHECK(!ult_wmodel_worn_now(&e, &wn));
        e.art.kind = ULT_WK_SNAKE_C4, pa->status = ULT_WS_C4_START;
        CHECK(ult_wmodel_worn_now(&e, &wn));
        pa->status = ULT_WS_C4_LAND;
        CHECK(!ult_wmodel_worn_now(&e, &wn));
        e.art.kind = ULT_WK_MARIO_PUMP;   // (a worn row of before: its attach as the motion poses it)
        CHECK(ult_wmodel_worn_now(&e, &wn) && !wn.rest);
    }
    // the items the moves make: the item folders (claim ult.model.item-weapons); the Pikmin's five colours preload (claim ult.model.pikmin-colours)
    CHECK(ult_wmodel_model(NULL, ULT_WK_PEACH_DAIKON) && !strcmp(ult_wmodel_model(NULL, ULT_WK_PEACH_DAIKON), "item:peachdaikon"));
    CHECK(!strcmp(ult_wmodel_model(NULL, ULT_WK_WARIO_BIKE_ITEM), "item:wariobike") && !strcmp(ult_wmodel_model(NULL, ULT_WK_ROCKMAN_METALBLADE), "item:metalblade"));
    {
        const char *pre[16];
        CHECK(ult_wmodel_preload("pikmin", pre) == 5 && !strcmp(pre[0], "r") && !strcmp(pre[4], "v"));
    }
    // the script articles' skip list: a vehicle and row-drawn held articles (Dedede's Jet Hammer has a held row since PT-U-MISC1, claim ult.dedede.jethammer-model)
    CHECK(ult_wmodel_script_skip("fox", "arwing") != NULL);
    CHECK(ult_wmodel_script_skip("link", "bow") != NULL);
    CHECK(ult_wmodel_script_skip("dedede", "jethammer") != NULL);
    // the preload names the agent rule's folders of the owner
    {
        const char *pre[16];
        u32 n = ult_wmodel_preload("krool", pre);
        int crown = 0;
        for (u32 i = 0; i < n; i++) crown |= !strcmp(pre[i], "crown");
        CHECK(n > 0 && n <= 16 && crown);
    }
    // the entrance's props (ENTRY1228): Villager's house turned as a fighter is (claim ult.entry.house-turn); Diddy Kong's Rocketbarrels in his win_2 on
    // his Shaft, Ganondorf's sword still in his right hand (claim ult.diddy.barreljet-win2)
    CHECK(ult_wmodel_flip(ULT_WK_MURABITO_HOUSE));
    CHECK(ult_wmodel_script_hand("diddy", "barreljet") && !strcmp(ult_wmodel_script_hand("diddy", "barreljet"), "shaft"));
    CHECK(ult_wmodel_script_hand("ganon", "sword") && !strcmp(ult_wmodel_script_hand("ganon", "sword"), "haver"));
    CHECK(ult_wmodel_script_hand("diddy", "gun") == NULL);
    {   // ULT-ENTRY-FX (claims ult.entry.props-gate-luma, ult.mariod.entry-capsuleblock): the live entrance's props by fighter. Palutena's gate and Dr. Mario's
        // pill stack are made; Rosalina's Luma is her companion body, never a second, model-only one; the pill stack keeps the facing-right frame
        CHECK(ult_article_entry_agent("palutena", 0) && !strcmp(ult_article_entry_agent("palutena", 0), "palutena_gate") && !ult_article_entry_agent("palutena", 1));
        CHECK(ult_article_entry_agent("mariod", 0) && !strcmp(ult_article_entry_agent("mariod", 0), "mariod_capsuleblock"));
        CHECK(!ult_article_entry_agent("rosetta", 0));
        CHECK(ult_wmodel_right_frame(0x100DB) && !ult_wmodel_right_frame(0x1001A));
    }
    if (fails) return 1;
    printf("ultimate_art_draw: ok\n");
    return 0;
}
