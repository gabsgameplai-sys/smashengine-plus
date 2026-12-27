// brawl_quake.h — Brawl's camera quake (cmQuake), presentation only: the game's five quake kinds play CHR0 curves from /system/cam_quake.brres.
//
// ref: cmQuake::reqQuake (0x8009D564), cmQuake::update (0x8009D744), cmQuake::loadResource (0x8009DA18), cmAIController::setQuakeAtOffset (0x800A259C).
// A kind is requested by cmReqQuake(kind 1..5); soCameraModule::reqQuake(type 0..4) maps type -> kind {3, 4, 5, 1, 2}. Kinds 1..5 play the slots
// {s_loop, s, s, m, l}; the displayed one is the highest active kind; kind 2 is halved. The offset is in pixels of a 640x480 picture at the
// camera's focus distance. Never read by the sim: it lives outside a World.
#pragma once
#include "sm_types.h"

typedef struct BrawlQuake {
    u8 mask;           // bit k-1: kind k is playing
    f32 cnt[5];        // frames played per kind (cmQuake +0x258..)
    f32 loop;          // kind 1's looping frame (+0x26c)
} BrawlQuake;

// The curves from the game's files (loaded once, on first use); false: unavailable (no quake).
bool brawl_quake_load(void);
// soCameraModule::reqQuake's type -> cmQuake kind (0 for an unknown type).
void brawl_quake_req(BrawlQuake *q, u32 kind);
// One camera update (once per tick, after the requests): the offset in pixels (0 when idle), then the frames advance. Returns true while a quake plays.
bool brawl_quake_step(BrawlQuake *q, f32 out[2]);
// The offset now (no advance), in pixels.
bool brawl_quake_peek(const BrawlQuake *q, f32 out[2]);
