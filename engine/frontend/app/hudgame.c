// hudgame.c — see hudgame.h. The dispatcher: each player's fighter's game's HUD backend, loaded on first use and kept.
#include "hudgame.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>
#include <string.h>

#include <math.h>
#include <stdlib.h>

#include "camera.h"
#include "debug_world.h"
#include "hud.h"
#include "lytplay.h"
#include "models.h"
#include "sm_start.h"
#include "ui_render.h"

// One entry per game's backend (hudgame_<game>.c): add `&kHudGame<Game>` here and its extern in hudgame.h.
static const HgDesc *const kHudGames[] = { &kHudGameSSB64, &kHudGameMelee, &kHudGameUlt, &kHudGameBrawl, &kHudGameSm4sh, NULL };
#define NHUD (s32)(sizeof kHudGames / sizeof kHudGames[0])
static HgState *s_hud[NHUD];
static bool s_failed[NHUD];

static s32 hud_of(s32 game)
{
    for (s32 i = 0; i < NHUD; i++)
        if (kHudGames[i] && kHudGames[i]->game == game) return i;
    return -1;
}

static HgState *hud_get(s32 i)
{
    if (i < 0 || s_failed[i]) return NULL;
    if (!s_hud[i]) {
        char err[256] = "";
        s_hud[i] = kHudGames[i]->create(err, sizeof err);
        if (!s_hud[i]) {
            s_failed[i] = true;
            SDL_Log("hud: game %d: %s; the placeholder panels instead", (int)kHudGames[i]->game, err[0] ? err : "not loaded");
        }
    }
    return s_hud[i];
}

// The players whose fighter's game is backend i's (their own order, each keeping its slot, n and mpos); their indexes into `p` in `idx`.
static s32 subset(const HudPlayer *p, s32 np, s32 i, HudPlayer *out, s32 *idx)
{
    s32 n = 0;
    for (s32 k = 0; k < np; k++)
        if (hud_of(p[k].game) == i) idx[n] = k, out[n++] = p[k];
    return n;
}

static f32 s_opacity = 1.0F;   // hudgame_present_faded's, for the games' present()
static s32 s_cur = -1;         // hudgame_player's

// --- the panels' fade under the fighters (hudgame.h) ------------------------------------------------------------------------

typedef struct FadeBox { f32 b[4]; bool on; } FadeBox;   // x0, y0, x1, y1 in the UI space
static FadeBox s_note[HG_FADE_KEYS];                     // this frame's, as the panels are drawn
static FadeBox s_last[HG_FADE_KEYS];                     // last frame's, which the fighters are tested against
static f32 s_cover[HG_FADE_KEYS];                        // 0 shown .. 1 faded (the ease's linear clock)
static f32 s_fade_tw = -1.0F;                            // the World time (tick + alpha) of the last update
static u64 s_fade_match;                                 // go_tick of the match it ran for (a new match starts shown)

static bool fade_dbg(void)
{
    static s32 on = -1;
    if (on < 0) on = SDL_getenv("SM_HUD_FADE_DBG") != NULL;
    return on;
}

f32 hudgame_fade(s32 key)
{
    if (key < 0 || key >= HG_FADE_KEYS) return 1.0F;
    const f32 c = s_cover[key], k = c * c * (3.0F - 2.0F * c);   // (eased in and out)
    return 1.0F - (1.0F - HG_FADE_MIN) * k;
}

f32 hudgame_opacity(void) { return s_opacity * hudgame_fade(s_cur); }

void hudgame_player(s32 key)
{
    s_cur = key;
    lytplay_set_opacity(hudgame_opacity());
}

void hudgame_note_ui(s32 key, f32 x0, f32 y0, f32 x1, f32 y1)
{
    if (key < 0 || key >= HG_FADE_KEYS || !(x1 > x0) || !(y1 > y0)) return;
    FadeBox *n = &s_note[key];
    if (!n->on) n->on = true, n->b[0] = x0, n->b[1] = y0, n->b[2] = x1, n->b[3] = y1;
    else {
        if (x0 < n->b[0]) n->b[0] = x0;
        if (y0 < n->b[1]) n->b[1] = y0;
        if (x1 > n->b[2]) n->b[2] = x1;
        if (y1 > n->b[3]) n->b[3] = y1;
    }
}

