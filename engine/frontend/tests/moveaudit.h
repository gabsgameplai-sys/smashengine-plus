// moveaudit.h — what frontend_sm4sh_moveaudit and frontend_ultimate_moveaudit share: the move list and its pads, the per-move
// stderr capture (each game's "not bound" / "missing native" diagnostics, once per sim per key: the tools clear the sim's
// warned list before each move, so a move's own lines are its own), and the JSON line every move writes.
//
// The audit is a set of observations, not a verdict: tools/dev/moveaudit.py ranks them (research/<game>/audit/).
#pragma once
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sm_player.h"
#include "sm_sim.h"

// --- the moves --------------------------------------------------------------------------------------------------------------
// MA_GROUND: from Wait, the dummy MA_GAP ahead (the dash attack's MA_DASH_GAP). MA_AIR: a short hop first, the dummy MA_AIR_GAP ahead, the move on the tick after
// the fighter left the ground. MA_GRAB: the dummy MA_GRAB_GAP ahead, a grab, then the throw's stick once the grab holds (CATCH_WAIT). Specials: B (with the slot's stick)
// held `hold` ticks; slot 0 is also run with a tap (2 ticks) and a long hold (90) on the ground: whether a held B charges.
enum { MA_GROUND, MA_AIR, MA_GRAB };
enum { MA_NORMAL, MA_SPECIAL, MA_THROW };
#define MA_GAP 14.0F
#define MA_GRAB_GAP 9.0F
#define MA_AIR_GAP 10.0F
#define MA_DASH_GAP 30.0F   // (the dash attack: 10 ticks of dash first)
typedef struct MaMove {
    const char *name;
    u8 where, cls;
    s8 sx, sy, cx, cy;   // the stick / C-stick held from the press (C-stick: 3 ticks)
    u16 press;           // buttons pressed
    u8 hold;             // ticks the buttons are held (0: 1 tick)
    u8 repeat;           // presses every `repeat` ticks for 60 ticks (the jab's follow-ups), 0 none
    u8 stick_first;      // ticks the stick is held before the press (tilts: the stick settles under the smash flick)
    s8 slot;             // specials: 0 n .. 3 lw; throws: 0 f 1 b 2 hi 3 lw; -1 none
} MaMove;

