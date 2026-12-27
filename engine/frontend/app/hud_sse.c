// hud_sse.c — the Subspace Emissary's enemy panel in the PvE mode (hud.h hud_sse): for each player, the last enemy it hit,
// with the enemy's name, its card and its hit points as the red bar, as the adventure's level interface shows it
// (brawl_advinfo.h; research/brawl/subspace.md §21). Presentation only: it reads the World (the enemies' hit points, their
// hittable pieces' hit records) and never writes it; its own state is the render thread's.
//
// The game's rules (sora_adv_stage stAdventureInfoEmZako, the DOL's IfAdvMngr / IfAdvZako; claims brawl.adv.zako-*):
// - a player's hit on an enemy (by a fighter, or a weapon or item it owns: m40:62a4 asks the attacker's owner) puts that enemy
//   on the player's panel and restarts the panel's hit animation (__1, 10 frames) and its counter (m40:1693c); the bosses and
//   the like are never shown (brawl_zako_kind_hidden)
// - every frame the panel shows the enemy's hit points as they are (no drain: the bar is set from LA-Float 1 and 3 each frame,
//   IfAdvZako::dispZako), the bar only while they are above 0
// - when the enemy dies the panel plays its defeat (__0, 31 frames) and goes (m40:16d64 -> IfAdvMngr::meleeMain); a panel no
//   one has hit for 300 frames goes at once (m40:16ac4)
// The game has two panels (its one or two players), top left, the second under the first; players 3 and 4 continue the
// column at the same spacing, clear of our player boxes along the bottom.
#include "hud.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brawl_advinfo.h"
#include "brawl_article.h"
#include "brawl_enemy.h"
#include "sm_piece.h"
#include "hudgame.h"
#include "ui.h"

#define SSE_PANELS 4
#define ZAKO_TIMEOUT 300   // m40:16ac4: the panel goes when its counter passes 300

typedef struct Track {
    u32 serial;            // the entity it was (Link.serial), 0 none
    f32 hp;
    PieceRec rec[SM_PIECE_RECS];
} Track;

typedef struct Panel {
    bool on, dying;
    s32 ent;
    u32 serial;
    s32 kind;
    u32 hit_tick, death_tick;
    f32 hp, max;           // as last seen (the defeat keeps them)
} Panel;

static BrawlZakoLayout s_lay;
static bool s_lay_tried, s_lay_ok;
static char s_name[256][40];
static bool s_name_tried[256];
static Track s_track[SM_MAX_ENTITIES];
static Panel s_panel[SSE_PANELS];
static u32 s_tick;
static bool s_any;

static const BrawlArtExt *enemy_of(const Entity *e)
{
    if (e->kind != SM_KIND_ARTICLE || e->game != SM_GAME_BRAWL) return NULL;
    const BrawlArtExt *x = brawl_cart(e);
    return x->code == BRAWL_ARTC_ENEMY && !x->en.wp ? x : NULL;
}

// Its hit points when full (Enemy's init m41:3e50: word 0 + word 1 x D; -1 none).
static f32 hp_max(const BrawlEnemy *en, const BrawlEnemyData *d)
{
    if (!d || d->param[0] == -1.0F) return -1.0F;
    if (d->param[1] == 0.0F) return d->param[0];
    return d->param[0] + d->param[1] * brawl_enemy_level_d(en, d);
}

// The player an attacking entity plays for: a fighter's port, else its owner's (a weapon, an item, a minion), -1 none.
static s32 attacker_port(const World *w, s32 idx)
{
    for (s32 hop = 0; hop < 8 && idx >= 0 && idx < w->nentities; hop++) {
        const Entity *e = &w->entities[idx];
        if (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) return e->fighter.port >= 0 && e->fighter.port < SSE_PANELS ? e->fighter.port : -1;
        if (enemy_of(e)) return -1;   // (another enemy's: a kill blow's flight)
        const Entity *o = world_entity((World *)w, e->link.owner);
        idx = o ? (s32)(o - w->entities) : -1;
    }
    return -1;
}