void hudgame_note_px(s32 key, f32 x0, f32 y0, f32 x1, f32 y1, s32 x, s32 y, s32 vw, s32 vh)
{
    if (vw <= 0 || vh <= 0) return;
    f32 ux0, uy0, ux1, uy1;
    ui_render_visible((u32)vw, (u32)vh, &ux0, &uy0, &ux1, &uy1);
    const f32 sx = (ux1 - ux0) / (f32)vw, sy = (uy1 - uy0) / (f32)vh;
    // (bottom-left origin -> the UI space's top-left one)
    hudgame_note_ui(key, ux0 + (x0 - (f32)x) * sx, uy1 - (y1 - (f32)y) * sy, ux0 + (x1 - (f32)x) * sx, uy1 - (y0 - (f32)y) * sy);
}

void hudgame_note_dl(s32 key, UiDrawList *dl, s32 from)
{
    if (key < 0 || key >= HG_FADE_KEYS || !dl) return;
    const f32 f = hudgame_fade(key);
    for (s32 i = from < 0 ? 0 : from; i < dl->count; i++) {
        UiCmd *c = &dl->cmd[i];
        f32 x0 = c->x, y0 = c->y, x1 = c->x + c->w, y1 = c->y + c->h;
        if (c->kind == UI_CMD_LINE) x0 = fminf(c->x, c->w), x1 = fmaxf(c->x, c->w), y0 = fminf(c->y, c->h), y1 = fmaxf(c->y, c->h);
        else if (c->kind == UI_CMD_QUAD) {   // (about its centre, turned: its circle's box)
            const f32 r = 0.5F * sqrtf(c->w * c->w + c->h * c->h);
            x0 = c->x - r, x1 = c->x + r, y0 = c->y - r, y1 = c->y + r;
        } else if (c->kind == UI_CMD_TRI) {
            f32 tx, ty;
            memcpy(&tx, &c->arg[0], sizeof tx), memcpy(&ty, &c->arg[1], sizeof ty);
            x0 = fminf(fminf(c->x, c->w), tx), x1 = fmaxf(fmaxf(c->x, c->w), tx);
            y0 = fminf(fminf(c->y, c->h), ty), y1 = fmaxf(fmaxf(c->y, c->h), ty);
        }
        hudgame_note_ui(key, x0, y0, x1 > x0 ? x1 : x0 + 0.01F, y1 > y0 ? y1 : y0 + 0.01F);
        if (f < 1.0F) c->rgba = (c->rgba & 0x00FFFFFFu) | (u32)((f32)(c->rgba >> 24) * f + 0.5F) << 24;
    }
}

