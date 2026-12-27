// desyncdump.c — see desyncdump.h.
#include "desyncdump.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "sm_assets.h"
#include "ss_base.h"

// --- parts -------------------------------------------------------------------------------------------

typedef struct Cut { const char *name; size_t off; } Cut;

// Parts from consecutive cuts: each runs to the next cut (the last to `end`), so padding belongs to the field
// before it and nothing is left out.
static s32 from_cuts(DesyncPart *out, s32 at, s32 cap, const char *prefix, size_t base, const Cut *c, s32 nc, size_t end)
{
    for (s32 i = 0; i < nc && at < cap; i++) {
        size_t to = i + 1 < nc ? c[i + 1].off : end;
        snprintf(out[at].name, sizeof out[at].name, "%s%s", prefix, c[i].name);
        out[at].off = (u32)(base + c[i].off);
        out[at].size = (u32)(to - c[i].off);
        at++;
    }
    return at;
}

s32 desync_parts(DesyncPart *out, s32 cap)
{
    s32 n = 0;
    {   // the session's own state
        Cut c[8 + SESSION_MAX_PLAYERS] = {
            { "header", offsetof(FsState, tick) },        { "room", offsetof(FsState, room) },   { "stagesel", offsetof(FsState, stagesel) },
            { "content_epoch", offsetof(FsState, content_epoch) }, { "party", offsetof(FsState, party) }, { "menus", offsetof(FsState, menus) },
            { "desc", offsetof(FsState, desc) },           { "stats", offsetof(FsState, stats) },
        };
        static char names[SESSION_MAX_PLAYERS][16];
        for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) {
            snprintf(names[i], sizeof names[i], "cpu[%d]", (int)i);
            c[8 + i] = (Cut){ names[i], offsetof(FsState, cpu) + (size_t)i * sizeof(CpuBrain) };
        }
        n = from_cuts(out, n, cap, "fs.", 0, c, 8 + SESSION_MAX_PLAYERS, sizeof(FsState));
    }
    const size_t wb = sizeof(FsState);
    {   // the world, up to its entities
        enum { NW = 10 + SM_MAX_PORTS + 8 };
        Cut c[NW] = {
            { "header", offsetof(World, tick) },   { "rng", offsetof(World, rng) },       { "rules", offsetof(World, rules) },
            { "stage", offsetof(World, stage) },   { "pieces", offsetof(World, pieces) }, { "hitlog", offsetof(World, hitlog) },
            { "xhits", offsetof(World, xhits) },   { "xholds", offsetof(World, xholds) }, { "spawn_serial", offsetof(World, spawn_serial) },
            { "go_tick", offsetof(World, go_tick) },
        };
        static char pn[SM_MAX_PORTS][20], gn[8][20];
        for (s32 i = 0; i < SM_MAX_PORTS; i++) {
            snprintf(pn[i], sizeof pn[i], "players[%d]", (int)i);
            c[10 + i] = (Cut){ pn[i], offsetof(World, players) + (size_t)i * sizeof(PlayerBodies) };
        }
        for (s32 g = 0; g < 8; g++) {
            snprintf(gn[g], sizeof gn[g], "game_ext[%d]", (int)g);
            c[10 + SM_MAX_PORTS + g] = (Cut){ gn[g], offsetof(World, game_ext) + (size_t)g * sizeof ((World *)0)->game_ext[0] };
        }
        n = from_cuts(out, n, cap, "world.", wb, c, NW, offsetof(World, entities));
    }
    static const Cut ke[] = {
        { "kind", offsetof(Entity, kind) },     { "posture", offsetof(Entity, posture) }, { "situation", offsetof(Entity, situation) },
        { "kin", offsetof(Entity, kin) },       { "input", offsetof(Entity, input) },     { "coll", offsetof(Entity, coll) },
        { "sm", offsetof(Entity, sm) },         { "anim", offsetof(Entity, anim) },       { "pose", offsetof(Entity, pose) },
        { "scripts", offsetof(Entity, scripts) }, { "fighter", offsetof(Entity, fighter) }, { "link", offsetof(Entity, link) },
        { "art", offsetof(Entity, art) },       { "hit", offsetof(Entity, hit) },         { "game_ext", offsetof(Entity, game_ext) },
    };
    for (s32 i = 0; i < FSESSION_ENTITY_CAP; i++) {
        char prefix[32];
        snprintf(prefix, sizeof prefix, "world.entities[%d].", (int)i);
        n = from_cuts(out, n, cap, prefix, wb + offsetof(World, entities) + (size_t)i * sizeof(Entity), ke, (s32)(sizeof ke / sizeof *ke),
                      sizeof(Entity));
    }
    return n;
}

static u64 part_hash(const u8 *state, const DesyncPart *p) { return sm_hash64(state + p->off, p->size, 0x44534e43ull); }

// --- the file ----------------------------------------------------------------------------------------

#define HDR 104

