// xgamesim --bounce: projectiles and articles that meet the ground, on every game's stages (research/crossgame.md §1.3).
//
// One fighter alone on a stage casts a move whose article falls, rolls or bounces (Pikachu's Thunder and Thunder Jolt,
// Mario's Fireball, Duck Hunt's can, Dedede's Gordo, Mega Man's Metal Blade, Link's bomb, Peach's turnip, Snake's grenade,
// ...). Every article of the fighter's game it makes is followed tick by tick in canonical units, relative to where the
// fighter stood when it cast: when it first meets the floor (its height stops falling: a bounce, a stop or a slide), how
// often it turns up again (bounces), how long it lives, where it ends, and whether it ever went down through a solid floor
// (a floor line without SM_SURF_PASS that was under it one tick and over it the next, within the line's span).
//
// The same cast runs on the fighter's own game's stage of a layout and on each other game's stage of that layout
// (Battlefield: three platforms over a floor; Final Destination: one floor). Cast from the middle (under Battlefield's top platform), a
// foreign stage passes when the article does in its first 40 ticks (the cast's window; before the stages' own edges and platform
// heights part the paths) what it does at home: it meets the floor within 3 ticks of the home tick, bounces as often (within one), is
// still there or gone as at home, and ends within 3 units of home's place (the cast's tol), or of home's height over the floor under it.
// Every run (the side and open places too) must never go through a solid floor.
//
//   xgamesim --bounce [--cast NAME] [--layout bf|fd] [--at mid|side|open] [--check] [--all] [-v]
//
// Without --check a line per stage for each cast; -v adds every article's path (every 4th tick). --check (ctest
// xgame_bounce) runs the quick list (--all: every cast) and exits nonzero on a failure; 77 without every game's data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "sm_env.h"
#include "xgamesim_hits.h"

#define BOUNCE_TICKS 300
#define MAX_ARTS 12
#define PATH_MAX_T BOUNCE_TICKS

typedef struct Step { s16 from, to; s8 sx, sy; u16 buttons; } Step;
typedef struct Cast {
    const char *name;        // "ultimate:pichu.thunder"
    const char *fighter;     // GAME:FIGHTER
    bool air;                // cast after a jump (X at tick 0, the steps from tick 8)
    bool quick;              // in the ctest's list
    Step step[4];
    f32 tol;                 // how far (canonical units) its place may be from home's at the end of the window (0: 3); a bolt that falls
                             // a long way a tick ends within one fall of the floor wherever the floor is
    s16 window;              // the ticks compared (0: WINDOW); a crawler meets the edge of the narrower stages sooner
} Cast;

