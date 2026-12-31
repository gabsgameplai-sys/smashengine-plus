// sm4sh_exe.h — data the game keeps in its executable (code/cross_f.rpx of the title the engine reads) rather than in its
// data files: each fighter's motion table (claim sm4sh.motion.exe-table).
//
// The executable is an RPL (a big-endian ELF whose sections may each be zlib-compressed). The tables are found by the
// game's own code, not by addresses: its fighter-kind switch (`cmplwi r4, kinds-1` .. `bctr` into one `bl` a kind, each
// to a getter `lis r3 / addi r3 / blr` returning the fighter's object), the object's +4 a {table, count} pair, the table
// one {u32 hash, u32 flags} entry per motion kind. A table is used only when its count is the fighter's motion count
// (motion.mtable's).
#pragma once
#include "sm_types.h"

struct Sm4shDisc;

// Motion flag bits (the entry's low halfword, as the motion module's accessors read it).
#define SM4SH_EXE_MOTION_MOVE 0x0004u   // the motion energy applies TransN (claim sm4sh.kinetic.motion-move-flag)

// The flags of fighter `kind`'s motions (count entries), NULL if the executable can't be read or its table for that
// kind doesn't have `count` entries. `update`: read the update title's executable (the effective one when the update's
// patch is applied), else the base game's. Read once per disc and kept (the pointers stay valid until
// sm4sh_exe_release).
const u16 *sm4sh_exe_motion_flags(struct Sm4shDisc *d, bool update, s32 nkinds, s32 kind, u32 count);
void sm4sh_exe_release(void);
