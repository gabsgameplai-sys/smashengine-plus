// party.c — the party flow's synced parts (research/ui/party_flow.md): the stage select's picker, the
// room's theme and the two popups (the stage's track, the next theme). Sim code by the
// ui.h rules: state only in FsState.party, immediate mode, a draw list; no libm, no I/O, no wall clock.
//
// A popup has one chooser; everyone sees its options and its cursor ("P2 IS CHOOSING..."). The chooser
// moves the cursor (D-pad or stick, an edge per move), locks with A, and previews with X: the press is
// counted in PartyState.preview, and only the chooser's own machine plays it (the app's theme player: local
// audio, never synced). The timer (PARTY_POPUP_TICKS) takes the default when it runs out: "keep the menu
// music" for the track, a random theme for the next theme. A locked choice stays on screen for
// PARTY_LOCK_TICKS, and the presentation plays it for everyone. A chooser who leaves passes the popup to
// another player of the same kind (a winner, a loser, else anyone still here); with nobody left it takes
// the default. No popups without a theme, after a no contest (a match decided by players leaving), a pause
// quit (no results at all) or a one-player match (never decided).
#include <stdio.h>
#include <string.h>

#include "../fsession.h"
#include "../gamedata.h"
#include "../theme.h"

// The draw's hash for a given count of matches begun (party_hash's, and the menu song's: party_menu_file).
static u32 hash_at(const FsState *st, u32 salt, u32 count)
{
    u32 h = st->seed * 2654435761u ^ (count + 1u) * 0x9E3779B9u ^ salt * 0x85EBCA6Bu;
    h ^= h >> 15, h *= 2246822519u, h ^= h >> 13, h *= 3266489917u, h ^= h >> 16;
    return h;
}

u32 party_hash(const FsState *st, u32 salt) { return hash_at(st, salt, st->match_count); }

enum { SALT_PICKER = 1, SALT_RANDOM_STAGE = 2, SALT_WINNER = 3, SALT_LOSER = 4, SALT_DEFAULT = 5, SALT_PASS = 6, SALT_DRAWN = 7, SALT_TRACK = 8, SALT_MENU_SONG = 9, SALT_MUSIC = 10 };   // (11, 12: the select screen's picked track, 2026-12-29, removed)
// The stage's track popup (PARTY_POPUP_TRACK); false draws the track among the stage's real options instead
// (--no-track-popup). Every peer must have the same value: it isn't synced state.
bool party_track_popup = false;   // the song picker is off for now: the first track plays (--track-popup brings the popup back)

static bool here(const FsState *st, s32 p) { return p >= 0 && p < SESSION_MAX_PLAYERS && !((st->room.gone >> p) & 1u); }
// A human player (FRONTEND §3.13 "CPU players": a CPU never picks the stage or chooses in a popup).
static bool human(const FsState *st, s32 p) { return !css_is_cpu(&st->menus, p) && !mslot_cpu(&st->desc.slot[p]); }

s32 party_draw(const FsState *st)
{
    s32 who[SESSION_MAX_PLAYERS], n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (st->menus.active[p] && here(st, p) && !css_is_cpu(&st->menus, p)) who[n++] = p;
    return n ? who[party_hash(st, SALT_PICKER) % (u32)n] : -1;
}

const SessionTheme *party_theme(const FsState *st, const SessionContent *c)
{
    return st->party.theme < c->nthemes ? &c->themes[st->party.theme] : NULL;
}

bool party_theme_costume(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return t && t->costume;
}

// The room theme is Half n Half (offered: a night-only theme at night): every player picks two fighters and the room two stages.
bool party_hnh(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return t && t->mode == THEME_MODE_HALF && session_theme_offered(st, c, st->party.theme);
}

bool party_pve(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return t && t->mode == THEME_MODE_PVE && session_theme_offered(st, c, st->party.theme);
}

u8 party_wide(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return t && t->wide >= 101 && t->wide <= 250 && session_theme_offered(st, c, st->party.theme) ? t->wide : 0;
}

bool session_theme_offered(const FsState *st, const SessionContent *c, s32 i)
{
    if (i < 0 || i >= c->nthemes) return false;
    return !c->themes[i].night_only || session_night(st);
}

s32 party_weird_stage(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    if (!t || !session_theme_offered(st, c, st->party.theme)) return -1;
    // The Subspace Army (THEME_MODE_PVE) plays on its set stage alone, Brawl's Final Destination, whatever the fighters' games (the player, 2026-12-22):
    // a roster of another game plays there as a cross-game match (css_stage_offered: the stage's game hosts), not on its own game's Final Destination.
    if (t->mode == THEME_MODE_PVE) return t->nset > 0 && t->set_stages[0] >= 0 && css_stage_offered(&st->menus, c, t->set_stages[0]) ? t->set_stages[0] : -1;
    for (s32 k = 0; k < t->nset && k < THEME_MAX_SET; k++)
        if (t->set_stages[k] >= 0 && css_stage_native(&st->menus, c, t->set_stages[k])) return t->set_stages[k];   // (the roster's own strip: stage_alt picks by it)
    return -1;
}

static bool file_here(const SessionTheme *t, s32 f) { return f >= 0 && f < THEME_MAX_FILES && ((t->files >> f) & 1u); }