#define B_ SM_PAD_B
#define A_ SM_PAD_A
#define Z_ SM_PAD_Z
// The pulled items: the down special, then a smash throw down onto the floor (lw) or forward (f).
#define PULL_LW { { 0, 3, 0, -127, 0 }, { 1, 3, 0, -127, B_ }, { 40, 43, 0, -127, A_ } }
#define PULL_F { { 0, 3, 0, -127, 0 }, { 1, 3, 0, -127, B_ }, { 40, 43, 127, 0, A_ } }
#define DOWN_B { { 0, 4, 0, -127, 0 }, { 1, 3, 0, -127, B_ } }
#define SIDE_B { { 0, 4, 127, 0, 0 }, { 1, 3, 127, 0, B_ } }
#define NEUTRAL_B { { 1, 3, 0, 0, B_ } }
static const Cast kCasts[] = {
    // Thunder: the bolt falls from the cloud through the platforms to the floor (or the caster)
    { "ultimate:pichu.thunder", "ultimate:pichu", false, true, DOWN_B, 0.0F, 0 },
    { "ultimate:pichu.thunder_air", "ultimate:pichu", true, true, DOWN_B, 0.0F, 0 },
    { "ultimate:pikachu.thunder", "ultimate:pikachu", false, true, DOWN_B, 0.0F, 0 },
    { "ultimate:pikachu.thunder_air", "ultimate:pikachu", true, false, DOWN_B, 0.0F, 0 },
    { "sm4sh:pikachu.thunder", "sm4sh:pikachu", false, true, DOWN_B, 0.0F, 0 },
    { "brawl:pikachu.thunder", "brawl:pikachu", false, true, DOWN_B, 0.0F, 0 },
    { "melee:pikachu.thunder", "melee:pikachu", false, true, DOWN_B, 6.0F, 0 },
    { "melee:pichu.thunder", "melee:pichu", false, false, DOWN_B, 6.0F, 0 },
    { "ssb64:pikachu.thunder", "ssb64:pikachu", false, true, DOWN_B, 16.0F, 0 },
    { "ssb64:pikachu.thunder_air", "ssb64:pikachu", true, false, DOWN_B, 16.0F, 0 },
    // Thunder Jolt: crawls along the floor (and bounces, in Melee)
    { "ultimate:pichu.jolt", "ultimate:pichu", false, true, NEUTRAL_B, 0.0F, 28 },
    { "ultimate:pichu.jolt_air", "ultimate:pichu", true, true, NEUTRAL_B, 0.0F, 28 },
    { "ultimate:pikachu.jolt", "ultimate:pikachu", false, false, NEUTRAL_B, 0.0F, 28 },
    { "sm4sh:pikachu.jolt", "sm4sh:pikachu", false, true, NEUTRAL_B, 0.0F, 28 },
    { "brawl:pikachu.jolt", "brawl:pikachu", false, true, NEUTRAL_B, 0.0F, 28 },
    { "brawl:pikachu.jolt_air", "brawl:pikachu", true, false, NEUTRAL_B, 0.0F, 28 },
    { "melee:pikachu.jolt", "melee:pikachu", false, true, NEUTRAL_B, 0.0F, 28 },
    { "melee:pichu.jolt_air", "melee:pichu", true, false, NEUTRAL_B, 0.0F, 28 },
    { "ssb64:pikachu.jolt", "ssb64:pikachu", false, true, NEUTRAL_B, 0.0F, 28 },
    { "ssb64:pikachu.jolt_air", "ssb64:pikachu", true, true, NEUTRAL_B, 0.0F, 28 },
    // Fireballs and pills: bounce along the floor
    { "ultimate:mario.fireball", "ultimate:mario", false, false, NEUTRAL_B, 0.0F, 0 },
    { "ultimate:mario.fireball_air", "ultimate:mario", true, true, NEUTRAL_B, 0.0F, 0 },
    { "sm4sh:mario.fireball_air", "sm4sh:mario", true, false, NEUTRAL_B, 0.0F, 0 },
    { "brawl:mario.fireball_air", "brawl:mario", true, true, NEUTRAL_B, 0.0F, 0 },
    { "melee:mario.fireball_air", "melee:mario", true, true, NEUTRAL_B, 0.0F, 0 },
    { "melee:drmario.pill_air", "melee:drmario", true, false, NEUTRAL_B, 0.0F, 0 },
    { "ultimate:mariod.pill_air", "ultimate:mariod", true, false, NEUTRAL_B, 0.0F, 0 },
    { "ssb64:mario.fireball_air", "ssb64:mario", true, true, NEUTRAL_B, 0.0F, 0 },
    // Duck Hunt's can, Dedede's Gordo / Waddle Dees, Mega Man's Metal Blade (thrown down and forward)
    { "ultimate:duckhunt.can", "ultimate:duckhunt", false, true, SIDE_B, 0.0F, 0 },
    { "sm4sh:duckhunt.can", "sm4sh:duckhunt", false, true, SIDE_B, 0.0F, 0 },
    { "ultimate:dedede.gordo", "ultimate:dedede", false, true, SIDE_B, 0.0F, 0 },
    { "sm4sh:dedede.gordo", "sm4sh:dedede", false, false, SIDE_B, 0.0F, 0 },
    { "brawl:dedede.waddle", "brawl:dedede", false, true, SIDE_B, 0.0F, 0 },
    { "ultimate:rockman.blade_dn", "ultimate:rockman", false, true, { { 0, 4, 90, -90, 0 }, { 1, 3, 90, -90, B_ } }, 0.0F, 0 },
    { "sm4sh:rockman.blade_dn", "sm4sh:rockman", false, false, { { 0, 4, 90, -90, 0 }, { 1, 3, 90, -90, B_ } }, 0.0F, 0 },
    // Pulled items thrown down onto the floor and forward
    { "ultimate:link.bomb_lw", "ultimate:link", false, true, PULL_LW, 0.0F, 0 },
    { "ultimate:toonlink.bomb_f", "ultimate:toonlink", false, false, PULL_F, 0.0F, 0 },
    { "sm4sh:link.bomb_lw", "sm4sh:link", false, false, PULL_LW, 0.0F, 0 },
    { "brawl:link.bomb_lw", "brawl:link", false, true, PULL_LW, 0.0F, 0 },
    { "melee:link.bomb_lw", "melee:link", false, true, PULL_LW, 0.0F, 0 },
    { "ssb64:link.bomb_lw", "ssb64:link", false, false, PULL_LW, 0.0F, 0 },
    { "ultimate:peach.turnip_f", "ultimate:peach", false, true, PULL_F, 0.0F, 0 },
    { "sm4sh:peach.turnip_f", "sm4sh:peach", false, false, PULL_F, 0.0F, 0 },
    { "brawl:peach.turnip_f", "brawl:peach", false, true, PULL_F, 0.0F, 0 },
    { "melee:peach.turnip_f", "melee:peach", false, true, PULL_F, 0.0F, 0 },
    { "ultimate:diddy.peanut", "ultimate:diddy", false, false, NEUTRAL_B, 0.0F, 0 },
    { "ultimate:snake.grenade", "ultimate:snake", false, true, { { 0, 18, 0, 0, B_ } }, 0.0F, 0 },
    { "brawl:snake.grenade", "brawl:snake", false, true, { { 0, 18, 0, 0, B_ } }, 0.0F, 0 },
    { "melee:samus.bomb", "melee:samus", false, false, DOWN_B, 0.0F, 0 },
    { "ultimate:samus.bomb", "ultimate:samus", false, false, DOWN_B, 0.0F, 0 },
};
#undef B_
#undef A_
#undef Z_