// A fighter's box in the UI space: its hurtboxes (as debug_world.c draws them: a capsule's world ends, or a joint-space box's
// bone point and its largest half extent) and its collision diamond, moved onto the drawn (interpolated) position, through the
// match camera at z 0 as the name tags are. False when it has none on screen.
static bool fighter_box(const World *w, const struct HudView *v, s32 i, f32 out[4])
{
    const Entity *e = &w->entities[i];
    const GameModule *gm = entity_game(w, e);
    const f32 s = gm && gm->unit_scale > 0.0F ? gm->unit_scale : 1.0F;
    const Vec2 p = debug_entity_pos(w, v->prev, v->alpha, i);
    const Vec2 off = { p.x - e->posture.pos.x * s, p.y - e->posture.pos.y * s };
    const Diamond *d = &e->coll.diamond;
    f32 b[4] = { p.x + d->left * s, p.y + d->bottom * s, p.x + d->right * s, p.y + d->top * s };   // (world: x0, y0, x1, y1)
    if (b[0] > b[2]) { const f32 t = b[0]; b[0] = b[2], b[2] = t; }
    if (b[1] > b[3]) { const f32 t = b[1]; b[1] = b[3], b[3] = t; }
    // (a hurtbox point far from the fighter is not its body: a slot not yet placed, a game's bone-space values)
    const f32 reach = 60.0F * (s < 1.0F ? 1.0F : s);
    const Hits *h = &e->hit;
    // (a game that places its capsules' world ends (Brawl, Smash 4, Ultimate) leaves a capsule it did not place with only its bone-space
    // ends, a few units from the world's origin: Banjo & Kazooie's extra slots, which stretched his box from x 26 to the stage's middle
    // and hid the P1 panel (the playtest of 2026-12-21). Such a capsule is not his body: when any capsule has world ends, the others are left out.)
    bool any_w = false;
    for (u32 k = 0; k < h->body.nhurt && k < SM_HURTBOXES && !any_w; k++) {
        const Hurtbox *hu = &h->hurt[k];
        any_w = hu->state != SM_HURT_NONE && hu->shape == SM_SHAPE_CAPSULE &&
                (hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F);
    }
    for (u32 k = 0; k < h->body.nhurt && k < SM_HURTBOXES; k++) {
        const Hurtbox *hu = &h->hurt[k];
        if (hu->state == SM_HURT_NONE) continue;
        Vec3 a, c;
        f32 r;
        if (hu->shape == SM_SHAPE_CAPSULE) {
            const bool w_ends = hu->wa.x != 0.0F || hu->wa.y != 0.0F || hu->wb.x != 0.0F || hu->wb.y != 0.0F;
            if (!w_ends && any_w) continue;
            a = w_ends ? hu->wa : hu->a, c = w_ends ? hu->wb : hu->b, r = hu->radius;
        } else {
            a = c = hu->pos;
            r = hu->b.x > hu->b.y ? hu->b.x : hu->b.y;
            if (hu->b.z > r) r = hu->b.z;
        }
        const f32 ax = a.x * s + off.x, ay = a.y * s + off.y, cx = c.x * s + off.x, cy = c.y * s + off.y;
        r *= s;
        if (fabsf(ax - p.x) > reach || fabsf(ay - p.y) > reach || fabsf(cx - p.x) > reach || fabsf(cy - p.y) > reach || r > reach) continue;
        b[0] = fminf(b[0], fminf(ax, cx) - r), b[1] = fminf(b[1], fminf(ay, cy) - r);
        b[2] = fmaxf(b[2], fmaxf(ax, cx) + r), b[3] = fmaxf(b[3], fmaxf(ay, cy) + r);
    }
    out[0] = out[1] = 1e30F, out[2] = out[3] = -1e30F;
    for (s32 k = 0; k < 4; k++) {
        const Vec2 q = { b[(k & 1) ? 2 : 0], b[(k & 2) ? 3 : 1] };
        const Vec2 u = v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, q)
                                    : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, q);
        out[0] = fminf(out[0], u.x), out[1] = fminf(out[1], u.y), out[2] = fmaxf(out[2], u.x), out[3] = fmaxf(out[3], u.y);
    }
    return out[2] > v->ui_x0 && out[0] < v->ui_x1 && out[3] > v->ui_y0 && out[1] < v->ui_y1;
}

// The player tag's head point (hudgame.h): `over` game units above the top of the fighter's head, its highest placed head hurtbox
// (a capsule's world ends plus its radius; any hurtbox without a head one, the collision diamond's top without any), on the drawn (interpolated) position,
// through the match camera at z 0.
Vec2 hudgame_head_point_mul(const World *w, const struct HudView *v, const Entity *e, f32 over, f32 mul)
{
    const GameModule *gm = entity_game(w, e);
    const f32 s = gm && gm->unit_scale > 0.0F ? gm->unit_scale : 1.0F;
    const Vec2 p = debug_entity_pos(w, v->prev, v->alpha, (s32)(e - w->entities));
    // the head's capsules (placement 2: the high zone, the head's) when it has any, else all of them: a raised arm doesn't lift the tag
    f32 top = -1e30F;
    const Hits *h = &e->hit;
    for (int pass = 0; pass < 2 && top < -1e29F; pass++)
        for (u32 k = 0; k < h->body.nhurt && k < SM_HURTBOXES; k++) {
            const Hurtbox *hu = &h->hurt[k];
            if (hu->state == SM_HURT_NONE || hu->shape != SM_SHAPE_CAPSULE || (pass == 0 && hu->placement != 2) ||
                (hu->wa.x == 0.0F && hu->wa.y == 0.0F && hu->wb.x == 0.0F && hu->wb.y == 0.0F))
                continue;
            const f32 t = fmaxf(hu->wa.y, hu->wb.y) + hu->radius - e->posture.pos.y;
            if (fabsf(hu->wa.x - e->posture.pos.x) > 60.0F || t > 60.0F) continue;   // (not his body: fighter_box's reach)
            top = fmaxf(top, t);
        }
    if (top < -1e29F) top = e->coll.diamond.top;
    const Vec2 q = { p.x, p.y + (top * mul + over) * s };
    return v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, q) : camera_world_to_ui(v->cam_center, v->cam_half, v->fb_w, v->fb_h, q);
}