s32 party_menu_file(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    if (!t) return -1;
    const bool alt = t->menu_alt_pm > 0 && file_here(t, t->menu_alt);   // (a song a peer lacks isn't offered: the room plays the other)
    if (!alt) return t->menu;
    if (!file_here(t, t->menu)) return t->menu_alt;
    // One draw per visit to the select screen: the visit is the count of matches begun when it opened. That count moves on when
    // the match starts, so the match (and its results) take the count before it: the song goes on from the select through
    // LOADING into play (the results screen keeps it too).
    const bool in_match = st->phase == SESSION_MATCH || st->phase == SESSION_RESULTS;
    const u32 visit = in_match && st->match_count ? st->match_count - 1u : st->match_count;
    return hash_at(st, SALT_MENU_SONG, visit) % 1000u < (u32)t->menu_alt_pm ? t->menu_alt : t->menu;
}

bool party_weird_track(const FsState *st, const SessionContent *c, u8 *track)
{
    const SessionTheme *t = party_theme(st, c);
    u8 have[THEME_SET_TRACKS];
    s32 n = 0;
    for (s32 k = 0; t && k < THEME_SET_TRACKS; k++) {
        if (t->music[k] == THEME_MUSIC_MENU) {   // "menu": the select's song goes on into the match
            if (file_here(t, t->menu) || (t->menu_alt_pm > 0 && file_here(t, t->menu_alt))) have[n++] = (u8)PARTY_TRACK_MENU;
        } else if (file_here(t, t->music[k])) {
            have[n++] = (u8)(PARTY_TRACK_THEME | (u8)t->music[k]);
        }
    }
    if (!n) return false;
    *track = have[party_hash(st, SALT_TRACK) % (u32)n];
    return true;
}

u8 party_own_track(const FsState *st, const SessionContent *c, s32 stage) { return party_music_pick(st, c, stage); }

bool party_game_has_music(s32 game) { return game == MGAME_MELEE || game == MGAME_BRAWL || game == MGAME_ULTIMATE; }

// --- a match's music (FRONTEND §3.12 "Music (2026-12-23)") -----------------------------------------------------------------------
// The rule, which tools/music/musictool.py's pool page shows (its numbers are smsong pool's, i.e. party_music_pool):
//   - the game music: the stage's picked tracks (data/picks.toml stage_tracks) by their shares (SessionStage.tw: the game's odds from
//     data/music/game_songs.toml, normalised; all 0: equal), else the game's own pick;
//   - bit 0 of one roll (the session's seed and match count) tosses a coin: 0 the game music; 1 by day one of the stage's game's
//     picked tracks (data/picks.toml [<game>].tracks: SessionContent.css_picks of that list), at night a song of the night playlist
//     (SessionTheme.play: the same songs under every theme), uniformly. The roll's other bits draw within the side the coin took.
//     Nothing on the other side (no picks for the game, or not under this room: stage_picks_ok; at night no playlist: empty, none
//     of its files at every peer, no theme): the game music.
// A weird theme's set stage plays its `music` instead (party_weird_track, the caller's; its stage takes no picks either).
static s32 game_music(const SessionContent *c, s32 stage, u8 *opt, u32 *w, u32 *total)
{
    const SessionStage *ss = &c->stages[stage];
    const s32 own = ss->ntracks < SESSION_STAGE_TRACKS ? ss->ntracks : SESSION_STAGE_TRACKS;
    *total = 0;
    if (!own) {
        opt[0] = (u8)PARTY_TRACK_GAME;
        w[0] = *total = 1;
        return 1;
    }
    u32 sum = 0;
    for (s32 k = 0; k < own; k++) sum += ss->tw[k];
    for (s32 k = 0; k < own; k++) {
        opt[k] = (u8)(PARTY_TRACK_GAME | (u8)(k + 1));
        w[k] = sum ? ss->tw[k] : 1u;
        *total += w[k];
    }
    if (!*total) {   // (every share 0: the game's tracks alike)
        for (s32 k = 0; k < own; k++) w[k] = 1u;
        *total = (u32)own;
    }
    return own;
}

static s32 playlist(const FsState *st, const SessionContent *c)
{
    const SessionTheme *t = party_theme(st, c);
    return t ? (t->nplay < THEME_MAX_PLAYLIST ? t->nplay : THEME_MAX_PLAYLIST) : 0;
}

_Static_assert(PARTY_STAGE_PICKS >= THEME_MAX_PLAYLIST && PARTY_STAGE_PICKS <= 64, "the pool holds either side; PICK's index is 6 bits");

// Whether this room's match on `stage` may draw its game's picks: not under the Subspace Army (THEME_MODE_PVE) or a weird theme
// (night_only: the Rhythm Game is one too), which keep their own music, nor on a weird theme's set stage.
static bool stage_picks_ok(const FsState *st, const SessionContent *c, s32 stage)
{
    const SessionTheme *t = party_theme(st, c);
    if (t && (t->mode == THEME_MODE_PVE || t->night_only)) return false;
    return party_weird_stage(st, c) != stage;
}

const SessionCssTrack *party_stage_pick(const SessionContent *c, s32 stage, s32 k)
{
    if (!c || stage < 0 || stage >= c->nstages || k < 0 || k >= PARTY_STAGE_PICKS) return NULL;
    const u8 g = c->stages[stage].game;
    for (s32 i = 0, at = 0; i < c->ncss_picks && i < SESSION_CSS_PICKS; i++)   // (a copy of another game: its adapter isn't the stage's)
        if (c->css_picks[i].list == g && c->css_picks[i].game == g && at++ == k) return &c->css_picks[i];
    return NULL;
}