typedef struct Layout { const char *name; const char *stage[SM_GAME_COUNT]; } Layout;
// Each game's stage of the layout (ssb64 has no Battlefield: Dream Land's three platforms stand in; no flat stage of its own)
static const Layout kLayouts[] = {
    { "bf", { NULL, "ssb64:pupupu", "melee:battle", "brawl:BATTLEFIELD", "sm4sh:BattleField_f", "ultimate:battlefield" } },
    { "fd", { NULL, NULL, "melee:last", "brawl:FINAL", "sm4sh:End_f", "ultimate:fd" } },
};
// Where the caster stands, canonical x from the stage's middle: under the top platform, under a side one, in the open
static const struct { const char *name; f32 x; } kAts[] = { { "mid", 0.0F }, { "side", -36.0F }, { "open", 55.0F } };

typedef struct ArtRun {
    u32 serial;
    s32 kind;
    s32 born, gone;          // ticks from the cast (gone -1: still there at the end)
    s32 contact;             // the first tick its fall stopped (vy went from < -0.05 to >= -0.05), -1 never
    s32 bounces;             // falls stopped after the first
    s32 through;             // ticks it went down through a solid floor
    s32 pass;                // ticks it went down through a pass-through floor
    f32 x0, y0, xe, ye, ymin;   // relative to the caster, canonical, x along its facing
    f32 path_x[PATH_MAX_T], path_y[PATH_MAX_T];
    f32 path_c[PATH_MAX_T];  // its height over the floor under it (floor_gap)
    u8 path_g[PATH_MAX_T];
    s32 npath;
    f32 vy_prev;
} ArtRun;

typedef struct CastRun {
    bool ran;
    s32 narts;
    ArtRun art[MAX_ARTS];
    f32 floor_y, floor_x;    // where the caster stood (canonical)
    char why[96];
} CastRun;

static Sim s_bsim;
static bool s_verbose;

static Entity *body0(World *w)
{
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == 0 && w->entities[i].fighter.role == 0) return &w->entities[i];
    return NULL;
}
static f32 gscale(const World *w, s32 game) { return sm_game_scale(world_assets(w), game, w->rules.xg_size); }

