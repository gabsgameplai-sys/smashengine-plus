#!/usr/bin/env python3
"""Generate engine/games/melee/gen/melee_data.h: typed big-endian accessors for Melee data
structs, from the Melee decomp's headers (doldecomp/melee, 100% matched) compiled for 32-bit
PowerPC with the decomp's own clang lint flags. Same machinery as tools/ssb64_gen.py.

    tools/melee_gen.py > engine/games/melee/gen/melee_data.h
"""
import os
import sys

sys.path.insert(0, os.path.dirname(__file__))
import ssb64_gen as G  # noqa: E402

DECOMP = os.path.expanduser(os.environ.get("MELEE_DECOMP", "~/decomps/melee"))
G.DECOMP = DECOMP
G.CLANG = [f"{G.LLVM}/clang", "-xc", "-std=c99", "-nostdinc", "-fno-builtin", "--target=ppc32-none-eabi",
           "-DLINT", "-fno-short-enums", "-w",
           "-I", f"{DECOMP}/src", "-isystem", f"{DECOMP}/src/MSL",
           "-isystem", f"{DECOMP}/libs/dolphin/include", "-isystem", f"{DECOMP}/libs/dolphin/src"]
G.HEADERS = ["melee/ft/types.h", "melee/ft/fighter.h", "melee/lb/lbanim.h", "melee/ft/kinds/ftCommon/types.h",
             "melee/it/types.h", "melee/it/itCharItems.h", "melee/it/kinds/itseakneedlethrown.h",
             "melee/ft/kinds/ftFox/types.h", "melee/ft/kinds/ftSeak/types.h", "melee/lb/types.h"]

# ftCommonData: PlCo.dat globals; ftCo_DatAttrs: per-fighter attributes; ftData: a fighter's
# data root (ftData<Name> in Pl<Xx>.dat). FigaTree/FigaTrack: a fighter animation (the root of
# each small archive inside Pl<Xx>AJ.dat) and its per-joint FObj track descriptors.
# FighterPartsTable: PlCo.dat pData[4][kind], generic Fighter_Part <-> the fighter's joint index.
# Fighter_804D6540_t/_x0_t: PlCo.dat pData[5][kind], a fighter's optional parts (joint x0 of each
# entry; entry i is bit i of an action's x594_bits).
TYPES = ["ftCommonData", "ftCo_DatAttrs", "ftData", "Fighter_WaitAnimData", "FigaTree", "FigaTrack",
         "FighterPartsTable", "Fighter_804D6540_t", "Fighter_804D6540_x0_t", "ftHurtboxInit", "ftData_x30",
         "ftData_x34", "ftData_x20"]
# Items (Melee's projectiles, engine/games/melee/melee_item.c): the item commons (ItCo.usd
# itPublicData x0), an Article and its parts, and the attributes of the fighters' articles and
# specials (ftXx_DatAttrs: ftData.ext_attr).
TYPES += ["ItemCommonData", "Article", "ItemAttr", "ItemStateDesc", "ItemModelDesc", "FoxLaserAttr",
          "itSeakNeedleThrownAttributes", "ftFox_DatAttrs", "_ftSeakAttributes", "ReflectDesc"]

# Subaction-script command words (lb/types.h, members of union CmdUnion), read by
# engine/games/melee/melee_script.c. Each struct describes one 32-bit word of a command; a multi-word
# command is several structs (spawn_hitbox_0..4 are words 0..4 of the create-hitbox command).
# ref: melee src/melee/ft/ftaction.c (fighter handlers), src/melee/lb/lbcommand.c (flow).
CMD_TYPES = ["Command_00", "Command_02", "Command_03", "set_hitbox_damage", "set_hitbox_scale",
             "set_hitbox_x42_b57", "set_throw_flags", "set_cmd_var", "set_airborne_state", "set_hurt_state",
             "set_jab_combo", "set_jab_rapid", "set_throw_hitbox_0", "set_throw_hitbox_1", "set_throw_hitbox_2",
             "unk27", "set_article_vis", "set_fighter_vis", "part_anim", "unk9", "unk12", "unk18", "unk19",
             "spawn_hitbox_0", "spawn_hitbox_1", "spawn_hitbox_2", "spawn_hitbox_3", "spawn_hitbox_4",
             "spawn_hitbox_5", "sound_effect_0", "smash_charge_0", "smash_charge_1",
             # item command scripts (it/itanimlist.c it_803F22A8): the item hitbox's own words 0 and 4
             "it_create_hitbox_0", "it_create_hitbox_4",
             # sound commands (engine/games/melee/melee_sound.c): 0x11 SFX, 0x26 RandomSFX, 0x27
             # PositionalSFX (stage_sfx_*), 0x36/0x37 footstep/landing (footstep_fx_0, unk_fx_0)
             "sound_effect_2", "pseudo_random_sfx_0", "stage_sfx_0", "stage_sfx_2", "stage_sfx_3",
             "footstep_fx_0", "unk_fx_0"]

SIGNED = {"s32", "int", "long", "s16", "short", "s8", "signed char", "sb32", "sb16", "sb8"}