s32 party_stage_picks(const FsState *st, const SessionContent *c, s32 stage, bool any_time)
{
    if (!c || stage < 0 || stage >= c->nstages || (!any_time && session_night(st)) || !stage_picks_ok(st, c, stage)) return 0;
    const u8 g = c->stages[stage].game;
    s32 n = 0;
    for (s32 i = 0; i < c->ncss_picks && i < SESSION_CSS_PICKS && n < PARTY_STAGE_PICKS; i++) n += c->css_picks[i].list == g && c->css_picks[i].game == g;
    return n;
}

// The other side of the coin now: by day the stage's game's picks (PARTY_TRACK_PICK), at night the playlist (PARTY_TRACK_THEME).
static s32 other_side(const FsState *st, const SessionContent *c, s32 stage, bool night, u8 *opt)
{
    if (night) {
        const s32 np = playlist(st, c);
        for (s32 k = 0; k < np; k++) opt[k] = (u8)(PARTY_TRACK_THEME | (u8)party_theme(st, c)->play[k]);
        return np;
    }
    const s32 np = party_stage_picks(st, c, stage, true);   // (any_time: the caller's `night` says which side, smsong asks both)
    for (s32 k = 0; k < np; k++) opt[k] = (u8)(PARTY_TRACK_PICK | (u8)k);
    return np;
}

s32 party_music_pool(const FsState *st, const SessionContent *c, s32 stage, bool night, u8 *opt, u32 *ppm)
{
    if (!c || stage < 0 || stage >= c->nstages) return 0;
    u32 w[SESSION_STAGE_TRACKS], total;
    const s32 ng = game_music(c, stage, opt, w, &total);
    const s32 np = other_side(st, c, stage, night, opt + ng);
    const u32 game_ppm = np ? 500000u : 1000000u;
    for (s32 k = 0; k < ng; k++) ppm[k] = (u32)((u64)game_ppm * w[k] / total);
    for (s32 k = 0; k < np; k++) ppm[ng + k] = 500000u / (u32)np;
    return ng + np;
}

u8 party_music_pick(const FsState *st, const SessionContent *c, s32 stage)
{
    if (!c || stage < 0 || stage >= c->nstages) return (u8)PARTY_TRACK_GAME;
    const u32 h = party_hash(st, SALT_MUSIC), roll = h >> 1;
    u8 side[PARTY_STAGE_PICKS];
    const s32 np = other_side(st, c, stage, session_night(st), side);
    if (np && (h & 1u)) return side[roll % (u32)np];
    u8 opt[SESSION_STAGE_TRACKS];
    u32 w[SESSION_STAGE_TRACKS], total;
    const s32 ng = game_music(c, stage, opt, w, &total);
    u32 r = roll % total;
    for (s32 k = 0; k < ng; k++) {
        if (r < w[k]) return opt[k];
        r -= w[k];
    }
    return opt[0];
}

// The stage's own tracks (data/picks.toml's stage_tracks, picks.h) its game's adapter can play: Melee's, Brawl's,
// Smash 4's and Ultimate's (SSB64's music is sequenced).
static s32 own_tracks(const SessionContent *c, s32 stage)
{
    if (stage < 0 || stage >= c->nstages) return 0;
    s32 g = c->stages[stage].game;
    return party_game_has_music(g) || g == MGAME_SM4SH ? c->stages[stage].ntracks : 0;
}

s32 party_track_options(const FsState *st, const SessionContent *c, s32 stage, u8 *opt)
{
    const SessionTheme *t = party_theme(st, c);
    s32 n = 0;
    if (t && t->menu >= 0) opt[n++] = PARTY_TRACK_MENU;
    bool game = stage >= 0 && stage < c->nstages && party_game_has_music(c->stages[stage].game);
    s32 own = own_tracks(c, stage);
    s32 cap = own ? PARTY_MAX_OPTS - own : 4 - (game ? 1 : 0);   // (the own tracks always fit: SESSION_STAGE_TRACKS < 8)
    // the night playlist's songs (the same under every theme), once each
    for (s32 k = 0; t && k < t->nplay && k < THEME_MAX_PLAYLIST && n < cap; k++) {
        if (t->play[k] < 0) continue;
        u8 o = (u8)(PARTY_TRACK_THEME | (u8)t->play[k]);
        bool dup = false;
        for (s32 j = 0; j < n; j++) dup |= opt[j] == o;
        if (!dup) opt[n++] = o;
    }
    // the stage's own music: its picked tracks (GAME 1..own), else the game's own pick (GAME 0)
    for (s32 k = 0; k < own && n < PARTY_MAX_OPTS; k++) opt[n++] = (u8)(PARTY_TRACK_GAME | (u8)(k + 1));
    if (game && !own) opt[n++] = PARTY_TRACK_GAME;
    // then the stage's game's picked tracks (data/picks.toml [<game>].tracks), by day or night, while they fit
    const s32 np = party_stage_picks(st, c, stage, true);
    for (s32 k = 0; k < np && n < PARTY_MAX_OPTS; k++) opt[n++] = (u8)(PARTY_TRACK_PICK | (u8)k);
    return n;
}

// The popup opens: chooser, options, cursor on the first, the timer full.
static void open_popup(FsState *st, u8 kind, s32 chooser, const u8 *opt, s32 n)
{
    PartyState *pa = &st->party;
    pa->popup = kind;
    pa->chooser = (s8)chooser;
    pa->nopt = (u8)n;
    memset(pa->opt, 0, sizeof pa->opt);
    memcpy(pa->opt, opt, (size_t)n);
    pa->cursor = 0;
    pa->locked = 0;
    pa->timer = PARTY_POPUP_TICKS;
    pa->preview = 0;
    pa->prev_dir = 0;
    pa->seq++;
}