// A floor line of the stage's own view crossed downward by the move from (xa, ya) to (xb, yb), canonical: 1 a solid one, 2 a
// pass-through one, 0 none. Both ends must be over the line's span, 3 units in from its ends (a crawler turning round a corner,
// an article put somewhere else, stay out).
static s32 floor_crossed(World *w, s32 stage_game, f32 xa, f32 ya, f32 xb, f32 yb)
{
    Stage st = world_stage_view_for(w, stage_game);
    const f32 k = gscale(w, stage_game);
    if (k <= 0.0F) return 0;
    xa /= k, ya /= k, xb /= k, yb /= k;
    const f32 m = 3.0F / k;
    s32 got = 0;
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
        if (b.x - a.x < 1e-6F || xa < a.x + m || xa > b.x - m || xb < a.x + m || xb > b.x - m) continue;
        const f32 la = a.y + (b.y - a.y) * ((xa - a.x) / (b.x - a.x)), lb = a.y + (b.y - a.y) * ((xb - a.x) / (b.x - a.x));
        if (ya >= la - 0.05F / k && yb < lb - 1.5F / k) {
            const bool pass = (world_line_flags(w, &st, l, 0) & SM_SURF_PASS) != 0;
            if (!pass) return 1;
            got = 2;
        }
    }
    return got;
}

// How high (x, y) (canonical units) is over the highest floor at or under it on the stage of stage_game; 999: none under it. What two stages
// whose platforms stand at other heights still share: a bolt resting on its platform, a bomb on its floor.
static f32 floor_gap(World *w, s32 stage_game, f32 x, f32 y)
{
    Stage st = world_stage_view_for(w, stage_game);
    const f32 k = gscale(w, stage_game);
    if (k <= 0.0F) return 999.0F;
    f32 best = 999.0F;
    for (s32 l = 0; l < stage_nlines_own(&st); l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
        if (a.x > b.x) { Vec2 c = a; a = b; b = c; }
        if (b.x - a.x < 1e-6F || x / k < a.x || x / k > b.x) continue;
        const f32 fy = (a.y + (b.y - a.y) * ((x / k - a.x) / (b.x - a.x))) * k;
        if (fy <= y + 0.5F && y - fy < best) best = y - fy;
    }
    return best;
}

static SmPad cast_pad(const Cast *c, s32 t)
{
    SmPad p = { 0 };
    s32 off = 0;
    if (c->air) {
        if (t < 2) p.buttons = SM_PAD_X;
        off = 8;
    }
    for (s32 k = 0; k < 4 && c->step[k].to > c->step[k].from; k++) {
        const Step *s = &c->step[k];
        if (t - off < s->from || t - off >= s->to) continue;
        p.sx = s->sx, p.sy = s->sy;
        p.buttons |= s->buttons;
    }
    return p;
}

static ArtRun *art_of(CastRun *r, const Entity *e, s32 t)
{
    for (s32 i = 0; i < r->narts; i++)
        if (r->art[i].serial == e->link.serial) return &r->art[i];
    if (r->narts == MAX_ARTS) return NULL;
    ArtRun *a = &r->art[r->narts++];
    memset(a, 0, sizeof *a);
    a->serial = e->link.serial;
    a->kind = e->art.kind;
    a->born = t;
    a->gone = -1;
    a->contact = -1;
    a->ymin = 1e9F;
    return a;
}

