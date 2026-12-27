#!/usr/bin/env python3
"""Generate engine/games/sm4sh/gen/sm4sh_acmd.h: the Smash 4 ACMD command dictionary.

    tools/sm4sh_acmd_table.py ~/path/to/SALT [OUT]

Source: Sammi-Husky's SALT (github.com/Sammi-Husky/SALT), SALT/Scripting/AnimCMD/CMD_INFO.cs:
CMD_SIZES (words, opcode included), CMD_NAMES, PARAM_FORMAT (per parameter: 0 int, 1 float,
2 decimal int, 3 fighter variable) and PARAM_SYNTAX. Community research (DESIGN §3 tier 3/4,
claim sm4sh.fmt.acmd-dictionary). The op class (SM4SH_SOP_*, sm4sh_script.h) is ours, assigned
here from the names.
"""
import os
import re
import sys

# name -> class. Classes must match the SM4SH_SOP_* enum in sm4sh_script.h.
FLOW = {  # handled structurally by the translator (class = FLOW)
    "FRAME", "WAIT", "Set_Loop", "Goto", "CALL", "JUMP", "Loop_Rest", "Script_End", "Else", "True", "False", "Is_Bool",
    "Is_Not_Bool",
}
EXACT = {
    "COND_MARKER": ["IF", "ELSE", "ELIF", "ENDIF", "SWITCH", "CASE", "DEFAULT", "ENDSWITCH", "END", "LOOP",
                    "FRAME_IF", "FRAME_CLR", "FRAME_END", "FRAME_W", "WAIT_LOOP", "POOL"],
    "LOOP_REST": ["WAIT_LOOP_CLR"],
    "TEST": ["IS_FLAG", "IS_EXIST_ARTICLE", "IS_GENERATABLE_ARTICLE", "IS_RANDOM", "IS_PLAYING", "IS_PLAYING_STATUS",
             "Float_Compare", "Float_Var_Compare", "Int_Compare", "Int_Var_Compare", "TEST_GROUND"],
    "MOTION": ["Set_Frame_Speed", "Set_Frame_Duration", "FT_MOTION_ANGLE", "MOT_CHANGE", "MOT_CHANGE_EXIST_ARTICLE",
               "MOT_SET_RATE_W"],
    "HITBOX": ["Hitbox", "Special_Hitbox", "Special_Hitbox2", "Extended_Hitbox", "Extended_Special_Hitbox",
               "Collateral_Hitbox", "Extended_Collateral_Hitbox", "Intensity_Special_Hitbox",
               "Intensity_Extended_Special_Hitbox", "ATTACK_FP_ATKW", "ATTACK_FP_CAPSULE_IGNORE_THROW",
               "ATTACK_FP_IGNORE_THROW", "ATTACK_FP_IND", "ATTACK_IND"],
    "HITBOX_MOD": ["Remove_Hitbox", "Remove_All_Hitboxes", "Change_Hitbox_Damage", "Change_Hitbox_Size", "Move_Hitbox",
                   "Set_Weight_All_Hitboxes", "Set_Weight_Gravity_Fallspeed_All_Hitboxes",
                   "Set_Weight_Gravity_Fallspeed_Hitbox", "Set_Weight_Hitbox", "SET_ATTACK_HIT_STOP", "HIT_STOP_MUL",
                   "ATK_CATEGORY", "ATK_HIT_ABS_VV", "ATK_HIT_ABS_WC", "ATK_HIT_ABS_WV", "ATK_LERP", "ATK_LERP_RATIO",
                   "ATK_POWER_ADD", "ATK_POWER_MUL", "ATK_POWER_MUL_STATUS", "ATK_REFERENCE_NODE", "ATK_RESERVE",
                   "ATK_SLEEP", "ATK_WHOLE", "ATTACK_SET_ATTACK_LEVEL", "ATTACK_SET_CHECK_BACK",
                   "ATTACK_SET_CHECK_FRONT", "ATTACK_SET_CHECK_FRONT_LR", "ATTACK_STRENGTH", "INFLICTION_OFF",
                   "COL_PRI"],
    "GRAB": ["Grab_Collision", "Grab_Collision2", "Grab_Collision3", "Extended_Grab_Collision",
             "Extended_Grab_Collision2", "Remove_Grab_Collision", "Remove_All_Grab_Collisions", "Throw_Specifier",
             "Throw_Specifier2", "Throw_Applier", "Special_Throw_Applier", "Intensity_Throw_Applier",
             "Intensity_Throw_Specifier", "CTH_SIZE", "FT_CATCH_SP"],
    "HURTBOX": ["Body_Collision", "Set_Bone_Intangibility", "Undo_Bone_Collision"],
    "DAMAGE": ["Set_Armor", "SHIELD_ON", "SHIELD_OFF", "Shield_Off2", "REFLECTOR", "Search_Collision", "SCH_CLR",
               "SCH_CLR_ALL", "SCH_SIZE", "SEARCH_CLR_ALL", "SET_SEARCH_OPPONENT"],
    "TRANSITION": ["STRANS_ON", "STRANS_OFF", "STRANS_GROUP_ON", "ENABLE_CANCEL"],
    "VARIABLE": ["ON_FLAG", "OFF_FLAG", "SET_INT", "SET_FLOAT", "ADD_INT", "ADD_FLOAT", "INC_INT", "SUB_FLOAT_2"],
    "KINETIC": ["Add_Momentum", "Add/Set_Momentum", "Add/Set_Momentum2", "Add/Subtract_Momentum", "ADD_SPEED_NO_LIMIT",
                "CLR_SPEED_ALL", "SET_LIMIT_SPEED_EX", "Set_Kinetic_Handler", "Set_Kinetic_Handler_Aerial",
                "Disallow_Certain_Movements", "Disallow_Horizontal_Movement", "Disallow_Vertical_Movement",
                "Enable_Certain_Movements", "UNABLE_ENERGY", "SET_AIR", "ADD_POS", "SET_POS", "INIT_POS"],
    "GROUND": ["IGNORE_BOX2D_GROUND", "IGNORE_BOX2D_SHAPE", "Allow/Disallow_Ledgegrab", "MODIFY_RHOMBUS",
               "MODIFY_RHOMBUS_DOWN", "MODIFY_RHOMBUS_UP", "MODIFY_RHOMBUS_WIDTH", "GROUND_SHAPE_FLAG",
               "GROUND_COLLISION", "UPDATE_GROUND", "PASSABLE_CHECK", "Set_Edge_Slide"],
    "FIGHTER": ["Reverse_Direction", "TURN_L", "TURN_R", "STICK_LR", "STICK_LR_UPDATE", "REVERSE_ROT", "UPDATE_ROT",
                "SET_ROT", "START_CHARGE", "STOP_CHARGE", "SA_SET", "EXECUTE", "Set_Model_Scale", "ENABLE_AREA",
                "UNABLE_AREA", "Time_Manipulation", "Time_Manipulation_Whole", "Terminate_Time_Manipulation",
                "SET_TEAM_OWNER", "SYNC_POS_NODE", "DETACH", "START_TRACE", "END_TRACE", "RENEW_TRACE",
                "GET_TRACE_TARGET_POSTURE_POS", "GET_TRACE_TARGET_VEC", "Terminate_Instance"],
    "ARTICLE": ["GENERATE_ARTICLE", "GENERATE_ARTICLE_ENABLE", "Remove_Article", "SHOOT_ARTICLE",
                "SHOOT_EXIST_ARTICLE", "Fire_Weapon", "Set_Anchored_Article_Action", "Set_ExAnchored_Article_Action",
                "Set_Remote_Article_Action", "Set_Remote_Article_Action2", "Article_Event", "Article_Visibility",
                "SET_FRAME_ARTICLE", "SET_OFFSET_ARTICLE", "SET_POS_ARTICLE", "SET_RATE_ARTICLE",
                "SET_RATE_ARTICLE_V", "SET_RATE_ARTICLE_W", "SET_ROT_ARTICLE", "VIS_SET_ARTICLE",
                "VIS_BACK_DEFAULT_ARTICLE"],
}
COSMETIC_PREFIX = ("EFFECT", "LAST_EFFECT", "Graphic_Effect", "External_Graphic", "Terminate_Graphic", "Sword_",
                   "Terminate_Sword", "AFTER_IMAGE", "Aesthetic_Wind", "Terminate_Wind", "AREA_WIND", "Flash_",
                   "Change_Flash", "FLASH_", "Color_Overlay", "Change_Overlay", "Terminate_Overlays", "Screen_Tint",
                   "Limited_Screen_Tint", "End_Screen_Tint", "Sound_Effect", "Stop_Sound", "STOP_SE", "PLAY_",
                   "Transient_Sound", "Low_Voice", "Rumble", "QUAKE", "Camera", "CAM_", "CAMERA_", "Normal_Camera",
                   "Set_Camera", "Model_Changer", "Visibility", "Morph_Model", "Tag_Visibility", "LANDING_EFFECT",
                   "DOWN_EFFECT", "FOOT_EFFECT", "SLOPE", "Slope_Full", "LIGHT_", "SET_LIGHT", "EM_",
                   "MATERIAL_ANIM", "VIS_", "SET_SHADOW", "DISABLE_GOLD_EYE", "Pause_Graphic", "SET_VOLUME",
                   "SET_PITCH", "GET_PITCH", "GET_VOLUME", "INTERRUPT_BGM", "RESUME_BGM", "DAMAGE_SE", "DAMAGEFLY_SE",
                   "EAT_SE", "ATTACK_SE", "ATK_KEEP_RUMBLE", "REG_LANDING_SE", "FT_ATTACK_ABS_CAMERA_QUAKE",
                   "SCROLL_SLOW", "MII_", "SET_CURSOR", "ITEM_EMPTY_SE")