bool party_open_track(FsState *st, const SessionContent *c, s32 stage)
{
    PartyState *pa = &st->party;
    u8 opt[PARTY_MAX_OPTS];
    s32 n = party_track_options(st, c, stage, opt);
    pa->track = n ? opt[0] : (u8)PARTY_TRACK_GAME;   // the default, also when there is nothing to choose
    if (!party_track_popup) {   // drawn as party_music_pick says (the game music, at night maybe the playlist), never "keep the menu's"
        pa->track = party_music_pick(st, c, stage);
        return false;
    }
    // without a theme only a stage with picked tracks to choose among has the popup
    if (n < 2 || (!party_theme(st, c) && own_tracks(c, stage) < 2)) return false;
    s32 who = here(st, pa->picker) && st->menus.active[pa->picker] ? pa->picker : party_draw(st);
    if (who < 0) return false;
    open_popup(st, PARTY_POPUP_TRACK, who, opt, n);
    return true;
}

// The match's players in first place (still in the room) / the others; `humans`: only those who may choose in a
// popup (never a CPU).
static s32 placed(const FsState *st, s32 *who, bool first, bool humans)
{
    s32 n = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (st->desc.slot[p].active && here(st, p) && (!humans || human(st, p)) && !st->stats.out_order[p] == first) who[n++] = p;
    return n;
}
static s32 losers(const FsState *st, s32 *who) { return placed(st, who, false, true); }

bool party_contest(const FsState *st)
{
    s32 w[SESSION_MAX_PLAYERS], l[SESSION_MAX_PLAYERS];
    s32 nw = placed(st, w, true, false), nl = placed(st, l, false, false);
    return st->stats.nplayers >= 2 && nw >= 1 && nw + nl >= 2;
}

// --- the theme rotation (ship plan "Day and night mode"): a music player's shuffle and repeat over the host's ticked themes --

u32 party_rot_candidates(const FsState *st, const SessionContent *c)
{
    u32 all = 0;
    for (s32 i = 0; i < c->nthemes && i < 24; i++)
        if (!c->themes[i].night_only || st->room.night) all |= 1u << i;   // (night-only themes: only at night)
    const u32 allow = (st->party.rot_flags & PARTY_ROT_SET) ? party_rot_u32(st->party.rot_allow) & all : all;
    return allow ? allow : all;   // (none of the ticked ones can appear: every one that can)
}

static s32 popcount24(u32 v)
{
    s32 n = 0;
    for (; v; v &= v - 1u) n++;
    return n;
}

// The k-th set bit of v (k < popcount16(v)).
static u8 nth_bit(u32 v, s32 k)
{
    for (u8 i = 0; i < 24; i++)
        if ((v >> i) & 1u) {
            if (!k--) return i;
        }
    return 0;
}

static void rot_mark(PartyState *pa, u8 theme)
{
    if (theme < 24) party_rot_put(pa->rot_played, party_rot_u32(pa->rot_played) | 1u << theme);
}

u8 party_rot_next(FsState *st, const SessionContent *c)
{
    PartyState *pa = &st->party;
    const u32 cand = party_rot_candidates(st, c);
    if (!cand) return (u8)PARTY_NONE;
    const u8 cur = pa->theme;
    const u32 curbit = cur < c->nthemes && cur < 24 ? 1u << cur : 0;
    if ((pa->rot_flags & PARTY_ROT_REPEAT) && (cand & curbit)) return cur;   // repeat one: the room stays
    // shuffle: never the one playing now, and none played since the list last ran out (then it starts over)
    u32 played = party_rot_u32(pa->rot_played) | curbit;
    u32 left = cand & ~played;
    if (!left) played = curbit, left = cand & ~curbit;
    if (!left) return cur < c->nthemes && (cand & curbit) ? cur : nth_bit(cand, 0);   // (only the room's own can appear)
    const u8 pick = nth_bit(left, (s32)(party_hash(st, SALT_DRAWN + 16u) % (u32)popcount24(left)));
    party_rot_put(pa->rot_played, played | 1u << pick);
    return pick;
}

void party_rot_apply(FsState *st, const PadFrame *f)
{
    PartyState *pa = &st->party;
    pa->rot_flags = (u8)(PARTY_ROT_SET | (((u8)f->cy & 1u) ? PARTY_ROT_REPEAT : 0u));
    party_rot_put(pa->rot_allow, (u32)(u8)f->sx | (u32)(u8)f->sy << 8 | (u32)f->l << 16);
}

bool party_theme_phase(const FsState *st)
{
    return st->phase == SESSION_CSS || st->phase == SESSION_STAGE || st->phase == SESSION_RESULTS;
}

u8 party_day_theme(const SessionContent *c)
{
    if (c->theme_first >= 0 && c->theme_first < c->nthemes && !c->themes[c->theme_first].night_only) return (u8)c->theme_first;
    s32 first = -1;
    for (s32 i = 0; i < c->nthemes; i++) {
        if (c->themes[i].night_only) continue;
        if (!strcmp(c->themes[i].label, "DEFAULT")) return (u8)i;
        if (first < 0) first = i;
    }
    return first >= 0 ? (u8)first : (u8)PARTY_NONE;
}

void party_night_set(FsState *st, const SessionContent *c, bool night)
{
    PartyState *pa = &st->party;
    st->room.night = night ? 1 : 0;
    if (night || !c) return;
    if (pa->theme < c->nthemes && !session_theme_offered(st, c, pa->theme)) {
        pa->theme = party_day_theme(c);
        rot_mark(pa, pa->theme);
    }
    if (pa->next_theme < c->nthemes && !session_theme_offered(st, c, pa->next_theme)) pa->next_theme = pa->theme;
}