# Per-fighter data for the special moves (engine/games/melee/melee_ft_*.c): each fighter's special
# attributes (ftData.x4, Fighter.dat_attrs), its Fighter.u vars and its Fighter.mv motion vars, and
# the multi-jump table (Fighter.x2D0, the start of Kirby's and Jigglypuff's attributes).
# (sizeof expression, record tag, emitted name): a typedef's tag can differ from its name.
FIGHTER_TYPES = [
    ("Fighter_x2D0_t", "Fighter_x2D0_t", "Fighter_x2D0_t"),
    ("MarsAttributes", "_MarsAttributes", "MarsAttributes"),
    ("struct ftMars_FighterVars", "ftMars_FighterVars", "ftMars_FighterVars"),
    ("union ftMars_MotionVars", "ftMars_MotionVars", "ftMars_MotionVars"),
    ("struct ftCaptain_DatAttrs", "ftCaptain_DatAttrs", "ftCaptain_DatAttrs"),
    ("struct ftCaptain_FighterVars", "ftCaptain_FighterVars", "ftCaptain_FighterVars"),
    ("union ftCaptain_MotionVars", "ftCaptain_MotionVars", "ftCaptain_MotionVars"),
    ("ftPurinAttributes", "_ftPurinAttributes", "ftPurinAttributes"),
    ("struct ftPurin_FighterVars", "ftPurin_FighterVars", "ftPurin_FighterVars"),
    ("ftPurin_MotionVars", "ftPurin_MotionVars", "ftPurin_MotionVars"),
    ("ftPe_DatAttrs", "ftPe_DatAttrs", "ftPe_DatAttrs"),
    ("struct ftPeach_FighterVars", "ftPeach_FighterVars", "ftPeach_FighterVars"),
    ("union ftPe_MotionVars", "ftPe_MotionVars", "ftPe_MotionVars"),
    ("struct ftKb_DatAttrs", "ftKb_DatAttrs", "ftKb_DatAttrs"),
    ("ftNessAttributes", "ftNessAttributes", "ftNessAttributes"),
    ("ftMewtwoAttributes", "_ftMewtwoAttributes", "ftMewtwoAttributes"),
    ("union ftCommon_MotionVars", "ftCommon_MotionVars", "ftCommon_MotionVars"),
    ("struct ftMario_DatAttrs", "ftMario_DatAttrs", "ftMario_DatAttrs"),
    ("struct ftMario_FighterVars", "ftMario_FighterVars", "ftMario_FighterVars"),
    ("ftLuigiAttributes", "_ftLuigiAttributes", "ftLuigiAttributes"),
    ("ftDonkeyAttributes", "_ftDonkeyAttributes", "ftDonkeyAttributes"),
    ("ftPikachuAttributes", "_ftPikachuAttributes", "ftPikachuAttributes"),
    ("ftSs_DatAttrs", "_ftSamusAttributes", "ftSs_DatAttrs"),
    ("itSamusChargeShot_Attributes", "itSamusChargeShot_Attributes", "itSamusChargeShot_Attributes"),
    ("itSamusMissileAttributes", "itSamusMissileAttributes", "itSamusMissileAttributes"),
    ("itSamusBombAttributes", "itSamusBombAttributes", "itSamusBombAttributes"),
    ("struct ftLk_DatAttrs", "ftLk_DatAttrs", "ftLk_DatAttrs"),
    ("struct itLinkBombAttributes", "itLinkBombAttributes", "itLinkBombAttributes"),
]


def emit_signed_bitfields(name, lines, out):
    """A sign-extending _s accessor for every signed bitfield (the shared generator masks only)."""
    for path, off, bits, ctype in G.parse_fields(lines):
        if bits is None or ctype not in SIGNED:
            continue
        bitoff, width = bits
        word = (bitoff // 32) * 4
        shift = 32 - (bitoff % 32) - width
        out.append(f"static inline int32_t {name}_{'_'.join(path)}_s(const uint8_t *p) "
                   f"{{ return (int32_t)(be_u32(p + 0x{word:X}) << {32 - shift - width}) >> {32 - width}; }}")


def main():
    recs = G.layouts(TYPES + CMD_TYPES + [t[0] for t in FIGHTER_TYPES])
    out = ["// Generated by tools/melee_gen.py from the Melee decomp (GALE01). Do not edit.",
           "#pragma once", "#include <stdint.h>", '#include "sm_be.h"']
    for t in TYPES:
        if t not in recs:
            sys.exit(f"no layout for {t}")
        G.emit_type(t, *recs[t], out)
    out.append("\n// --- Subaction-script command words ---")
    for t in CMD_TYPES:
        if t not in recs:
            sys.exit(f"no layout for {t}")
        n = len(G.FIELD_TABLES)
        G.emit_type(t, *recs[t], out)
        del G.FIELD_TABLES[n:]   # bitfield words: no parameter tables
        emit_signed_bitfields(t, recs[t][0], out)
    out.append("\n// --- Per-fighter special attributes, fighter vars and motion vars ---")
    for _, tag, name in FIGHTER_TYPES:
        if tag not in recs:
            sys.exit(f"no layout for {tag}")
        n = len(G.FIELD_TABLES)
        G.emit_type(name, *recs[tag], out)
        del G.FIELD_TABLES[n:]   # read by the fighters' code only: no parameter tables
    G.emit_field_tables(out)
    print("\n".join(out))


if __name__ == "__main__":
    main()