ITEM_PREFIX = ("IT_", "Item_", "ITEM_", "Pickup_Item", "Throw_Item", "THROW_ITEM", "Consume_Item", "Fire_Item",
               "Generate_Item", "BORN_ITEM", "DROP_", "REMOVE_ITEM", "FLIP_HAVE_ITEM", "SHOOT_ITEM",
               "Terminate_Item", "VIS_ATTACH_ITEM")


def classify(name):
    if name in FLOW:
        return "FLOW"
    for cls, names in EXACT.items():
        if name in names:
            return cls
    if name.startswith(ITEM_PREFIX):
        return "ITEM"
    if name.startswith(COSMETIC_PREFIX):
        return "COSMETIC"
    return "OTHER"


def parse_cs(path):
    src = open(path, encoding="utf-8-sig").read()
    out = {}
    for name in ("CMD_SIZES", "CMD_NAMES", "PARAM_FORMAT", "PARAM_SYNTAX"):
        m = re.search(name + r" = new Dictionary<uint, \w+>\(\)\s*\{(.*?)\n\s*\};", src, re.S)
        d = {}
        for mm in re.finditer(r'\{\s*0x([0-9A-Fa-f]+)\s*,\s*("((?:[^"\\]|\\.)*)"|[Ss]tring\.Empty|(-?\d+))\s*\}', m.group(1)):
            k = int(mm.group(1), 16)
            d[k] = mm.group(3) if mm.group(3) is not None else (int(mm.group(4)) if mm.group(4) else "")
        out[name] = d
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    cs = os.path.join(os.path.expanduser(sys.argv[1]), "SALT", "Scripting", "AnimCMD", "CMD_INFO.cs")
    here = os.path.dirname(os.path.abspath(__file__))
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "..", "engine", "games", "sm4sh", "gen", "sm4sh_acmd.h")
    d = parse_cs(cs)
    rows = []
    for crc in sorted(d["CMD_SIZES"]):
        name = d["CMD_NAMES"].get(crc, "unk_%08X" % crc)
        fmt = d["PARAM_FORMAT"].get(crc, "")
        fmt = "".join(fmt.split(",")) if fmt else ""
        syn = d["PARAM_SYNTAX"].get(crc, "")
        rows.append((crc, d["CMD_SIZES"][crc], name, fmt, syn, classify(name)))
    lines = [
        "// sm4sh_acmd.h: generated by tools/sm4sh_acmd_table.py from SALT's CMD_INFO.cs (community",
        "// research, DESIGN §3). Do not edit. Sorted by opcode.",
        "#pragma once",
        "",
        "typedef struct Sm4shAcmdInfo {",
        "    unsigned int crc;        // opcode (CRC-32 of the command name)",
        "    unsigned char words;     // total size in 32-bit words, opcode included",
        "    unsigned char cls;       // SM4SH_SOP_* (sm4sh_script.h); SM4SH_CLS_FLOW for flow control",
        "    const char *name;",
        "    const char *fmt;         // one digit per parameter: 0 int, 1 float, 2 int (decimal), 3 variable",
        "    const char *syntax;      // parameter names, comma separated",
        "} Sm4shAcmdInfo;",
        "",
        "#define SM4SH_NACMD %d" % len(rows),
        "static const Sm4shAcmdInfo kSm4shAcmd[SM4SH_NACMD] = {",
    ]
    for crc, words, name, fmt, syn, cls in rows:
        esc = syn.replace("\\", "\\\\").replace('"', '\\"')
        lines.append(f'    {{ 0x{crc:08X}u, {words}, SM4SH_CLS_{cls}, "{name}", "{fmt}", "{esc}" }},')
    lines += ["};", ""]
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as o:
        o.write("\n".join(lines))
    from collections import Counter
    print(f"wrote {out}: {len(rows)} commands", dict(Counter(r[5] for r in rows)))


if __name__ == "__main__":
    main()