bool party_theme_select(FsState *st, const SessionContent *c, u8 theme)
{
    if (!party_theme_phase(st) || !c || theme >= c->nthemes || !session_theme_offered(st, c, theme)) return false;
    PartyState *pa = &st->party;
    pa->theme = theme;
    rot_mark(pa, theme);
    if (pa->next_theme != PARTY_NONE) pa->next_theme = theme;
    return true;
}

bool party_open_theme(FsState *st, const SessionContent *c)
{
    st->party.next_theme = (u8)PARTY_NONE;   // (PartyState.next_theme: the room's theme changes when the results are left)
    if (c->nthemes < 2 || !party_contest(st)) return false;
    s32 l[SESSION_MAX_PLAYERS];
    s32 nl = losers(st, l);
    if (!nl || !(c->flags & SESSION_CONTENT_PARTY_CHOOSE)) { // no choosing, or only CPUs lost: the rotation draws the next theme
        st->party.next_theme = party_rot_next(st, c);
        return false;
    }
    // the room's theme first, then the others the rotation allows in content order (at most PARTY_MAX_OPTS)
    const u32 cand = party_rot_candidates(st, c);
    u8 opt[PARTY_MAX_OPTS];
    s32 n = 0;
    if (st->party.theme < c->nthemes) opt[n++] = st->party.theme;
    for (s32 i = 0; i < c->nthemes && n < PARTY_MAX_OPTS; i++)
        if (i != st->party.theme && (cand >> i & 1u)) opt[n++] = (u8)i;
    open_popup(st, PARTY_POPUP_THEME, l[party_hash(st, SALT_LOSER) % (u32)nl], opt, n);
    return true;
}

// The choice takes effect (locked by the chooser or by the timer): it shows for PARTY_LOCK_TICKS.
static void lock(FsState *st, s32 pick)
{
    PartyState *pa = &st->party;
    pa->cursor = (u8)pick;
    pa->locked = 1;
    pa->timer = PARTY_LOCK_TICKS;
    u8 v = pa->opt[pick];
    if (pa->popup == PARTY_POPUP_TRACK) pa->track = v;
    else if (pa->popup == PARTY_POPUP_THEME) pa->next_theme = v, rot_mark(pa, v);   // (a chosen theme counts as played)
}

// The default when the timer runs out or nobody is left to choose: keep the menu music (the first track
// option), else an option at random.
static s32 default_pick(const FsState *st)
{
    const PartyState *pa = &st->party;
    if (pa->popup == PARTY_POPUP_TRACK || !pa->nopt) return 0;
    return (s32)(party_hash(st, SALT_DEFAULT + (u32)pa->seq * 16u) % pa->nopt);
}

static void close_popup(PartyState *pa)
{
    pa->popup = PARTY_POPUP_NONE;
    pa->chooser = -1;
    pa->locked = 0;
    pa->timer = 0;
}

static u8 menu_dir(const PadFrame *f)
{
    if (f->buttons & PAD_DUP) return 1;
    if (f->buttons & PAD_DDOWN) return 2;
    if (f->buttons & PAD_DLEFT) return 3;
    if (f->buttons & PAD_DRIGHT) return 4;
    if (f->sy > 64) return 1;
    if (f->sy < -64) return 2;
    if (f->sx < -64) return 3;
    if (f->sx > 64) return 4;
    return 0;
}

bool party_back(FsState *st, const PadFrame *in)
{
    PartyState *pa = &st->party;
    s32 ch = pa->chooser;
    if (pa->popup != PARTY_POPUP_TRACK || pa->locked || !here(st, ch) || pa->timer + PARTY_GRACE_TICKS > PARTY_POPUP_TICKS)
        return false;
    if (!(ui_pressed(&st->menus, in, ch) & PAD_B)) return false;
    close_popup(pa);
    pa->track = PARTY_TRACK_MENU;
    return true;
}

bool party_step(FsState *st, const SessionContent *c, const PadFrame *in)
{
    (void)c;
    PartyState *pa = &st->party;
    if (pa->popup == PARTY_POPUP_NONE) return false;
    if (pa->locked) {
        if (pa->timer > 0) pa->timer--;
        if (pa->timer > 0) return true;
        close_popup(pa);
        return false;
    }
    s32 ch = pa->chooser;
    // (the first ticks take no input: an A mashed through the screen before it doesn't choose)
    bool grace = pa->timer + PARTY_GRACE_TICKS > PARTY_POPUP_TICKS;
    if (here(st, ch) && grace) {
        pa->prev_dir = menu_dir(&in[ch]);
    } else if (here(st, ch)) {
        u16 pr = ui_pressed(&st->menus, in, ch);
        u8 d = menu_dir(&in[ch]);
        if (d && d != pa->prev_dir && pa->nopt) {
            if (d == 1 || d == 3) pa->cursor = (u8)((pa->cursor + pa->nopt - 1) % pa->nopt);
            else pa->cursor = (u8)((pa->cursor + 1) % pa->nopt);
        }
        pa->prev_dir = d;
        if (pr & PAD_X) pa->preview++;
        if (pr & PAD_A) {
            lock(st, pa->cursor);
            return true;
        }
    } else if (ch >= 0) {
        party_player_left(st, c, ch);
        if (pa->popup == PARTY_POPUP_NONE) return false;
    }
    if (pa->timer > 0) pa->timer--;
    if (pa->timer == 0) lock(st, default_pick(st));
    return true;
}

