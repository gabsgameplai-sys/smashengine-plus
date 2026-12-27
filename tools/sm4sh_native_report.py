#!/usr/bin/env python3
"""Write research/sm4sh/natives.toml and research/sm4sh/native_order.md from the native census.

    tools/sm4sh_native_report.py DIR --toml research/sm4sh/natives.toml --md research/sm4sh/native_order.md

DIR holds the extracted .mscsb files (see tools/sm4sh_native_census.py). The module and method names
in NAMES come from the engine's own bindings (engine/games/sm4sh/sm4sh_msc_sys.c, each cited there),
claims sm4sh.msc.sys / sm4sh.msc.approx-natives / sm4sh.msc.sys-35 and research/crossgame.md 16.1;
a name nothing in the repo supports stays "unknown". A research aid (claim sm4sh.natives.census).
"""
import argparse
import collections
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sm4sh_native_census as C  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# sys id -> (module, evidence). Only ids the repo supports; every other id is "unknown".
MODULES = {
    0x00: ("runtime: callback slot register", "claim sm4sh.msc.sys; sm4sh_msc_sys.c sys_runtime"),
    0x01: ("runtime: callback slot clear", "sm4sh_msc_sys.c sys_runtime"),
    0x02: ("runtime: status table line lookup", "sm4sh_msc_sys.c sys_runtime"),
    0x03: ("runtime: status table registration", "sm4sh_msc_sys.c sys_runtime"),
    0x05: ("runtime: callback slot is-set", "sm4sh_msc_sys.c sys_runtime"),
    0x07: ("runtime: the object's category and kind", "sm4sh_msc_sys.c sys_runtime"),
    0x0A: ("math", "sm4sh_msc_sys.c sm4sh_msc_sys_approx (call sites; claim sm4sh.msc.approx-natives)"),
    0x0E: ("ControlModule", "claim sm4sh.msc.sys"),
    0x0F: ("ControlModule", "claim sm4sh.msc.sys"),
    0x10: ("KineticModule", "claim sm4sh.msc.sys"),
    0x11: ("KineticModule", "claim sm4sh.msc.sys"),
    0x12: ("MotionModule", "claim sm4sh.msc.sys"),
    0x13: ("MotionModule", "claim sm4sh.msc.sys"),
    0x14: ("PostureModule", "claim sm4sh.msc.sys"),
    0x15: ("PostureModule", "claim sm4sh.msc.sys"),
    0x16: ("WorkModule", "claim sm4sh.msc.sys"),
    0x17: ("WorkModule", "claim sm4sh.msc.sys"),
    0x18: ("StatusModule", "claim sm4sh.msc.sys"),
    0x1A: ("GroundModule", "claim sm4sh.msc.sys"),
    0x1B: ("GroundModule", "sm4sh_msc_sys.c sm4sh_msc_sys_approx (floor normal; claim sm4sh.msc.approx-natives)"),
    0x1C: ("effects", "sm4sh_msc_sys.c sys_weapon (a weapon's 0x1C 6 is an effect)"),
    0x20: ("ArticleModule", "claim sm4sh.msc.sys"),
    0x21: ("the object's own natives", "claim sm4sh.msc.sys"),
    0x23: ("CancelModule", "claim sm4sh.msc.sys"),
    0x2E: ("AttackModule", "claim sm4sh.msc.sys"),
    0x30: ("StopModule", "claim sm4sh.msc.sys"),
    0x35: ("KineticUtility", "claim sm4sh.msc.sys-35"),
    0x36: ("reflector", "claim sm4sh.msc.sys"),
    0x49: ("StopModule", "claim sm4sh.msc.sys"),
    0x4C: ("StopModule", "claim sm4sh.msc.sys"),
}