static void parts_text(FILE *f, const DesyncInfo *info, s32 n, const u64 *ticks, const u64 *sums, const u8 *const *states)
{
    static DesyncPart parts[DESYNC_MAX_PARTS];
    s32 np = desync_parts(parts, DESYNC_MAX_PARTS);
    fprintf(f, "desync latched at tick %llu: ours %016llx, stream %d's %016llx (this peer: stream %d, room %s, build %016llx)\n",
            (unsigned long long)info->tick, (unsigned long long)info->local_sum, (int)info->stream, (unsigned long long)info->remote_sum,
            (int)info->me, info->room[0] ? info->room : "-", (unsigned long long)info->build_id);
    for (s32 s = 0; s < n; s++) {
        fprintf(f, "\ntick %llu checksum %016llx\n", (unsigned long long)ticks[s], (unsigned long long)sums[s]);
        for (s32 p = 0; p < np; p++) {
            // empty entity slots are left out of the listing (their hash is the zero bytes')
            if (!strncmp(parts[p].name, "world.entities[", 15)) {
                bool zero = true;
                for (u32 k = 0; k < parts[p].size && zero; k++) zero = states[s][parts[p].off + k] == 0;
                if (zero) continue;
            }
            fprintf(f, "  %016llx  %-34s %6u B\n", (unsigned long long)part_hash(states[s], &parts[p]), parts[p].name, parts[p].size);
        }
    }
}

bool desync_dump_write(const char *path, const DesyncInfo *info, s32 n, const u64 *ticks, const u64 *sums, const u8 *const *states,
                       char *err, size_t errlen)
{
    if (n > DESYNC_STATES) n = DESYNC_STATES;
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, errlen, "cannot write %s", path);
        return false;
    }
    u8 h[HDR];
    memset(h, 0, sizeof h);
    memcpy(h, "SMDESYNC", 8);
    ss_w32(h + 8, DESYNC_VERSION);
    ss_w32(h + 12, (u32)n);
    ss_w64(h + 16, info->build_id);
    ss_w64(h + 24, info->tick);
    ss_w64(h + 32, info->local_sum);
    ss_w64(h + 40, info->remote_sum);
    ss_w32(h + 48, (u32)info->stream);
    ss_w32(h + 52, (u32)info->me);
    memcpy(h + 56, info->room, sizeof info->room);
    ss_w64(h + 72, (u64)fsession_state_size());
    ss_w64(h + 80, (u64)sizeof(FsState));
    bool ok = fwrite(h, 1, HDR, f) == HDR;
    for (s32 s = 0; s < n && ok; s++) {
        u8 t[16];
        ss_w64(t, ticks[s]);
        ss_w64(t + 8, sums[s]);
        ok = fwrite(t, 1, 16, f) == 16 && fwrite(states[s], 1, fsession_state_size(), f) == fsession_state_size();
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        snprintf(err, errlen, "writing %s failed", path);
        return false;
    }
    char txt[1100];
    size_t l = strlen(path);
    if (l > 5 && !strcmp(path + l - 5, ".smds")) snprintf(txt, sizeof txt, "%.*s.txt", (int)(l - 5), path);
    else snprintf(txt, sizeof txt, "%s.txt", path);
    FILE *t = fopen(txt, "w");
    if (t) {
        parts_text(t, info, n, ticks, sums, states);
        fclose(t);
    }
    return true;
}

bool desync_dump_read(const char *path, DesyncDump *d, char *err, size_t errlen)
{
    memset(d, 0, sizeof *d);
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err, errlen, "cannot read %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    d->blob = len > 0 ? malloc((size_t)len) : NULL;
    bool ok = d->blob && fread(d->blob, 1, (size_t)len, f) == (size_t)len;
    fclose(f);
    const u8 *h = d->blob;
    if (!ok || len < HDR || memcmp(h, "SMDESYNC", 8) || ss_r32(h + 8) != DESYNC_VERSION) {
        snprintf(err, errlen, "%s is not a desync dump (v%u)", path, DESYNC_VERSION);
        desync_dump_free(d);
        return false;
    }
    d->n = (s32)ss_r32(h + 12);
    d->info.build_id = ss_r64(h + 16);
    d->info.tick = ss_r64(h + 24);
    d->info.local_sum = ss_r64(h + 32);
    d->info.remote_sum = ss_r64(h + 40);
    d->info.stream = (s32)ss_r32(h + 48);
    d->info.me = (s32)ss_r32(h + 52);
    memcpy(d->info.room, h + 56, sizeof d->info.room);
    d->info.room[sizeof d->info.room - 1] = 0;
    d->state_size = ss_r64(h + 72);
    d->fs_size = ss_r64(h + 80);
    if (d->n < 0 || d->n > DESYNC_STATES || (u64)len != HDR + (u64)d->n * (16 + d->state_size)) {
        snprintf(err, errlen, "%s is truncated or damaged", path);
        desync_dump_free(d);
        return false;
    }
    const u8 *p = h + HDR;
    for (s32 s = 0; s < d->n; s++, p += 16 + d->state_size) {
        d->tick[s] = ss_r64(p);
        d->sum[s] = ss_r64(p + 8);
        d->state[s] = (u8 *)p + 16;
    }
    return true;
}

void desync_dump_free(DesyncDump *d)
{
    free(d->blob);
    memset(d, 0, sizeof *d);
}