void party_player_left(FsState *st, const SessionContent *c, s32 port)
{
    (void)c;
    PartyState *pa = &st->party;
    // the stage select's picker: drawn again among those still here
    if (st->phase == SESSION_STAGE && pa->picker == port && pa->popup == PARTY_POPUP_NONE) {
        pa->picker = (s8)party_draw(st);
        if (pa->picker >= 0) st->stagesel.pick[pa->picker] = st->menus.stage;
    }
    if (pa->popup == PARTY_POPUP_NONE || pa->locked || pa->chooser != port) return;
    // pass it: a player of the same kind (a loser), else anyone still here; the timer goes on
    s32 who[SESSION_MAX_PLAYERS], n = 0;
    if (pa->popup == PARTY_POPUP_THEME) n = losers(st, who);
    if (!n)
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
            if (here(st, p) && human(st, p) && (st->menus.active[p] || st->desc.slot[p].active)) who[n++] = p;
    if (pa->popup == PARTY_POPUP_TRACK) pa->picker = (s8)(n ? who[party_hash(st, SALT_PASS + pa->seq) % (u32)n] : -1);
    if (!n) {
        pa->chooser = -1;
        lock(st, default_pick(st));
        return;
    }
    pa->chooser = (s8)who[party_hash(st, SALT_PASS + pa->seq) % (u32)n];
    pa->prev_dir = 0;
}

// A theme file's song metadata (NULL none).
static const SessionSong *theme_song_meta(const SessionTheme *t, s32 file)
{
    for (s32 k = 0; t && file >= 0 && k < t->nsongs && k < THEME_MAX_SONGS; k++)
        if (t->sfile[k] == file) return &t->song[k];
    return NULL;
}

bool party_option_song(const FsState *st, const SessionContent *c, s32 popup, u8 opt, SessionSong *out)
{
    memset(out, 0, sizeof *out);
    out->art = -1;
    const SessionTheme *t = party_theme(st, c);
    const SessionSong *m = NULL;
    if (popup == PARTY_POPUP_TRACK) {
        switch (PARTY_TRACK_KIND(opt)) {
        case PARTY_TRACK_MENU:   // "keep the menu music": the menu song under it
            if (!t || !(m = theme_song_meta(t, party_menu_file(st, c))) || !m->title[0]) return false;
            snprintf(out->title, sizeof out->title, "KEEP THE MENU MUSIC");
            snprintf(out->artist, sizeof out->artist, "%s", m->title);
            out->art = m->art;
            return true;
        case PARTY_TRACK_THEME:
            m = theme_song_meta(t, PARTY_TRACK_INDEX(opt));
            break;
        case PARTY_TRACK_PICK: {   // the shipped title table's name for it (data/music/track_equiv.toml: the same file at every peer)
            const SessionCssTrack *pk = party_stage_pick(c, st->menus.stage, PARTY_TRACK_INDEX(opt));
            char tt[SONG_TEXT];
            if (!pk || !gamedata_track_title(pk->game, pk->id, tt, sizeof tt)) return false;
            theme_song_text(tt, out->title, sizeof out->title);
            snprintf(out->artist, sizeof out->artist, "%s", session_game_label(pk->game));
            return true;
        }
        default: {
            s32 stg = st->menus.stage;
            u8 k = PARTY_TRACK_INDEX(opt);
            if (stg >= 0 && stg < c->nstages && k && k <= c->stages[stg].ntracks && c->stages[stg].tmeta[k - 1].title[0])
                m = &c->stages[stg].tmeta[k - 1];
            break;
        }
        }
    }
    if (!m || (!m->title[0] && !m->artist[0] && m->art < 0)) return false;
    *out = *m;
    return true;
}

void party_option_label(const FsState *st, const SessionContent *c, s32 popup, u8 opt, char *out, size_t n)
{
    const SessionTheme *t = party_theme(st, c);
    SessionSong sm;
    if (popup != PARTY_POPUP_THEME && party_option_song(st, c, popup, opt, &sm) && sm.title[0]) {
        snprintf(out, n, "%s", sm.title);
        return;
    }
    if (popup == PARTY_POPUP_THEME) {
        snprintf(out, n, "%s", opt < c->nthemes ? c->themes[opt].label : "?");
        return;
    }
    switch (PARTY_TRACK_KIND(opt)) {
    case PARTY_TRACK_MENU:
        snprintf(out, n, "KEEP THE MENU MUSIC");
        break;
    case PARTY_TRACK_THEME: {
        u8 f = PARTY_TRACK_INDEX(opt);
        snprintf(out, n, "%s", t && t->flabel[f][0] ? t->flabel[f] : "THEME TRACK");
        break;
    }
    default: {
        s32 stg = st->menus.stage;
        u8 k = PARTY_TRACK_INDEX(opt);
        bool have = stg >= 0 && stg < c->nstages;
        const SessionCssTrack *pk = PARTY_TRACK_KIND(opt) == PARTY_TRACK_PICK ? party_stage_pick(c, stg, k) : NULL;
        const char *tid = pk ? pk->id : have && k && k <= c->stages[stg].ntracks ? c->stages[stg].tracks[k - 1] : NULL;
        if (tid) {   // a picked track: its id, upper case (titles live in the inventory)
            char id[SESSION_TRACK_ID];
            size_t i = 0;
            for (const char *p = tid; *p && i + 1 < sizeof id; p++)
                id[i++] = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p == '_' || *p == '-' ? ' ' : *p;
            id[i] = 0;
            snprintf(out, n, "%s: %s", session_game_label(c->stages[stg].game), id);
        } else
            snprintf(out, n, "%s STAGE MUSIC", have ? session_game_label(c->stages[stg].game) : "THE");
        break;
    }
    }
}