// Who landed the hit that took its hit points down this frame: a record its piece didn't hold last frame (else any it holds).
static s32 hit_port(const World *w, const Piece *p, const Track *t)
{
    s32 any = -1;
    for (s32 r = SM_PIECE_RECS - 1; p && r >= 0; r--) {
        const PieceRec *rc = &p->rec[r];
        if (rc->attacker < 0) continue;
        bool old = false;
        for (s32 q = 0; q < SM_PIECE_RECS && !old; q++)
            old = t->rec[q].attacker == rc->attacker && t->rec[q].serial == rc->serial && t->rec[q].group == rc->group;
        s32 port = attacker_port(w, rc->attacker);
        if (port < 0) continue;
        if (!old) return port;
        if (any < 0) any = port;
    }
    return any;
}

static void reset(void)
{
    memset(s_track, 0, sizeof s_track);
    memset(s_panel, 0, sizeof s_panel);
}

static void step(const World *w, u32 tick)
{
    s_any = false;
    for (s32 i = 0; i < w->nentities && i < SM_MAX_ENTITIES; i++) {
        const Entity *e = &w->entities[i];
        const BrawlArtExt *x = enemy_of(e);
        Track *t = &s_track[i];
        if (!x) {
            t->serial = 0;
            continue;
        }
        s_any = true;
        const Piece *p = x->en_piece >= 0 && x->en_piece < SM_MAX_PIECES && w->pieces.p[x->en_piece].used ? &w->pieces.p[x->en_piece] : NULL;
        if (t->serial == e->link.serial && x->en.alive && x->en.hp >= 0.0F && x->en.hp < t->hp) {
            s32 port = hit_port(w, p, t);
            if (port >= 0 && !brawl_zako_kind_hidden(x->en_kind)) {
                Panel *pn = &s_panel[port];
                *pn = (Panel){ true, false, i, e->link.serial, x->en_kind, tick, 0, 0.0F, 0.0F };
            }
        }
        t->serial = e->link.serial;
        t->hp = x->en.hp;
        if (p) memcpy(t->rec, p->rec, sizeof t->rec);
        else memset(t->rec, 0xFF, sizeof t->rec);
    }
    for (s32 k = 0; k < SSE_PANELS; k++) {
        Panel *pn = &s_panel[k];
        if (!pn->on) continue;
        if (pn->dying) {
            if (tick - pn->death_tick >= BRAWL_ZAKO_DEATH_FRAMES) pn->on = false;
            continue;
        }
        const Entity *e = pn->ent < w->nentities ? &w->entities[pn->ent] : NULL;
        const BrawlArtExt *x = e && e->link.serial == pn->serial ? enemy_of(e) : NULL;
        if (!x || !x->en.alive) {
            pn->dying = true, pn->death_tick = tick, pn->hp = 0.0F;
            continue;
        }
        if (tick - pn->hit_tick > ZAKO_TIMEOUT) {
            pn->on = false;
            continue;
        }
        pn->hp = x->en.hp;
        pn->max = hp_max(&x->en, brawl_enemy_edata(w, e));
    }
}

static const char *name_of(const World *w, const Panel *pn)
{
    s32 k = pn->kind & 0xFF;
    if (!s_name_tried[k]) {
        s_name_tried[k] = true;
        const BrawlEnemyData *d = brawl_enemy_data_of(w, pn->kind);
        if (!brawl_zako_name(brawl_zako_name_id(d), s_name[k], sizeof s_name[k])) snprintf(s_name[k], sizeof s_name[k], "ENEMY");
    }
    return s_name[k];
}

// Our own layout when the files don't give the game's (the same arrangement in round numbers).
static void fallback_layout(BrawlZakoLayout *l)
{
    memset(l, 0, sizeof *l);
    l->cam_dist = 136.5F, l->cam_fovy = 20.0F;
    l->loc[0][0] = (Vec2){ -25.0F, 16.0F }, l->loc[0][1] = (Vec2){ -23.0F, 8.0F };
    l->loc[1][0] = (Vec2){ -32.0F, 16.0F }, l->loc[1][1] = (Vec2){ -30.0F, 8.0F };
    l->enemy_n = (Vec2){ 0.0F, -2.0F }, l->bar_at = (Vec2){ -1.7F, -2.6F };
    l->bar_h0 = -0.4F, l->bar_h1 = 0.4F;
    l->img0 = (Vec2){ -2.9F, -2.1F }, l->img1 = (Vec2){ 2.1F, 2.1F };
    for (s32 f = 0; f < BRAWL_ZAKO_HIT_FRAMES; f++) memset(l->hit[f].mat, 255, 4), l->hit[f].card_a = 255;
    for (s32 f = 0; f < BRAWL_ZAKO_DEATH_FRAMES; f++) {
        memset(l->death[f].mat, 255, 4);
        u8 a = f < 26 ? 255 : (u8)(255 - 51 * (f - 25));
        l->death[f].mat[3] = l->death[f].card_a = a, l->death[f].dx = f < 24 ? 0.0F : -11.0F * (f32)(f - 24) / 6.0F;
    }
}