Vec2 hudgame_head_point(const World *w, const struct HudView *v, const Entity *e, f32 over)
{
    return hudgame_head_point_mul(w, v, e, over, 1.0F);
}

static f32 s_dbg_fbox[16][4];   // (SM_HUD_FADE_DBG: the boxes drawn)
static s32 s_dbg_nf;

void hudgame_fade_update(const FSession *s, const struct HudView *v)
{
    if (!s || s->st.phase != SESSION_MATCH || !v) {
        memset(s_cover, 0, sizeof s_cover), memset(s_note, 0, sizeof s_note), memset(s_last, 0, sizeof s_last);
        s_fade_tw = -1.0F;
        return;
    }
    const World *w = &s->sim.world;
    // the step: World time since the last update (a rewind steps back: its size counts; a jump, a new match: shown at once)
    const f32 tw = (f32)w->tick + v->alpha;
    f32 dt = s_fade_tw < 0.0F ? 0.0F : fabsf(tw - s_fade_tw);
    const bool reset = s_fade_tw < 0.0F || dt > 30.0F || w->go_tick != s_fade_match;
    s_fade_tw = tw, s_fade_match = w->go_tick;
    // the fighters' boxes (a handful of rects)
    f32 fb[16][4];
    s32 nf = 0;
    for (s32 i = 0; i < w->nentities && nf < 16; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || !fsession_body_entity(e) || sm_entry_pending(w, e)) continue;
        const s32 port = e->fighter.port;
        if (port < 0 || port >= SESSION_MAX_PLAYERS || !s->st.desc.slot[port].active || w->rules.out[port]) continue;
        if (fighter_box(w, v, i, fb[nf])) nf++;
    }
    for (s32 k = 0; k < HG_FADE_KEYS; k++) {
        s_last[k] = s_note[k], s_note[k].on = false;
        bool hit = false;
        for (s32 j = 0; j < nf && s_last[k].on && !hit; j++)
            hit = fb[j][0] < s_last[k].b[2] && fb[j][2] > s_last[k].b[0] && fb[j][1] < s_last[k].b[3] && fb[j][3] > s_last[k].b[1];
        const f32 target = hit ? 1.0F : 0.0F;
        if (reset) s_cover[k] = 0.0F;
        else if (s_cover[k] < target) s_cover[k] = fminf(target, s_cover[k] + dt / HG_FADE_TICKS);
        else if (s_cover[k] > target) s_cover[k] = fmaxf(target, s_cover[k] - dt / HG_FADE_TICKS);
    }
    if (fade_dbg()) memcpy(s_dbg_fbox, fb, sizeof fb), s_dbg_nf = nf;
}

// SM_HUD_FADE_DBG: the panels' boxes (yellow, red while faded) and the fighters' (cyan) over the HUD, and a log line on changes.
static void fade_dbg_draw(UiDrawList *dl)
{
    if (!fade_dbg()) return;
    for (s32 k = 0; k < HG_FADE_KEYS; k++)
        if (s_last[k].on)
            uidl_border(dl, s_last[k].b[0], s_last[k].b[1], s_last[k].b[2] - s_last[k].b[0], s_last[k].b[3] - s_last[k].b[1],
                        s_cover[k] > 0.0F ? ui_rgba(255, 60, 60, 255) : ui_rgba(255, 230, 60, 255));
    for (s32 j = 0; j < s_dbg_nf; j++)
        uidl_border(dl, s_dbg_fbox[j][0], s_dbg_fbox[j][1], s_dbg_fbox[j][2] - s_dbg_fbox[j][0], s_dbg_fbox[j][3] - s_dbg_fbox[j][1], ui_rgba(60, 230, 255, 255));
    static f32 was[HG_FADE_KEYS];
    for (s32 k = 0; k < HG_FADE_KEYS; k++)
        if ((s_cover[k] > 0.0F) != (was[k] > 0.0F) || (s_cover[k] >= 1.0F) != (was[k] >= 1.0F))
            SDL_Log("hud fade: World tick %.0f: panel %d cover %.2f (opacity %.2f)", (double)s_fade_tw, (int)k, (double)s_cover[k], (double)hudgame_fade(k)), was[k] = s_cover[k];
}