// --- the draw ----------------------------------------------------------------------------------------

// The popup's text is in the app's faces (the text hook; the stroke font where there is none): presentation only, fitted from an
// estimate of a face's width (about uidl_text_w_est's per capital, Michroma, the title face, 1.6 times that), so no renderer is asked.
static void text_fit_face(UiDrawList *dl, u32 face, f32 wk, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s)
{
    f32 h = h_max, tw = uidl_text_w_est(s, 1.0F) * wk;   // (by code point: a song's name may be Japanese)
    if (tw * h > w && tw > 0.0F) h = w / tw;
    uidl_text_face(dl, face, x, y + (h_max - h) * 0.5F, h, col, s);
}
static void text_fit(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s)
{
    text_fit_face(dl, UI_FACE_BODY, 1.0F, x, y, w, h_max, col, s);
}

// The popup's layout: full-width rows of a title (and, when any option has song metadata, its artist below),
// with the option's album art as a small square at the row's right end when any option has art.
#define POP_LIST_W 190.0F
#define POP_ROW_ART 16.0F   // a row's height when the options have art (its cover is the row's height less 2)
typedef struct PopLayout {
    f32 x, y, w, h, rowh, list_w;
    bool artist, art;
} PopLayout;

// Option i's row (where party_emit draws it).
static UiRect pop_row(const PopLayout *L, s32 i)
{
    return (UiRect){ L->x + 5.0F, L->y + 19.0F + L->rowh * (f32)i, L->list_w - 10.0F, L->rowh - 1.5F };
}

// A row's cover square: at its right end, inside its frame.
static UiRect pop_cover(const UiRect *r)
{
    f32 s = r->h - 2.0F;
    return (UiRect){ r->x + r->w - s - 1.0F, r->y + 1.0F, s, s };
}

static void pop_layout(const FsState *st, const SessionContent *c, PopLayout *L)
{
    const PartyState *pa = &st->party;
    L->artist = L->art = false;
    for (s32 i = 0; c && i < pa->nopt && pa->popup != PARTY_POPUP_THEME; i++) {
        SessionSong sm;
        if (!party_option_song(st, c, pa->popup, pa->opt[i], &sm)) continue;
        L->artist |= sm.artist[0] != 0;
        L->art |= sm.art >= 0;
    }
    L->rowh = L->art ? POP_ROW_ART : L->artist ? 14.0F : 11.0F;
    L->list_w = POP_LIST_W;
    L->w = L->list_w;
    L->h = 30.0F + L->rowh * (f32)pa->nopt;
    L->x = (UI_SPACE_W - L->w) * 0.5F;
    L->y = (UI_SPACE_H - L->h) * 0.5F - 4.0F;
}

bool party_popup_rect(const FsState *st, const SessionContent *c, f32 *x, f32 *y, f32 *w, f32 *h)
{
    if (st->party.popup == PARTY_POPUP_NONE) return false;
    PopLayout L;
    pop_layout(st, c, &L);
    *x = L.x, *y = L.y, *w = L.w, *h = L.h;
    return true;
}

bool party_art_rect(const FsState *st, const SessionContent *c, s32 i, f32 *x, f32 *y, f32 *w, f32 *h, PartyArt *src)
{
    const PartyState *pa = &st->party;
    if (pa->popup == PARTY_POPUP_NONE || pa->popup == PARTY_POPUP_THEME || i < 0 || i >= pa->nopt) return false;
    PopLayout L;
    pop_layout(st, c, &L);
    SessionSong sm;
    if (!L.art || !party_option_song(st, c, pa->popup, pa->opt[i], &sm) || sm.art < 0) return false;
    UiRect r = pop_row(&L, i), a = pop_cover(&r);
    *x = a.x, *y = a.y, *w = a.w, *h = a.h;
    u8 o = pa->opt[i];
    src->theme = -1, src->file = -1, src->stage = -1, src->track = 0;
    if (pa->popup == PARTY_POPUP_TRACK && PARTY_TRACK_KIND(o) == PARTY_TRACK_GAME) {
        src->stage = st->menus.stage;
        src->track = PARTY_TRACK_INDEX(o);
    } else {
        src->theme = pa->theme;
        src->file = sm.art;
    }
    return true;
}