static bool cast_run(MatchAssets *as, s32 chr, s32 stage_game, const Cast *c, f32 at_x, CastRun *r)
{
    memset(r, 0, sizeof *r);
    sim_init(&s_bsim, as, 1, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)chr, 0 };
    if (!sim_start_match(&s_bsim, &slot, 1)) return snprintf(r->why, sizeof r->why, "no match"), false;
    World *w = &s_bsim.world;
    const SmPad idle = { 0 };
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_bsim, &idle, 1);
    Entity *f = body0(w);
    if (!f) return snprintf(r->why, sizeof r->why, "no fighter"), false;
    const f32 s = gscale(w, f->game);
    // stand on the main floor at at_x: put it a little over the lowest floor there
    f32 top = 0.0F;
    {
        Stage st = world_stage_view_for(w, stage_game);
        const f32 k = gscale(w, stage_game);
        f32 best = 1e9F;
        for (s32 l = 0; l < stage_nlines_own(&st); l++) {
            if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
            Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
            if (a.x > b.x) { Vec2 q = a; a = b; b = q; }
            const f32 sx = at_x / k;
            if (sx < a.x || sx > b.x || b.x - a.x < 1e-6F) continue;
            const f32 ly = (a.y + (b.y - a.y) * ((sx - a.x) / (b.x - a.x))) * k;
            if (ly < best) best = ly;
        }
        if (best > 1e8F) return snprintf(r->why, sizeof r->why, "no floor at x %.0f", (double)at_x), false;
        top = best;
    }
    if (!sim_place_body(&s_bsim, f, at_x / s, (top + 1.0F) / s, 1)) return snprintf(r->why, sizeof r->why, "no place"), false;
    for (s32 t = 0; t < 40; t++) sim_step_pads(&s_bsim, &idle, 1);
    f = body0(w);
    if (!f || f->situation != SM_GROUND) return snprintf(r->why, sizeof r->why, "not standing"), false;
    const f32 fx = f->posture.pos.x * s, fy = f->posture.pos.y * s;
    const s32 face = f->posture.facing >= 0 ? 1 : -1;
    r->floor_y = fy, r->floor_x = fx;
    u8 seen[SM_MAX_ENTITIES];
    for (s32 t = 0; t < BOUNCE_TICKS; t++) {
        SmPad p = cast_pad(c, t);
        p.sx = (s8)(p.sx * face);
        sim_step_pads(&s_bsim, &p, 1);
        if (s_verbose && getenv("XGB_STATUS") && t < 60) {
            Entity *q = body0(w);
            const FuzzAdapter *ad = q ? fuzz_adapter(q->game) : NULL;
            const char *sn = q && ad && ad->status_name ? ad->status_name(w, q) : "?";
            printf("      t%d pad %d,%d %x: %s sit %d n %d\n", t, p.sx, p.sy, p.buttons, sn ? sn : "?", q ? (int)q->situation : -1, w->nentities);
        }
        memset(seen, 0, sizeof seen);
        for (s32 i = 0; i < w->nentities; i++) {
            Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_ARTICLE || e->link.freed || e->game != f->game) continue;
            ArtRun *a = art_of(r, e, t);
            if (!a) continue;
            seen[a - r->art] = 1;
            const f32 k = gscale(w, e->game);
            const f32 x = e->posture.pos.x * k, y = e->posture.pos.y * k;
            const f32 rx = (x - fx) * (f32)face, ry = y - fy;
            if (a->npath == 0) a->x0 = rx, a->y0 = ry;
            else {
                const f32 px = a->path_x[a->npath - 1], py = a->path_y[a->npath - 1];
                const f32 vy = ry - py;
                if (a->npath >= 2 && a->vy_prev < -0.05F && vy >= -0.05F) {
                    if (a->contact < 0) a->contact = t - a->born;
                    else a->bounces++;
                }
                a->vy_prev = vy;
                // (a move of more than 4 units in a tick is a run's hop landing somewhere else, not a fall through the floor)
                const f32 mx = rx - px, my = ry - py;
                const s32 cr = mx * mx + my * my > 16.0F ? 0 : floor_crossed(w, stage_game, px * (f32)face + fx, py + fy, x, y);
                if (cr == 1) a->through++;
                else if (cr == 2) a->pass++;
            }
            if (a->npath < PATH_MAX_T) {
                a->path_x[a->npath] = rx, a->path_y[a->npath] = ry, a->path_g[a->npath] = e->situation == SM_GROUND;
                a->path_c[a->npath] = floor_gap(w, stage_game, x, y);
                a->npath++;
            }
            a->xe = rx, a->ye = ry;
            if (ry < a->ymin) a->ymin = ry;
        }
        for (s32 i = 0; i < r->narts; i++)
            if (!seen[i] && r->art[i].gone < 0) r->art[i].gone = t;
    }
    r->ran = true;
    return true;
}

// The article followed: the one that falls lowest (the bolt, not the cloud), the first such.
static const ArtRun *main_art(const CastRun *r)
{
    const ArtRun *any = NULL;
    for (s32 i = 0; i < r->narts; i++) {
        const ArtRun *a = &r->art[i];
        if (a->npath < 3) continue;
        if (a->contact >= 0) return a;
        if (!any) any = a;
    }
    return any;
}

static s32 life_of(const ArtRun *a) { return (a->gone < 0 ? BOUNCE_TICKS : a->gone) - a->born; }