#define MA_STICK 127   // a full stick on the canonical pad (Smash 4 clamps its GC unit at 80; Ultimate's curve reaches its 120 by 109)
static const MaMove kMaMoves[] = {
    { "jab", MA_GROUND, MA_NORMAL, 0, 0, 0, 0, SM_PAD_A, 2, 6, 0, -1 },
    { "dash_attack", MA_GROUND, MA_NORMAL, 127, 0, 0, 0, SM_PAD_A, 2, 0, 10, -1 },
    { "ftilt", MA_GROUND, MA_NORMAL, 42, 0, 0, 0, SM_PAD_A, 2, 0, 4, -1 },
    { "utilt", MA_GROUND, MA_NORMAL, 0, 42, 0, 0, SM_PAD_A, 2, 0, 4, -1 },
    { "dtilt", MA_GROUND, MA_NORMAL, 0, -62, 0, 0, SM_PAD_A, 2, 0, 6, -1 },
    { "fsmash", MA_GROUND, MA_NORMAL, 0, 0, 127, 0, 0, 0, 0, 0, -1 },
    { "usmash", MA_GROUND, MA_NORMAL, 0, 0, 0, 127, 0, 0, 0, 0, -1 },
    { "dsmash", MA_GROUND, MA_NORMAL, 0, 0, 0, -127, 0, 0, 0, 0, -1 },
    { "nair", MA_AIR, MA_NORMAL, 0, 0, 0, 0, SM_PAD_A, 2, 0, 0, -1 },
    { "fair", MA_AIR, MA_NORMAL, 0, 0, 127, 0, 0, 0, 0, 0, -1 },
    { "bair", MA_AIR, MA_NORMAL, 0, 0, -127, 0, 0, 0, 0, 0, -1 },
    { "uair", MA_AIR, MA_NORMAL, 0, 0, 0, 127, 0, 0, 0, 0, -1 },
    { "dair", MA_AIR, MA_NORMAL, 0, 0, 0, -127, 0, 0, 0, 0, -1 },
    { "fthrow", MA_GRAB, MA_THROW, MA_STICK, 0, 0, 0, SM_PAD_Z, 2, 0, 0, 0 },
    { "bthrow", MA_GRAB, MA_THROW, -MA_STICK, 0, 0, 0, SM_PAD_Z, 2, 0, 0, 1 },
    { "uthrow", MA_GRAB, MA_THROW, 0, MA_STICK, 0, 0, SM_PAD_Z, 2, 0, 0, 2 },
    { "dthrow", MA_GRAB, MA_THROW, 0, -MA_STICK, 0, 0, SM_PAD_Z, 2, 0, 0, 3 },
    { "n_ground", MA_GROUND, MA_SPECIAL, 0, 0, 0, 0, SM_PAD_B, 20, 0, 0, 0 },
    { "s_ground", MA_GROUND, MA_SPECIAL, MA_STICK, 0, 0, 0, SM_PAD_B, 20, 0, 0, 1 },
    { "hi_ground", MA_GROUND, MA_SPECIAL, 0, MA_STICK, 0, 0, SM_PAD_B, 20, 0, 0, 2 },
    { "lw_ground", MA_GROUND, MA_SPECIAL, 0, -MA_STICK, 0, 0, SM_PAD_B, 20, 0, 0, 3 },
    { "n_air", MA_AIR, MA_SPECIAL, 0, 0, 0, 0, SM_PAD_B, 20, 0, 0, 0 },
    { "s_air", MA_AIR, MA_SPECIAL, MA_STICK, 0, 0, 0, SM_PAD_B, 20, 0, 0, 1 },
    { "hi_air", MA_AIR, MA_SPECIAL, 0, MA_STICK, 0, 0, SM_PAD_B, 20, 0, 0, 2 },
    { "lw_air", MA_AIR, MA_SPECIAL, 0, -MA_STICK, 0, 0, SM_PAD_B, 20, 0, 0, 3 },
    // the charge check (ground): a tap and a long hold of each special's button
    { "n_tap", MA_GROUND, MA_SPECIAL, 0, 0, 0, 0, SM_PAD_B, 2, 0, 0, 0 },
    { "n_hold", MA_GROUND, MA_SPECIAL, 0, 0, 0, 0, SM_PAD_B, 90, 0, 0, 0 },
    { "s_tap", MA_GROUND, MA_SPECIAL, MA_STICK, 0, 0, 0, SM_PAD_B, 2, 0, 0, 1 },
    { "s_hold", MA_GROUND, MA_SPECIAL, MA_STICK, 0, 0, 0, SM_PAD_B, 90, 0, 0, 1 },
    { "lw_tap", MA_GROUND, MA_SPECIAL, 0, -MA_STICK, 0, 0, SM_PAD_B, 2, 0, 0, 3 },
    { "lw_hold", MA_GROUND, MA_SPECIAL, 0, -MA_STICK, 0, 0, SM_PAD_B, 90, 0, 0, 3 },
};
#define MA_NMOVES ((s32)(sizeof kMaMoves / sizeof kMaMoves[0]))
// Player 0's pad at tick u of move m. `t_ref`: a throw's, the tick the grab first held (the throw's stick from then); an air
// move's, the first tick in the air; -1 not yet.
static inline void ma_pad(const MaMove *m, s32 u, s32 t_ref, SmPad *p)
{
    memset(p, 0, sizeof *p);
    s32 t0 = m->stick_first;
    if (m->where == MA_AIR) {
        if (u < 1) p->buttons = SM_PAD_X;
        if (t_ref < 0) return;
        t0 = t_ref + 1;
    }
    if (m->cls == MA_THROW) {
        if (u < 2) p->buttons = SM_PAD_Z;
        if (t_ref >= 0 && u >= t_ref + 4 && u < t_ref + 10) p->sx = m->sx, p->sy = m->sy;
        return;
    }
    if (m->where == MA_GROUND && m->stick_first && u < t0) p->sx = m->sx, p->sy = m->sy;
    if (u < t0) return;
    s32 j = u - t0;
    s32 hold = m->hold ? m->hold : 1;
    bool on = j < hold || (m->repeat && j < 60 && j % m->repeat < hold);
    if (on) p->buttons |= m->press;
    // (a special's stick for its first 6 ticks; the long hold keeps it with the button, as a player holding the move does: Sonic's
    // Spin Charge goes on to its hold only with the stick still down when the start ends, Smash 4 msc script_2271: G32 <= common 0x200001a)
    if (m->cls == MA_SPECIAL ? j < (hold >= 90 ? hold : hold < 6 ? hold : 6) : on) p->sx = m->sx, p->sy = m->sy;
    if ((m->cx || m->cy) && j < 3) p->cx = m->cx, p->cy = m->cy;
}