void party_emit(const FsState *st, const SessionContent *c, UiDrawList *dl)
{
    const PartyState *pa = &st->party;
    if (pa->popup == PARTY_POPUP_NONE) return;
    static const char *const kTitle[] = { "", "STAGE MUSIC", "", "NEXT THEME" };
    const u32 dim = ui_rgba(0, 0, 0, 150), panel = ui_rgba(14, 18, 32, 232), frame = ui_rgba(100, 104, 150, 255),
              text = ui_rgba(232, 232, 244, 255), faint = ui_rgba(140, 142, 168, 255), gold = ui_rgba(255, 214, 110, 255);
    uidl_rect(dl, -200.0F, -100.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 200.0F, dim);
    s32 n = pa->nopt;
    PopLayout L;
    pop_layout(st, c, &L);
    const f32 w = L.w, x = L.x, h = L.h, y = L.y, lw = L.list_w;
    u32 pc = pa->chooser >= 0 ? ui_player_color(pa->chooser) : faint;
    uidl_rect(dl, x, y, w, h, panel);
    uidl_border(dl, x, y, w, h, frame);
    uidl_rect(dl, x, y, w, 1.5F, pc);
    text_fit_face(dl, UI_FACE_TITLE, 1.6F, x + 5.0F, y + 4.0F, w * 0.55F, 5.4F, text, kTitle[pa->popup < 4 ? pa->popup : 0]);
    char who[48];
    if (pa->chooser < 0) snprintf(who, sizeof who, "%s", pa->locked ? "CHOSEN" : "NOBODY IS CHOOSING");
    else snprintf(who, sizeof who, pa->locked ? "P%d CHOSE" : "P%d IS CHOOSING...", (int)pa->chooser + 1);
    {
        const f32 ww = uidl_text_w(who, 3.6F) < 90.0F ? uidl_text_w(who, 3.6F) : 90.0F;
        text_fit(dl, x + w - 5.0F - ww, y + 5.5F, ww, 3.8F, pc, who);
    }
    if (pa->popup == PARTY_POPUP_TRACK) {
        s32 sg = st->menus.stage;
        char sub[64];
        snprintf(sub, sizeof sub, "FOR %s", sg >= 0 && sg < c->nstages ? c->stages[sg].label : "THE STAGE");
        text_fit(dl, x + 5.0F, y + 12.0F, lw - 10.0F, 3.0F, faint, sub);
    } else if (pa->popup == PARTY_POPUP_THEME) {
        text_fit(dl, x + 5.0F, y + 12.0F, w - 10.0F, 3.0F, faint, "A LOSER PICKS THE ROOM'S NEXT THEME");
    }
    for (s32 i = 0; i < n; i++) {
        bool cur = i == pa->cursor;
        UiRect r = pop_row(&L, i);
        uidl_rect(dl, r.x, r.y, r.w, r.h, cur ? ui_rgba(52, 58, 92, 255) : ui_rgba(30, 32, 48, 255));
        if (cur) uidl_border(dl, r.x, r.y, r.w, r.h, pa->locked ? gold : pc);
        uidl_rect(dl, r.x, r.y, cur ? 1.6F : 0.8F, r.h, cur ? (pa->locked ? gold : pc) : ui_rgba(60, 64, 96, 255));   // (the accent down its left edge)
        char lab[64];
        party_option_label(st, c, pa->popup, pa->opt[i], lab, sizeof lab);
        if (pa->popup == PARTY_POPUP_THEME && pa->opt[i] == st->party.theme && !pa->locked) {
            size_t L = strlen(lab);
            snprintf(lab + L, sizeof lab - L, "  (NOW)");
        }
        SessionSong sm;
        bool meta = pa->popup != PARTY_POPUP_THEME && party_option_song(st, c, pa->popup, pa->opt[i], &sm) && sm.artist[0];
        f32 cov = L.art ? r.h + 1.0F : 0.0F;   // (the cover's place at the right end)
        f32 tw = r.w - 8.0F - cov - (cur && pa->locked ? 10.0F : 0.0F);
        if (L.art && meta) {   // (a taller row: the title, its artist under it)
            text_fit(dl, r.x + 4.0F, r.y + 2.4F, tw, 4.6F, cur ? text : faint, lab);
            text_fit(dl, r.x + 4.0F, r.y + 8.8F, tw, 3.2F, cur ? ui_rgba(176, 180, 210, 255) : ui_rgba(112, 114, 140, 255), sm.artist);
        } else if (L.art) {
            text_fit(dl, r.x + 4.0F, r.y + (r.h - 4.6F) * 0.5F, tw, 4.6F, cur ? text : faint, lab);
        } else if (L.artist) {   // the title, its artist or source under it
            text_fit(dl, r.x + 4.0F, r.y + (meta ? 1.6F : (r.h - 4.4F) * 0.5F), tw, 4.4F, cur ? text : faint, lab);   // (alone: centred)
            if (meta) text_fit(dl, r.x + 4.0F, r.y + 7.9F, tw, 3.0F, cur ? ui_rgba(176, 180, 210, 255) : ui_rgba(112, 114, 140, 255), sm.artist);
        } else {
            text_fit(dl, r.x + 4.0F, r.y + 2.2F, tw, 4.6F, cur ? text : faint, lab);
        }
        if (cur && pa->locked) text_fit_face(dl, UI_FACE_TITLE, 1.6F, r.x + r.w - 10.0F - cov, r.y + (r.h - 3.8F) * 0.5F, 8.0F, 3.8F, gold, "OK");
        f32 bx, by, bw, bh;
        PartyArt src;
        if (party_art_rect(st, c, i, &bx, &by, &bw, &bh, &src)) {   // its cover, drawn over this by the app
            uidl_rect(dl, bx, by, bw, bh, ui_rgba(22, 24, 38, 255));
            uidl_border(dl, bx, by, bw, bh, cur ? pc : ui_rgba(52, 54, 78, 255));
        }
    }
    // the timer, then the hint
    f32 frac = pa->locked ? 0.0F : (f32)pa->timer / (f32)PARTY_POPUP_TICKS;
    f32 ry = y + h - 11.0F;
    uidl_rect(dl, x + 5.0F, ry + 2.0F, w - 10.0F, 1.6F, ui_rgba(40, 42, 60, 255));
    uidl_rect(dl, x + 5.0F, ry + 2.0F, (w - 10.0F) * frac, 1.6F, pc);
    const char *hint = pa->locked                       ? ""
                       : pa->popup == PARTY_POPUP_TRACK ? "A CHOOSE   B BACK   X PREVIEW: ONLY YOU HEAR IT"
                                                        : "A CHOOSE   X PREVIEW: ONLY YOU HEAR IT";
    text_fit(dl, x + 5.0F, ry + 6.0F, w - 10.0F, 3.0F, faint, hint);
    (void)gold;
}
