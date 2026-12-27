// sm_worldfeed.h — a stream of World states, one record per tick, from a game simulator's trace run (sm_harness
// --world-feed) to a renderer (the app's $SM_WORLD_FEED): the frames tools/sidebyside.py draws are the very states
// the suite compares against the emulator's trace, tick for tick (docs/porting/sidebyside.md). Capture tooling only:
// never read or written by a sim step, and nothing in a match depends on it.
//
// A record is a WorldFeedHead, then `bytes` bytes of the World: its live prefix (the World up to its entities, then
// entities[0 .. nentities), sm_world.h; about 100 KB a tick for two fighters), then `nchars` WorldFeedChars (who each of the
// writer's CharIds is), then `nevents` SimEvents: the cosmetic events the tick's step emitted (the effects and sounds a
// presenter makes from them). Both ends must be the same build of the engine (the head's sizes are checked). The reader's
// match may hold its characters in another order (the app's Pokemon Trainer brings his three Pokemon where the simulator's
// solo Charizard brings one): each fighter's CharId is turned into the reader's own for the same character.
#pragma once
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <signal.h>
#endif

#include "sm_sim.h"

#define WORLDFEED_MAGIC 0x46574D53u   // "SMWF"
#define WORLDFEED_VERSION 3u

typedef struct WorldFeedHead {
    u32 magic, version;
    s64 tick;            // the harness's tick (the trace record's "tick" for that state)
    u32 bytes;           // World bytes that follow
    u32 head_bytes;      // offsetof(World, entities) of the writer
    u32 entity_bytes;    // sizeof(Entity) of the writer
    s32 nentities;       // entities that follow the World's head (its nentities)
    u32 event_bytes;     // sizeof(SimEvent) of the writer
    u32 nevents;         // SimEvents after the characters
    u32 nchars;          // WorldFeedChars after the World
} WorldFeedHead;

// One of the writer's characters (MatchAssets.chars[CharId], in CharId order).
typedef struct WorldFeedChar {
    s32 kind;            // CharData.kind
    u16 game;            // CharData.game
    u8 _pad[2];          // (0)
} WorldFeedChar;

// The events of the tick being stepped (the harness wraps the Sim's sink with worldfeed_sink, forwarding to the one it had).
typedef struct WorldFeedEvents {
    SimEventSink next;
    SimEvent *ev;
    u32 n, cap;
} WorldFeedEvents;

static inline void worldfeed_sink(void *user, const SimEvent *ev)
{
    WorldFeedEvents *e = (WorldFeedEvents *)user;
    if (e->n == e->cap) {
        u32 nc = e->cap ? e->cap * 2 : 64;
        SimEvent *ne = (SimEvent *)realloc(e->ev, nc * sizeof *ne);
        if (!ne) return;
        e->ev = ne, e->cap = nc;
    }
    e->ev[e->n++] = *ev;
    if (e->next.emit) e->next.emit(e->next.user, ev);
}

// Append tick t's state and its events. False once the reader is gone (the caller stops feeding).
static inline bool worldfeed_write(FILE *f, const Sim *s, long t, const SimEvent *ev, u32 nev)
{
#ifndef _WIN32
    static bool sigpipe_off;
    if (!sigpipe_off) signal(SIGPIPE, SIG_IGN), sigpipe_off = true;   // (a reader that quits early must not end the run)
#endif
    s32 n = s->world.nentities < s->entity_cap ? s->world.nentities : s->entity_cap;
    if (n < 0) n = 0;
    u32 nch = s->assets ? s->assets->nchars : 0;
    if (nch > SM_MAX_CHARS) nch = SM_MAX_CHARS;
    WorldFeedChar ch[SM_MAX_CHARS];
    memset(ch, 0, sizeof ch);
    for (u32 i = 0; i < nch; i++) {
        const CharData *c = s->assets->chars[i];
        if (c) ch[i].kind = c->kind, ch[i].game = c->game;
    }
    WorldFeedHead h = { WORLDFEED_MAGIC, WORLDFEED_VERSION, (s64)t, (u32)(offsetof(World, entities) + (size_t)n * sizeof(Entity)),
                        (u32)offsetof(World, entities), (u32)sizeof(Entity), n, (u32)sizeof(SimEvent), nev, nch };
    if (fwrite(&h, sizeof h, 1, f) != 1) return false;
    if (fwrite(&s->world, 1, h.bytes, f) != h.bytes) return false;
    if (nch && fwrite(ch, sizeof *ch, nch, f) != nch) return false;
    if (nev && fwrite(ev, sizeof *ev, nev, f) != nev) return false;
    return fflush(f) == 0;
}

// Read the next record into dst's World (the writer's entities, the rest of dst's up to its cap cleared: a slot of zeros
// is SM_KIND_NONE) and its events into *ev (grown with realloc; *nev of them). False at the end of the stream or on a
// record of another build (*why says which).
static inline bool worldfeed_read(FILE *f, Sim *dst, s64 *tick, SimEvent **ev, u32 *nev, u32 *evcap, const char **why)
{
    WorldFeedHead h;
    *why = "end of the feed";
    if (fread(&h, sizeof h, 1, f) != 1) return false;
    *why = "not a world feed of this build (magic, version or sizes differ)";
    s32 cap = dst->entity_cap > 0 ? dst->entity_cap : SM_MAX_ENTITIES;
    if (h.magic != WORLDFEED_MAGIC || h.version != WORLDFEED_VERSION || h.head_bytes != (u32)offsetof(World, entities) ||
        h.entity_bytes != (u32)sizeof(Entity) || h.event_bytes != (u32)sizeof(SimEvent) || h.nentities < 0 || h.nentities > SM_MAX_ENTITIES ||
        h.bytes != h.head_bytes + (u32)h.nentities * h.entity_bytes || h.nchars > SM_MAX_CHARS)
        return false;
    *why = "short record";
    if (fread(&dst->world, 1, h.bytes, f) != h.bytes) return false;
    if (h.nentities < cap) memset(&dst->world.entities[h.nentities], 0, (size_t)(cap - h.nentities) * sizeof(Entity));
    if (dst->world.nentities > cap) dst->world.nentities = cap;
    WorldFeedChar ch[SM_MAX_CHARS];
    if (h.nchars && fread(ch, sizeof *ch, h.nchars, f) != h.nchars) return false;
    // the writer's CharIds -> the reader's (the same game and kind); one the reader lacks keeps its number
    if (dst->assets) {
        s32 map[SM_MAX_CHARS];
        for (u32 i = 0; i < h.nchars; i++) {
            map[i] = (s32)i;
            for (u32 k = 0; k < dst->assets->nchars && k < SM_MAX_CHARS; k++) {
                const CharData *c = dst->assets->chars[k];
                if (c && c->kind == ch[i].kind && c->game == ch[i].game) {
                    map[i] = (s32)k;
                    break;
                }
            }
        }
        for (s32 i = 0; i < dst->world.nentities; i++) {
            Entity *e = &dst->world.entities[i];
            if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->fighter.chr < h.nchars) e->fighter.chr = (CharId)map[e->fighter.chr];
        }
    }
    if (h.nevents > *evcap) {
        SimEvent *ne = (SimEvent *)realloc(*ev, h.nevents * sizeof *ne);
        if (!ne) return false;
        *ev = ne, *evcap = h.nevents;
    }
    if (h.nevents && fread(*ev, sizeof **ev, h.nevents, f) != h.nevents) return false;
    *nev = h.nevents;
    *tick = h.tick;
    return true;
}