# (sys, selector) -> (meaning in our words, lua_bind method when the repo states it, behaviour)
# behaviour "stub": the engine binds it but returns a constant (nothing simulated).
NAMES = {
    (0x0A, 0): ("sqrt", "", ""), (0x0A, 1): ("atan2(y, x)", "", ""), (0x0A, 4): ("cos", "", ""), (0x0A, 5): ("sin", "", ""),
    (0x0A, 7): ("angle between two vectors", "", ""), (0x0A, 8): ("normalized vector, y", "", ""),
    (0x0A, 0xA): ("normalized vector, x", "", ""),
    (0x0E, 0): ("flick direction y", "", ""), (0x0E, 2): ("flick x counter", "", ""), (0x0E, 3): ("flick y counter", "", ""),
    (0x0E, 9): ("trigger buffer", "", ""), (0x0E, 0xA): ("command flags of a category", "", ""),
    (0x0E, 0xB): ("clear the trigger buffer", "", ""), (0x0E, 0xC): ("a status change is in progress", "", ""),
    (0x0E, 0xD): ("clear the trigger buffer and the commands", "", ""), (0x0E, 0x13): ("returns 0", "", "stub"),
    (0x0E, 0x2710): ("button pressed this frame", "", ""), (0x0E, 0x2711): ("button released this frame", "", ""),
    (0x0E, 0x2712): ("button held", "", ""), (0x0E, 0x2713): ("button not held", "", ""),
    (0x0E, 0x2719): ("set flick x counter", "", ""), (0x0E, 0x271A): ("set flick y counter", "", ""),
    (0x0E, 0x271C): ("the 0x8000 button held", "", ""),
    (0x0F, 0): ("stick x", "", ""), (0x0F, 1): ("stick y", "", ""),
    (0x10, 0): ("change kinetic type", "", ""), (0x10, 4): ("energy enabled", "", ""), (0x10, 0xB): ("enable energy", "", ""),
    (0x10, 0xC): ("disable energy", "", ""), (0x10, 0xE): ("reset energy (type, speed x, y)", "", ""),
    (0x10, 0xF): ("set energy acceleration", "", ""), (0x10, 0x10): ("set energy brake", "", ""),
    (0x10, 0x11): ("set energy speed", "", ""), (0x10, 0x14): ("set energy stable speed", "", ""),
    (0x10, 0x15): ("set energy limit", "", ""), (0x10, 0x18): ("kinetic type", "", ""),
    (0x11, 0): ("sum speed x", "", ""), (0x11, 1): ("sum speed y", "", ""), (0x11, 0xA): ("energy speed x", "", ""),
    (0x11, 0xB): ("energy speed y", "", ""),
    (0x12, 1): ("change motion (kind, frame, rate)", "", ""), (0x12, 3): ("change motion, optional frame and rate", "", ""),
    (0x12, 4): ("set rate", "MotionModule::set_rate", ""), (0x12, 7): ("motion kind", "", ""),
    (0x12, 0x25): ("change motion, optional frame and rate", "", ""), (0x12, 0x2712): ("motion is at its end", "", ""),
    (0x13, 1): ("motion frame", "", ""), (0x13, 2): ("motion rate", "", ""),
    (0x14, 0): ("set facing", "", ""), (0x14, 2): ("model rotation", "", "stub"), (0x14, 0x2710): ("reverse facing", "", ""),
    (0x14, 0x271C): ("set facing from the stick", "PostureModule::set_stick_lr", ""),
    (0x15, 0): ("facing", "", ""),
    (0x16, 0): ("set float (value, id)", "", ""), (0x16, 6): ("get int (id)", "WorkModule::get_int", ""),
    (0x16, 7): ("set int (value, id)", "WorkModule::set_int", ""), (0x16, 9): ("increment int", "", ""),
    (0x16, 0xA): ("decrement int", "", ""), (0x16, 0x10): ("is flag", "", ""), (0x16, 0x11): ("on flag", "WorkModule::on_flag", ""),
    (0x16, 0x12): ("off flag", "WorkModule::off_flag", ""), (0x16, 0x15): ("transition term enabled", "", ""),
    (0x16, 0x16): ("enable transition term", "", ""), (0x16, 0x17): ("unable transition term", "", ""),
    (0x16, 0x2710): ("on flag", "", ""), (0x16, 0x2711): ("off flag", "", ""), (0x16, 0x2712): ("is flag", "", ""),
    (0x17, 0): ("get float (id)", "", ""),
    (0x18, 0): ("status kind", "", ""), (0x18, 1): ("situation (0 ground, 1 ledge, 2 air)", "", ""),
    (0x18, 2): ("set situation", "", ""), (0x18, 3): ("change status (status, clear buffer)", "", ""),
    (0x18, 5): ("init settings (situation, kinetic type, ground correct, keep masks, ...)", "StatusModule::init_settings", ""),
    (0x18, 6): ("a status change is pending", "", ""), (0x18, 7): ("status kind", "", ""),
    (0x18, 9): ("next status kind", "", ""), (0x18, 0xD): ("previous status kind", "", ""),
    (0x18, 0x2711): ("change status request", "", ""), (0x18, 0x2713): ("set fighter status data", "", "stub"),
    (0x1A, 0x2710): ("set ground correct kind", "", ""),
    (0x1A, 0x2722): ("is touch (sides mask)", "GroundModule::is_touch", ""),
    (0x1B, 5): ("floor normal x", "", ""), (0x1B, 6): ("floor normal y", "", ""),
    (0x1C, 6): ("an effect", "", "stub"),
    (0x20, 0x2710): ("generate article", "ArticleModule::generate_article", ""),
    (0x20, 0x2711): ("remove article", "", ""), (0x20, 0x2717): ("article exists", "", ""),
    (0x21, 9): ("remove itself (a weapon)", "", ""), (0x21, 0xC): ("a weapon's own, returns 0", "", "stub"),
    (0x21, 0xD): ("effects, sounds (fighter)", "", "stub"), (0x21, 0x55): ("effects, sounds (fighter)", "", "stub"),
    (0x21, 0x61): ("the final smash's", "", "stub"),
    (0x23, 0x2713): ("enable cancel", "CancelModule::enable_cancel", ""),
    (0x2E, 0x2719): ("clear all attacks", "", ""),
    (0x30, 1): ("victim in a stop", "", ""), (0x35, 1): ("clear unable energy", "KineticUtility::clear_unable_energy", "stub"),
    (0x36, 0): ("reflector on", "", ""),
    (0x39, 0x2710): ("a weapon's own, returns 0", "", "stub"),
    (0x49, 2): ("attacker in a stop", "", ""), (0x49, 3): ("attacker in a stop", "", ""),
    (0x4C, 0): ("attacker's motion creep rate in a stop", "", ""),
    # S4-7 (sm4sh_msc_sys_s47.c, checked against Fox's Cemu systrace; claims sm4sh.s47.*)
    (0x0A, 1): ("atan2(y, x)", "", ""), (0x0A, 4): ("cos", "", ""), (0x0A, 5): ("sin", "", ""), (0x0A, 7): ("the angle between two vectors", "", ""),
    (0x0C, 6): ("a pose (the flight angle in degrees), returns 0", "", "stub"), (0x0C, 0x23): ("a pose, returns 0", "", "stub"),
    (0x10, 0xE): ("reset an energy (energy, type, speed x, y)", "", ""), (0x10, 0x10): ("an energy's brake", "", ""),
    (0x10, 0x14): ("an energy's limit", "", ""), (0x10, 0x2712): ("is the energy enabled", "", ""),
    (0x12, 0): ("the motion's end frame (int)", "", ""),
    (0x14, 5): ("set facing from the stick", "", ""),
    (0x16, 0x11): ("on_flag", "", ""), (0x16, 0x12): ("off_flag", "", ""),
    (0x16, 0x19): ("unable a transition term group (stored)", "", "stub"), (0x16, 0x1A): ("enable a transition term group (stored)", "", "stub"),
    (0x18, 0xD): ("status_kind_interrupt: -1, none", "", "stub"),
    (0x19, 0x2710): ("a body pose setter, returns 1", "", "stub"),
    (0x1A, 0x2711): ("set cliff check (stored by nothing)", "", "stub"), (0x1A, 0x2712): ("a ground setter", "", "stub"),
    (0x1A, 0x2713): ("a ground setter", "", "stub"), (0x1A, 0x2724): ("ledge catchable (after the test), 1", "", "stub"),
    (0x1A, 0x2725): ("a catchable ledge is in reach (makes the catch)", "", ""), (0x1A, 0x2726): ("returns 0", "", "stub"),
    (0x3E, 0): ("item query, 0 with nothing held", "", "stub"), (0x3E, 1): ("item query, 0 with nothing held", "", "stub"),
    (0x3E, 4): ("item query, 0 with nothing held", "", "stub"), (0x3E, 5): ("item query, 0 with nothing held", "", "stub"),
    (0x3E, 0xF): ("item query, 1", "", "stub"), (0x3E, 0x10): ("item query, 1", "", "stub"),
    (0x3E, 0x11): ("item query, -1 with nothing held", "", "stub"), (0x3E, 0x25): ("item query, -1", "", "stub"),
    (0x21, 0x86): ("a fighter's own, 0 in every sample", "", "stub"), (0x21, 0x18): ("a fighter's own, 0", "", "stub"),
    (0x21, 9): ("remove itself (a weapon); a fighter's own, 0", "", ""), (0x21, 0xA): ("a fighter's own, 0", "", "stub"),
}
NAMES[(0x35, 1)] = ("clear unable energy: off, its speed gone, kept off by the status's type changes", "KineticUtility::clear_unable_energy", "")

