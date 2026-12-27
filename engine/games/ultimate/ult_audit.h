// ult_audit.h — the missing-request audit (docs/FUZZ.md §9): every effect, sound, article and visual-module request the
// game's own scripts and status code make, classified by what became of it. A log mode for tools only: it is off unless a
// tool turns it on (smfuzz --audit, or SM_ULT_AUDIT=FILE for any program that loads Ultimate), costs one branch per hook
// when off, and reads nothing back into the sim: the sim's bytes are the same with it on or off.
//
// A request is keyed by (category, class, fighter, context, name, site) and counted:
//   category  UA_EFFECT, UA_SOUND, UA_ARTICLE, UA_VISUAL (visibility, model, colour blend / flash), UA_NATIVE (any other
//             family a hook watches)
//   class     UA_REALISED   drawn / played / spawned, its asset found
//             UA_UNBOUND    nothing handles the call: a script command no reader takes, a native bound to a no-op or missing
//             UA_UNRESOLVED handled, but its asset (effect set, sound label) is not in the game's data as loaded
//             UA_UNREALISED resolved, but it never reaches the draw list (an effect that draws nothing, an article that is
//                           not simulated)
//             UA_REQUESTED  a game-script call seen; whether something handles it is decided offline (tools/fuzz/fuzz.py
//                           --audit greps the sources for its name)
//             UA_BY_DESIGN  the engine leaves it out on purpose (queries answered with a default)
//   fighter   the owner's folder name ("link"); an article's owner's
//   context   the motion's hash40 (scripts) or the status number | UA_CTX_STATUS (status code)
//   name      the call's name ("macros::FLASH", "EffectModule::req_follow") and the asset's hash40 when it has one
//   site      where it was seen ("acmd:effect", "acmd:sound", "acmd:game", "lua", "vfx", "audio", "article")
#pragma once
#include <stdio.h>

#include "sm_types.h"

enum { UA_EFFECT, UA_SOUND, UA_ARTICLE, UA_VISUAL, UA_NATIVE, UA_NCAT };
enum { UA_REALISED, UA_UNBOUND, UA_UNRESOLVED, UA_UNREALISED, UA_REQUESTED, UA_BY_DESIGN, UA_NCLS };

#define UA_CTX_STATUS 0x8000000000000000ull   // context is a status number, not a motion hash

extern bool g_ult_audit;   // the hooks' one test

// Turns the audit on (every later request is counted). `log`: also one line per first sighting (NULL: none).
void ult_audit_enable(FILE *log);
// SM_ULT_AUDIT=FILE: on, the tally written to FILE at exit (atexit). Called by the match loader; a no-op when unset.
void ult_audit_from_env(void);

// A key's first sighting since the last reset, for a tool's oracle (smfuzz's unrealised_fx): NULL none.
typedef void (*UltAuditFirst)(void *user, u32 cat, u32 cls, const char *fighter, u64 ctx, const char *name, u64 hash, const char *site);
void ult_audit_on_first(UltAuditFirst fn, void *user);

// One request. `fighter`, `name`, `site` are copied (NULL: ""). `hash`: the asset's hash40 (0 none).
void ult_audit_note(u32 cat, u32 cls, const char *fighter, u64 ctx, const char *name, u64 hash, const char *site);

// The tally as JSON lines on `f` ({"type":"audit",...}), one per key with its count. Returns the keys written.
u32 ult_audit_dump(FILE *f);
void ult_audit_reset(void);

const char *ult_audit_cat_name(u32 cat);
const char *ult_audit_cls_name(u32 cls);

struct World;
struct Entity;
// The owner of a request made by entity `e` (a fighter, or an article: its owner): its folder name and its context (a fighter's motion kind,
// an article's WEAPON_KIND as UA_CTX_STATUS | kind << 16; with `status`, the status number instead of the motion).
void ult_audit_who(const struct World *w, const struct Entity *e, bool status, const char **fighter, u64 *ctx);