// What an article does in its first WINDOW ticks, before it gets far from where it was cast (the stages' edges and platforms
// are each game's own: past them two stages may rightly differ): when it first meets the floor, how often it turns up again,
// whether it is still there, and where it is then.
#define WINDOW 40
typedef struct Window { s32 contact, bounces, n; bool alive; f32 x, y, gap; } Window;
static void window_of(const ArtRun *a, s32 win, Window *o)
{
    memset(o, 0, sizeof *o);
    o->contact = -1;
    o->n = a->npath < win ? a->npath : win;
    o->alive = a->npath >= win;
    if (o->n > 0) o->x = a->path_x[o->n - 1], o->y = a->path_y[o->n - 1], o->gap = a->path_c[o->n - 1];
    for (s32 j = 2; j < o->n; j++) {
        const f32 v0 = a->path_y[j - 1] - a->path_y[j - 2], v1 = a->path_y[j] - a->path_y[j - 1];
        if (!(v0 < -0.05F && v1 >= -0.05F)) continue;
        if (o->contact < 0) o->contact = j;
        else o->bounces++;
    }
}

static void art_line(const char *stage, const CastRun *r)
{
    if (!r->ran) {
        printf("    %-22s (%s)\n", stage, r->why);
        return;
    }
    printf("    %-22s %d articles:", stage, r->narts);
    if (s_verbose) printf(" (caster at %.2f,%.2f)", (double)r->floor_x, (double)r->floor_y);
    for (s32 i = 0; i < r->narts; i++) {
        const ArtRun *a = &r->art[i];
        printf(" [k%d b%d life %d contact %d bounces %d ymin %.1f end %.1f,%.1f%s%s]", a->kind, a->born, life_of(a), a->contact, a->bounces,
               (double)a->ymin, (double)a->xe, (double)a->ye, a->through ? " THROUGH" : "", a->pass ? " pass" : "");
    }
    printf("\n");
    if (!s_verbose) return;
    for (s32 i = 0; i < r->narts; i++) {
        const ArtRun *a = &r->art[i];
        printf("      k%d:", a->kind);
        for (s32 j = 0; j < a->npath; j += 4) printf(" %d:%.1f,%.1f%s", a->born + j, (double)a->path_x[j], (double)a->path_y[j], a->path_g[j] ? "g" : "");
        printf("\n");
    }
}

static MatchAssets *assets_for(const char *stage, s32 g, s32 k, s32 *chr)
{
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage(stage, &key.stage_game, &key.stage)) return NULL;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    key.games[0] = g, key.kinds[0] = k, key.nchars = 1;
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("bounce: no assets for %s (%s)\n", stage, err);
        return NULL;
    }
    *chr = asset_char_for(a, g, k);
    return a;
}