# convoluted fighters: the plan's list (mechanics beyond natives) and the data's additions (own natives, status counts)
CONVOLUTED_PLAN = {"pikmin", "murabito", "wiifit", "duckhunt", "rosetta", "reflet", "littlemac", "cloud", "shulk", "rockman",
                   "pacman", "palutena", "bayonetta", "robot", "kamui", "ryu"}
CONVOLUTED_DATA = {"kirby", "koopajr", "szerosuit"}
SIBLINGS = [("marth", "lucina", "roy"), ("link", "toonlink"), ("mario", "mariod"), ("pit", "pitb"), ("fox", "falco"),
            ("zelda", "sheik"), ("lizardon", "gekkouga"), ("lucario", "mewtwo")]
VERIFIED_FIGHTERS = {"mario", "fox", "bayonetta"}


def q(s):
    return json.dumps(s)


def sel_str(k):
    return "var" if k[1] is None else "0x%X" % k[1]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--toml", required=True)
    ap.add_argument("--md", required=True)
    args = ap.parse_args()
    res, ncommon, common = C.census(args.dir)
    bound = C.parse_bound([os.path.join(ROOT, "engine/games/sm4sh/sm4sh_msc_sys.c"), os.path.join(ROOT, "engine/games/sm4sh/sm4sh_msc_sys_s47.c")])
    sp, ot = C.needs(res)
    inscope = sorted(n for n in res if n not in C.EXCLUDED)
    cls = lambda k: C.classify(k, bound)
    # --- per native ---
    allk = set(common)
    for n in res:
        allk |= set(res[n]["own_all"]) | set(res[n]["weapons"])
    users = collections.defaultdict(list)   # specials chain + weapons, in-scope fighters
    users_other = collections.defaultdict(list)
    for n in inscope:
        for k in sp[n]:
            users[k].append(n)
        for k in ot[n]:
            users_other[k].append(n)
    wusers = collections.defaultdict(set)
    for n in inscope:
        for k in res[n]["weapons"]:
            wusers[k].add(n)
    sites = collections.Counter()
    for n in res:
        for k, v in res[n]["own_all"].items():
            sites[k] += v
        for k, v in res[n]["weapons"].items():
            sites[k] += v
    csites = {k: v for k, v in common.items()}
    # --- verified in Fox's scope ---
    fox_ver = sorted(k for k in sp["fox"] | ot["fox"] if cls(k) == "verified" and k[0] not in C.RUNTIME_IDS)
    # --- TOML ---
    out = ["# research/sm4sh/natives.toml: the 914 distinct (sys, selector) natives of the Smash 4 MSC cast, one entry each.",
           "# Written by tools/sm4sh_native_report.py from the census (tools/sm4sh_native_census.py); claims sm4sh.natives.census",
           "# and sm4sh.natives.names (tier 4). `status`: verified = bound in sm4sh_msc_sys.c and passing the Cemu systrace",
           "# on Fox; guessed = bound in sm4sh_msc_sys_approx from call sites only; unbound = not bound (warns once, returns 0).",
           "# `module` / `meaning` / `lua_bind` are \"unknown\" or empty unless the repo supports them (the bindings' comments,",
           "# claims, research/crossgame.md 16.1). `selector = \"var\"`: the selector is computed at run time, so the pair stands",
           "# for every call with that sys id whose selector is not a constant. `fighters`: playable fighters (55) whose",
           "# specials chain or weapons call it; `fighters_other`: only their other own scripts do; `sites_*`: static call sites.",
           ""]
    keys = sorted(allk, key=lambda k: (k[0], -1 if k[1] is None else k[1]))
    for k in keys:
        mod = MODULES.get(k[0])
        nm = NAMES.get(k)
        out.append("[[native]]")
        out.append("sys = 0x%02X" % k[0])
        out.append("selector = %s" % ("\"var\"" if k[1] is None else "0x%X" % k[1]))
        out.append("module = %s" % q(mod[0] if mod else "unknown"))
        if mod:
            out.append("module_source = %s" % q(mod[1]))
        out.append("meaning = %s" % q(nm[0] if nm else "unknown"))
        if nm and nm[1]:
            out.append("lua_bind = %s" % q(nm[1]))
        out.append("status = %s" % q({"verified": "verified", "approx": "guessed", "unbound": "unbound"}[cls(k)]))
        if nm and nm[2]:
            out.append("behaviour = %s" % q(nm[2]))
        u = sorted(users.get(k, []))
        out.append("fighters = %d" % len(u))
        if u:
            out.append("fighter_list = [%s]" % ", ".join(q(x) for x in u))
        out.append("fighters_other = %d" % len(users_other.get(k, [])))
        out.append("sites_common = %d" % csites.get(k, 0))
        out.append("sites_cast = %d" % sites.get(k, 0))
        out.append("claims = [\"sm4sh.natives.census\"%s]" % (", \"sm4sh.natives.names\"" if (mod or nm) else ""))
        out.append("")
    open(args.toml, "w").write("\n".join(out))
    # --- numbers for the md ---
    nver = sum(1 for k in allk if cls(k) == "verified")
    napp = sum(1 for k in allk if cls(k) == "approx")
    nun = sum(1 for k in allk if cls(k) == "unbound")
    nvar = sum(1 for k in allk if k[1] is None)
    need_any = {k for n in inscope for k in sp[n]}
    need_ver = {k for k in need_any if cls(k) == "verified"}
    unv = lambda n: [k for k in sp[n] if cls(k) != "verified"]
    verified_all = {k for n in sp for k in sp[n] | ot[n] if cls(k) == "verified"}
    core = {k for k in need_any if len(users[k]) >= 0.9 * len(inscope)}
    have = verified_all | core   # task zero binds the shared core first (section 7)
    order = C.greedy(sp, have, inscope)
    cum = set(have)
    rank_row = {}
    for i, (n, new) in enumerate(order):
        cum |= new
        rank_row[n] = (i + 1, new, len(cum))
    cntf = collections.Counter({k: len(users[k]) for k in users})
    top = sorted((k for k in need_any if cls(k) != "verified"), key=lambda k: (-cntf[k], k[0], -1 if k[1] is None else k[1]))
    flag = lambda n: ("C" if n in CONVOLUTED_PLAN else "") + ("D" if n in CONVOLUTED_DATA else "")
    uniq = {n: [k for k in unv(n) if cntf[k] == 1] for n in inscope}
    L = []
    w = L.append
    w("# Smash 4 natives: census, binding order and wave plan (S4-2, 2026-11-14)")
    w("")
    w("Offline census of the MSC bytecode of Smash 4 (Wii U 1.1.7, the user's own extracted `.mscsb` files: 65 fighter files, 228 weapon")
    w("files). Tools: `tools/sm4sh_native_census.py` (the census), `tools/sm4sh_native_report.py` (this file and")
    w("`research/sm4sh/natives.toml`). Claims `sm4sh.natives.census`, `sm4sh.natives.names` (tier 4). No sim change.")
    w("")
    w("## 1. Method and what the numbers mean")
    w("")
    w("- A native is `sys N` plus a selector: the first argument when it is a pushed constant (`tools/sm4sh_msc_survey.py`'s rule),")
    w("  else the pair `(N, var)`. %d of the %d pairs are `var`: their selector is computed, so only a systrace says which methods hide there." % (nvar, len(allk)))
    w("- A fighter's **specials need** is the set of natives in the scripts reachable from its own status table entries at status 0x152 and")
    w("  up (SpecialN and the chain after it), following every pushed script offset except the status-table registrations, plus every")
    w("  script of its weapon files (so the weapon library's natives count for every fighter with a weapon). Natives only the common")
    w("  status library calls are not part of any fighter's need: the engine runs those statuses as hand-ported C. The **other own**")
    w("  need is what the remaining own scripts call (status overrides below 0x152, the Final Smash's, helpers): not counted in the order.")
    w("- Not a specials need by construction: Final Smashes (own scripts below 0x152 in the table, e.g. 0x14D) are outside the owner's scope")
    w("  and sit in `other own`. The cost: a few helper natives the specials chain reaches may also be used only by the Final Smash.")
    w("- State comes from the bindings file: `verified` = a case in `sys_fighter` / `sys_weapon` / `sys_runtime` (bound from Fox's Cemu")
    w("  systrace); `guessed` = a case in `sm4sh_msc_sys_approx` (call sites only); `unbound` = neither. Some verified ones are stubs")
    w("  (they return a constant; marked `behaviour = \"stub\"` in natives.toml).")
    w("- Scope of the order: 55 playable fighters. Left out: the three Mii classes (later, per the owner), the four Final Smash forms")
    w("  (koopag, littlemacg, lucariom, warioman) and the three Mii enemies.")
    w("")
    w("## 2. Where the engine stands")
    w("")
    w("| | pairs |")
    w("|---|---|")
    w("| distinct natives in the cast (survey) | %d (common library %d, fighters' own %d, weapons %d) |" % (
        len(allk), len(common), len({k for n in res for k in res[n]['own_all']}), len({k for n in res for k in res[n]['weapons']})))
    w("| bound and traced (`verified`) | %d (of which %d are the runtime ids 0..7, bound by id) |" % (nver, sum(1 for k in allk if cls(k) == 'verified' and k[0] in C.RUNTIME_IDS)))
    w("| bound from call sites only (`guessed`) | %d |" % napp)
    w("| unbound | %d |" % nun)
    w("| reached by some playable fighter's specials chain or weapons | %d (verified %d, guessed %d, unbound %d) |" % (
        len(need_any), len(need_ver), sum(1 for k in need_any if cls(k) == 'approx'), sum(1 for k in need_any if cls(k) == 'unbound')))
    w("")
    w("The engine binds %d non-runtime selectors as verified. Fox's specials chain and weapons reach %d of them (the 38 of claim" % (
        sum(1 for k in allk if cls(k) == 'verified' and k[0] not in C.RUNTIME_IDS), len(fox_ver)))
    w("`sm4sh.msc.sys` are the closure of the two traced specials and the blaster bullet; this census cannot tell whether a Fox trace")
    w("exercises each of the others). Fox's remaining %d unverified natives are what his Up B, Side B, Illusion and Fire Fox chains and" % len(unv("fox")))
    w("weapons add, and %d of the top 40 of section 4 are among them: Fox is the first vehicle to verify the top of that list." % sum(1 for k in top[:40] if k in sp["fox"]))
    w("")
    w("## 3. The shared core")
    w("")
    core = sorted(core, key=lambda k: (k[0], -1 if k[1] is None else k[1]))
    w("Natives called by at least 90%% of the %d fighters (%d natives): %d verified, %d guessed, %d unbound. These are what every fighter's" % (
        len(inscope), len(core), sum(1 for k in core if cls(k) == 'verified'), sum(1 for k in core if cls(k) == 'approx'),
        sum(1 for k in core if cls(k) == 'unbound')))
    w("specials need before anything fighter-specific; the unverified ones come first (section 4).")
    w("")
    hist = collections.Counter()
    for k in need_any:
        c = cntf[k]
        hist["1" if c == 1 else "2-4" if c <= 4 else "5-9" if c <= 9 else "10-24" if c <= 24 else "25-49" if c <= 49 else "50-55"] += 1
    w("Fighters needing a native (specials chain + weapons): " + ", ".join("%s fighters: %d natives" % (b, hist[b]) for b in
                                                                         ("50-55", "25-49", "10-24", "5-9", "2-4", "1")) + ".")
    w("")
    w("## 4. The next 40 natives to bind, by fighters needing them")
    w("")
    w("Unverified natives only (guessed or unbound), most fighters first; ties by id. `fx` = Fox calls it (so Fox's remaining specials can")
    w("verify it on the systrace). Names only where the repo supports them.")
    w("")
    w("| # | native | module | meaning | state | fighters | fx |")
    w("|---|---|---|---|---|---|---|")
    for i, k in enumerate(top[:40]):
        mod = MODULES.get(k[0])
        nm = NAMES.get(k)
        w("| %d | %02X:%s | %s | %s | %s | %d | %s |" % (i + 1, k[0], sel_str(k).replace("0x", ""), mod[0] if mod else "unknown",
                                                    nm[0] if nm else "unknown", "guessed" if cls(k) == "approx" else "unbound", cntf[k],
                                                    "y" if k in sp["fox"] else ""))
    covered = sum(1 for k in top[:40])
    w("")
    # how many fighters have all their unverified natives inside the top N
    for N in (40, 100, 200):
        s = set(top[:N])
        full = sum(1 for n in inscope if not (set(unv(n)) - s))
        w("- Binding the top %d unverified natives leaves %d of %d fighters with nothing unverified; their mean remaining count is %.1f." % (
            N, full, len(inscope), sum(len(set(unv(n)) - s) for n in inscope) / len(inscope)))
    w("")
    w("## 5. Greedy order of fighters")
    w("")
    w("Start: the verified set plus the shared core of section 3 (task zero of section 7 binds it first, so `new` is what a fighter adds beyond it). Each step takes the fighter whose specials need adds the fewest natives not yet bound (ties by name),")
    w("then counts them as bound. `new` = natives the fighter adds (g guessed, u unbound among them); `cum` = natives bound after it;")
    w("`unq` = natives only this fighter needs; `scr` = scripts in its specials chain; `wp` = weapon files; `ovr` = own status overrides below")
    w("0x152 (normals-side risk); flags: C plan-convoluted, D data-flagged (own natives or status counts), V verified movement today.")
    w("")
    w("| # | fighter | new | g/u | cum | need | unq | scr | wp | ovr | var | flags |")
    w("|---|---|---|---|---|---|---|---|---|---|---|---|")
    for n, new in order:
        r, _, cu = rank_row[n]
        g = sum(1 for k in new if cls(k) == "approx")
        varn = sum(v for k, v in res[n]["special"].items() if k[1] is None)
        w("| %d | %s | +%d | %d/%d | %d | %d | %d | %d | %d | %d | %d | %s |" % (
            r, n, len(new), g, len(new) - g, cu, len(sp[n]), len(uniq[n]), res[n]["nspecial"], res[n]["nweapons"],
            len(res[n]["status_over"]), varn, (flag(n) + ("V" if n in VERIFIED_FIGHTERS else "")) or "-"))
    w("")
    w("Reading it: most fighters add 2-15 natives each; the tail (murabito +%d, kirby +%d) is" % (
        len(rank_row["murabito"][1]), len(rank_row["kirby"][1])))
    w("fighter-specific machinery (murabito: %d weapon files; kirby: %d own status ids)." % (res["murabito"]["nweapons"], len(res["kirby"]["status_special"])))
    w("")
    w("## 6. Per fighter: the natives it adds in the order, and what is still unverified")
    w("")
    w("`+` lists are the natives the fighter adds when it comes up in section 5's order (the ones its agent binds and verifies);")
    w("`still` is how many unverified natives its specials need in all (the rest are bound by earlier fighters). The full per-native")
    w("fighter lists are in natives.toml (`fighter_list`).")
    w("")
    for n, new in order:
        items = sorted(new, key=lambda k: (k[0], -1 if k[1] is None else k[1]))
        w("- **%s** (%s): +%d, still %d unverified: %s" % (n, flag(n) or "-", len(new), len(unv(n)),
                                                      " ".join("%02X:%s%s" % (k[0], sel_str(k).replace("0x", ""), "*" if cls(k) == "approx" else "")
                                                               for k in items) or "none"))
    w("")
    w("`*` = guessed (bound from call sites), no mark = unbound.")
    w("")
    # --- waves ---
    heavy_order = [n for n, _ in order]
    for grp in SIBLINGS:   # siblings share most natives: keep them next to each other (at the first one's place)
        at = [n for n in grp if n in heavy_order]
        if len(at) > 1:
            for n in at[1:]:
                heavy_order.remove(n)
            i = heavy_order.index(at[0]) + 1
            heavy_order[i:i] = at[1:]
    conv = [n for n in heavy_order if n in CONVOLUTED_PLAN | CONVOLUTED_DATA]
    plain = [n for n in heavy_order if n not in CONVOLUTED_PLAN | CONVOLUTED_DATA and n != "fox"]
    quota = [1, 1, 2, 2, 2, 2, 2, 2, 3, 2]
    waves2, ci, pi = [], 0, 0
    for qv in quota:
        wv = []
        for _ in range(qv):
            if ci < len(conv):
                wv.append(conv[ci])
                ci += 1
        while len(wv) < 6 and pi < len(plain):
            wv.append(plain[pi])
            pi += 1
        waves2.append(wv)
    while pi < len(plain) or ci < len(conv):
        wv = []
        while len(wv) < 6 and (pi < len(plain) or ci < len(conv)):
            wv.append(plain[pi] if pi < len(plain) else conv[ci])
            if pi < len(plain):
                pi += 1
            else:
                ci += 1
        waves2.append(wv)
    w("## 7. Proposed waves")
    w("")
    w("Smash 4 wave numbering continues the plan's (wave 1 = S4-1..S4-6). One fighter per fresh agent, two agents per fighter (moves,")
    w("then effects), natives in each fighter's own `sm4sh_msc_sys_s4<name>.c` registered by table, verification by the native-call diff.")
    w("")
    w("### Wave 2 task zero: the shared core (one agent, before the fighter agents)")
    w("")
    w("Bind the %d unverified natives of section 3's core (called by 90%% or more of the fighters) in `sm4sh_msc_sys_core.c`, verifying them" % sum(1 for k in core if cls(k) != "verified"))
    w("on Fox's remaining specials (Up B, Side B; Illusion and Fire Fox chains) with the native-call diff: %d of the top 40 of section 4 are" % sum(1 for k in top[:40] if k in sp['fox']))
    w("Fox's own calls (`fx` column), so one fighter verifies the shared table. Every later fighter then starts with it behind them and adds")
    w("only its own (section 5's `new`). Fox is therefore not in the fighter waves below.")
    w("")
    w("### Phase 2 (specials), waves 2-6 and on")
    w("")
    w("Built from the greedy order: each wave takes the next fighters of the order, with the convoluted ones (C/D) spread 1, 1, 2, 2, 2")
    w("per wave so no wave has more than three fighters that need a pre-scan (research/fighters brief first; they are the plan's list plus")
    w("kirby, koopajr and szerosuit, whose own natives or status counts stand out). Siblings that share most natives stay in one wave when the order puts them")
    w("together where the cut allows (marth/lucina/roy, mario/mariod); the wave cut and the quota still split pit/pitb and link/toonlink by one wave, which costs nothing: the second only adds its own natives.")
    w("")
    w("| wave | fighters (convoluted marked *) | new natives (cum. over the verified set) |")
    w("|---|---|---|")
    cumw = set(have)
    for i, wv in enumerate(waves2):
        # natives new in this wave, in the wave's own order
        newn = set()
        for n in wv:
            newn |= sp[n] - cumw - newn
        cumw |= newn
        w("| %d | %s | +%d (%d) |" % (i + 2, ", ".join(n + ("*" if n in CONVOLUTED_PLAN | CONVOLUTED_DATA else "") for n in wv), len(newn),
                                      len(cumw)))
    w("")
    w("The order inside a wave is the greedy order, not the wave's schedule: all six run in parallel on the shared core. Waves 2-6 take")
    w("%d fighters, waves 7-%d the rest; Fox's Up and Side B are task zero; the Mii classes come later." % (
        sum(len(x) for x in waves2[:5]), len(waves2) + 1))
    w("")
    # --- Phase 1 normals
    over = {n: len(res[n]["status_over"]) for n in inscope}
    todo1 = [n for n in inscope if n not in VERIFIED_FIGHTERS and n not in ("ryu", "pikmin")]
    units, seen = [], set()
    for s in SIBLINGS:
        u = [n for n in s if n in todo1]
        if u:
            units.append(u)
            seen |= set(u)
    units += [[n] for n in todo1 if n not in seen]
    units.sort(key=lambda u: -sum(over[n] + 1 for n in u))
    nwaves = (len(todo1) + 5) // 6
    bins = [[] for _ in range(nwaves)]
    wt = [0] * nwaves
    for u in units:   # heavy first, into the lightest wave with room
        cand = [i for i in range(nwaves) if len(bins[i]) + len(u) <= 6]
        i = min(cand, key=lambda j: wt[j])
        bins[i] += u
        wt[i] += sum(over[n] + 1 for n in u)
    order1 = sorted(range(nwaves), key=lambda i: wt[i])
    w("### Phase 1 (normals, aerials, throws), waves 2-6 and on")
    w("")
    w("Normals run on the hand-ported common statuses, so the natives matter little; the risk is how many statuses a fighter overrides")
    w("with its own scripts (`ovr`: own status ids below 0x152: the table column of section 5; heavy = 14 or more). Mario, Fox and Bayonetta")
    w("(verified movement), Ryu and Pikmin (S4-6) are left out. Waves are balanced on summed overrides, siblings kept together, lightest")
    w("first so the recording and diff loop is calibrated on fighters the common C already carries; the tool is a Cemu batch per wave.")
    w("")
    w("| wave | fighters (overrides) | summed |")
    w("|---|---|---|")
    for j, i in enumerate(order1):
        w("| %d | %s | %d |" % (j + 2, ", ".join("%s (%d)" % (n, over[n]) for n in bins[i]), sum(over[n] for n in bins[i])))
    w("")
    w("Heavy overriders (14 or more): " + ", ".join("%s %d" % (n, over[n]) for n in sorted(inscope, key=lambda n: -over[n]) if over[n] >= 14) + ".")
    w("")
    w("## 8. Convoluted fighters: what the data says beside the plan's list")
    w("")
    w("| fighter | flag | unq | weapons | scr | spec. status ids | var sites | note |")
    w("|---|---|---|---|---|---|---|---|")
    broken = {"pikmin": "grab broken today (S4-6)", "ryu": "normals broken today (S4-6)", "bayonetta": "verified movement today"}
    soft = {"littlemac": "few natives for a plan-flagged fighter", "shulk": "few natives for a plan-flagged fighter"}

    def note(n):
        ws = ", ".join(sorted(res[n]["wfiles"]))
        return "; ".join(x for x in (broken.get(n, ""), soft.get(n, ""), ("weapon files: " + ws) if ws else "") if x)
    for n in sorted(inscope, key=lambda n: -len(uniq[n])):
        if n in CONVOLUTED_PLAN or n in CONVOLUTED_DATA or len(uniq[n]) >= 5:
            w("| %s | %s | %d | %d | %d | %d | %d | %s |" % (n, flag(n) or "watch", len(uniq[n]), res[n]["nweapons"], res[n]["nspecial"],
                                                          len(res[n]["status_special"]), sum(v for k, v in res[n]["special"].items() if k[1] is None),
                                                          note(n)))
    w("")
    w("`unq` is natives only this fighter")
    w("needs (bind them with it); `var sites` is how many of its calls have a computed selector, which the census cannot name.")
    w("")
    w("## 9. What is not known")
    w("")
    w("- Method names: the repo supports a module for %d sys ids (of 70) and a method meaning for %d (sys, selector) pairs; the rest are \"unknown\" in" % (
        len(MODULES), len(NAMES)))
    nomod = sorted({k[0] for k in allk if k[0] not in MODULES})
    w("  natives.toml. The sys ids with no module here (%s) are common in the cast; they" % ", ".join("0x%02X" % i for i in nomod))
    w("  are the first targets of a systrace read-out, not of guessing from Ultimate's lua_bind order (no table of Smash 4 selectors to")
    w("  Ultimate methods exists in the repo, and crossgame.md 16.1 maps statuses and parameters, not selectors).")
    w("- `var` selectors (%d pairs, %d call sites in the cast): need the dynamic trace." % (nvar, sum(sites[k] for k in allk if k[1] is None)))
    w("- Static closure over-approximates (a branch never taken still counts) and under-approximates scripts reached only through a")
    w("  computed offset or a status chosen at run time (change_status to a status the closure's roots do not name: they are roots, so")
    w("  every 0x152-and-up status is covered, but not a common script a special borrows through a table).")
    open(args.md, "w").write("\n".join(L) + "\n")
    print("wrote", args.toml, len(keys), "natives;", args.md, len(L), "lines")


if __name__ == "__main__":
    main()