void hud_sse(const FSession *s, const HudView *v, UiDrawList *dl)
{
    if (s->st.phase != SESSION_MATCH) return;
    const World *w = &s->sim.world;
    if (w->tick < s_tick) reset();   // (a rewind, a new match)
    if (w->tick != s_tick || !s_any) step(w, w->tick);
    s_tick = w->tick;
    if (!s_any) return;
    if (!s_lay_tried) {   // (the files read once, at the first enemy: menu2/if_adv_mngr_en.pac)
        s_lay_tried = true;
        s_lay_ok = brawl_zako_layout_load(&s_lay);
        if (!s_lay_ok) fallback_layout(&s_lay);
    }
    const BrawlZakoLayout *l = &s_lay;
    f32 vw = v->ui_x1 - v->ui_x0, vh = v->ui_y1 - v->ui_y0;
    if (vw <= 0.0F || vh <= 0.0F) return;
    // the scene camera's plane at the panels: half its height in scene units fills half the view
    f32 half = l->cam_dist * tanf(l->cam_fovy * 0.5F * 0.017453292F), k = vh * 0.5F / half;
    f32 cx = (v->ui_x0 + v->ui_x1) * 0.5F, cy = (v->ui_y0 + v->ui_y1) * 0.5F;
    s32 wide = vw / vh > 1.55F ? 1 : 0;   // (the game's 16:9 places, else its 4:3 ones)
    s32 nplayers = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) nplayers += s->st.desc.slot[p].active ? 1 : 0;
    for (s32 p = 0; p < SSE_PANELS; p++) {
        const Panel *pn = &s_panel[p];
        if (!pn->on) continue;
        const s32 pfrom = dl->count;   // (noted and faded under the fighters: hudgame.h)
        Vec2 o = l->loc[wide][p < 2 ? p : 1];
        if (p >= 2) o.x += (f32)(p - 1) * (l->loc[wide][1].x - l->loc[wide][0].x), o.y += (f32)(p - 1) * (l->loc[wide][1].y - l->loc[wide][0].y);
        u32 t = w->tick - (pn->dying ? pn->death_tick : pn->hit_tick);
        BrawlZakoKey key = { 0.0F, 0.0F, { 255, 255, 255, 255 }, { 0, 0, 0 }, 255 };
        if (pn->dying) key = l->death[t < BRAWL_ZAKO_DEATH_FRAMES ? t : BRAWL_ZAKO_DEATH_FRAMES - 1];
        else if (t < BRAWL_ZAKO_HIT_FRAMES) key = l->hit[t];
        Vec2 en = { o.x + l->enemy_n.x + key.dx, o.y + l->enemy_n.y + key.dy };
        // the card in its frame (multiplied by the frame's material colour), then the flash (the TEV konst colour, added in the
        // game: here the white shape laid over at that strength)
        f32 x0 = cx + (en.x + l->img0.x) * k, y0 = cy - (en.y + l->img1.y) * k;
        f32 pw = (l->img1.x - l->img0.x) * k, ph = (l->img1.y - l->img0.y) * k;
        u8 a = key.mat[3] < key.card_a ? key.mat[3] : key.card_a;
        if (s_lay_ok) {
            uidl_image(dl, x0, y0, pw, ph, UI_IMG_BRAWL_ZAKO_PANEL(pn->kind), ui_rgba(key.mat[0], key.mat[1], key.mat[2], a), 0);
            u8 km = key.konst[0] > key.konst[1] ? key.konst[0] : key.konst[1];
            km = km > key.konst[2] ? km : key.konst[2];
            if (km) {
                u32 ka = (u32)km * a / 255u;
                uidl_image(dl, x0, y0, pw, ph, UI_IMG_BRAWL_ZAKO_LIT(pn->kind),
                           ui_rgba((u8)(key.konst[0] * 255u / km), (u8)(key.konst[1] * 255u / km), (u8)(key.konst[2] * 255u / km), (u8)ka), 0);
            }
        } else {
            uidl_rect(dl, x0 + pw * 0.08F, y0, pw * 0.84F, ph, ui_rgba(225, 225, 230, a));
            uidl_rect(dl, x0 + pw * 0.2F, y0 + ph * 0.12F, pw * 0.6F, ph * 0.76F, ui_rgba(60, 60, 80, a));
        }
        // the bar: rightN at hp tan(rad(int(45 hp / max))) / 1.5 from its left end (IfAdvZako::dispZako), only while hp > 0
        if (!pn->dying && pn->hp > 0.0F && pn->max > 0.0F) {
            s32 deg = (s32)(45.0F * (pn->hp / pn->max));
            if (deg > 89) deg = 89;
            f32 len = pn->hp * tanf(0.017453292F * (f32)deg) / 1.5F;
            Vec2 b = { en.x + l->bar_at.x + l->bar_lead, en.y + l->bar_at.y };
            f32 bx = cx + b.x * k, by = cy - (b.y + l->bar_h1) * k, bw = len * k, bh = (l->bar_h1 - l->bar_h0) * k;
            if (bw > 0.0F) {
                if (s_lay_ok) {
                    uidl_image(dl, bx, by, bw, bh, UI_IMG_BRAWL_ZAKO_BAR, 0xFFFFFFFFu, 0);
                } else {
                    uidl_rect(dl, bx, by, bw, bh * 0.6F, ui_rgba(235, 30, 30, 255));
                    uidl_rect(dl, bx, by + bh * 0.6F, bw, bh * 0.4F, ui_rgba(20, 10, 10, 255));
                }
            }
        }
        // the name at the panel's root (it stays put while the card shakes or flies off): black, edged light grey (MuMsg's font colour
        // and its 221 grey edge, IfAdvZako::dispZako), in our UI face; its place and size as the recording shows them beside the card
        // (its capitals 1.2 units tall on a line 0.1 over the frame's top, starting 1.44 right of the frame's top-left corner: the
        // game's message layout is not read)
        const char *nm = name_of(w, pn);
        f32 th = 1.2F * k, tx = cx + (o.x + l->enemy_n.x + l->img0.x + 1.44F) * k, ty = cy - (o.y + l->enemy_n.y + l->img1.y + 1.3F) * k;
        f32 e = 0.12F * k, e2 = 0.03F * k;
        for (s32 d = 0; d < 8; d++) {
            static const s8 kDir[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
            uidl_text_face(dl, UI_FACE_BODY, tx + e * (f32)kDir[d][0], ty + e * (f32)kDir[d][1], th, ui_rgba(221, 221, 221, 255), nm);
        }
        for (s32 d = 0; d < 5; d++)   // (a heavier black, nearer the game's bold letters)
            uidl_text_face(dl, UI_FACE_BODY, tx + (d == 1 ? -e2 : d == 2 ? e2 : 0.0F), ty + (d == 3 ? -e2 : d == 4 ? e2 : 0.0F), th, ui_rgba(0, 0, 0, 255), nm);
        // whose panel (the game has at most two, in a known order; with more players the port's tag)
        if (nplayers > 1) {
            char tag[4];
            snprintf(tag, sizeof tag, "P%d", (int)p + 1);
            f32 gh = 0.9F * k;
            uidl_text(dl, tx - uidl_text_w(tag, gh) - 0.4F * k, ty + th - gh, gh, ui_player_color(p), tag);
        }
        hudgame_note_dl(HG_FADE_SSE + p, dl, pfrom);
    }
}

