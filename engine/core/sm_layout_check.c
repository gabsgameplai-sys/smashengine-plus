// sm_layout_check.c — compiled with -Wpadded -Werror=padded (CMakeLists.txt): the structs that
// make up World must have no implicit padding, so a snapshot's bytes never include uninitialised
// ones and its checksum agrees on every machine (sm_sim.h). Gaps are explicit `_pad` members.
// The game modules' extension blocks (SSB64Ext, MeleeExt and what they contain) follow the same
// rule; their headers pull in generated tables that aren't checked, so they aren't included here.
#include "sm_world.h"

// Layouts are only checked when computed: sizeof World computes it and every member's.
typedef char sm_layout_check_world[sizeof(World)];
typedef char sm_layout_check_chardata[sizeof(CharData)];