// --- the diff ----------------------------------------------------------------------------------------

static void show_bytes(FILE *out, const char *who, const u8 *p, u32 n)
{
    if (!out) return;
    fprintf(out, "      %s:", who);
    for (u32 i = 0; i < n; i++) fprintf(out, " %02x", p[i]);
    fprintf(out, "\n");
}

s32 desync_diff(const DesyncDump *a, const DesyncDump *b, FILE *out, char *first, size_t firstlen)
{
    if (first && firstlen) first[0] = 0;
    if (out) {
        const DesyncDump *d[2] = { a, b };
        for (s32 k = 0; k < 2; k++) {
            fprintf(out, "%c: stream %d, room %s, latched at tick %llu (ours %016llx, stream %d's %016llx); states at ticks", 'A' + k,
                    (int)d[k]->info.me, d[k]->info.room[0] ? d[k]->info.room : "-", (unsigned long long)d[k]->info.tick,
                    (unsigned long long)d[k]->info.local_sum, (int)d[k]->info.stream, (unsigned long long)d[k]->info.remote_sum);
            for (s32 s = 0; s < d[k]->n; s++) fprintf(out, " %llu", (unsigned long long)d[k]->tick[s]);
            fprintf(out, "\n");
        }
    }
    if (a->info.build_id != b->info.build_id || a->state_size != b->state_size || a->fs_size != b->fs_size) {
        if (out) fprintf(out, "different builds (%016llx / %016llx, states %llu / %llu B): not comparable\n", (unsigned long long)a->info.build_id,
                         (unsigned long long)b->info.build_id, (unsigned long long)a->state_size, (unsigned long long)b->state_size);
        return 2;
    }
    if (a->state_size != fsession_state_size() || a->fs_size != sizeof(FsState)) {
        if (out) fprintf(out, "the dumps' layout (%llu B) isn't this tool's build's (%zu B): rebuild smdesync at their revision\n",
                         (unsigned long long)a->state_size, fsession_state_size());
        return 2;
    }
    static DesyncPart parts[DESYNC_MAX_PARTS];
    s32 np = desync_parts(parts, DESYNC_MAX_PARTS);
    s32 common = 0;
    for (s32 i = 0; i < a->n; i++) {
        s32 j = 0;
        while (j < b->n && b->tick[j] != a->tick[i]) j++;
        if (j == b->n) continue;
        common++;
        const u8 *sa = a->state[i], *sb = b->state[j];
        if (!memcmp(sa, sb, a->state_size)) {
            if (out) fprintf(out, "tick %llu: equal (%016llx)\n", (unsigned long long)a->tick[i], (unsigned long long)a->sum[i]);
            continue;
        }
        if (out) fprintf(out, "tick %llu: DIFFERS (%016llx / %016llx)\n", (unsigned long long)a->tick[i], (unsigned long long)a->sum[i],
                         (unsigned long long)b->sum[j]);
        s32 shown = 0;
        for (s32 p = 0; p < np; p++) {
            const DesyncPart *pt = &parts[p];
            if (!memcmp(sa + pt->off, sb + pt->off, pt->size)) continue;
            u32 at = 0;
            while (sa[pt->off + at] == sb[pt->off + at]) at++;
            u32 nd = 0;
            for (u32 k = 0; k < pt->size; k++) nd += sa[pt->off + k] != sb[pt->off + k];
            if (!shown && first) snprintf(first, firstlen, "tick %llu: %s (+0x%x)", (unsigned long long)a->tick[i], pt->name, at);
            if (out && shown < 24) {
                fprintf(out, "  %-34s first at +0x%04x, %u byte%s differ\n", pt->name, at, nd, nd == 1 ? "" : "s");
                if (shown == 0) {   // the first one's bytes: 16 from the 4-aligned offset at or before it
                    u32 from = at & ~3u, cnt = pt->size - from < 16 ? pt->size - from : 16;
                    show_bytes(out, "A", sa + pt->off + from, cnt);
                    show_bytes(out, "B", sb + pt->off + from, cnt);
                    if (from + 4 <= pt->size) {
                        u32 ua, ub;
                        f32 fa, fb;
                        memcpy(&ua, sa + pt->off + from, 4);
                        memcpy(&ub, sb + pt->off + from, 4);
                        memcpy(&fa, &ua, 4);
                        memcpy(&fb, &ub, 4);
                        fprintf(out, "      as u32 %u / %u, as s32 %d / %d, as f32 %g / %g\n", ua, ub, (int)ua, (int)ub, (double)fa, (double)fb);
                    }
                }
            }
            shown++;
        }
        if (out && shown > 24) fprintf(out, "  ... and %d more parts\n", (int)(shown - 24));
        if (out) fprintf(out, "FIRST DIFFERENCE %s\n", first ? first : "");
        return 1;
    }
    if (!common) {
        if (out) fprintf(out, "no tick in both dumps: compare the latched checksums above\n");
        return 2;
    }
    if (out) fprintf(out, "every tick both dumps hold is equal (%d compared): the divergence is after them\n", (int)common);
    return 0;
}