// --- the bosses' gauge ---------------------------------------------------------------------------------------------------
// The boss fight's gauge as the adventure's level interface draws it (brawl_advinfo.h BrawlBossLayout; research/brawl/tabuu.md §18;
// claims brawl.adv.boss-*), top left: the boss's icon in its frame, the name beside it and the long red bar over both. The game's rules
// (sora_adv_stage stAdventureInfoEmBoss m40:15f74, the DOL's IfAdvBoss):
// - shown from the fight's first frame, rising into place over 8 frames (the locator's frames)
// - every frame the bar is set from his hit points, 50 hp / max units long (no drain, no trailing segment), only while hp > 0
// - a hit plays the panel's hit animation (14 frames: the icon pulses and shakes, its frame and the icon flash red)
// - his defeat plays the fade (60 frames: the icon and its frame fade, the name stays), then the gauge goes
// Render-side state only: it reads the World (his kind and hit points) and never writes it; a hit is his hit points dropping between
// rendered frames (the game's is the stage's damage notice: m40:16634).

static BrawlBossLayout s_boss_lay;
static bool s_boss_tried, s_boss_ok;
static char s_boss_name[64][40];
static bool s_boss_name_tried[64];
static struct {
    u32 last_tick, shown_tick, hit_tick, death_tick;
    bool shown, hit, dying;
    f32 hp, max;
} s_boss;