void hudgame_present_faded(const FSession *s, s32 x, s32 y, s32 w, s32 h, f32 opacity)
{
    s_opacity = opacity < 0.0F ? 0.0F : opacity > 1.0F ? 1.0F : opacity;
    if (s_opacity <= 0.0F) {
        s_opacity = 1.0F;
        return;
    }
    lytplay_set_opacity(s_opacity);
    hudgame_present(s, x, y, w, h);
    lytplay_set_opacity(1.0F);
    s_opacity = 1.0F;
}

void hudgame_prepare(const FSession *s)
{
    if (!s) return;
    const MatchDesc *d = &s->st.desc;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (d->slot[p].active) (void)hud_get(hud_of((s32)fsession_sm_game(d->slot[p].game)));
}

void hudgame_present(const FSession *s, s32 x, s32 y, s32 w, s32 h)
{
    if (!s || s->st.phase != SESSION_MATCH) return;
    HudPlayer p[HG_MAX_PLAYERS], sub[HG_MAX_PLAYERS];
    s32 idx[HG_MAX_PLAYERS];
    s32 np = hud_players(s, p, HG_MAX_PLAYERS);
    for (s32 i = 0; i < NHUD && np; i++) {
        if (!kHudGames[i] || !kHudGames[i]->present) continue;
        s32 n = subset(p, np, i, sub, idx);
        if (!n) continue;
        HgState *g = hud_get(i);
        if (g) kHudGames[i]->present(g, &s->sim.world, sub, n, (u32)s->sim.world.tick, x, y, w, h);
        hudgame_player(-1);
    }
}

bool hudgame_hud(const FSession *s, const HudView *v, const HudPlayer *p, s32 np, UiDrawList *dl, bool *drawn)
{
    HudPlayer sub[HG_MAX_PLAYERS];
    s32 idx[HG_MAX_PLAYERS];
    bool any = false;
    for (s32 k = 0; k < np; k++) drawn[k] = false;
    for (s32 i = 0; i < NHUD; i++) {
        if (!kHudGames[i] || !kHudGames[i]->hud) continue;
        s32 n = subset(p, np, i, sub, idx);
        if (!n) continue;
        HgState *g = hud_get(i);
        if (!g || !kHudGames[i]->hud(g, &s->sim.world, sub, n, (u32)s->sim.world.tick, v, v->models, dl)) continue;
        for (s32 k = 0; k < n; k++) drawn[idx[k]] = true;
        any = true;
    }
    fade_dbg_draw(dl);
    return any;
}

bool hudgame_tag(const FSession *s, const HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl)
{
    if (!s || !e) return false;
    const s32 i = hud_of((s32)e->game);   // (the fighter's own game: a cross-game match mixes them)
    if (i < 0 || !kHudGames[i] || !kHudGames[i]->tag) return false;
    HgState *g = hud_get(i);
    return g && kHudGames[i]->tag(g, s, v, e, port, cpu, x, y, dl);
}

// --- the players' tags (hudgame.h) ---------------------------------------------------------------------------------------------

// The wait `frame` frames into a status that began with `entry`: down a frame at a time, to 1.
static s32 tag_wait_at(s32 entry, u32 frame) { return entry <= 1 ? entry : frame + 1u >= (u32)entry ? 1 : entry - (s32)frame; }

bool hg_tag_wait(HgTagWait *tw, u32 t, s32 id, u32 frame, s32 rule, bool same)
{
    if (!tw->seen || t < tw->tick || t - tw->tick > 30u) {   // (no history: the status as if just entered)
        tw->seen = true, tw->id = id;
        tw->entry = rule > 0 ? rule : 0;
    } else if (t != tw->tick && (id != tw->id || frame < tw->frame)) {
        // a new status (or the same one again): its rule, or the wait running on from where it was
        const s32 carried = tag_wait_at(tw->entry, tw->frame);
        tw->entry = rule == HG_TAG_KEEP || (id == tw->id && same) ? carried : rule;
        tw->id = id;
    }
    tw->tick = t, tw->frame = frame;
    return tag_wait_at(tw->entry, frame) == 1;
}

void hudgame_shutdown(void)
{
    for (s32 i = 0; i < NHUD; i++) {
        if (s_hud[i]) kHudGames[i]->destroy(s_hud[i]);
        s_hud[i] = NULL;
        s_failed[i] = false;
    }
}