// --- stderr per move ------------------------------------------------------------------------------------------------------
typedef struct MaCapture {
    int saved, fd;
    char path[64];
} MaCapture;

static inline void ma_capture_init(MaCapture *c)
{
    snprintf(c->path, sizeof c->path, "/tmp/moveaudit.%d.err", (int)getpid());
    c->fd = open(c->path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    unlink(c->path);   // (gone when the process ends)
    c->saved = -1;
}

static inline void ma_capture_begin(MaCapture *c)
{
    if (c->fd < 0) return;
    fflush(stderr);
    if (ftruncate(c->fd, 0) != 0) return;
    lseek(c->fd, 0, SEEK_SET);
    c->saved = dup(2);
    dup2(c->fd, 2);
}

// The text written since ma_capture_begin (NUL-terminated, at most n - 1 bytes).
static inline void ma_capture_end(MaCapture *c, char *out, size_t n)
{
    out[0] = 0;
    if (c->saved < 0) return;
    fflush(stderr);
    dup2(c->saved, 2);
    close(c->saved);
    c->saved = -1;
    off_t len = lseek(c->fd, 0, SEEK_END);
    lseek(c->fd, 0, SEEK_SET);
    size_t k = len < 0 ? 0 : (size_t)len < n - 1 ? (size_t)len : n - 1;
    ssize_t r = k ? read(c->fd, out, k) : 0;
    out[r > 0 ? r : 0] = 0;
}

// --- JSON -----------------------------------------------------------------------------------------------------------------
static inline void ma_json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; s && *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') fprintf(f, "\\%c", ch);
        else if (ch == '\n') fputs("\\n", f);
        else if (ch < 0x20) fprintf(f, "\\u%04x", ch);
        else fputc(ch, f);
    }
    fputc('"', f);
}

// The distinct lines of a capture as a JSON array (a line repeated by several moves' sims is printed once per move).
static inline void ma_json_lines(FILE *f, const char *text)
{
    fputc('[', f);
    bool first = true;
    for (const char *p = text; p && *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n > 0) {
            char line[400];
            size_t k = n < sizeof line - 1 ? n : sizeof line - 1;
            memcpy(line, p, k);
            line[k] = 0;
            if (!first) fputc(',', f);
            ma_json_str(f, line);
            first = false;
        }
        p = e ? e + 1 : p + n;
    }
    fputc(']', f);
}

// A small set of ints (article ids, statuses, motions) kept in first-seen order.
#define MA_SET 24
typedef struct MaSet {
    s32 n;
    s32 v[MA_SET];
} MaSet;
static inline bool ma_set_has(const MaSet *s, s32 v)
{
    for (s32 i = 0; i < s->n; i++)
        if (s->v[i] == v) return true;
    return false;
}
static inline void ma_set_add(MaSet *s, s32 v)
{
    if (!ma_set_has(s, v) && s->n < MA_SET) s->v[s->n++] = v;
}
static inline void ma_json_set(FILE *f, const MaSet *s, bool hex)
{
    fputc('[', f);
    for (s32 i = 0; i < s->n; i++) fprintf(f, hex ? "%s\"0x%x\"" : "%s%d", i ? "," : "", (int)s->v[i]);
    fputc(']', f);
}

static inline bool ma_finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e5F || a[i] < -1e5F) return false;
    return true;
}

// The entity whose owner chain (Link.owner, up to 3 steps) reaches a fighter of port 0, the audited player (its leader or another of
// its bodies: Nana, Luma, a resting form).
static inline bool ma_owned_by0(World *w, const Entity *e)
{
    for (int k = 0; k < 3 && e; k++) {
        if (e->link.owner == SM_NO_ENTITY) return false;
        const Entity *o = world_entity(w, e->link.owner);
        if (o && o->kind == SM_KIND_FIGHTER && o->fighter.port == 0) return true;
        e = o;
    }
    return false;
}

// Whether entity index i is a fighter of port 0 (a hit event's attacker or owner).
static inline bool ma_port0(const World *w, s32 i) { return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == 0; }

// The cheap check's moves that must hit the copy in front (the rest may whiff by their reach: a back air, an up air over a standing
// copy). Every normal and throw must start, and none may write a diagnostic.
static inline bool ma_cheap_must_hit(const char *move)
{
    static const char *const k[] = { "jab", "dash_attack", "ftilt", "dtilt", "fsmash", "usmash", "dsmash", "nair", "fthrow", "bthrow", "uthrow", "dthrow" };
    for (u32 i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!strcmp(k[i], move)) return true;
    return false;
}
