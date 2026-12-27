// bakeseq.c — see bakeseq.h.
#include "bakeseq.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// manifest.c's kManifestGameKeys (this library doesn't link the manifest)
static const char *const kGameKeys[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

const char *const kBakeSeqPhaseNames[BSEQ_PHASES] = { "off", "loading", "still", "idle", "spin", "select", "select idle" };

// --- the spin --------------------------------------------------------------------------------------------------------------

void css_spin_step(f32 *rot, bool *posed, bool selected, f32 dt)
{
    // ref: mnPlayersVSFighterProcUpdate: 2 degrees a frame while hovering; once picked, 20 a frame until past 360 (then
    // 0: facing front) and the selected pose, at once if already front (< 0.1).
    if (!selected) {
        *rot += 2.0F * dt;
        while (*rot >= 360.0F) *rot -= 360.0F;
    } else if (!*posed) {
        if (*rot < 0.1F) {
            *posed = true;
        } else {
            *rot += 20.0F * dt;
            if (*rot >= 360.0F) *rot = 0.0F, *posed = true;
        }
    }
}

// --- the sequence ------------------------------------------------------------------------------------------------------------

f32 bake_seq_frame(f32 t, f32 len)
{
    if (len < 0.0F) len = 0.0F;
    if (t < 0.0F) t = len + 1.0F + t;
    return t < 0.0F ? 0.0F : t > len ? len : t;
}

f32 bake_seq_select_end(const BakeSpec *s, f32 len)
{
    f32 a = bake_seq_frame(s->select_from, len), b = bake_seq_frame(s->select_to, len);
    return b < a ? a : b;
}

const char *bake_seq_select_default(s32 game) { return game == 0 || game == 1 ? "selected" : "appeal_hi"; }

const char *bake_seq_motion(const BakeSpec *s, s32 game, s32 track)
{
    switch (track) {
    case BSEQ_STILL: return s->motion[0] ? s->motion : "wait";
    case BSEQ_IDLE: return s->idle[0] ? s->idle : s->motion[0] ? s->motion : "wait";   // (unset: the still's motion)
    case BSEQ_SELECT_IDLE: return s->select_idle;
    default: return s->select[0] ? s->select : bake_seq_select_default(game);
    }
}

// --- a fighter without some of the spec's motions ------------------------------------------------------------------------

static void fb_add(char (*out)[BAKE_NAME], s32 *n, s32 max, const char *skip, const char *name)
{
    if (*n >= max || !strcmp(name, skip)) return;
    for (s32 k = 0; k < *n; k++)
        if (!strcmp(out[k], name)) return;
    snprintf(out[(*n)++], BAKE_NAME, "%s", name);
}

s32 bake_motion_fallbacks(s32 game, const char *name, char (*out)[BAKE_NAME], s32 max)
{
    s32 n = 0;
    const s32 nwin = game == 0 ? 4 : 3;   // (SSB64 has a fourth victory pose)
    int num = 0, len = 0;
    const bool us = !strncmp(name, "win_", 4);   // Ultimate's own spelling
    char b[BAKE_NAME];
    if ((sscanf(name, us ? "win_%d%n" : "win%d%n", &num, &len) == 1) && num >= 1 && num <= 9) {
        const char *suffix = name + len;   // "" or "_wait"
        if (!suffix[0] || !strcmp(suffix, "_wait"))   // another win of the same kind, from the next one round
            for (s32 k = 1; k < nwin; k++) {
                snprintf(b, sizeof b, us ? "win_%d%s" : "win%d%s", (num - 1 + k) % nwin + 1, suffix);
                fb_add(out, &n, max, name, b);
            }
    } else if (!strncmp(name, "appeal_", 7)) {
        static const char *const kAp[] = { "appeal_hi", "appeal_s", "appeal_lw" };
        for (u32 i = 0; i < 3; i++) fb_add(out, &n, max, name, kAp[i]);
    }
    // then any victory or taunt the fighter has, its wait, and SSB64's select-screen pose
    static const char *const kTail[] = { "win1", "win2", "win3", "appeal_hi", "appeal_s", "appeal_lw", "wait", "selected" };
    const bool win_wait = num > 0 && strstr(name, "_wait");
    for (u32 i = 0; i < sizeof kTail / sizeof kTail[0]; i++) {
        if (win_wait && i == 0) fb_add(out, &n, max, name, "wait");   // (a victory's wait: the plain wait before the wins)
        fb_add(out, &n, max, name, kTail[i]);
    }
    return n;
}

void bake_spec_rename_motion(BakeSpec *s, const char *from, const char *to)
{
    char f[BAKE_NAME];
    snprintf(f, sizeof f, "%s", from);   // (from may be one of the fields)
    char *fields[] = { s->motion, s->face, s->idle, s->select, s->select_idle };
    for (u32 i = 0; i < sizeof fields / sizeof fields[0]; i++)
        if (!strcmp(fields[i], f)) snprintf(fields[i], BAKE_NAME, "%s", to);
}

bool bake_spec_rebase_still(BakeSpec *s, const BakeStill *b)
{
    if (!b->motion[0] || (!strcmp(s->motion, b->motion) && s->frame == b->frame)) return false;
    char old[BAKE_NAME];
    snprintf(old, sizeof old, "%s", s->motion);
    const bool idle_was_still = !s->idle[0] || !strcmp(s->idle, old);
    snprintf(s->motion, sizeof s->motion, "%s", b->motion);
    s->frame = b->frame, s->yaw = b->yaw;
    snprintf(s->face, sizeof s->face, "%s", b->face);
    s->face_frame = b->face_frame;
    if (idle_was_still) {   // the bake's motion loops whole, at the game's rate; a still at its end (a victory's last
                            // frame) loops that end slowly, back and forth, as Melee's and SSB64's defaults do
        snprintf(s->idle, sizeof s->idle, "%s", b->motion);
        s->loop_from[0] = 0.0F, s->loop_to[0] = -1.0F, s->loop_mode[0] = BAKE_LOOP_WRAP, s->loop_seam[0] = 0.0F, s->loop_speed[0] = 1.0F;
        if (b->frame < 0.0F)
            s->loop_from[0] = b->frame - 4.0F, s->loop_to[0] = b->frame, s->loop_mode[0] = BAKE_LOOP_PINGPONG, s->loop_speed[0] = 0.1F;
        if (!s->select_idle[0]) {   // (linked, or none: the select goes back to the idle loop)
            s->loop_from[1] = s->loop_from[0], s->loop_to[1] = s->loop_to[0], s->loop_mode[1] = s->loop_mode[0];
            s->loop_seam[1] = s->loop_seam[0], s->loop_speed[1] = s->loop_speed[0];
        }
        if (!strcmp(s->select, old)) {   // it stopped where the old loop began: now it plays out and blends
            s->select_to = -1.0F;
            if (s->blend[2] < s->blend[0]) s->blend[2] = s->blend[0];
        }
    }
    return true;
}

void bake_motion_name(const char *raw, char *out, size_t n)
{
    if (!n) return;
    size_t k = 0;
    for (size_t i = 0; raw[i] && k + 1 < n; i++) {
        char c = raw[i];
        bool up = c >= 'A' && c <= 'Z';
        if (c == '_' || c == ' ' || c == '-') {
            if (k && out[k - 1] != '_') out[k++] = '_';
            continue;
        }
        if (up && k && out[k - 1] != '_' && k + 2 < n) out[k++] = '_';   // (each capital starts a word: "SR" is s_r)
        out[k++] = up ? (char)(c - 'A' + 'a') : c;
    }
    while (k && out[k - 1] == '_') k--;
    out[k] = 0;
}

// The loop's range [a, b] in its motion (len its last frame).
static void loop_range(const BakeSpec *s, s32 loop, f32 len, f32 *a, f32 *b)
{
    *a = bake_seq_frame(s->loop_from[loop], len), *b = bake_seq_frame(s->loop_to[loop], len);
    if (*b < *a) *b = *a;
}

// The wrap's seam (frames), at most the loop's length.
static f32 loop_seam(const BakeSpec *s, s32 loop, f32 span)
{
    f32 n = s->loop_seam[loop];
    return n <= 0.0F ? 0.0F : n > span ? span : n;
}

void bake_seq_loop_frame(const BakeSpec *s, s32 loop, f32 len, f32 u, BakeLoopFrame *out)
{
    f32 a, b;
    loop_range(s, loop, len < 0.0F ? 0.0F : len, &a, &b);
    f32 S = b - a;
    out->f2 = 0.0F, out->w = 0.0F;
    if (u < 0.0F) {   // the lead-in
        out->f = a + u < 0.0F ? 0.0F : a + u;
        return;
    }
    if (S <= 0.0F) {
        out->f = a;
        return;
    }
    switch (s->loop_mode[loop]) {
    case BAKE_LOOP_HOLD: out->f = a + u > b ? b : a + u; return;
    case BAKE_LOOP_PINGPONG: {
        f32 p = u - 2.0F * S * floorf(u / (2.0F * S));
        out->f = p <= S ? a + p : a + 2.0F * S - p;
        return;
    }
    default: {   // wrap: the first pass from..to (and the step back to from: a period of S + 1, as a whole motion loops)
        f32 P = S + 1.0F, N = loop_seam(s, loop, S);
        f32 pos = u < P ? u : N + (u - P) - (P - N) * floorf((u - P) / (P - N));
        out->f = a + pos > b ? b : a + pos;
        if (N > 0.0F && pos >= P - N) out->w = (pos - (P - N)) / N, out->f2 = a + (pos - (P - N));
        return;
    }
    }
}

void bake_seq_reset(BakeSeq *q, u64 key)
{
    memset(q, 0, sizeof *q);
    q->key = key;
    q->phase = BSEQ_LOADING;
    q->cur = BSEQ_STILL, q->prev = -1;
    q->press_age = -1.0F;
}

// A track's time kept in its range: the still's and the select's held at their ends; a loop's clock kept small (whole
// periods taken off once well past its first pass: the same frame).
static f32 track_time(const BakeSpec *s, const BakeSeqLens *len, s32 track, f32 t)
{
    f32 L = len->len[track] > 0.0F ? len->len[track] : 0.0F;
    if (track == BSEQ_IDLE || track == BSEQ_SELECT_IDLE) {
        s32 k = track == BSEQ_IDLE ? BAKE_LOOP_IDLE : BAKE_LOOP_SELECT_IDLE;
        f32 a, b;
        loop_range(s, k, L, &a, &b);
        f32 S = b - a;
        if (t < 0.0F) return t;
        if (S <= 0.0F) return 0.0F;
        switch (s->loop_mode[k]) {
        case BAKE_LOOP_HOLD: return t > S + 1.0F ? S + 1.0F : t;
        case BAKE_LOOP_PINGPONG: return t >= 4.0F * S ? t - 2.0F * S * floorf(t / (2.0F * S)) : t;
        default: {
            f32 Q = S + 1.0F - loop_seam(s, k, S);   // (the passes after the first)
            return t >= S + 1.0F + 2.0F * Q ? t - Q * (floorf((t - (S + 1.0F)) / Q) - 1.0F) : t;
        }
        }
    }
    if (track == BSEQ_SELECT) {
        f32 e = bake_seq_select_end(s, L);
        return t > e ? e : t < 0.0F ? 0.0F : t;
    }
    return t > L ? L : t < 0.0F ? 0.0F : t;
}

static f32 track_rate(const BakeSpec *s, s32 track)
{
    f32 r = track == BSEQ_IDLE ? s->loop_speed[BAKE_LOOP_IDLE] : track == BSEQ_SELECT_IDLE ? s->loop_speed[BAKE_LOOP_SELECT_IDLE] : 1.0F;
    return r > 0.0F ? r : 1.0F;   // (0: a spec built by hand, unresolved)
}

static void start(BakeSeq *q, s32 track, f32 t, f32 blend)
{
    if (blend > 0.0F) q->prev = q->cur, q->prev_t = q->cur_t;
    else q->prev = -1;
    q->cur = (s8)track, q->cur_t = t;
    q->blend_t = 0.0F, q->blend_len = blend;
}

static void start_select(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *len)
{
    start(q, BSEQ_SELECT, bake_seq_frame(s->select_from, len->len[BSEQ_SELECT]), s->blend[1]);
    q->phase = BSEQ_SELECTING;
}

// What a track shows at its clock: a loop's frame (and seam), the others' clock as it is.
static void track_frames(const BakeSpec *s, const BakeSeqLens *len, s32 track, f32 t, f32 out[3])
{
    out[0] = t, out[1] = 0.0F, out[2] = 0.0F;
    if (track != BSEQ_IDLE && track != BSEQ_SELECT_IDLE) return;
    BakeLoopFrame lf;
    bake_seq_loop_frame(s, track == BSEQ_IDLE ? BAKE_LOOP_IDLE : BAKE_LOOP_SELECT_IDLE, len->len[track], t, &lf);
    out[0] = lf.f, out[1] = lf.f2, out[2] = lf.w;
}

static void step(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *len, u64 key, bool loaded, bool pressed, f32 dt);
void bake_seq_step(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *len, u64 key, bool loaded, bool pressed, f32 dt)
{
    step(q, s, len, key, loaded, pressed, dt);
    if (q->cur >= 0) track_frames(s, len, q->cur, q->cur_t, q->cur_f);
    if (q->prev >= 0) track_frames(s, len, q->prev, q->prev_t, q->prev_f);
}

static void step(BakeSeq *q, const BakeSpec *s, const BakeSeqLens *len, u64 key, bool loaded, bool pressed, f32 dt)
{
    if (q->key != key || q->phase == BSEQ_OFF) {
        bake_seq_reset(q, key);
        q->pressed = pressed;   // (arriving pressed is no press)
    }
    if (dt < 0.0F) dt = 0.0F;
    if (q->phase == BSEQ_LOADING) {
        // a press while it loads: the still stays, its age counted (the caller's, when it set one)
        if (!pressed) q->press_age = -1.0F;
        else if (!q->pressed) q->press_age = q->press_age > 0.0F ? q->press_age : 0.0F;
        else if (q->press_age >= 0.0F) q->press_age += dt;
        q->pressed = pressed;
        if (!loaded) return;
        // the live model, exactly at the still: its motion at the still's frame, unturned, this very step
        q->phase = BSEQ_PLAY;
        q->cur = BSEQ_STILL, q->prev = -1;
        q->cur_t = bake_seq_frame(s->frame, len->len[BSEQ_STILL]);
        q->played = q->live = q->rot = 0.0F;
        q->posed = false;
        if (pressed && q->press_age >= 0.0F) {
            // pressed before it could play: the press now, then as many frames as it has been, so the pose is where the
            // select motion would be (the lock-in's sound is that far along); `live` counts them too (the still's hand-off
            // is as far along as the model would be: a late arrival cuts to it)
            const f32 age = q->press_age < BSEQ_CATCHUP_MAX ? q->press_age : BSEQ_CATCHUP_MAX;
            q->pressed = false;
            step(q, s, len, key, true, true, 0.0F);
            for (f32 t = 0.0F; t < age; t += 1.0F) step(q, s, len, key, true, true, age - t < 1.0F ? age - t : 1.0F);
        }
        q->press_age = -1.0F;
        return;
    }
    bool rise = pressed && !q->pressed, fall = !pressed && q->pressed;
    q->pressed = pressed;
    q->live += dt;
    // the clocks (a loop at its speed)
    q->cur_t = track_time(s, len, q->cur, q->cur_t + dt * track_rate(s, q->cur));
    if (q->prev >= 0) {
        q->prev_t = track_time(s, len, q->prev, q->prev_t + dt * track_rate(s, q->prev));
        q->blend_t += dt;
        if (q->blend_t >= q->blend_len) q->prev = -1;
    }
    // the spin (SSB64's rule), or none: front at once
    if (rise || fall) q->posed = false;
    if (s->spin) css_spin_step(&q->rot, &q->posed, pressed, dt);
    else q->rot = 0.0F, q->posed = pressed;
    bool has_select = len->len[BSEQ_SELECT] >= 0.0F;   // (the caller passes < 0 for a missing select motion)
    switch (q->phase) {
    case BSEQ_PLAY: {
        q->played += dt;
        bool done = s->still_play < 0.0F ? q->cur_t >= (len->len[BSEQ_STILL] > 0.0F ? len->len[BSEQ_STILL] : 0.0F) : q->played >= s->still_play;
        if (done) {   // into the idle loop; the still's own motion carries on where it is (no jump, no blend) when the loop
                      // is ahead of it (a frame before its `from` plays on into it); past the loop, or another motion, blends
            f32 a, b;
            loop_range(s, BAKE_LOOP_IDLE, len->len[BSEQ_IDLE] > 0.0F ? len->len[BSEQ_IDLE] : 0.0F, &a, &b);
            if (!strcmp(bake_seq_motion(s, -1, BSEQ_IDLE), bake_seq_motion(s, -1, BSEQ_STILL)) && q->cur_t <= b + 1e-3F)
                start(q, BSEQ_IDLE, q->cur_t - a, 0.0F);
            else start(q, BSEQ_IDLE, 0.0F, s->blend[0]);
            q->phase = BSEQ_LOOP;
        }
        break;
    }
    case BSEQ_SELECTING:
        if (fall) {   // released during it: back to idle
            start(q, BSEQ_IDLE, 0.0F, s->blend[0]);
            q->phase = BSEQ_LOOP;
        } else if (q->cur_t >= bake_seq_select_end(s, len->len[BSEQ_SELECT])) {
            if (len->len[BSEQ_SELECT_IDLE] >= 0.0F) start(q, BSEQ_SELECT_IDLE, 0.0F, s->blend[2]), q->phase = BSEQ_HELD;
            else start(q, BSEQ_IDLE, 0.0F, s->blend[2]), q->phase = BSEQ_LOOP;   // (none: SSB64's, back to idle)
        }
        break;
    case BSEQ_HELD:   // the select's loop while locked in; a release blends back to idle
        if (fall) start(q, BSEQ_IDLE, 0.0F, s->blend[0]), q->phase = BSEQ_LOOP;
        break;
    case BSEQ_SPIN:
        if (fall) q->phase = q->cur == BSEQ_STILL ? BSEQ_PLAY : BSEQ_LOOP;
        else if (q->posed) start_select(q, s, len);
        break;
    default: break;
    }
    if (rise && has_select && q->phase != BSEQ_SELECTING && q->phase != BSEQ_HELD) {
        if (s->spin && !q->posed) q->phase = BSEQ_SPIN;
        else start_select(q, s, len);
    }
}

void bake_seq_pose(const BakeSeq *q, BakeSeqPose *out)
{
    memset(out, 0, sizeof *out);
    out->rot = q->rot;
    out->track[1] = q->cur, out->t[1] = q->cur_f[0], out->t2[1] = q->cur_f[1], out->w2[1] = q->cur_f[2];
    out->track[0] = q->prev, out->t[0] = q->prev_f[0], out->t2[0] = q->prev_f[1], out->w2[0] = q->prev_f[2];
    if (q->prev >= 0 && q->blend_len > 0.0F) {
        f32 u = q->blend_t / q->blend_len;
        u = u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
        out->w = u * u * (3.0F - 2.0F * u);
    } else {
        out->track[0] = -1, out->w = 1.0F, out->t2[0] = out->w2[0] = 0.0F;
    }
}

// --- the tables ----------------------------------------------------------------------------------------------------------------

const BakeSpecTable *bake_specs_find(const BakeSpecs *s, s32 game, const char *id, s32 costume)
{
    for (s32 i = 0; s && i < s->n; i++)
        if (s->t[i].game == game && s->t[i].costume == costume && !strcmp(s->t[i].id, id ? id : "")) return &s->t[i];
    return NULL;
}

BakeSpecTable *bake_specs_table(BakeSpecs *s, s32 game, const char *id, s32 costume)
{
    BakeSpecTable *t = (BakeSpecTable *)bake_specs_find(s, game, id, costume);
    if (t) return t;
    if (s->n >= BAKE_SPEC_MAX) return NULL;
    t = &s->t[s->n++];
    memset(t, 0, sizeof *t);
    t->game = (s8)game, t->costume = (s8)costume;
    snprintf(t->id, sizeof t->id, "%s", id ? id : "");
    return t;
}

void bake_specs_prune(BakeSpecs *s)
{
    s32 k = 0;
    for (s32 i = 0; i < s->n; i++)
        if (s->t[i].set) s->t[k++] = s->t[i];
    s->n = k;
}

bool bake_table_has_cell_bodies(const BakeSpecTable *t) { return t && (t->set & BS_CELL) && (t->s.cell.set & BC_BODIES); }

bool bake_table_cell_body_put(BakeSpecTable *t, const BakeSpec *cell, s32 i, const f32 b[BAKE_BODY_F])
{
    if (!t || !cell || i < 0 || i >= cell->nbody || i >= BAKE_BODIES - 1) return false;
    BakeCellOv *c = &t->s.cell;
    if (!bake_table_has_cell_bodies(t)) {   // (seeded: where the cell's bodies are now)
        if (!(t->set & BS_CELL)) c->set = 0;   // (a table without cell_* keys: nothing of its cell block is live)
        memcpy(c->body, cell->body, sizeof c->body);
        c->nbody_set = cell->nbody, c->set |= BC_BODIES, t->set |= BS_CELL;
    }
    for (s32 j = c->nbody_set; j <= i; j++) memcpy(c->body[j], cell->body[j], sizeof(f32) * BAKE_BODY_F);   // (a shorter list: grown from the cell's)
    if (c->nbody_set <= i) c->nbody_set = (u8)(i + 1);
    memcpy(c->body[i], b, sizeof(f32) * BAKE_BODY_F);
    return true;
}

bool bake_table_cell_bodies_reset(BakeSpecTable *t)
{
    if (!bake_table_has_cell_bodies(t)) return false;
    t->s.cell.set &= ~(u32)BC_BODIES, t->s.cell.nbody_set = 0;
    memset(t->s.cell.body, 0, sizeof t->s.cell.body);
    if (!t->s.cell.set) t->set &= ~(u64)BS_CELL;
    return true;
}

static bool feq(f32 a, f32 b) { return fabsf(a - b) <= 1e-6F * (1.0F + fabsf(a)); }

bool bake_spec_table_equal(const BakeSpecTable *a, const BakeSpecTable *b)
{
    if (a->set != b->set) return false;
    const BakeSpec *x = &a->s, *y = &b->s;
    u64 m = a->set;
    if ((m & BS_POSE) && (strcmp(x->motion, y->motion) || !feq(x->frame, y->frame))) return false;
    if ((m & BS_FACE) && (strcmp(x->face, y->face) || !feq(x->face_frame, y->face_frame))) return false;
    if ((m & BS_YAW) && !feq(x->yaw, y->yaw)) return false;
    if ((m & BS_FOV) && !feq(x->fov, y->fov)) return false;
    if ((m & BS_ANCHOR) && x->anchor != y->anchor) return false;
    if ((m & BS_ZOOM) && !feq(x->zoom, y->zoom)) return false;
    if ((m & BS_OFFSET) && (!feq(x->off[0], y->off[0]) || !feq(x->off[1], y->off[1]))) return false;
    if ((m & BS_HEAD) && (x->has_head != y->has_head || !feq(x->head[0], y->head[0]) || !feq(x->head[1], y->head[1]) ||
                          !feq(x->head[2], y->head[2]) || !feq(x->head[3], y->head[3])))
        return false;
    if ((m & BS_CROP_ZOOM) && !feq(x->crop_zoom, y->crop_zoom)) return false;
    if ((m & BS_CROP_OFFSET) && (!feq(x->crop_off[0], y->crop_off[0]) || !feq(x->crop_off[1], y->crop_off[1]))) return false;
    if ((m & BS_FLAT_ZOOM) && !feq(x->flat_zoom, y->flat_zoom)) return false;
    if ((m & BS_FLAT_OFFSET) && (!feq(x->flat_off[0], y->flat_off[0]) || !feq(x->flat_off[1], y->flat_off[1]))) return false;
    if ((m & BS_PLAYER_ZOOM) && !feq(x->player_zoom, y->player_zoom)) return false;
    if ((m & BS_PLAYER_OFFSET) && (!feq(x->player_off[0], y->player_off[0]) || !feq(x->player_off[1], y->player_off[1]))) return false;
    if ((m & BS_DRAW_TOP) && !feq(x->limit[BAKE_LIMIT_TOP], y->limit[BAKE_LIMIT_TOP])) return false;
    if ((m & BS_DRAW_LEFT) && !feq(x->limit[BAKE_LIMIT_LEFT], y->limit[BAKE_LIMIT_LEFT])) return false;
    if ((m & BS_DRAW_RIGHT) && !feq(x->limit[BAKE_LIMIT_RIGHT], y->limit[BAKE_LIMIT_RIGHT])) return false;
    if ((m & BS_COSTUMES) && (x->ncostumes != y->ncostumes || memcmp(x->costumes, y->costumes, sizeof(s32) * (size_t)x->ncostumes))) return false;
    if ((m & BS_SKIP) && x->skip != y->skip) return false;
    if (m & BS_EXPAND)
        for (int k = 0; k < 6; k++)
            if (!feq(x->expand[k], y->expand[k])) return false;
    if ((m & BS_EXPAND_ON) && x->expand_on != y->expand_on) return false;
    if (m & BS_POPOUT) {
        if (x->npop != y->npop) return false;
        for (int k = 0; k < x->npop; k++)
            if (strcmp(x->pop[k], y->pop[k])) return false;
    }
    if (m & BS_POPOUT_ADD) {
        if (x->npop_add != y->npop_add) return false;
        for (int k = 0; k < x->npop_add; k++)
            if (strcmp(x->pop_add[k], y->pop_add[k])) return false;
    }
    if (m & BS_POPOUT_REMOVE) {
        if (x->npop_rem != y->npop_rem) return false;
        for (int k = 0; k < x->npop_rem; k++)
            if (strcmp(x->pop_rem[k], y->pop_rem[k])) return false;
    }
    if (m & BS_BODIES) {
        if (x->nbody_set != y->nbody_set) return false;
        for (int k = 0; k < x->nbody_set * BAKE_BODY_F; k++)
            if (!feq(x->body[k / BAKE_BODY_F][k % BAKE_BODY_F], y->body[k / BAKE_BODY_F][k % BAKE_BODY_F])) return false;
    }
    if ((m & BS_PROPS) && (x->nprop != y->nprop || memcmp(x->prop, y->prop, sizeof(BakeProp) * x->nprop))) return false;
    if (m & BS_CELL) {   // the grid cell's own keys (BakeCellOv), each that is set
        const BakeCellOv *p = &x->cell, *q = &y->cell;
        if (p->set != q->set) return false;
        if ((p->set & BC_POSE) && (strcmp(p->motion, q->motion) || !feq(p->frame, q->frame))) return false;
        if ((p->set & BC_FACE) && (strcmp(p->face, q->face) || !feq(p->face_frame, q->face_frame))) return false;
        if ((p->set & BC_YAW) && !feq(p->yaw, q->yaw)) return false;
        if ((p->set & BC_FOV) && !feq(p->fov, q->fov)) return false;
        if (p->set & BC_CAMERA)
            for (int k = 0; k < 6; k++)
                if (!feq(p->cam[k], q->cam[k])) return false;
        if (p->set & BC_BODIES) {
            if (p->nbody_set != q->nbody_set) return false;
            for (int k = 0; k < p->nbody_set * BAKE_BODY_F; k++)
                if (!feq(p->body[k / BAKE_BODY_F][k % BAKE_BODY_F], q->body[k / BAKE_BODY_F][k % BAKE_BODY_F])) return false;
        }
    }
    if (m & BS_CAMERA)
        for (int k = 0; k < 6; k++)
            if (!feq(x->cam[k], y->cam[k])) return false;
    if ((m & BS_STILL_PLAY) && !feq(x->still_play, y->still_play)) return false;
    if ((m & BS_IDLE) && strcmp(x->idle, y->idle)) return false;
    if ((m & BS_SELECT) && strcmp(x->select, y->select)) return false;
    if ((m & BS_SELECT_FRAMES) && (!feq(x->select_from, y->select_from) || !feq(x->select_to, y->select_to))) return false;
    if ((m & BS_SELECT_IDLE) && strcmp(x->select_idle, y->select_idle)) return false;
    if ((m & BS_BLEND) && (!feq(x->blend[0], y->blend[0]) || !feq(x->blend[1], y->blend[1]) || !feq(x->blend[2], y->blend[2]))) return false;
    if ((m & BS_SPIN) && x->spin != y->spin) return false;
    for (s32 k = 0; k < 2; k++) {
        if ((m & (k ? BS_SELECT_IDLE_FRAMES : BS_IDLE_FRAMES)) && (!feq(x->loop_from[k], y->loop_from[k]) || !feq(x->loop_to[k], y->loop_to[k])))
            return false;
        if ((m & (k ? BS_SELECT_IDLE_LOOP : BS_IDLE_LOOP)) && x->loop_mode[k] != y->loop_mode[k]) return false;
        if ((m & (k ? BS_SELECT_IDLE_SEAM : BS_IDLE_SEAM)) && !feq(x->loop_seam[k], y->loop_seam[k])) return false;
        if ((m & (k ? BS_SELECT_IDLE_SPEED : BS_IDLE_SPEED)) && !feq(x->loop_speed[k], y->loop_speed[k])) return false;
    }
    if ((m & BS_SELECT_IDLE_LINK) && x->select_idle_link != y->select_idle_link) return false;
    if ((m & BS_SIL_OUTLINE) && x->sil_outline != y->sil_outline) return false;
    if ((m & BS_FX) && x->fx != y->fx) return false;
    return true;
}

// A number as the file writes it: an integer bare, else up to four decimals without trailing zeros.
static const char *num(char *b, f32 v)
{
    if (fabsf(v) < 5e-5F) v = 0.0F;
    if (fabsf(v - roundf(v)) < 5e-5F && fabsf(v) < 1e9F) {
        snprintf(b, 24, "%d", (int)roundf(v));
        return b;
    }
    snprintf(b, 24, "%.4f", (double)v);
    char *e = b + strlen(b) - 1;
    while (e > b && *e == '0') *e-- = 0;
    if (*e == '.') *e = 0;
    return b;
}

typedef struct Out { char *buf; size_t n, len; char last[2]; } Out;   // buf NULL: only measures
static void put(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Out *o, const char *fmt, ...)
{
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int k = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (k <= 0) {
        va_end(ap2);
        return;
    }
    char *tmp = malloc((size_t)k + 1);
    vsnprintf(tmp, (size_t)k + 1, fmt, ap2);
    va_end(ap2);
    for (int i = 0; i < k; i++) {
        if (o->buf && o->len + 1 < o->n) o->buf[o->len] = tmp[i], o->buf[o->len + 1] = 0;
        o->len++;
        o->last[0] = o->last[1], o->last[1] = tmp[i];
    }
    free(tmp);
}

static bool bare_id(const char *id)
{
    if (!id[0]) return false;
    for (const char *c = id; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-')) return false;
    return true;
}

static void header(Out *o, const BakeSpecTable *t)
{
    if (t->game < 0) {
        put(o, "[global]\n");
        return;
    }
    put(o, "[%s", kGameKeys[t->game]);
    if (t->id[0]) put(o, bare_id(t->id) ? ".%s" : ".\"%s\"", t->id);
    if (t->costume >= 0) put(o, ".c%d", (int)t->costume);
    put(o, "]\n");
}

// The key lines, in a fixed order. comment(key) gives an original line's trailing comment to keep ("" none).
typedef const char *(*CommentFn)(void *user, const char *key);
static void keys(Out *o, const BakeSpecTable *t, CommentFn cf, void *user)
{
    const BakeSpec *s = &t->s;
    u64 m = t->set;
    char a[24], b[24], c[24], d[24], e[24], f[24];
#define C(k) (cf ? cf(user, k) : "")
    if (m & BS_POSE) put(o, "still = \"%s@%s\"%s\n", s->motion, num(a, s->frame), C("still"));
    if (m & BS_FACE) put(o, s->face[0] ? "face = \"%s@%s\"%s\n" : "face = \"%s%s\"%s\n", s->face, s->face[0] ? num(a, s->face_frame) : "", C("face"));
    if (m & BS_YAW) put(o, "yaw = %s%s\n", num(a, s->yaw), C("yaw"));
    if (m & BS_FOV) put(o, "fov = %s%s\n", num(a, s->fov), C("fov"));
    if (m & BS_CAMERA)
        put(o, "camera = [%s, %s, %s, %s, %s, %s]%s\n", num(a, s->cam[0]), num(b, s->cam[1]), num(c, s->cam[2]), num(d, s->cam[3]), num(e, s->cam[4]),
            num(f, s->cam[5]), C("camera"));
    if (m & BS_STILL_PLAY) {
        if (s->still_play < 0.0F) put(o, "still_play = \"end\"%s\n", C("still_play"));
        else put(o, "still_play = %s%s\n", num(a, s->still_play), C("still_play"));
    }
    if (m & BS_IDLE) put(o, "idle = \"%s\"%s\n", s->idle, C("idle"));
    if (m & BS_IDLE_FRAMES) put(o, "idle_frames = [%s, %s]%s\n", num(a, s->loop_from[0]), num(b, s->loop_to[0]), C("idle_frames"));
    if (m & BS_IDLE_LOOP) put(o, "idle_loop = \"%s\"%s\n", kBakeLoopNames[s->loop_mode[0] % BAKE_LOOP_MODES], C("idle_loop"));
    if (m & BS_IDLE_SEAM) put(o, "idle_seam = %s%s\n", num(a, s->loop_seam[0]), C("idle_seam"));
    if (m & BS_IDLE_SPEED) put(o, "idle_speed = %s%s\n", num(a, s->loop_speed[0]), C("idle_speed"));
    if (m & BS_SELECT) put(o, "select = \"%s\"%s\n", s->select, C("select"));
    if (m & BS_SELECT_FRAMES) put(o, "select_frames = [%s, %s]%s\n", num(a, s->select_from), num(b, s->select_to), C("select_frames"));
    if (m & BS_SELECT_IDLE_LINK) put(o, "select_idle_link = %s%s\n", s->select_idle_link ? "true" : "false", C("select_idle_link"));
    if (m & BS_SELECT_IDLE) put(o, "select_idle = \"%s\"%s\n", s->select_idle, C("select_idle"));
    if (m & BS_SELECT_IDLE_FRAMES)
        put(o, "select_idle_frames = [%s, %s]%s\n", num(a, s->loop_from[1]), num(b, s->loop_to[1]), C("select_idle_frames"));
    if (m & BS_SELECT_IDLE_LOOP)
        put(o, "select_idle_loop = \"%s\"%s\n", kBakeLoopNames[s->loop_mode[1] % BAKE_LOOP_MODES], C("select_idle_loop"));
    if (m & BS_SELECT_IDLE_SEAM) put(o, "select_idle_seam = %s%s\n", num(a, s->loop_seam[1]), C("select_idle_seam"));
    if (m & BS_SELECT_IDLE_SPEED) put(o, "select_idle_speed = %s%s\n", num(a, s->loop_speed[1]), C("select_idle_speed"));
    if (m & BS_BLEND) put(o, "blend = [%s, %s, %s]%s\n", num(a, s->blend[0]), num(b, s->blend[1]), num(c, s->blend[2]), C("blend"));
    if (m & BS_SPIN) put(o, "spin = %s%s\n", s->spin ? "true" : "false", C("spin"));
    if (m & BS_SIL_OUTLINE) put(o, "silhouette_outline = %s%s\n", s->sil_outline ? "true" : "false", C("silhouette_outline"));
    if (m & BS_FX) put(o, "fx = %s%s\n", s->fx ? "true" : "false", C("fx"));
    if (m & BS_ANCHOR) put(o, "anchor = \"%s\"%s\n", s->anchor == BAKE_ANCHOR_BODY ? "body" : "face", C("anchor"));
    if (m & BS_ZOOM) put(o, "zoom = %s%s\n", num(a, s->zoom), C("zoom"));
    if (m & BS_OFFSET) put(o, "offset = [%s, %s]%s\n", num(a, s->off[0]), num(b, s->off[1]), C("offset"));
    if (m & BS_HEAD)
        put(o, "head = [%s, %s, %s, %s]%s\n", num(a, s->head[0]), num(b, s->head[1]), num(c, s->head[2]), num(d, s->head[3]), C("head"));
    if (m & BS_CROP_ZOOM) put(o, "crop_zoom = %s%s\n", num(a, s->crop_zoom), C("crop_zoom"));
    if (m & BS_CROP_OFFSET) put(o, "crop_offset = [%s, %s]%s\n", num(a, s->crop_off[0]), num(b, s->crop_off[1]), C("crop_offset"));
    if (m & BS_FLAT_ZOOM) put(o, "flat_zoom = %s%s\n", num(a, s->flat_zoom), C("flat_zoom"));
    if (m & BS_FLAT_OFFSET) put(o, "flat_offset = [%s, %s]%s\n", num(a, s->flat_off[0]), num(b, s->flat_off[1]), C("flat_offset"));
    if (m & BS_PLAYER_ZOOM) put(o, "player_zoom = %s%s\n", num(a, s->player_zoom), C("player_zoom"));
    if (m & BS_PLAYER_OFFSET) put(o, "player_offset = [%s, %s]%s\n", num(a, s->player_off[0]), num(b, s->player_off[1]), C("player_offset"));
    if (m & BS_DRAW_TOP) put(o, "draw_top = %s%s\n", num(a, s->limit[BAKE_LIMIT_TOP]), C("draw_top"));
    if (m & BS_DRAW_LEFT) put(o, "draw_left = %s%s\n", num(a, s->limit[BAKE_LIMIT_LEFT]), C("draw_left"));
    if (m & BS_DRAW_RIGHT) put(o, "draw_right = %s%s\n", num(a, s->limit[BAKE_LIMIT_RIGHT]), C("draw_right"));
    if (m & BS_COSTUMES) {
        put(o, "costumes = [");
        for (s32 i = 0; i < s->ncostumes; i++) put(o, i ? ", %d" : "%d", (int)s->costumes[i]);
        put(o, "]%s\n", C("costumes"));
    }
    if (m & BS_SKIP) put(o, "skip = %s%s\n", s->skip ? "true" : "false", C("skip"));
    if (m & BS_EXPAND) {
        put(o, "expand = [");
        bool first = true;
        for (s32 r = 0; r < 6; r++)
            if (s->expand[r] > 0.0F) put(o, first ? "%d, %s" : ", %d, %s", (int)r, num(a, s->expand[r])), first = false;
        put(o, "]%s\n", C("expand"));
    }
    if (m & BS_EXPAND_ON) put(o, "expand_on = %s%s\n", s->expand_on ? "true" : "false", C("expand_on"));
    for (int w = 0; w < 3; w++) {   // the pop-out's lists
        static const char *const kKey[3] = { "popout", "popout_add", "popout_remove" };
        static const u64 kBit[3] = { BS_POPOUT, BS_POPOUT_ADD, BS_POPOUT_REMOVE };
        if (!(m & kBit[w])) continue;
        const s32 n = w == 0 ? s->npop : w == 1 ? s->npop_add : s->npop_rem;
        put(o, "%s = [", kKey[w]);
        for (s32 i = 0; i < n; i++) put(o, i ? ", \"%s\"" : "\"%s\"", w == 0 ? s->pop[i] : w == 1 ? s->pop_add[i] : s->pop_rem[i]);
        put(o, "]%s\n", C(kKey[w]));
    }
    if (m & BS_BODIES) {   // (5 numbers a body, the file's own form: x, y, scale, z, yaw; the parser takes 3 too)
        const s32 st = BAKE_BODY_F;
        put(o, "bodies = [");
        for (s32 i = 0; i < s->nbody_set * st; i++) put(o, !i ? "%s" : i % st ? ", %s" : ",  %s", num(a, s->body[i / st][i % st]));
        put(o, "]%s\n", C("bodies"));
    }
    if (m & BS_CELL) {   // the grid cell's own render
        const BakeCellOv *co = &s->cell;
        if (co->set & BC_POSE) put(o, "cell_pose = \"%s@%s\"%s\n", co->motion, num(a, co->frame), C("cell_pose"));
        if (co->set & BC_FACE) put(o, co->face[0] ? "cell_face = \"%s@%s\"%s\n" : "cell_face = \"%s%s\"%s\n", co->face, co->face[0] ? num(a, co->face_frame) : "", C("cell_face"));
        if (co->set & BC_YAW) put(o, "cell_yaw = %s%s\n", num(a, co->yaw), C("cell_yaw"));
        if (co->set & BC_FOV) put(o, "cell_fov = %s%s\n", num(a, co->fov), C("cell_fov"));
        if (co->set & BC_CAMERA)
            put(o, "cell_camera = [%s, %s, %s, %s, %s, %s]%s\n", num(a, co->cam[0]), num(b, co->cam[1]), num(c, co->cam[2]), num(d, co->cam[3]), num(e, co->cam[4]),
                num(f, co->cam[5]), C("cell_camera"));
        if (co->set & BC_BODIES) {
            const s32 st = BAKE_BODY_F;
            put(o, "cell_bodies = [");
            for (s32 i = 0; i < co->nbody_set * st; i++) put(o, !i ? "%s" : i % st ? ", %s" : ",  %s", num(a, co->body[i / st][i % st]));
            put(o, "]%s\n", C("cell_bodies"));
        }
    }
    if (m & BS_PROPS) {
        put(o, "props = [");
        for (s32 i = 0; i < s->nprop; i++) {
            const BakeProp *p = &s->prop[i];
            put(o, i ? ", \"%s" : "\"%s", p->art);
            if (p->pos[0] != 0.0F) put(o, " x=%s", num(a, p->pos[0]));
            if (p->pos[1] != 0.0F) put(o, " y=%s", num(a, p->pos[1]));
            if (p->pos[2] != 0.0F) put(o, " z=%s", num(a, p->pos[2]));
            if (p->yaw != 0.0F) put(o, " yaw=%s", num(a, p->yaw));
            if (p->scale != 1.0F) put(o, " scale=%s", num(a, p->scale));
            if (p->motion[0]) put(o, " motion=%s", p->motion);
            if (p->frame != 0.0F) put(o, " frame=%s", num(a, p->frame));
            put(o, "\"");
        }
        put(o, "]%s\n", C("props"));
    }
#undef C
}

size_t bake_spec_table_text(const BakeSpecTable *t, char *buf, size_t n)
{
    Out o = { buf, n, 0, { 0, 0 } };
    if (buf && n) buf[0] = 0;
    header(&o, t);
    keys(&o, t, NULL, NULL);
    return o.len;
}

// --- the rewrite ---------------------------------------------------------------------------------------------------------------

enum { LN_BLANK, LN_COMMENT, LN_HEADER, LN_KEY };
typedef struct Line {
    const char *p;
    size_t n;                      // with its newline
    u8 kind;
    s32 game, costume;             // a header's table
    char id[48];
} Line;

// A header line's table (bakeport.c's parse, for one line); false if it isn't one.
static bool parse_header(const char *l, size_t n, s32 *game, char *id, size_t idn, s32 *costume)
{
    char buf[256];
    if (n >= sizeof buf) n = sizeof buf - 1;
    memcpy(buf, l, n);
    buf[n] = 0;
    char text[300];
    snprintf(text, sizeof text, "%s\n", buf);
    BakeSpecs *s = malloc(sizeof *s);
    char err[64];
    bool ok = bake_specs_parse(s, text, err, sizeof err) == 0 && s->n == 1;
    if (ok) *game = s->t[0].game, *costume = s->t[0].costume, snprintf(id, idn, "%s", s->t[0].id);
    free(s);
    return ok;
}

static int table_cmp(s32 g1, const char *i1, s32 c1, s32 g2, const char *i2, s32 c2)
{
    if (g1 != g2) return g1 < g2 ? -1 : 1;
    int k = strcmp(i1, i2);
    if (k) return k;
    return c1 < c2 ? -1 : c1 > c2 ? 1 : 0;
}

typedef struct Block { s32 head, end; s32 game, costume; const char *id; } Block;   // lines [head, end)
typedef struct Ins { s32 pos, prio; const BakeSpecTable *t; } Ins;

typedef struct KeyComments { const Line *ln; s32 a, b; } KeyComments;   // a block's body lines
static const char *key_comment(void *user, const char *key)
{
    static char out[160];
    KeyComments *kc = user;
    out[0] = 0;
    for (s32 i = kc->a; i < kc->b; i++) {
        const Line *L = &kc->ln[i];
        if (L->kind != LN_KEY) continue;
        const char *p = L->p, *e = L->p + L->n;
        while (p < e && (*p == ' ' || *p == '\t')) p++;
        size_t k = 0;
        char name[32];
        while (p + k < e && p[k] != ' ' && p[k] != '=' && p[k] != '\t' && k + 1 < sizeof name) name[k] = p[k], k++;
        name[k] = 0;
        if (!strcmp(name, "pose")) snprintf(name, sizeof name, "still");
        if (strcmp(name, key)) continue;
        // its comment: from the whitespace before a '#' outside quotes to the line's end (its newline left out)
        bool q = false;
        const char *h = NULL;
        for (const char *c = L->p; c < e; c++) {
            if (*c == '"') q = !q;
            else if (*c == '#' && !q) {
                h = c;
                break;
            }
        }
        if (!h) return out;
        while (h > L->p && (h[-1] == ' ' || h[-1] == '\t')) h--;
        const char *t = e;
        while (t > h && (t[-1] == '\n' || t[-1] == '\r')) t--;
        snprintf(out, sizeof out, "%.*s", (int)(t - h), h);
        return out;
    }
    return out;
}

// A key line's name ("pose" read as "still", the name keys() writes); "" none.
static void line_key(const char *p, size_t n, char *name, size_t nn)
{
    const char *e = p + n;
    while (p < e && (*p == ' ' || *p == '\t')) p++;
    size_t k = 0;
    while (p + k < e && p[k] != ' ' && p[k] != '=' && p[k] != '\t' && p[k] != '\n' && k + 1 < nn) name[k] = p[k], k++;
    name[k] = 0;
    if (!strcmp(name, "pose")) snprintf(name, nn, "still");
}

// The line of a keys() text whose key is `name` (its length with the newline in *len); NULL none.
static const char *text_key(const char *text, const char *name, size_t *len)
{
    for (const char *p = text; p && *p;) {
        const char *e = strchr(p, '\n');
        const size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
        char k[32];
        line_key(p, n, k, sizeof k);
        if (!strcmp(k, name)) return *len = n, p;
        p += n;
    }
    return NULL;
}

static char *keys_text(const BakeSpecTable *t, CommentFn cf, void *user)
{
    Out m = { NULL, 0, 0, { 0, 0 } };
    keys(&m, t, cf, user);
    char *buf = malloc(m.len + 1);
    Out o = { buf, m.len + 1, 0, { 0, 0 } };
    buf[0] = 0;
    keys(&o, t, cf, user);
    return buf;
}

// A changed table's body (lines [a, b) after its header) key by key: a key whose value is the same as the file had (`w`'s) keeps its line
// byte for byte, a changed one is written in its place (its comment kept), a key `t` no longer sets goes, and the keys it newly sets follow
// the table's last key line in keys()' order; comment and blank lines stay where they are.
static void rewrite_keys(Out *o, const Line *ln, s32 a, s32 b, const BakeSpecTable *t, const BakeSpecTable *w, KeyComments *kc)
{
    char *nt = keys_text(t, key_comment, kc), *wt = w ? keys_text(w, key_comment, kc) : NULL;
    s32 last = -1;   // the last key line (the new keys go after it; none: right after the header)
    for (s32 k = a; k < b; k++)
        if (ln[k].kind == LN_KEY) last = k;
    char done[64][32];
    s32 nd = 0;
    for (s32 k = (last < 0 ? a - 1 : a); k < b; k++) {
        if (k >= a) {
            if (ln[k].kind != LN_KEY) {
                put(o, "%.*s", (int)ln[k].n, ln[k].p);
            } else {
                char name[32];
                line_key(ln[k].p, ln[k].n, name, sizeof name);
                bool seen = false;   // (a key written twice in a table: its first line stands for it)
                for (s32 d = 0; d < nd; d++) seen |= !strcmp(done[d], name);
                size_t nl2 = 0, wl = 0;
                const char *nk = seen ? NULL : text_key(nt, name, &nl2), *wk = wt ? text_key(wt, name, &wl) : NULL;
                if (nk) {
                    if (wk && wl == nl2 && !memcmp(wk, nk, nl2)) {
                        put(o, "%.*s", (int)ln[k].n, ln[k].p);
                        if (ln[k].n && ln[k].p[ln[k].n - 1] != '\n') put(o, "\n");
                    } else {
                        put(o, "%.*s", (int)nl2, nk);
                    }
                    if (nd < 64) snprintf(done[nd++], sizeof done[0], "%s", name);
                }
            }
        }
        if (k != (last < 0 ? a - 1 : last)) continue;
        for (const char *p = nt; *p;) {   // the keys the table didn't have
            const char *e = strchr(p, '\n');
            const size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
            char name[32];
            line_key(p, n, name, sizeof name);
            bool seen = false;
            for (s32 d = 0; d < nd; d++) seen |= !strcmp(done[d], name);
            if (!seen) put(o, "%.*s", (int)n, p);
            p += n;
        }
    }
    free(nt), free(wt);
}

char *bake_specs_rewrite(const char *text, const BakeSpecs *now)
{
    char err[128];
    BakeSpecs *was = malloc(sizeof *was);
    if (bake_specs_parse(was, text, err, sizeof err)) {
        free(was);
        return NULL;
    }
    // the lines
    s32 nl = 0, cap = 256;
    Line *ln = malloc(sizeof *ln * (size_t)cap);
    for (const char *p = text; *p;) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) + 1 : strlen(p);
        if (nl == cap) cap *= 2, ln = realloc(ln, sizeof *ln * (size_t)cap);
        Line *L = &ln[nl++];
        memset(L, 0, sizeof *L);
        L->p = p, L->n = n;
        const char *c = p;
        while (c < p + n && (*c == ' ' || *c == '\t')) c++;
        if (c >= p + n || *c == '\n' || *c == '\r') L->kind = LN_BLANK;
        else if (*c == '#') L->kind = LN_COMMENT;
        else if (*c == '[') {
            L->kind = LN_HEADER;
            if (!parse_header(c, (size_t)(p + n - c), &L->game, L->id, sizeof L->id, &L->costume)) L->kind = LN_COMMENT;   // (can't be: it parsed)
        } else L->kind = LN_KEY;
        p += n;
    }
    // the blocks: a header to the comments and blank lines leading into the next header (they are that one's)
    Block *bl = malloc(sizeof *bl * (size_t)(nl + 1));
    s32 nb = 0;
    for (s32 i = 0; i < nl; i++)
        if (ln[i].kind == LN_HEADER) bl[nb++] = (Block){ i, nl, ln[i].game, ln[i].costume, ln[i].id };
    for (s32 b = 0; b < nb; b++) {
        s32 e = b + 1 < nb ? bl[b + 1].head : nl;
        while (e > bl[b].head + 1 && (ln[e - 1].kind == LN_BLANK || ln[e - 1].kind == LN_COMMENT)) e--;
        bl[b].end = e;
    }
    // what each block becomes (0 keep, 1 rewrite, 2 drop) and the new tables' places
    u8 *act = calloc((size_t)nb + 1, 1);
    for (s32 b = 0; b < nb; b++) {
        const BakeSpecTable *n = bake_specs_find(now, bl[b].game, bl[b].id, bl[b].costume);
        const BakeSpecTable *w = bake_specs_find(was, bl[b].game, bl[b].id, bl[b].costume);
        bool first = true;   // a table written twice in the file: the first block stands for it
        for (s32 k = 0; k < b; k++)
            if (bl[k].game == bl[b].game && bl[k].costume == bl[b].costume && !strcmp(bl[k].id, bl[b].id)) first = false;
        if (!n || !n->set) act[b] = 2;
        else if (!first) act[b] = (w && bake_spec_table_equal(n, w)) ? 0 : 2;
        else act[b] = (w && bake_spec_table_equal(n, w)) ? 0 : 1;
    }
    Ins *ins = malloc(sizeof *ins * (size_t)(now->n + 1));
    s32 ni = 0;
    for (s32 i = 0; i < now->n; i++) {
        const BakeSpecTable *t = &now->t[i];
        if (!t->set || bake_specs_find(was, t->game, t->id, t->costume)) continue;
        s32 after = -1, first = -1;
        for (s32 b = 0; b < nb; b++) {
            if (bl[b].game != t->game) continue;
            if (first < 0) first = b;
            if (table_cmp(bl[b].game, bl[b].id, bl[b].costume, t->game, t->id, t->costume) < 0) after = b;
        }
        if (first < 0)   // no table of its game: before the first of a later game's
            for (s32 b = 0; b < nb && first < 0; b++)
                if (bl[b].game > t->game) first = b;
        Ins in = { nl, 2, t };
        if (after >= 0) in.pos = bl[after].end, in.prio = 0;
        else if (first >= 0) {   // before the game's first table and the comments leading into it
            s32 p = bl[first].head;
            while (p > 0 && (ln[p - 1].kind == LN_COMMENT || ln[p - 1].kind == LN_BLANK)) p--;
            while (p < bl[first].head && ln[p].kind == LN_BLANK) p++;
            in.pos = p, in.prio = 1;
        }
        ins[ni++] = in;
    }
    // (insertion order: by place, then priority, then the table's order)
    for (s32 i = 1; i < ni; i++)
        for (s32 j = i; j > 0; j--) {
            Ins *a = &ins[j - 1], *b = &ins[j];
            int c = a->pos != b->pos ? (a->pos < b->pos ? -1 : 1) : a->prio != b->prio ? (a->prio < b->prio ? -1 : 1)
                                                                  : table_cmp(a->t->game, a->t->id, a->t->costume, b->t->game, b->t->id, b->t->costume);
            if (c <= 0) break;
            Ins tmp = *a;
            *a = *b, *b = tmp;
        }
    // the output: measured (buf NULL), then written
    char *res = NULL;
    size_t need = 0;
    for (int pass = 0; pass < 2; pass++) {
        Out o = { pass ? res : NULL, pass ? need + 1 : 0, 0, { 0, 0 } };
        s32 ii = 0, b = 0;
        for (s32 i = 0; i <= nl; i++) {
            for (; ii < ni && ins[ii].pos == i; ii++) {   // new tables at this place
                if (o.len && o.last[1] != '\n') put(&o, "\n");
                if (o.len && !(o.last[0] == '\n' && o.last[1] == '\n')) put(&o, "\n");
                header(&o, ins[ii].t);
                keys(&o, ins[ii].t, NULL, NULL);
                if (ins[ii].prio == 1 || (i < nl && ln[i].kind != LN_BLANK)) put(&o, "\n");
            }
            if (i == nl) break;
            while (b < nb && bl[b].head < i) b++;
            if (b < nb && bl[b].head == i) {
                if (act[b] == 0) {
                    for (s32 k = bl[b].head; k < bl[b].end; k++) put(&o, "%.*s", (int)ln[k].n, ln[k].p);
                } else if (act[b] == 1) {
                    const BakeSpecTable *t = bake_specs_find(now, bl[b].game, bl[b].id, bl[b].costume);
                    const BakeSpecTable *w = bake_specs_find(was, bl[b].game, bl[b].id, bl[b].costume);
                    put(&o, "%.*s", (int)ln[i].n, ln[i].p);   // its header as written
                    if (ln[i].n && ln[i].p[ln[i].n - 1] != '\n') put(&o, "\n");
                    KeyComments kc = { ln, bl[b].head + 1, bl[b].end };
                    rewrite_keys(&o, ln, bl[b].head + 1, bl[b].end, t, w, &kc);
                } else if (bl[b].end < nl) {   // dropped: and a blank line it leaves doubled
                    s32 k = bl[b].end;
                    bool prev_blank = o.len == 0 || (o.last[0] == '\n' && o.last[1] == '\n');
                    if (prev_blank && k < nl && ln[k].kind == LN_BLANK) {
                        i = k;   // (skip one blank line)
                        continue;
                    }
                }
                i = bl[b].end - 1;
                continue;
            }
            put(&o, "%.*s", (int)ln[i].n, ln[i].p);
        }
        if (!pass) {
            need = o.len;
            res = malloc(need + 1);
            res[0] = 0;
        }
    }
    free(ln), free(bl), free(act), free(ins), free(was);
    return res;
}
