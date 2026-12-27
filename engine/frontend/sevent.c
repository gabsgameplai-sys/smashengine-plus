// sevent.c — see sevent.h. Sim code by the ui.h rules (state only in FsState, no libm, no clock); only sevent_files reads files, when a
// machine's content is made.
#include "sevent.h"

#include <string.h>

#include "brawl_disc.h"
#include "brawl_game.h"
#include "fsession.h"

enum { SALT_EVENT = 40, SALT_EVENT_ROW = 41 };   // party_hash's (party.c's salts are below 32)

// The files app/challenger.c draws Tabuu's screen from.
static bool tabuu_files(void)
{
    const BrawlFs *fs = brawl_fs();
    return fs && brawl_fs_exists(fs, SEVENT_CHALLENGER_PAC) && brawl_fs_exists(fs, SEVENT_CHALLENGER_CAMERA) && brawl_fs_exists(fs, SEVENT_TABUU_TROPHY) &&
           brawl_fs_exists(fs, SEVENT_TABUU_LEVEL);   // (the fight's own: his enemy archive's level)
}

const SpecialEvent kSpecialEvents[SEVENT_COUNT] = {
    [SEVENT_NONE] = { "none", "", 0, NULL },
    [SEVENT_TABUU] = { "tabuu", "??????", 1u << MGAME_BRAWL, tabuu_files },
};

s32 sevent_find(const char *id)
{
    for (s32 e = 1; id && e < SEVENT_COUNT; e++)
        if (!strcmp(id, kSpecialEvents[e].id)) return e;
    return SEVENT_NONE;
}

u32 sevent_files(s32 game)
{
    u32 m = 0;
    for (s32 e = 1; e < SEVENT_COUNT; e++)
        if (kSpecialEvents[e].games >> game & 1u && kSpecialEvents[e].files && kSpecialEvents[e].files()) m |= 1u << e;
    return m;
}

bool sevent_theme_ok(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return !(t && (t->night_only || t->nset || t->mode != THEME_MODE_NONE)) && !st->beat.on && !st->vmask.on;
}

static bool can(const SessionContent *c, s32 e)
{
    return (c->events >> e & 1u) && (c->games & kSpecialEvents[e].games) == kSpecialEvents[e].games;
}

s32 sevent_draw(const FsState *st, const SessionContent *c, s32 force)
{
    if (force > SEVENT_NONE && force < SEVENT_COUNT) return can(c, force) ? force : SEVENT_NONE;
    if (!sevent_theme_ok(st, c) || party_hash(st, SALT_EVENT) % SEVENT_ONE_IN) return SEVENT_NONE;
    s32 row[SEVENT_COUNT], n = 0;
    for (s32 e = 1; e < SEVENT_COUNT; e++)
        if (can(c, e)) row[n++] = e;
    return n ? row[party_hash(st, SALT_EVENT_ROW) % (u32)n] : SEVENT_NONE;
}

// --- the screen -------------------------------------------------------------------------------------------------------------------------

// PartyState.event_out: the clock at the press plus one, little endian; 0 none.
static u32 out_at(const PartyState *pa) { return (u32)pa->event_out[0] | (u32)pa->event_out[1] << 8; }

SeventClock sevent_clock(const FsState *st)
{
    SeventClock k = { false, SEVENT_NONE, -1, -1, false, false };
    if (st->phase != SESSION_EVENT) return k;
    k.event = st->party.event;
    k.on = !st->room.barrier;
    // (the step that shows tick t has moved the timer on to t + 1)
    if (!k.on || st->timer <= SEVENT_LEAD) return k;
    const u32 t = st->timer - 1u, o = out_at(&st->party);
    const u32 f = t - SEVENT_LEAD;
    k.in = f < 59u ? (s32)f : 59;
    k.pressed = o != 0;
    if (o && t >= o - 1u + SEVENT_OUT_AT) {
        const u32 g = t - (o - 1u + SEVENT_OUT_AT);
        k.out = g < 61u ? (s32)g : 61;
        k.siren = g < SEVENT_OUT_TICKS;
    } else k.siren = true;
    return k;
}

void sevent_clear(FsState *st)
{
    st->party.event = SEVENT_NONE;
    st->party.event_skip = 0;
    memset(st->party.event_out, 0, sizeof st->party.event_out);
}

bool sevent_started(const FsState *st)
{
    return st->party.event && st->phase != SESSION_CSS && st->phase != SESSION_STAGE && st->phase != SESSION_EVENT;
}