bool hud_sse_boss(const FSession *s, const HudView *v, UiDrawList *dl)
{
    const World *w = &s->sim.world;
    f32 hp = 0.0F, max = 0.0F;
    s32 phase = brawl_boss_phase(w, &hp, &max), kind = brawl_boss_kind(w);
    if (phase == BRAWL_BOSS_NONE || kind < 0 || kind > 0x3F || !brawl_boss_kind_gauged(kind)) {
        s_boss.shown = false;
        return false;
    }
    if (!s_boss_tried) {   // (the files read once, at the first boss: menu2/if_adv_mngr_en.pac)
        s_boss_tried = true;
        s_boss_ok = brawl_boss_layout_load(&s_boss_lay);
    }
    if (!s_boss_ok) return false;   // (the caller draws its plain bar)
    const BrawlBossLayout *l = &s_boss_lay;
    u32 tick = w->tick;
    if (!s_boss.shown || tick < s_boss.last_tick) {   // (the first frame, a new match, a rewind)
        memset(&s_boss, 0, sizeof s_boss);
        s_boss.shown = true, s_boss.shown_tick = tick, s_boss.hp = hp;
    }
    bool dead = phase >= BRAWL_BOSS_DEFEATED || hp <= 0.0F;
    if (dead && !s_boss.dying) s_boss.dying = true, s_boss.death_tick = tick;
    if (!dead && hp < s_boss.hp) s_boss.hit = true, s_boss.hit_tick = tick;
    if (!dead) s_boss.hp = hp, s_boss.max = max;
    s_boss.last_tick = tick;
    // (the panel's animations show their frame t + 1 on the frame they start: the game's counter and the model's own step, as the
    // recording's frames have them)
    u32 dt = s_boss.dying ? tick - s_boss.death_tick + 1u : 0u;
    if (s_boss.dying && dt >= BRAWL_BOSS_DEATH_FRAMES) return true;   // (gone: IfAdvBoss::main takes it off after 60)
    f32 vw = v->ui_x1 - v->ui_x0, vh = v->ui_y1 - v->ui_y0;
    if (vw <= 0.0F || vh <= 0.0F) return true;
    // the scene camera's plane at the gauge: its height fills the view's, its width (the scene's own aspect) the view's width
    s32 wide = vw / vh > 1.55F ? 1 : 0;   // (the game's 16:9 places and camera, else its 4:3 ones)
    f32 half = l->cam_dist * tanf(l->cam_fovy * 0.5F * 0.017453292F);
    f32 ky = vh * 0.5F / half, kx = vw * 0.5F / (half * l->cam_aspect[wide]);
    f32 cx = (v->ui_x0 + v->ui_x1) * 0.5F, cy = (v->ui_y0 + v->ui_y1) * 0.5F;
    u32 since = tick - s_boss.shown_tick;
    Vec2 o = l->at[wide][since < BRAWL_BOSS_ENTRY_FRAMES ? since : BRAWL_BOSS_ENTRY_FRAMES - 1];
    BrawlBossKey key = { 0.0F, 0.0F, 1.0F, 1.0F, 255 };
    s32 frame = 0;
    if (s_boss.dying) {
        key = l->death[dt];
        frame = BRAWL_BOSS_DEFEAT_LOOK;
    } else if (s_boss.hit && tick - s_boss.hit_tick + 1u < BRAWL_BOSS_HIT_FRAMES) {
        frame = (s32)(tick - s_boss.hit_tick + 1u);
        key = l->hit[frame];
    }
    // the icon in its frame (the hit's colours baked into the frame's image), scaled about bossiconN
    Vec2 ic = { o.x + l->icon_n.x + key.dx, o.y + l->icon_n.y + key.dy };
    f32 x0 = cx + (ic.x + l->img0.x * key.sx) * kx, y0 = cy - (ic.y + l->img1.y * key.sy) * ky;
    f32 pw = (l->img1.x - l->img0.x) * key.sx * kx, ph = (l->img1.y - l->img0.y) * key.sy * ky;
    for (s32 k = 0; k <= BRAWL_BOSS_DEFEAT_LOOK; k++)   // (the other frames asked for, empty, so they are built before a hit or the defeat shows them)
        if (k != frame) uidl_image(dl, x0, y0, 0.0F, 0.0F, UI_IMG_BRAWL_BOSS_PANEL(kind, k), 0, 0);
    uidl_image(dl, x0, y0, pw, ph, UI_IMG_BRAWL_BOSS_PANEL(kind, frame), ui_rgba(255, 255, 255, key.alpha), 0);
    // the bar: from leftN at pos00, 50 hp / max long, its two ends their own size (IfAdvBoss::dispBoss), only while he has hit points
    if (!s_boss.dying && s_boss.hp > 0.0F && s_boss.max > 0.0F) {
        f32 len = BRAWL_BOSS_BAR_FULL * (s_boss.hp / s_boss.max);
        Vec2 b = { o.x + l->bar_at.x, o.y + l->bar_at.y };
        f32 by = cy - (b.y + l->bar_y1) * ky, bh = (l->bar_y1 - l->bar_y0) * ky, bx = cx + b.x * kx;
        uidl_image(dl, bx - l->cap_l * kx, by, l->cap_l * kx, bh, UI_IMG_BRAWL_BOSS_BAR(0), 0xFFFFFFFFu, 0);
        uidl_image(dl, bx, by, len * kx, bh, UI_IMG_BRAWL_BOSS_BAR(1), 0xFFFFFFFFu, 0);
        uidl_image(dl, bx + len * kx, by, l->cap_r * kx, bh, UI_IMG_BRAWL_BOSS_BAR(2), 0xFFFFFFFFu, 0);
    }
    // the name at the panel's root (it stays put while the icon shakes, and through the fade): black edged with light grey (MuMsg's
    // font colour and its 221 grey edge), its left end at the name box's (textR0), its middle at textN0's height; its size as the
    // recording shows it (capitals about 1.5 units tall: the game's font layout is not read), in our UI face (Rajdhani Bold: the
    // shell's text draws capitals only, where the game's has "Tabuu")
    if (!s_boss_name_tried[kind]) {
        s_boss_name_tried[kind] = true;
        const BrawlEnemyData *d = brawl_enemy_data_of(w, kind);
        if (!brawl_zako_name(brawl_zako_name_id(d), s_boss_name[kind], sizeof s_boss_name[kind])) snprintf(s_boss_name[kind], sizeof s_boss_name[kind], "BOSS");
    }
    const char *nm = s_boss_name[kind];
    f32 th = 1.5F * ky, tx = cx + (o.x + l->text_at.x + 0.15F) * kx, ty = cy - (o.y + l->text_at.y) * ky - th * 0.5F;
    f32 e = 0.14F * ky, e2 = 0.035F * ky;
    for (s32 d = 0; d < 8; d++) {
        static const s8 kDir[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 }, { -1, 0 }, { 1, 0 }, { -1, 1 }, { 0, 1 }, { 1, 1 } };
        uidl_text_face(dl, UI_FACE_NAME, tx + e * (f32)kDir[d][0], ty + e * (f32)kDir[d][1], th, ui_rgba(221, 221, 221, 255), nm);
    }
    for (s32 d = 0; d < 5; d++)   // (a heavier black, nearer the game's bold letters)
        uidl_text_face(dl, UI_FACE_NAME, tx + (d == 1 ? -e2 : d == 2 ? e2 : 0.0F), ty + (d == 3 ? -e2 : d == 4 ? e2 : 0.0F), th, ui_rgba(0, 0, 0, 255), nm);
    return true;
}