// One cast on one layout at one place: home first, then each other game's stage. Returns the failures.
static int cast_layout(const Cast *c, const Layout *L, const char *at_name, f32 at_x, bool check, bool compare)
{
    s32 g, k;
    if (!xgamesim_fighter(c->fighter, &g, &k)) {
        printf("bounce: no fighter %s\n", c->fighter);
        return 1;
    }
    s32 home = L->stage[g] ? g : -1;
    if (home < 0) home = SM_GAME_ULTIMATE == g ? SM_GAME_ULTIMATE : SM_GAME_BRAWL;   // (ssb64 on fd: Brawl's stands in as the reference)
    if (!L->stage[home]) return 0;
    static CastRun runs[SM_GAME_COUNT];
    int bad = 0;
    printf("  %s %s %s\n", c->name, L->name, at_name);
    for (s32 pass = 0; pass < 2; pass++)
        for (s32 sg = 1; sg < SM_GAME_COUNT; sg++) {
            if (!L->stage[sg] || (pass == 0) != (sg == home)) continue;
            s32 chr = -1;
            MatchAssets *a = assets_for(L->stage[sg], g, k, &chr);
            CastRun *r = &runs[sg];
            memset(r, 0, sizeof *r);
            if (a && chr >= 0) cast_run(a, chr, sg, c, at_x, r);
            else snprintf(r->why, sizeof r->why, "no assets");
            if (a) match_assets_free(a), free(a);
            art_line(L->stage[sg], r);
            if (!check || !r->ran) continue;
            const ArtRun *m = main_art(r), *h = main_art(&runs[home]);
            for (s32 i = 0; i < r->narts; i++)
                if (r->art[i].through) printf("bounce: FAIL %s %s %s on %s: article k%d went through a solid floor\n", c->name, L->name, at_name, L->stage[sg], r->art[i].kind), bad++;
            // A crawler (a cast with its own window: the Thunder Jolts) cast on the ground from Final Destination's middle reaches the floor's
            // end and goes on down its wall, on every game's Final Destination, its own too (SSB64's ended at the first joint of a foreign floor
            // or wall, Brawl's stuck at its own FD's corner before). Not Ultimate's: its jolt is gone before the edge. Not the air casts: what
            // is followed there is the shot that flies down.
            if (check && c->window && !c->air && strncmp(c->name, "ultimate:", 9) && !strcmp(L->name, "fd") && compare && m && m->ymin > -3.0F)
                printf("bounce: FAIL %s %s %s on %s: the crawler stays over the floor (lowest %.1f): it never went down the wall\n", c->name, L->name, at_name, L->stage[sg], (double)m->ymin), bad++;
            if (sg == home || !compare) continue;
            if (!runs[home].ran || !h) continue;
            if (!m) {
                printf("bounce: FAIL %s %s %s on %s: no article followed (home has one)\n", c->name, L->name, at_name, L->stage[sg]), bad++;
                continue;
            }
            Window wh, wm;
            const s32 win = c->window ? c->window : WINDOW;
            const f32 tol = c->tol > 0.0F ? c->tol : 3.0F;
            window_of(h, win, &wh), window_of(m, win, &wm);
            const char *why = NULL;
            char b[160];
            if ((wh.contact < 0) != (wm.contact < 0) || (wh.contact >= 0 && abs(wh.contact - wm.contact) > 3))
                snprintf(b, sizeof b, "meets the floor at %d, home %d", wm.contact, wh.contact), why = b;
            else if (abs(wh.bounces - wm.bounces) > 1) snprintf(b, sizeof b, "%d bounces, home %d", wm.bounces, wh.bounces), why = b;
            else if (wh.alive != wm.alive) snprintf(b, sizeof b, "%s at %d ticks, home %s", wm.alive ? "there" : "gone", win, wh.alive ? "there" : "gone"), why = b;
            else if (fabsf(wh.x - wm.x) > tol || (fabsf(wh.y - wm.y) > tol && fabsf(wh.gap - wm.gap) > tol))   // (its height, or its height over the floor under it)
                snprintf(b, sizeof b, "at %.1f,%.1f (%.1f over the floor) after %d ticks, home %.1f,%.1f (%.1f)", (double)wm.x, (double)wm.y, (double)wm.gap, wm.n, (double)wh.x, (double)wh.y, (double)wh.gap), why = b;
            if (why) printf("bounce: FAIL %s %s %s on %s: %s\n", c->name, L->name, at_name, L->stage[sg], why), bad++;
        }
    return bad;
}

int xgamesim_bounce_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *only = NULL, *layout = NULL, *at = NULL;
    bool check = false, all = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "--cast") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--layout") && i + 1 < argc) layout = argv[++i];
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) at = argv[++i];
        else if (!strcmp(argv[i], "--check")) check = true;
        else if (!strcmp(argv[i], "-v")) s_verbose = true;
    }
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (--bounce needs every game's data)\n");
        return 77;
    }
    int bad = 0;
    for (u32 ci = 0; ci < SM_ARRAY_COUNT(kCasts); ci++) {
        const Cast *c = &kCasts[ci];
        if (only ? !strstr(c->name, only) : check && !all && !c->quick) continue;
        for (u32 li = 0; li < SM_ARRAY_COUNT(kLayouts); li++) {
            if (layout && strcmp(layout, kLayouts[li].name)) continue;
            for (u32 ai = 0; ai < SM_ARRAY_COUNT(kAts); ai++) {
                if (at ? strcmp(at, kAts[ai].name) : (check && ai == 2 && li == 1)) continue;   // (fd: mid and side are the same open floor)
                if (li == 1 && ai == 1 && !at) continue;
                bad += cast_layout(c, &kLayouts[li], kAts[ai].name, kAts[ai].x, check, ai == 0);
            }
        }
    }
    if (check) printf("bounce: %s (%d)\n", bad ? "FAIL" : "ok", bad);
    return bad ? 1 : 0;
}