void sevent_open(FSession *s)
{
    FsState *st = &s->st;
    st->phase = SESSION_EVENT;
    st->phase_tick = st->tick;
    st->timer = 0;
    memset(st->party.event_out, 0, sizeof st->party.event_out);
    st->party.event_skip = 0;
    fsession_open_barrier(s);   // every peer's screen loaded, then its clock starts for all of them
}

void sevent_step(FSession *s, const PadFrame *in)
{
    FsState *st = &s->st;
    RoomState *r = &st->room;
    PartyState *pa = &st->party;
    uidl_rect(&s->dl, -200.0F, -100.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 200.0F, ui_rgba(0, 0, 0, 255));   // (the app draws the screen on it)
    s32 joined = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) joined += st->menus.active[p] != 0;
    if (!joined) {   // everyone left: the character select, as the stage select does
        st->phase = SESSION_CSS;
        st->phase_tick = st->tick;
        st->menus.css_phase = CSS_SELECT;
        r->barrier = 0;
        return;
    }
    if (pa->event_skip) {   // a machine can't show it (its ready frame said so): straight on, for everyone
        sevent_launch(s);
        return;
    }
    if (r->barrier && !fsession_barrier_missing(s)) r->barrier = 0;
    if (r->barrier) return;
    const u32 t = st->timer++, o = out_at(pa);
    if (!o) {
        if (t < SEVENT_LEAD + SEVENT_READ_AT) return;
        bool press = t >= SEVENT_LEAD + SEVENT_READ_AT + SEVENT_HOLD_MAX;
        for (s32 p = 0; p < SESSION_MAX_PLAYERS && !press; p++)   // (the game reads player 1's pad; here anyone playing)
            press = st->menus.active[p] && !css_is_cpu(&st->menus, p) && (ui_pressed(&st->menus, in, p) & (PAD_A | PAD_B | PAD_START));
        if (press) pa->event_out[0] = (u8)(t + 1u), pa->event_out[1] = (u8)((t + 1u) >> 8);
        return;
    }
    if (t >= o - 1u + SEVENT_OUT_AT + SEVENT_OUT_TICKS + SEVENT_END_TICKS) sevent_launch(s);
}

// `game`'s stage `gkind` (SessionStage.gkind) when this match can be played on it, -1 otherwise.
static s32 stage_offered(const FsState *st, const SessionContent *c, s32 game, s32 gkind)
{
    for (s32 i = 0; i < c->nstages; i++)
        if (c->stages[i].game == game && c->stages[i].gkind == gkind && c->stages[i].ok && css_stage_offered(&st->menus, c, i)) return i;
    return -1;
}

// The content's index of the event-only stage `gkind` of `game` (session_stage_event_only) when it loaded, -1 otherwise: never offered by the stage select, so
// stage_offered does not find it.
static s32 stage_event(const SessionContent *c, s32 game, s32 gkind)
{
    for (s32 i = 0; i < c->nstages; i++)
        if (c->stages[i].game == game && c->stages[i].gkind == gkind && c->stages[i].ok && session_stage_event_only(&c->stages[i])) return i;
    return -1;
}

// What a special event starts once its screen is over. Tabuu's: the players' fighters against him (MatchDesc.pve SM_PVE_TABUU, research/brawl/tabuu.md) on his own
// arena (MATCH_BRAWL_STAGE_TABUU, 420101_2), else on Brawl's Final Destination (the nearest of its versus stages to his arena: his points are mapped onto its floor);
// when the match can't be played there either, an ordinary match on a random stage.
void sevent_launch(FSession *s)
{
    FsState *st = &s->st;
    MatchDesc d = st->desc;
    s32 stage = -1;
    const u8 event = st->party.event;
    switch (event) {
    case SEVENT_TABUU:
        stage = stage_event(s->content, MGAME_BRAWL, MATCH_BRAWL_STAGE_TABUU);
        if (stage < 0) stage = stage_offered(st, s->content, MGAME_BRAWL, 0);   // (match_brawl_stage 0)
        if (stage >= 0) d.pve = SM_PVE_TABUU;
        break;
    default: break;
    }
    if (stage < 0) stage = stagesel_random_stage(st, s->content);
    if (stage < 0) stage = s->content->default_stage[s->content->default_game];
    st->menus.stage = (s16)stage;
    st->party.track = party_own_track(st, s->content, stage);
    d.stage = (s16)stage;
    d.stage_game = (u8)s->content->stages[stage].game;
    fsession_start_loading(s, &d);
    st->party.event = event;   // (what this match came from: sevent_started)
}
