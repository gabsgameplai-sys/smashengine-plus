#!/usr/bin/env python3
"""smdev: one command per step of docs/PORTING.md (porting a special, porting a stage, fixing a bug).

A thin layer over the engine's own CLI tools (ssb64tool, meleetool, brawltool, sm4shtool, ultimatetool,
the tools, the sims, xgamesim, the app), the decomps (~/decomps/ssb64, ~/decomps/melee), the probes
(probes/*) and tools/tracediff.py. It adds no parser of its own where one exists.

    smdev env                                   what's built, which game data and decomps are reachable
    smdev moves    GAME FIGHTER                 a fighter's specials: states, scripts, articles, and our port's status
    smdev script   GAME FIGHTER MOVE            a move's script as text (decomp / PSA / ACMD / GML), --engine our side
    smdev ref      GAME SYMBOL                  a decomp function's source and every `// ref:` that cites it
    smdev extract  GAME PATH                    a file or archive member as raw bytes (+ --hex), --ls to list
    smdev params   GAME FIGHTER|common          a fighter's or the game's parameters as named fields
    smdev stage    GAME STAGE                   collision, blast zones, spawns, ledges, camera as text + a PNG plot
    smdev sim      GAME SCENARIO                one trace scenario through our sim and tracediff (DESIGN 2.1)
    smdev shot     GAME FIGHTER                 a headless app screenshot of a match (optionally doing a special)
    smdev trace    GAME SCENARIO                record the emulator's trace (headless probe), then sim + tracediff
    smdev claims   GAME [QUERY]                 search research/<game>/claims.toml and divergences.toml
    smdev verify   GAME FIGHTER                 a playtest against the original game (docs/PLAYTEST.md); facts in its folder
    smdev notes    [FOLDER|latest]              our app's recorded matches and their voice notes: list, --replay to a note, --export
    smdev desync   A B                          two peers' desync dumps (or report zips holding them): the first differing part
    smdev fuzz     GAME                         every fighter's moves against bad states, headless (docs/FUZZ.md)

GAME is ssb64, melee, brawl, sm4sh, ultimate. FIGHTER is a data/fighters.toml id (fox, marth,
captain_falcon, ...) or the game's own name. Every subcommand has --help. Output files go under
/tmp/smashengine/dev/ ($SMDEV_OUT), never into the repo. Game images come from the same places the
engine looks (flag, $SSB64_ROM / $MELEE_ISO / $BRAWL_ISO / $SM4SH_WUA / $ULT_ARC, default
under $SM_GAMEDATA_DIR); tools run from $SMDEV_BUILD, else build-fe or build next to
this checkout (or the main checkout's). SMDEV_ECHO=1 prints each engine command it runs.
"""
import argparse
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zlib

if sys.version_info < (3, 11):
    sys.exit("smdev: needs Python 3.11+ (tomllib)")
import tomllib  # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import smdev_lib as L  # noqa: E402
import smdev_notes  # noqa: E402
import smdev_verify  # noqa: E402

ROOT = L.ROOT
ULTX_DEFAULT = os.path.join(L.MAIN_CHECKOUT, "tools/import/ultimate/target/release/ultx")


# ------------------------------------------------------------------------------------------- fighters

def manifest():
    with open(os.path.join(ROOT, "data/fighters.toml"), "rb") as f:
        return tomllib.load(f)["fighter"]


def fighter_kind(game, name):
    """(game kind, manifest id or None, manifest entry for the game or {})."""
    m = manifest()
    if name in m and game in m[name]:
        return m[name][game]["kind"], name, m[name][game]
    for fid, e in m.items():
        g = e.get(game)
        if isinstance(g, dict) and g.get("kind") == name:
            return name, fid, g
    return name, None, {}


def status_line(game, fid, entry):
    if not entry:
        return f"(not in data/fighters.toml for {game})"
    bits = [f"status={entry.get('status', '(module decides)')}", f"specials={entry.get('specials', '(unset)')}"]
    return f"data/fighters.toml [{fid}] {game}: " + ", ".join(bits)


def game_env():
    e = {"SDL_AUDIO_DRIVER": "dummy"}
    if "ULTX" not in os.environ and os.path.exists(ULTX_DEFAULT):
        e["ULTX"] = ULTX_DEFAULT
    return e


def gtool(game, *args, check=True, image=None):
    """Run a game's inspection tool with its image (the forms each tool takes)."""
    env = game_env()
    if game == "ssb64":
        cmd = [L.tool("ssb64tool"), L.image("ssb64", image)] + list(args)
    elif game == "melee":
        cmd = [L.tool("meleetool"), L.image("melee", image)] + list(args)
    elif game == "brawl":
        cmd = [L.tool("brawltool"), L.image("brawl", image)] + list(args)
    elif game == "sm4sh":
        cmd = [L.tool("sm4shtool"), L.image("sm4sh", image)] + list(args)
    elif game == "ultimate":
        cmd = [L.tool("ultimatetool"), "--arc", L.image("ultimate", image)] + list(args)
    else:
        L.die(f"unknown game {game}")
    return L.run(cmd, env=env, check=check)


def rel(p):
    """A path (or a grep hit "path:line:text") relative to the repo when it's inside it, else with the home folder as ~
    (so a line pasted into a note names no user)."""
    if not p.startswith(ROOT + "/"):
        home = os.path.expanduser("~")
        return "~" + p[len(home):] if home != "~" and p.startswith(home + "/") else p
    return p[len(ROOT) + 1:]


# ------------------------------------------------------------------------------------------- env

def cmd_env(a):
    print(f"repo        {ROOT}")
    try:
        b = L.build_dir()
        print(f"build       {b}")
    except SystemExit:
        b = None
        print("build       (none: cmake -S . -B build-fe -DSM_FRONTEND=ON && cmake --build build-fe)")
    for t in ("ssb64sim", "meleesim", "brawlsim", "sm4shsim", "ultimatesim", "xgamesim", "smashengine", "m64probe"):
        ok = b and os.path.isfile(os.path.join(b, t))
        print(f"  {t:<12} {'yes' if ok else 'no'}")
    print("game data (flag > env > default; engine/frontend/gamedata.h):")
    for g in L.GAMES:
        env, dflt = L.IMAGES[g]
        p = os.environ.get(env) or dflt
        print(f"  {g:<9} {'ok ' if os.path.exists(p) else 'MISSING'} ${env} {p}")
    print("decomps (DESIGN 3, tier 1):")
    for g, d in L.DECOMPS.items():
        print(f"  {g:<9} {'ok ' if os.path.isdir(d) else 'MISSING'} {d}")
    ultx = os.environ.get("ULTX", ULTX_DEFAULT)
    print(f"ultx        {'ok ' if os.path.exists(ultx) else 'MISSING'} {ultx}")
    tr = os.environ.get("SM_TRACES", os.path.join(L.MAIN_CHECKOUT, "build-sim"))
    print(f"traces      {'ok ' if os.path.isdir(tr) else 'MISSING'} {tr} ($SM_TRACES; emulator traces are never committed)")
    print(f"cache root  {L.CACHE_ROOT}")
    emu = os.path.join(L.HOME, "emulator_codebases")
    for name, p in (("mupen64plus", "n64/install"), ("dolphin-nogui", "dolphin/build/Binaries/dolphin-emu-nogui"),
                    ("cemu", "cemu/bin/Cemu_release"), ("eden", "eden/build/bin/eden.app")):
        q = os.path.join(emu, p)
        print(f"  emulator {name:<14} {'ok ' if os.path.exists(q) else 'MISSING'} {q}")
    print(f"out         {L.OUT_DEFAULT}")
    return 0


# ------------------------------------------------------------------------------------------- SSB64 decomp

SSB64_CAP = {"mario": "Mario", "fox": "Fox", "donkey": "Donkey", "samus": "Samus", "luigi": "Luigi", "link": "Link",
             "yoshi": "Yoshi", "captain": "Captain", "kirby": "Kirby", "pikachu": "Pikachu", "purin": "Purin", "ness": "Ness"}


def ssb64_tables():
    return open(os.path.join(ROOT, "engine/games/ssb64/gen/ssb64_tables.h")).read()


def ssb64_specials(kind):
    cap = SSB64_CAP.get(kind) or L.die(f"ssb64: unknown fighter {kind} ({', '.join(SSB64_CAP)})")
    t = ssb64_tables()
    m = re.search(r"kSSB64Special%s\[\d+\] = \{(.*?)\n\};" % cap, t, re.S)
    rows = re.findall(r'\{ "(\w+)", (-?\d+), (-?\d+) \},\s*// (\d+)', m.group(1))
    mm = re.search(r"kSSB64Motions%s\[\d+\] = \{(.*?)\n\};" % cap, t, re.S)
    motions = re.findall(r"\{ (0x[0-9A-F]+), (-?\d+), (0x[0-9A-Fa-f]+)u \}", mm.group(1))
    offs = {}
    hdr = os.path.join(L.DECOMPS["ssb64"], "include/ft/motiondesc_offsets.h")
    if os.path.exists(hdr):
        for name, v in re.findall(r"#define (d%sMainMotion_\w+) (0x[0-9A-Fa-f]+)" % cap, open(hdr).read()):
            offs[int(v, 16)] = name
    out = []
    for name, motion, attack, status in rows:
        mo = int(motion)
        anim, script = (motions[mo][0], int(motions[mo][1])) if 0 <= mo < len(motions) else ("-", -1)
        out.append(dict(status=int(status), name=name, motion=mo, attack=int(attack), anim=anim, script_off=script,
                        script=offs.get(script, "-" if script < 0 else f"+0x{script:X}")))
    return cap, out


def ssb64_status_procs(kind):
    """{status: {field: proc}} from the decomp's ft<kind>status.h (Status N comments)."""
    p = os.path.join(L.DECOMPS["ssb64"], f"src/ft/ftchar/ft{kind}/ft{kind}status.h")
    if not os.path.exists(p):
        return {}, None
    procs, cur = {}, None
    for line in open(p):
        m = re.search(r"// Status (\d+) \(0x[0-9A-Fa-f]+\): (\w+)", line)
        if m:
            cur = int(m.group(1))
            procs[cur] = {}
            continue
        m = re.match(r"\s*(\w+),?\s*// Proc (\w+)", line)
        if m and cur is not None and m.group(1) != "NULL":
            procs[cur][m.group(2)] = m.group(1)
    return procs, p


def ssb64_engine_file(kind):
    p = os.path.join(ROOT, f"engine/games/ssb64/ssb64_ft_{kind}.c")
    return p if os.path.exists(p) else None


def ssb64_motion_script_text(cap, array):
    files = glob.glob(os.path.join(L.DECOMPS["ssb64"], f"src/relocData/*_{cap}MainMotion.c"))
    for f in files:
        text = open(f).read()
        m = re.search(r"ftMotionCommand %s\[\] = \{.*?\n\};" % re.escape(array), text, re.S)
        if m:
            line = text[:m.start()].count("\n") + 1
            return f, line, m.group(0)
    return None, 0, None


# ------------------------------------------------------------------------------------------- Melee decomp

MELEE_DIR = {"gkoopa": "ftGigaKoopa", "boy": "ftZakoBoy", "girl": "ftZakoGirl", "clink": "ftCLink",
             "gamewatch": "ftGameWatch", "drmario": "ftDrMario"}


def melee_fighter_file(kind):
    t = open(os.path.join(ROOT, "engine/games/melee/melee_fighters.h")).read()
    m = re.search(r'\{ "%s", "(\w+\.dat)", "(\w+)" \}' % re.escape(kind), t)
    if not m:
        L.die(f"melee: unknown fighter {kind} (engine/games/melee/melee_fighters.h)")
    return m.group(1), m.group(2)


def melee_decomp_dir(kind):
    base = os.path.join(L.DECOMPS["melee"], "src/melee/ft/kinds")
    want = MELEE_DIR.get(kind, "ft" + kind)
    for d in os.listdir(base) if os.path.isdir(base) else []:
        if d.lower() == want.lower():
            return os.path.join(base, d)
    return None


def melee_states(kind):
    """The fighter's own motion states from ft<X>_Init_MotionStateTable: [(msid, name, submotion, procs)]."""
    d = melee_decomp_dir(kind)
    if not d:
        return [], None
    for f in sorted(glob.glob(os.path.join(d, "*.c"))):
        text = open(f).read()
        m = re.search(r"MotionState (\w+)_Init_MotionStateTable\[[^\]]*\] = \{(.*?)\n\};", text, re.S)
        if not m:
            continue
        out = []
        for blk in re.findall(r"\{(.*?)\n    \}", m.group(2), re.S):
            c = re.search(r"// (\w+?)_MS_(\w+) = (\d+)", blk)
            fields = [x.strip() for x in re.sub(r"//.*", "", blk).split(",") if x.strip()]
            if not c or len(fields) < 8:
                continue
            out.append(dict(msid=int(c.group(3)), name=c.group(2), sm=fields[0], procs=fields[3:8]))
        return out, f
    return [], None


def melee_actions(kind):
    fn, root = melee_fighter_file(kind)
    rows = []
    for line in gtool("melee", "actions", fn, root).splitlines():
        m = re.match(r"\s*(\d+) off (0x[0-9a-f]+) size (0x[0-9a-f]+) script (\w+) flags (\w+) (\S+)", line)
        if m:
            nm = re.sub(r"^Ply\w+?_Share_ACTION_|_figatree$", "", m.group(6))
            rows.append(dict(idx=int(m.group(1)), name=nm, script=m.group(4), raw=m.group(6)))
    return fn, root, rows


# ------------------------------------------------------------------------------------------- moves

def cmd_moves(a):
    kind, fid, entry = fighter_kind(a.game, a.fighter)
    print(status_line(a.game, fid, entry))
    g = a.game
    if g == "ssb64":
        cap, rows = ssb64_specials(kind)
        procs, ph = ssb64_status_procs(kind)
        eng = ssb64_engine_file(kind)
        engtext = open(eng).read() if eng else ""
        print(f"ssb64 {kind}: own statuses (gen/ssb64_tables.h kSSB64Special{cap}; decomp {rel(ph) if ph else '-'})")
        print(f"  {'st':>4} {'name':<22} {'motion':>6} {'anim':>6} {'script (relocData *_' + cap + 'MainMotion.c)':<38} port")
        for r in rows:
            if not a.all and "Special" not in r["name"]:
                continue
            ported = "hand (" + os.path.basename(eng) + ")" if eng and re.search(r"\b%s\b" % r["name"], engtext) else "template (ssb64_ft_tmpl.c)"
            print(f"  {r['status']:>4} {r['name']:<22} {r['motion']:>6} {r['anim']:>6} {r['script']:<38} {ported}")
            if a.procs and r["status"] in procs:
                for k, v in procs[r["status"]].items():
                    print(f"         {k:<10} {v}")
        wp = os.path.join(L.DECOMPS["ssb64"], f"src/wp/wp{kind}")
        if os.path.isdir(wp):
            print(f"articles (weapons): {rel(wp)}/: " + ", ".join(sorted(os.listdir(wp))))
        print(f"engine: {rel(eng) if eng else '(no hand port: engine/games/ssb64/ssb64_ft_tmpl.c rows)'}; weapons engine/games/ssb64/ssb64_weapon.c")
        print(f"next: smdev script ssb64 {a.fighter} <name>   smdev ref ssb64 <proc>   (--procs lists each status's procs)")
    elif g == "melee":
        states, f = melee_states(kind)
        fn, root, acts = melee_actions(kind)
        byname = {r["name"]: r for r in acts}
        eng = os.path.join(ROOT, f"engine/games/melee/melee_ft_{kind}.c")
        eng = eng if os.path.exists(eng) else None
        print(f"melee {kind}: {fn} root {root}; states from {rel(f) if f else '(decomp dir not found)'}")
        pre = re.match(r"(ft\w\w_)", states[0]["procs"][0]).group(1) if states and re.match(r"ft\w\w_", states[0]["procs"][0]) else ""
        print(f"  {'msid':>4} {'state':<22} {'action':>6} {'script':<10} anim / IASA / phys / coll  (procs {pre}*)")
        for s in states:
            if not a.all and "Special" not in s["name"]:
                continue
            sm = re.sub(r"^\w+?_SM_", "", s["sm"])
            act = byname.get(sm)
            print(f"  {s['msid']:>4} {s['name']:<22} {act['idx'] if act else '-':>6} {act['script'] if act else '-':<10} "
                  + " / ".join(re.sub(r'^ft\w\w_', '', p) for p in s["procs"][:4]))
        if a.all and not states:
            for r in acts:
                print(f"  action {r['idx']:>4} {r['name']}")
        d = melee_decomp_dir(kind)
        if d:
            print(f"decomp: {rel(d)}/ ({', '.join(sorted(x for x in os.listdir(d) if x.endswith('.c')))})")
        print(f"articles: meleetool ISO items {fn} {root} N  (ftData x48_items); decomp src/melee/it/kinds/")
        print(f"engine: {rel(eng) if eng else 'engine/games/melee/melee_ft_tmpl_rows.c (template)'}; dispatch melee_specials.c melee_specials_for")
    elif g == "brawl":
        out = gtool("brawl", "subactions", kind)
        print(f"brawl {kind}: subactions with animations (brawltool subactions {kind}); actions 0x112+ are the fighter's own")
        for line in out.splitlines():
            m = re.match(r"\s*(\d+) (0x[0-9A-F]+) (\S+)\s+.*frames\s+(\d+)", line)
            if m and (a.all or m.group(3).startswith("Special")):
                print(f"  sub {m.group(2)} {m.group(3):<28} frames {m.group(4)}")
        info = gtool("brawl", "fighter", kind)
        m = re.search(r"entry_actions\s+\w+ size (\d+)", info)
        n = int(m.group(1)) // 4 if m else 0
        if n:
            print(f"  own actions: 0x112..0x{0x112 + n - 1:X} ({n}); entry script: smdev script brawl {a.fighter} --action 0x112")
        fk = re.search(r"ftKind (0x[0-9A-Fa-f]+)", info)
        fk = int(fk.group(1), 16) if fk else -1
        art = open(os.path.join(ROOT, "engine/games/brawl/brawl_article.c")).read()
        tbl = re.search(r"kArtFighters\[\] = \{(.*?)\n\};", art, re.S)
        has = tbl and re.search(r"\{ 0x%02X," % fk, tbl.group(1))
        tm = open(os.path.join(ROOT, "engine/games/brawl/brawl_special.c")).read()
        rows = re.findall(r"\{ 0x%02X, (0x[0-9A-Fa-f]+), (T_\w+)" % fk, tm)
        print(f"engine (ftKind 0x{fk:02X}): brawl_article.c kArtFighters " + ("has its articles and specials (hand port)" if has else "doesn't list it")
              + "; brawl_special.c kTmpl rows: " + (", ".join(f"{a_} {b_}" for a_, b_ in rows) or "none"))
    elif g == "sm4sh":
        out = gtool("sm4sh", "motions", kind)
        print(f"sm4sh {kind}: motions (sm4shtool motions {kind}); flags g/e/s/x = game/effect/sound/expression scripts")
        for line in out.splitlines():
            m = re.match(r"\s*(\d+) (0x[0-9A-F]+) ([0-9A-F]{8}) (\S+)\s+(\S+)\s+frames\s+(\d+).*?(\S{4})$", line)
            if m and (a.all or m.group(4).startswith("Special")):
                print(f"  {m.group(2)} {m.group(4):<26} frames {m.group(6):>4} scripts {m.group(7)}")
        mt = open(os.path.join(ROOT, "engine/games/sm4sh/sm4sh_match.c")).read()
        traced = re.search(r'kMscFighters\[\][^;]*"%s"' % kind, mt, re.S)
        print(f"MSC statuses: smdev script sm4sh {a.fighter} --msc-status  (status tables of fighter/{kind}/script/msc/{kind}.mscsb)")
        print("engine: " + ("sm4sh_match.c kMscFighters (traced MSC)" if traced else "approximate MSC (every special since PB-S4-SPECIALS2) / kSimpleWeapons, kMscArticles"))
    elif g == "ultimate":
        out = gtool("ultimate", "motions", kind)
        print(f"ultimate {kind}: motions (ultimatetool motions {kind}): motion, game script, animation")
        for line in out.splitlines():
            m = re.match(r"\s*(\d+)\s+(\S+)\s+\S+\s+\S+\s+(\S+)\s+(\S+)", line)
            if m and (a.all or m.group(2).startswith("special")):
                print(f"  {m.group(1):>4} {m.group(2):<30} {m.group(3):<28} {m.group(4)}")
        eng = os.path.join(ROOT, f"engine/games/ultimate/ult_ft_{kind}.c")
        print("engine: " + (rel(eng) if os.path.exists(eng) else "ult_ft_tmpl.c (template)") + "; weapons ult_article.c")
        print(f"status code: lua2cpp_{kind}.nro (probes/switch/status_funcs.py, lua_status.py; ~/emulator_codebases/dumps/ultimate_13.0.2/nro)")
    return 0


# ------------------------------------------------------------------------------------------- script

def engine_side(game, kind, words, limit=40):
    """Our port's lines that name the move or cite its decomp functions."""
    gdir = os.path.join(ROOT, "engine/games", game)
    pat = "|".join(re.escape(w) for w in words if w and len(w) > 3)
    if not pat:
        return
    lines = L.grep(r"(%s)" % pat, [gdir], include=["*.c", "*.h"], maxn=400)
    lines = [l for l in lines if "/gen/" not in l]
    # the fighter's own files first (melee_ft_fox.c, ult_ft_fox.c, ssb64_ft_fox.c, ...)
    lines.sort(key=lambda l: 0 if re.search(r"_ft_%s\.|%s" % (re.escape(kind), re.escape(kind)), os.path.basename(l.split(":", 1)[0])) else 1)
    print(f"--- our side ({len(lines)} lines in engine/games/{game} naming {', '.join(words[:6])}{'...' if len(words) > 6 else ''}):")
    for l in lines[:limit]:
        print("  " + rel(l))
    if len(lines) > limit:
        print(f"  ... {len(lines) - limit} more (smdev ref {game} SYMBOL for one)")


def cmd_script(a):
    kind, fid, entry = fighter_kind(a.game, a.fighter)
    g, mv = a.game, a.move
    words = [mv]
    if g == "ssb64":
        cap, rows = ssb64_specials(kind)
        procs, _ = ssb64_status_procs(kind)
        r = next((r for r in rows if r["name"].lower() == (mv or "").lower()), None)
        array = r["script"] if r else (mv if mv.startswith("d") else f"d{cap}MainMotion_{mv}")
        if r:
            print(f"status {r['status']} {r['name']}: motion {r['motion']}, anim file {r['anim']}, script {array}")
            for k, v in procs.get(r["status"], {}).items():
                print(f"  proc {k:<10} {v}")
                words.append(v)
        f, line, text = ssb64_motion_script_text(cap, array)
        if text:
            print(f"--- {rel(f)}:{line} (decomp; the engine reads the same words from the ROM: ssb64_script.c)")
            print(text)
        else:
            print(f"(no motion script {array}; names: smdev moves ssb64 {a.fighter} --all)")
    elif g == "melee":
        fn, root, acts = melee_actions(kind)
        if re.fullmatch(r"\d+", mv):
            act = next((r for r in acts if r["idx"] == int(mv)), None)
        else:
            act = next((r for r in acts if r["name"].lower() == mv.lower()), None)
        if not act:
            L.die(f"melee: no action {mv} for {kind} (smdev moves melee {a.fighter} --all)")
        states, _ = melee_states(kind)
        for s in states:
            if re.sub(r"^\w+?_SM_", "", s["sm"]) == act["name"]:
                print(f"state {s['msid']} {s['name']}: " + ", ".join(s["procs"][:4]))
                words += [p for p in s["procs"][:4] if p.startswith("ft")]
        args = ["script", fn, root, str(act["idx"])] + ([str(a.frames)] if a.frames else [])
        print(gtool("melee", *args), end="")
    elif g == "brawl":
        if a.action:
            print(gtool("brawl", "action", kind, a.action) + gtool("brawl", "action", kind, a.action, "exit", check=False), end="")
        else:
            sub = mv
            if not re.fullmatch(r"(0x)?[0-9A-Fa-f]+", sub or ""):
                for line in gtool("brawl", "subactions", kind).splitlines():
                    m = re.match(r"\s*\d+ (0x[0-9A-F]+) (\S+)", line)
                    if m and m.group(2).lower() == sub.lower():
                        sub = m.group(1)
                        break
                else:
                    L.die(f"brawl: no subaction {mv} for {kind} (smdev moves brawl {a.fighter} --all)")
            for th in ([a.thread] if a.thread else ["main", "gfx", "sfx", "other"]):
                print(gtool("brawl", "script", kind, sub, th, check=False), end="")
    elif g == "sm4sh":
        if a.msc_status or a.msc is not None:
            mscsb = os.path.join(L.outdir("extract", "sm4sh"), f"{kind}.mscsb")
            if not os.path.exists(mscsb):
                gtool("sm4sh", "extract", f"fighter/{kind}/script/msc/{kind}.mscsb", mscsb)
            cmd = [sys.executable, os.path.join(ROOT, "tools/sm4sh_msc_dec.py"), mscsb]
            cmd += ["--status"] if a.msc_status else [str(a.msc)]
            out = L.run(cmd)
            if a.msc_status:   # the fighter's own statuses (0x152 SpecialN on); the common ones are hand-ported C
                out = "".join(l for l in out.splitlines(True)
                              if not (m := re.match(r"status (0x[0-9a-fA-F]+)", l)) or int(m.group(1), 16) >= 0x152)
                print("fighter statuses (0x152 = SpecialN on; lines 0 pre, 1 main, 2 end, 3 init, 4 exec); decompile: --msc N")
            print(out, end="")
        else:
            print(gtool("sm4sh", "script", kind, mv, a.cat or "game"), end="")
    elif g == "ultimate":
        acmd = os.path.join(os.environ.get("ULT_ACMD_DIR", os.path.join(L.CACHE_ROOT, "ultimate/acmd")), f"{kind}.acmd")
        if not os.path.exists(acmd):
            L.die(f"ultimate: no {acmd} (ultx acmd DATA_ARC LABELS_DIR OUTDIR --only {kind}, or the app's library import)")
        name = mv
        if not name.startswith(("game_", "effect_", "sound_", "expression_", "0x")):
            for line in gtool("ultimate", "motions", kind).splitlines():
                m = re.match(r"\s*\d+\s+(\S+)\s+\S+\s+\S+\s+(\S+)", line)
                if m and m.group(1) == mv:
                    name = m.group(2) if not a.cat else a.cat + "_" + m.group(2).split("_", 1)[1]
                    break
            else:
                name = (a.cat or "game") + "_" + mv.replace("_", "")
        h = name if name.startswith("0x") else "0x%010x" % ((len(name) << 32) | zlib.crc32(name.encode()))
        print(f"{name} = hash40 {h} in {acmd}")
        agent = a.agent or kind
        if a.raw:
            text = open(acmd, errors="replace").read()
            m = re.search(r"^script \w+ %s .*?^end$" % h, text, re.S | re.M)
            print(m.group(0) if m else "(not in the extracted module)")
        else:
            out = L.run([L.tool("ultimatetool"), "acmdx", acmd, agent, h], env=game_env())
            print("\n".join(l for l in out.splitlines() if not l.startswith(acmd)) or "(no such script for agent " + agent + ")")
    if a.engine:
        engine_side(g, kind, words)
    return 0


# ------------------------------------------------------------------------------------------- ref

def c_function(path, name):
    """The definition of function `name` in a C file: (line, text) or None."""
    text = open(path, errors="replace").read()
    for m in re.finditer(r"^[^\n;{}#/]*\b%s\s*\([^;{]*\)\s*\{" % re.escape(name), text, re.M):
        i, depth = m.end() - 1, 0
        while i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
                if depth == 0:
                    return text[:m.start()].count("\n") + 1, text[m.start():i + 1]
            i += 1
    return None


def cmd_ref(a):
    sym = a.symbol
    if a.game in L.DECOMPS:
        d = L.DECOMPS[a.game]
        hits = L.grep(r"\b%s\s*\(" % re.escape(sym), [os.path.join(d, "src")], flags="-rln", include=["*.c"], maxn=50)
        shown = 0
        for f in hits:
            r = c_function(f, sym)
            if r:
                line, body = r
                print(f"--- {f}:{line} (decomp, tier 1)")
                body_lines = body.splitlines()
                print("\n".join(body_lines[:a.max_lines]))
                if len(body_lines) > a.max_lines:
                    print(f"... ({len(body_lines) - a.max_lines} more lines)")
                shown += 1
                break
        if not shown:
            decl = L.grep(r"\b%s\b" % re.escape(sym), [os.path.join(d, "src"), os.path.join(d, "include")], maxn=10)
            print(f"(no definition of {sym} found; mentions:)" if decl else f"(nothing named {sym} in {d})")
            for l in decl:
                print("  " + l)
    else:
        print(f"{a.game} has no decomp (DESIGN 3). Citations name the game's own code instead:")
        print({"brawl": "  main.dol / module addresses from BrawlFuncMap.map; read with tools/brawl_disasm.py on a RAM dump",
               "sm4sh": "  MSC script numbers (tools/sm4sh_msc.py, sm4sh_msc_dec.py on the fighter's .mscsb)",
               "ultimate": "  lua2cpp_<fighter>.nro offsets (probes/switch/status_funcs.py, lua_status.py, nro_dis.py)"}.get(a.game, ""))
        fmap = os.environ.get("BRAWL_MAP", os.path.join(L.HOME, "decomps/brawl_refs/BrawlFuncMap.map"))
        if a.game == "brawl" and os.path.exists(fmap):
            hits = L.grep(re.escape(sym), [fmap], flags="-n", maxn=12)
            print(f"--- {fmap} ({len(hits)} shown; disassemble one: tools/brawl_disasm.py DUMP 'NAME' ADDR:LEN):")
            for l in hits:
                print("  " + l[:200])
    cites = L.grep(r"ref:.*\b%s\b" % re.escape(sym), [os.path.join(ROOT, "engine")], include=["*.c", "*.h"], maxn=60)
    print(f"--- our citations ({len(cites)}) of {sym}:")
    for l in cites:
        print("  " + rel(l))
    claims = L.grep(re.escape(sym), [os.path.join(ROOT, "research", a.game)], include=["*.toml"], maxn=20)
    if claims:
        print(f"--- research/{a.game} mentions:")
        for l in claims:
            print("  " + rel(l)[:220])
    return 0


# ------------------------------------------------------------------------------------------- extract

def gc_fst(iso):
    """A GameCube disc's file table: {path: (offset, size)}."""
    with open(iso, "rb") as f:
        f.seek(0x424)
        fst_off, fst_size = struct.unpack(">II", f.read(8))
        f.seek(fst_off)
        fst = f.read(fst_size)
    n = struct.unpack(">I", fst[8:12])[0]
    strs = fst[n * 12:]
    files, stack = {}, [("", n)]
    i = 1
    while i < n:
        flags_name, a, b = struct.unpack(">III", fst[i * 12:i * 12 + 12])
        is_dir, noff = flags_name >> 24, flags_name & 0xFFFFFF
        name = strs[noff:strs.index(b"\0", noff)].decode("latin-1")
        while stack and i >= stack[-1][1]:
            stack.pop()
        prefix = stack[-1][0] if stack else ""
        if is_dir:
            stack.append((prefix + name + "/", b))
        else:
            files[prefix + name] = (a, b)
        i += 1
    return files


def cmd_extract(a):
    g = a.game
    if a.ls is not None:
        flt = a.ls
        if g == "melee":
            for p, (o, n) in sorted(gc_fst(L.image("melee")).items()):
                if flt.lower() in p.lower():
                    print(f"{n:>10}  {p}")
        elif g in ("brawl", "sm4sh"):
            print(gtool(g, "ls", flt) if flt else gtool(g, "ls"), end="")
        elif g == "ultimate":
            ultx = os.environ.get("ULTX", ULTX_DEFAULT)
            labels = os.path.join(os.environ.get("ULT_LABELS_DIR", os.path.join(L.CACHE_ROOT, "ultimate/labels")), "Hashes")
            d = (flt or "fighter").rstrip("/")
            if os.path.exists(labels):   # names from the community hash list (tier 4: names only)
                print("".join(f"{d}/{l}" for l in L.run([ultx, "names", L.image("ultimate"), d, labels]).splitlines(True)), end="")
            else:
                print(L.run([ultx, "ls", L.image("ultimate"), d]), end="")
        elif g == "ssb64":
            print("ssb64 files are numbered (decomp include/reloc_data.h / src/relocData/NNN_*.c); give the id in hex")
            for f in sorted(glob.glob(os.path.join(L.DECOMPS["ssb64"], "src/relocData/*.c"))):
                b = os.path.basename(f)
                if not flt or flt.lower() in b.lower():
                    num = int(b.split("_")[0])
                    print(f"  0x{num:03X}  {b}")
        return 0
    path = a.path or L.die("give PATH (or --ls FILTER)")
    if a.arc:
        if g != "brawl":
            L.die("--arc is for brawl's .pac/.pcs archives")
        print(gtool("brawl", "arc", path), end="")
        return 0
    out = a.out or os.path.join(L.outdir("extract", g), re.sub(r"[/:]", "_", path.strip("/")))
    if g == "ssb64":
        words = gtool("ssb64", "dump", path).split()
        data = b"".join(struct.pack(">I", int(w, 16)) for w in words if re.fullmatch(r"[0-9a-f]{8}", w))
        open(out, "wb").write(data)
    elif g == "melee":
        fst = gc_fst(L.image("melee"))
        key = next((k for k in fst if k.lower() == path.lower().lstrip("/")), None) or L.die(f"melee: no {path} (--ls)")
        o, n = fst[key]
        with open(L.image("melee"), "rb") as f:
            f.seek(o)
            open(out, "wb").write(f.read(n))
    elif g == "brawl":
        if a.member:   # an ARC child path (brawltool extract PATH OUT I/J; smdev extract brawl PATH --arc lists them)
            out = a.out or out + "." + a.member.replace("/", "_")
        gtool("brawl", "extract", path, out, *([a.member] if a.member else []))
    elif g == "sm4sh":
        gtool(g, "extract", path, out)
    elif g == "ultimate":
        gtool("ultimate", "extract", path, out)
    size = os.path.getsize(out)
    L.note(f"{path}: {size} bytes -> {out}")
    if a.hex is not None:
        data = open(out, "rb").read()
        start = int(a.offset, 0) if a.offset else 0
        print(L.hexdump(data[start:], base=start, limit=a.hex or 256), end="")
    return 0


# ------------------------------------------------------------------------------------------- params

def ssb64_struct(name, header="engine/games/ssb64/gen/ssb64_data.h"):
    """[(field, type, offset, is_array)] from the generated accessors (gen/ssb64_data.h, gen/melee_data.h)."""
    t = open(os.path.join(ROOT, header)).read()
    out = []
    for m in re.finditer(r"static inline \w+ %s_(\w+)\(const uint8_t \*p(, int i)?\) \{ return be_(\w+)\(p \+ (0x[0-9A-Fa-f]+)( \+ (\d+) \* i)?\);" % name, t):
        out.append((m.group(1), m.group(3), int(m.group(4), 16), bool(m.group(2))))
    size = re.search(r"#define %s_SIZE (0x[0-9A-Fa-f]+)" % name, t)
    return out, int(size.group(1), 16) if size else 0


def decode_be(data, off, typ):
    fmt = {"f32": ">f", "s32": ">i", "u32": ">I", "s16": ">h", "u16": ">H", "u8": ">B"}[typ]
    n = struct.calcsize(fmt)
    return struct.unpack(fmt, data[off:off + n])[0] if off + n <= len(data) else None


def melee_file(name):
    fst = gc_fst(L.image("melee"))
    key = next((k for k in fst if k.lower() == name.lower().lstrip("/")), None) or L.die(f"melee: no {name} on the disc")
    o, n = fst[key]
    with open(L.image("melee"), "rb") as f:
        f.seek(o)
        return f.read(n)


def hsd_dat(b):
    """An HSD archive's data block and its roots {name: data offset} (pointers stay data-relative)."""
    size, dsize, nreloc, nroot, nref = struct.unpack(">IIIII", b[:20])
    data = b[0x20:0x20 + dsize]
    rt = 0x20 + dsize + nreloc * 4
    strs = rt + (nroot + nref) * 8
    roots = {}
    for i in range(nroot):
        off, so = struct.unpack(">II", b[rt + i * 8:rt + i * 8 + 8])
        nm = b[strs + so:b.index(b"\0", strs + so)].decode("latin-1")
        roots[nm] = off
    return data, roots


def dump_struct(data, off, name, header):
    fields, size = ssb64_struct(name, header)
    print(f"{name} @0x{off:X} ({header} accessors, {len(fields)} fields, size 0x{size:X})")
    for fname, typ, fo, arr in fields:
        v = decode_be(data, off + fo, typ)
        sv = f"{v:.9g}" if typ == "f32" and v is not None else str(v)
        print(f"  +0x{fo:03X} {typ:<4} {fname:<40} {sv}{'  [array]' if arr else ''}")


def cmd_params(a):
    kind = a.fighter
    if kind != "common":
        kind, fid, entry = fighter_kind(a.game, a.fighter)
    g = a.game
    if g == "ssb64":
        if kind == "common":
            L.die("ssb64: the common attributes live in code (decomp src/ft/ftparam.c, ftcommon*); see smdev ref ssb64 ftParamGetCommonKnockback")
        t = ssb64_tables()
        m = re.search(r'\{ "%s", (0x[0-9A-F]+), (0x[0-9A-F]+), (0x[0-9A-F]+),' % kind, t) or L.die(f"ssb64: unknown {kind}")
        file_id, off = a.file or m.group(1), int(a.offset or m.group(3), 16 if not (a.offset or "").startswith("0x") else 0)
        struct_name = a.struct or "FTAttributes"
        words = gtool("ssb64", "dump", file_id).split()
        data = b"".join(struct.pack(">I", int(w, 16)) for w in words if re.fullmatch(r"[0-9a-f]{8}", w))
        fields, size = ssb64_struct(struct_name)
        print(f"ssb64 {kind}: {struct_name} at file {file_id} + 0x{off:X} (gen/ssb64_data.h accessors, {len(fields)} fields, size 0x{size:X})")
        for name, typ, fo, arr in fields:
            v = decode_be(data, off + fo, typ)
            print(f"  +0x{fo:03X} {typ:<4} {name:<34} {v:.9g}" if typ == "f32" and v is not None else f"  +0x{fo:03X} {typ:<4} {name:<34} {v}{'  [array]' if arr else ''}")
    elif g == "melee":
        if kind == "common":
            print(gtool("melee", "common"), end="")
        else:
            fn, root = melee_fighter_file(kind)
            data, roots = hsd_dat(melee_file(fn))
            if root not in roots:
                L.die(f"melee: no root {root} in {fn}")
            ft = roots[root]
            attr, sattr = struct.unpack(">II", data[ft:ft + 8])
            hdr = "engine/games/melee/gen/melee_data.h"
            print(f"melee {kind}: {fn} root {root} @0x{ft:X}; ftData x0 (ftCo_DatAttrs) @0x{attr:X}, "
                  f"x4 (special attributes) @0x{sattr:X}")
            dump_struct(data, attr, "ftCo_DatAttrs", hdr)
            gen = open(os.path.join(ROOT, hdr)).read()
            d = melee_decomp_dir(kind)
            dn = os.path.basename(d).lower() if d else ""
            cands = sorted(set(re.findall(r"^// (\w+_DatAttrs) \(sizeof", gen, re.M)) - {"ftCo_DatAttrs"})
            mine = [c for c in cands if c[:-9].lower() in (f"ft{kind}", dn)]
            if mine:
                dump_struct(data, sattr, mine[0], hdr)
            else:
                print(f"special attributes: no generated accessors for {kind} (add its DatAttrs type to tools/melee_gen.py; "
                      f"layout: {rel(os.path.join(d, 'types.h')) if d else 'decomp types.h'}); raw:")
                print(L.hexdump(data[sattr:sattr + 0x80], base=sattr), end="")
    elif g == "brawl":
        print(gtool("brawl", "common" if kind == "common" else "fighter", *([] if kind == "common" else [kind])), end="")
    elif g == "sm4sh":
        print(gtool("sm4sh", "params", kind), end="")
        if a.vl and kind != "common":
            print(gtool("sm4sh", "vl", kind), end="")
    elif g == "ultimate":
        print(gtool("ultimate", "params", kind), end="")
        if a.vl and kind != "common":
            print(gtool("ultimate", "vl", kind), end="")
    return 0


# ------------------------------------------------------------------------------------------- stage

XG_STAGES = {
    "ssb64": ["castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie"],
    "melee": ["last", "battle", "story", "oldpupupu", "izumi", "pstadium", "kongo", "pura", "corneria", "garden"],
    "brawl": ["FINAL", "BATTLEFIELD", "VILLAGE_00_en", "CRAYON", "STARFOX_GDIFF", "STADIUM_en", "DXPSTADIUM_en", "MADEIN_en",
              "NORFAIR", "PLANKTON", "GREENHILL"],
    "sm4sh": ["End_f", "BattleField_f", "end/Gw3", "end/PunchOut", "end/Miiverse"],
    "ultimate": ["fd", "battlefield"],
}
XG_FIGHTER = {"ssb64": "fox", "melee": "fox", "brawl": "fox", "sm4sh": "fox", "ultimate": "fox"}
STAGE_ALIAS = {"battlefield": {"melee": "battle", "brawl": "BATTLEFIELD", "sm4sh": "BattleField_f", "ultimate": "battlefield"},
               "final_destination": {"melee": "last", "brawl": "FINAL", "sm4sh": "End_f", "ultimate": "fd"},
               "fd": {"melee": "last", "brawl": "FINAL", "sm4sh": "End_f", "ultimate": "fd"}}


STAGE_GAME = [""]


def parse_stage_text(text):
    """Lines, points and rectangles from xgamesim --dump-stage or the per-game tools' stage output."""
    st = {"lines": [], "points": [], "blast": None, "camera": None}
    pend = None
    for line in text.splitlines():
        m = re.match(r"\s*(\d+) (floor|ceil|rwall|lwall)\s+(?:obj\s+-?\d+\s+)?\(\s*(-?[\d.]+),\s*(-?[\d.]+)\) -+>? \(\s*(-?[\d.]+),\s*(-?[\d.]+)\)(.*)", line)
        if m:
            fl = re.search(r"flags ([0-9a-f]+)", m.group(7))
            pend = dict(id=int(m.group(1)), kind=m.group(2), pts=[(float(m.group(3)), float(m.group(4))), (float(m.group(5)), float(m.group(6)))],
                        flags=int(fl.group(1), 16) if fl else 0, vflags=[])
            st["lines"].append(pend)
            continue
        m = re.match(r"\s*line\s+(\d+) (floor|ceil|rwall|lwall)\s+obj\s+-?\d+\s+\(\s*(-?[\d.]+)\s+(-?[\d.]+)\) -> \(\s*(-?[\d.]+)\s+(-?[\d.]+)\)", line)
        if m:   # brawltool ("surf" = the SM_SURF_* bits)
            sf = re.search(r"surf ([0-9a-f]+)", line)
            pend = dict(id=int(m.group(1)), kind=m.group(2), pts=[(float(m.group(3)), float(m.group(4))), (float(m.group(5)), float(m.group(6)))],
                        flags=int(sf.group(1), 16) if sf else 0, vflags=[])
            st["lines"].append(pend)
            continue
        m = re.match(r"\s*obj -?\d+ verts (.*)", line)
        if m and pend:
            vs = re.findall(r"\((-?[\d.]+), (-?[\d.]+) f([0-9a-f]+) m\d+(?: g([0-9a-f]+))?\)", m.group(1))
            pend["pts"] = [(float(x), float(y)) for x, y, _, _ in vs]
            # SM_SURF_* (1 pass, 2/4 ledge); SSB64 keeps its cliff and pass bits in the game flags (0x8000, 0x4000)
            pend["vflags"] = [int(f, 16) | (6 if gf and int(gf, 16) & 0x8000 and STAGE_GAME[0] == "ssb64" else 0)
                              | (1 if gf and int(gf, 16) & 0x4000 and STAGE_GAME[0] == "ssb64" else 0) for _, _, f, gf in vs]
            continue
        m = re.match(r"\s*point\s+(spawn|respawn|item|other|\w+N)\s+(?:kind \d+ index\s+)?(-?\d+)?\s*\(\s*(-?[\d.]+),?\s+(-?[\d.]+)", line)
        if m:
            kind = m.group(1)
            if kind.endswith("N"):   # brawltool: named position bones
                kind = "spawn" if kind.startswith("Player") else "respawn" if kind.startswith("Rebirth") else "other"
            st["points"].append((kind, m.group(2), float(m.group(3)), float(m.group(4))))
            continue
        for key in ("blast", "camera"):
            m = re.search(key + r"\s+[lL]\s*(-?[\d.]+)\s+[rR]\s*(-?[\d.]+)\s+[tT]\s*(-?[\d.]+)\s+[bB]\s*(-?[\d.]+)", line)
            if m and st[key] is None:
                st[key] = tuple(float(x) for x in m.groups())
        m = re.match(r"game \d+: \d+ lines, blast l(-?[\d.]+) r(-?[\d.]+) t(-?[\d.]+) b(-?[\d.]+)", line)
        if m:
            st["blast"] = tuple(float(x) for x in m.groups())
    return st


def plot_stage(st, path, title):
    c = L.Canvas(1400, 900)
    xs = [p[0] for l in st["lines"] for p in l["pts"]] + [p[2] for p in st["points"]]
    ys = [p[1] for l in st["lines"] for p in l["pts"]] + [p[3] for p in st["points"]]
    for r in (st["blast"], st["camera"]):
        if r:
            xs += [r[0], r[1]]
            ys += [r[2], r[3]]
    if not xs:
        L.die("nothing to plot")
    c.fit(min(xs), max(xs), min(ys), max(ys), margin=50)
    if st["blast"]:
        l, r, t, b = st["blast"]
        c.rect(l, b, r, t, (220, 40, 40))
        c.text(l, t, "BLAST", (220, 40, 40))
    if st["camera"]:
        l, r, t, b = st["camera"]
        c.rect(l, b, r, t, (150, 150, 150))
        c.text(l, t, "CAMERA", (130, 130, 130))
    col = {"floor": (20, 140, 40), "ceil": (200, 120, 0), "rwall": (40, 80, 220), "lwall": (140, 40, 200)}
    for ln in st["lines"]:
        pts = ln["pts"]
        thin = ln["flags"] & 1 or (ln["vflags"] and ln["vflags"][0] & 1)
        for i in range(len(pts) - 1):
            c.line(pts[i], pts[i + 1], col[ln["kind"]], 1 if thin else 3, dash=bool(thin))
        vf = ln["vflags"] or [ln["flags"]] * len(pts)
        if ln["kind"] == "floor" and any(f & 6 for f in vf):   # ledges: SM_SURF_LEDGE_L/R on the floor's ends
            if any(f & 2 for f in vf):
                c.cross(*pts[0], (255, 0, 160), 8)
            if any(f & 4 for f in vf):
                c.cross(*pts[-1], (255, 0, 160), 8)
    for kind, idx, x, y in st["points"]:
        colr = {"spawn": (0, 120, 255), "respawn": (0, 190, 190)}.get(kind)
        if colr:
            c.cross(x, y, colr, 5)
            c.text(x + 0, y, ("S" if kind == "spawn" else "R") + str(idx or ""), colr, scale=1)
    c.text(10, 10, title, (0, 0, 0), world=False)
    c.text(10, 26, "FLOOR CEIL RWALL LWALL - DASHED PASS - X LEDGE - S SPAWN R RESPAWN", (90, 90, 90), world=False, scale=1)
    return c.save(path)


def cmd_stage(a):
    g = a.game
    if a.list:
        print(f"{g} stages the engine offers (xgamesim / the app):  " + " ".join(XG_STAGES[g]))
        if g == "ultimate":
            print(gtool("ultimate", "stages"), end="")
        elif g == "sm4sh":
            print("any stage/melee/<Folder> or end/<Name>: smdev extract sm4sh --ls stage/melee/")
        elif g == "brawl":
            print("any STG*.PAC: smdev extract brawl --ls STG")
        return 0
    name = STAGE_ALIAS.get(a.stage, {}).get(g, a.stage)
    if g == "ssb64" and name in ("final_destination", "fd"):
        name = "last"
    if name in XG_STAGES[g]:
        src = f"xgamesim --stage {g}:{name} --dump-stage (the engine's imported Stage, game units)"
        text = L.run([L.tool("xgamesim"), "--stage", f"{g}:{name}", "--p", f"{g}:{XG_FIGHTER[g]}", "--dump-stage"], env=game_env())
    elif g == "brawl":
        src, text = f"brawltool stage {name}", gtool("brawl", "stage", name)
    elif g == "sm4sh":
        src, text = f"sm4shtool stage {name}", gtool("sm4sh", "stage", name)
    elif g == "ultimate":
        args = ["stage", name] + ([a.lvd] if a.lvd else [])
        src, text = "ultimatetool " + " ".join(args), gtool("ultimate", *args)
    else:
        L.die(f"{g}: unknown stage {a.stage} (smdev stage {g} --list)")
    STAGE_GAME[0] = g
    out_txt = os.path.join(L.outdir("stage", g), re.sub(r"\W", "_", name) + ".txt")
    open(out_txt, "w").write(text)
    st = parse_stage_text(text)
    print(f"{g} {name}: {src}")
    if not a.quiet:
        print(text, end="")
    nl = len(st["lines"])
    ledges = sum(1 for l in st["lines"] if l["kind"] == "floor" for f in (l["vflags"] or [l["flags"]]) if f & 6)
    print(f"summary: {nl} lines, {sum(1 for p in st['points'] if p[0] == 'spawn')} spawns, "
          f"{sum(1 for p in st['points'] if p[0] == 'respawn')} respawns, ledge-flagged floor vertices {ledges}, "
          f"blast {st['blast']}, camera {st['camera']}")
    L.note(f"text -> {out_txt}")
    if not a.no_png:
        png, svg = plot_stage(st, os.path.splitext(out_txt)[0] + ".png", f"{g} {name}")
        L.note(f"plot -> {png} (+ {os.path.basename(svg)})")
    return 0


# ------------------------------------------------------------------------------------------- sim

def traces_root():
    return os.environ.get("SM_TRACES", os.path.join(L.MAIN_CHECKOUT, "build-sim"))


def trace_for(g, n):
    """The expected trace of tests/<g>/<n>.txt, as tools/suite.sh maps it."""
    TR = traces_root()
    if g == "ssb64":
        if n.startswith("hits_"):
            return f"{TR}/hits/{n}.exp.jsonl"
        if n.startswith(("ledge_", "rebirth_")):
            return f"{TR}/ssb64_ledge/{n}.exp.jsonl"
        if n.startswith("proj_"):
            return f"{TR}/ssb64/projectiles/{n}.exp.jsonl"
        if n.startswith("specials_"):
            return f"{TR}/ssb64/specials/{n}.exp.jsonl"
        return f"{TR}/ssb64_extra/{n}.exp.jsonl"
    if g == "melee":
        fixed = {"fox_movement": "fox", "marth_movement": "marth"}
        if n in fixed:
            return f"{TR}/melee/{fixed[n]}.exp.jsonl"
        if n in ("fox_edges", "fox_wall", "marth_edges"):
            return f"{TR}/melee/{n}.exp.jsonl"
        sub = {"camera_": "camera", "stage_": "stage", "hits_": "hits", "ledge_": "ledge", "rebirth_": "ledge",
               "proj_": "projectiles", "ic_": "multibody"}
        d = next((v for k, v in sub.items() if n.startswith(k)), "multibody" if n in ("zelda_transform", "sheik_transform") else "specials")
        p = f"{TR}/melee/{d}/{n}.exp.jsonl"
        alt = f"{TR}/melee/stage/{n}.exp.jsonl"
        return p if os.path.exists(p) or not os.path.exists(alt) else alt
    if g == "brawl":
        fixed = {"fox_movement": "fox", "marth_movement": "marth"}
        if n in fixed:
            return f"{TR}/brawl/{fixed[n]}.exp.jsonl"
        sub = {"hits_": "hits", "proj_": "projectiles", "stage_": "stages", "sp_": "specials", "land_": "land", "roll_": "roll",
               "tether_": "tether", "misc_": "misc", "wall_": "walls"}
        return f"{TR}/brawl/{next((v for k, v in sub.items() if n.startswith(k)), 'ledge')}/{n}.exp.jsonl"
    if g in ("sm4sh", "ultimate"):
        if n.startswith("hits_"):
            return f"{TR}/sm4sh/hits/{n}.jsonl" if g == "sm4sh" else f"{TR}/ultimate/hits/b/{n}.jsonl"
        if n.startswith(("ledge_", "rebirth")):
            return f"{TR}/{g}/ledge/{n}.jsonl"
        if n.startswith("proj_"):
            return f"{TR}/{g}/projectiles/{n}.jsonl"
        return f"{TR}/{g}/{n}.jsonl"


def scenario_path(g, s):
    if os.path.exists(s):
        return os.path.abspath(s)
    p = os.path.join(ROOT, "tests", g, s if s.endswith(".txt") else s + ".txt")
    return p if os.path.exists(p) else L.die(f"no scenario {s} (smdev sim {g} --list)")


def sim_cmd(g, script, trace, out, extra):
    if g == "ssb64":
        c = [L.tool("ssb64sim"), "--rom", L.image("ssb64")]
    elif g == "melee":
        c = [L.tool("meleesim"), "--iso", L.image("melee")]
    elif g == "brawl":
        c = [L.tool("brawlsim"), "--iso", L.image("brawl")]
    elif g == "sm4sh":
        c = [L.tool("sm4shsim"), "--img", L.image("sm4sh")]
    elif g == "ultimate":
        c = [L.tool("ultimatesim"), "--arc", L.image("ultimate")]
    c += ["--inputs", script, "--out", out]
    if trace:
        c += ["--trace", trace]
    return c + extra


def run_sim_and_diff(g, script, trace, extra, tag, diff_args, check=True):
    n = os.path.splitext(os.path.basename(script))[0]
    out = os.path.join(L.outdir("sim", g), f"{n}{tag}.jsonl")
    log = out[:-6] + ".log"
    t0 = time.time()
    r = subprocess.run(sim_cmd(g, script, trace, out, extra), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       env=dict(os.environ, **game_env()), stdin=subprocess.DEVNULL)
    open(log, "w").write(L.safe_stderr(r.stdout))
    print(f"sim {g} {n}{tag}: exit {r.returncode} in {time.time() - t0:.1f} s -> {out} (log {log})")
    tail = [l for l in r.stdout.splitlines() if re.search(r"rollback|snapshot|mismatch|PASS|FAIL|error|abort", l, re.I)]
    for l in tail[-6:]:
        print("  " + L.safe_stderr(l).rstrip())
    if not trace or not os.path.exists(trace):
        print(f"  (no emulator trace at {trace}: smdev trace {g} {n} records one)")
        return r.returncode
    d = subprocess.run([sys.executable, os.path.join(ROOT, "tools/tracediff.py"), "--game", g, "--strict"] + diff_args + [trace, out],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    lines = d.stdout.splitlines()
    for l in lines[:40]:
        print("  " + (l if len(l) < 400 else l[:400] + " ..."))
    if len(lines) > 40:
        print(f"  ... {len(lines) - 40} more lines")
    return r.returncode or d.returncode


def cmd_sim(a):
    g = a.game
    if a.list or not a.scenario:
        names = sorted(os.path.basename(p)[:-4] for p in glob.glob(os.path.join(ROOT, "tests", g, "*.txt")))
        for n in names:
            if a.scenario and a.scenario not in n:
                continue
            t = trace_for(g, n)
            print(f"  {n:<36} {'trace' if os.path.exists(t) else 'no trace'}  {t}")
        return 0
    script = scenario_path(g, a.scenario)
    trace = a.trace or trace_for(g, os.path.splitext(os.path.basename(script))[0])
    extra = []
    if a.feed:
        extra += ["--feed", a.feed]
    if a.rollback_fuzz:
        extra += ["--rollback-fuzz", str(a.rollback_fuzz), "1"]
    if a.snapshot_test:
        extra += ["--snapshot-test"]
    if a.ticks:
        extra += ["--ticks", str(a.ticks)]
    diff = (["--exact-all"] if a.exact_all else []) + (["--max", str(a.max)] if a.max else [])
    tag = (".fed" if a.feed else "") + (".rb" if a.rollback_fuzz else "") + (".snap" if a.snapshot_test else "")
    return 1 if run_sim_and_diff(g, script, trace, extra, tag, diff) else 0


# ------------------------------------------------------------------------------------------- shot

APP_GAME = {"ssb64": "ssb64", "melee": "melee", "brawl": "brawl", "sm4sh": "sm4sh", "ultimate": "ultimate"}


SHOT_TICKS = {"ssb64": 480, "melee": 300, "brawl": 300, "sm4sh": 300, "ultimate": 300}   # past each game's countdown


def cmd_shot(a):
    g = a.game
    a.ticks = a.ticks or SHOT_TICKS[g]
    out = a.out or os.path.join(L.outdir("shot", g), f"{a.fighter}{'_' + a.special if a.special else ''}_{a.ticks}.png")
    cmd = [L.tool("smashengine"), "--quick", "--game", g, "--fighter", a.fighter, "--game2", g,
           "--fighter2", a.fighter2 or a.fighter, "--no-pads", "--no-picks", "--no-themes",
           "--screenshot", out, "--ticks", str(a.ticks)]
    if a.stage:
        cmd += ["--stage", a.stage]
    if a.special:
        cmd += ["--demo-shoot", a.special]
    if os.environ.get("SMDEV_ECHO"):
        L.note("$ " + " ".join(cmd))
    env = dict(os.environ, **game_env())
    if a.no_hud:
        env["SM_NO_HUD"] = "1"
    log = os.path.splitext(out)[0] + ".log"
    with open(log, "w") as lf:   # the app is chatty; its log goes to a file
        r = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env, timeout=600)
    ok = r.returncode == 0 and os.path.exists(out)
    L.note(f"screenshot -> {out} (headless: --screenshot implies it; app log {log})" if ok else f"app exited {r.returncode}; log {log}")
    return 0 if ok else 1


# ------------------------------------------------------------------------------------------- trace

def script_ticks(g, path):
    text = open(path).read()
    m = re.search(r"--ticks (\d+)", text) or re.search(r"(?m)^ticks (\d+)", text)
    if m:
        return int(m.group(1))
    last = max([int(x) for x in re.findall(r"(?m)^(\d+)\s+\d+\s", text)] or [400])
    return last + 240


def dolphin_module():
    """probes/dolphin built into the output folder (a fresh build: a shared one can be stale)."""
    bd = os.path.join(L.OUT_DEFAULT, "build-dolphin")
    so = os.path.join(bd, "libdprobe.so")
    srcs = glob.glob(os.path.join(ROOT, "probes/dolphin/*.[ch]")) + [os.path.join(ROOT, "probes/dolphin/CMakeLists.txt")]
    if not os.path.exists(so) or any(os.path.getmtime(s) > os.path.getmtime(so) for s in srcs):
        L.note("building the Dolphin probe module (probes/dolphin) into " + bd)
        L.run(["cmake", "-S", os.path.join(ROOT, "probes/dolphin"), "-B", bd, "-G", "Ninja"], capture=True)
        L.run(["cmake", "--build", bd], capture=True)
    return so


def cmd_trace(a):
    g = a.game
    if a.play:
        if g == "ssb64":
            L.die("ssb64: mupen64plus can only take a picture with its video plugin, i.e. a window (emu_match.sh: --headless "
                  "--shot dies), so --play isn't run headless; traces (smdev trace ssb64 NAME) are")
        cmd = [os.path.join(ROOT, "tools/emu_match.sh"), g, "--p1", a.scenario, "--p2", a.p2 or a.scenario] + ([] if g == "ssb64" else ["--headless"]) + [
               "--mute", "--no-pads", "--shot", str(a.shot), "--shot-exit"] + (["--stage", a.stage] if a.stage else [])
        print("$ " + " ".join(cmd), flush=True)
        return subprocess.run(cmd, stdin=subprocess.DEVNULL).returncode
    script = scenario_path(g, a.scenario)
    n = os.path.splitext(os.path.basename(script))[0]
    ref = trace_for(g, n)
    ticks = a.ticks
    if not ticks and os.path.exists(ref) and not re.search(r"(?m)--ticks \d+|^ticks \d+", open(script).read()):
        ticks = sum(1 for _ in open(ref)) + (4 if g == "sm4sh" else 0)   # as long as the stored trace
    ticks = ticks or script_ticks(g, script)
    tdir = L.outdir("traces", g)
    exp = os.path.join(tdir, f"{n}.exp.jsonl")
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy", SDL_JOYSTICK_HIDAPI="0", SDL_MAC_BACKGROUND_APP="1")
    if g == "ssb64":
        cmd = [L.tool("m64probe"), "--rom", L.image("ssb64"), "--inputs", script, "--out", exp, "--ticks", str(ticks), "--headless"]
    elif g in ("melee", "brawl"):
        # Dolphin boots a disc: Brawl's sim image ($BRAWL_ISO) is the extracted folder, so the probe takes $BRAWL_DISC, else
        # brawl_rev2.iso beside the other images
        disc = L.image(g) if g == "melee" else (os.environ.get("BRAWL_DISC") or os.path.join(L.STUFF, "brawl_rev2.iso"))
        if not os.path.exists(disc):
            L.die(f"{g}: no disc image at {disc} (set $BRAWL_DISC)", 3)
        cmd = [sys.executable, os.path.join(ROOT, "probes/dolphin/run_probe.py"), "--iso", disc, "--inputs", script,
               "--out", exp, "--ticks", str(ticks), "--module", dolphin_module()]
    elif g == "sm4sh":
        cmd = [sys.executable, os.path.join(ROOT, "probes/cemu/run_probe.py"), script, exp, "--ticks", str(ticks), "--bg"]
    elif g == "ultimate":
        cmd = [sys.executable, os.path.join(ROOT, "probes/switch/run_probe.py"), script, exp, "--ticks", str(ticks), "--bg"]
    else:
        L.die(f"no probe for {g}")
    if not a.no_record:
        L.note(f"recording {g} {n} ({ticks} ticks) -> {exp}")
        t0 = time.time()
        log = exp + ".probe.log"
        with open(log, "w") as lf:
            r = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, env=env)
        lines = sum(1 for _ in open(exp)) if os.path.exists(exp) else 0
        print(f"probe {g} {n}: exit {r.returncode}, {lines} ticks in {time.time() - t0:.0f} s -> {exp} (log {log})")
        if not lines:
            for l in L.safe_stderr(open(log, errors="replace").read()).splitlines()[-8:]:
                print("  " + l)
            return 1
    if a.no_sim:
        return 0
    if os.path.exists(ref) and not a.no_record:
        # the probes gain fields over time (a newer recording has more), so compare as tracediff does, bit-exact
        if open(ref, "rb").read() == open(exp, "rb").read():
            what = "byte-identical"
        else:
            d = subprocess.run([sys.executable, os.path.join(ROOT, "tools/tracediff.py"), "--game", g, "--exact-all", ref, exp],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout.splitlines()
            what = "tracediff --exact-all: " + "; ".join(l for l in d if "compared" in l or l in ("PASS", "FAIL"))
        print(f"the new recording against the stored trace {ref}: {what}")
    return 1 if run_sim_and_diff(g, script, exp, ["--feed", a.feed] if a.feed else [], ".vs_rec", []) else 0


# ------------------------------------------------------------------------------------------- claims

def cmd_claims(a):
    g = a.game
    base = os.path.join(ROOT, "research", g)
    q = (a.query or "").lower()
    if a.template:
        print(f'[[claim]]\nid = "{a.template}"\nstatement = ""\nvalue = ""\nsource = ""   # URL, research/sources/<file>, '
              f'or decomp path:function\nstatus = "unverified"   # unverified | from-decomp | confirmed | contradicted\n'
              f'tests = []   # e.g. ["{g}.<scenario>"]\nnotes = ""\n')
        print(f'[[divergence]]\nid = "{a.template}"\nbehaviour = ""\nours = ""\nreason = ""   # glitch policy / float quirk not worth the cost\nscenarios = []')
        return 0
    n = 0
    for fn, key in (("claims.toml", "claim"), ("divergences.toml", "divergence")):
        p = os.path.join(base, fn)
        if not os.path.exists(p):
            continue
        with open(p, "rb") as f:
            rows = tomllib.load(f).get(key, [])
        for r in rows:
            blob = " ".join(str(v) for v in r.values()).lower()
            if q and q not in blob:
                continue
            if a.status and r.get("status") != a.status:
                continue
            n += 1
            st = r.get("status", "divergence")
            text = r.get("statement") or r.get("behaviour") or ""
            print(f"{key:<10} {r.get('id', '?'):<44} {st:<12} {text[:160]}")
            if a.verbose:
                for k, v in r.items():
                    if k not in ("id", "status"):
                        print(f"    {k} = {v}")
    print(f"({n} matching in research/{g}/)")
    return 0


# ------------------------------------------------------------------------------------------- desync

def desync_dump(path):
    """A desync dump's path: the file itself, or the newest desync/*.smds in a report zip (extracted)."""
    if not path.endswith(".zip"):
        return path
    import zipfile
    with zipfile.ZipFile(path) as z:
        names = sorted(n for n in z.namelist() if n.startswith("desync/") and n.endswith(".smds"))
        if not names:
            L.die(f"{path}: no desync dump in this report")
        out = L.outdir("desync", os.path.splitext(os.path.basename(path))[0])
        z.extract(names[-1], out)
        return os.path.join(out, names[-1])


def cmd_desync(a):
    """smdesync on two peers' dumps (engine/frontend/desyncdump.h): their common ticks, the first part that differs."""
    r = subprocess.run([L.tool("smdesync"), desync_dump(a.a), desync_dump(a.b)])
    return r.returncode


# ------------------------------------------------------------------------------------------- fuzz

def cmd_fuzz(a):
    """tools/fuzz/fuzz.py (docs/FUZZ.md): smfuzz over the roster in parallel, the findings triaged into a report."""
    cmd = [sys.executable, os.path.join(ROOT, "tools/fuzz/fuzz.py"), a.game]
    for flag, val in (("--fighters", a.fighters), ("--seeds", a.seeds), ("--budget", a.budget), ("-j", a.jobs), ("--out", a.out),
                      ("--replay", a.replay), ("--shrink", a.shrink), ("--max-ticks", a.max_ticks)):
        if val is not None:
            cmd += [flag, str(val)]
    if a.no_determinism:
        cmd.append("--no-determinism")
    if a.smoke:
        cmd.append("--smoke")
    if a.audit:
        cmd.append("--audit")
        if a.doc:
            cmd += ["--doc", a.doc]
    return subprocess.run(cmd, env=dict(os.environ, **game_env())).returncode


# ------------------------------------------------------------------------------------------- selftest

def cmd_selftest(a):
    """The parsers and writers on built-in samples: no game data, no build tree (the ctest tools_smdev)."""
    fails = []

    def check(name, cond):
        print(f"  {'ok  ' if cond else 'FAIL'} {name}")
        if not cond:
            fails.append(name)
    # stage text: xgamesim --dump-stage form, and brawltool's
    xg = ("game 2: 3 lines, blast l-224.0 r224.0 t200.0 b-108.8\n"
          "    0 floor (-68.4, 0.0) - (68.4, 0.0) prev -1 next -1 flags 6\n"
          "      obj 0 verts (-68.400, 0.000 f6 m0 g200) (68.400, 0.000 f6 m0 g200)\n"
          "    1 floor (-57.6, 27.2) - (-20.0, 27.2) prev -1 next -1 flags 1\n"
          "    2 lwall (-68.4, -40.0) - (-68.4, 0.0) prev -1 next 0 flags 0\n"
          "  point spawn   0 (0.000, 8.000, 0.000) game_kind 0\n"
          "  point respawn 0 (12.800, 80.000, 0.000) game_kind 4\n"
          "  camera l-160.0 r160.0 t136.0 b-47.2; bounds l-68.4 r68.4 t54.4 b-40.0\n")
    st = parse_stage_text(xg)
    check("stage text: lines, points, blast, camera", len(st["lines"]) == 3 and len(st["points"]) == 2
          and st["blast"] == (-224.0, 224.0, 200.0, -108.8) and st["camera"] == (-160.0, 160.0, 136.0, -47.2))
    br = ("  line   0 floor obj 0 ( -59.2220   24.3750) -> ( -24.7700   24.3750) prev  -1 next  -1 surf 01 mat  0 raw 010011\n"
          "  point Player0N       kind 0 index  0 ( -40.0000   24.3752    0.0000) bone 21\n"
          "  blast  L -230.0000 R 230.0000 T 180.0000 B -115.0000\n")
    sb = parse_stage_text(br)
    check("stage text (brawltool form)", len(sb["lines"]) == 1 and sb["points"][0][0] == "spawn" and sb["blast"][0] == -230.0)
    png, svg = plot_stage(st, os.path.join(L.outdir("selftest"), "stage.png"), "SELFTEST")
    check("stage plot: PNG and SVG written", open(png, "rb").read(8) == b"\x89PNG\r\n\x1a\n" and os.path.getsize(svg) > 100)
    check("hexdump", L.hexdump(b"ABC\x00", base=0x10).startswith("00000010  41 42 43 00"))
    h = (len("game_specialnloop") << 32) | zlib.crc32(b"game_specialnloop")
    check("hash40", "0x%010x" % h == "0x115199b99d")
    fields, size = ssb64_struct("FTAttributes")
    check("ssb64 FTAttributes accessors parse", size == 0x348 and any(f[0] == "gravity" for f in fields))
    mfields, msize = ssb64_struct("ftCo_DatAttrs", "engine/games/melee/gen/melee_data.h")
    check("melee ftCo_DatAttrs accessors parse", msize == 0x184 and any(f[0] == "gravity" for f in mfields))
    check("decode_be f32", abs(decode_be(struct.pack(">f", 1.5), 0, "f32") - 1.5) < 1e-9)
    check("trace mapping (suite.sh)", trace_for("melee", "hits_jab").endswith("/melee/hits/hits_jab.exp.jsonl")
          and trace_for("ultimate", "hits_jab").endswith("/ultimate/hits/b/hits_jab.jsonl")
          and trace_for("ssb64", "proj_laser_hit").endswith("/ssb64/projectiles/proj_laser_hit.exp.jsonl"))
    for g in L.GAMES:
        for fn in ("claims.toml", "divergences.toml"):
            p = os.path.join(ROOT, "research", g, fn)
            if os.path.exists(p):
                try:
                    with open(p, "rb") as f:
                        tomllib.load(f)
                    ok = True
                except tomllib.TOMLDecodeError:
                    ok = False
                check(f"research/{g}/{fn} parses", ok)
    kind, fid, _ = fighter_kind("melee", "marth")
    check("fighters.toml: marth -> melee kind mars", kind == "mars" and fid == "marth")
    tbl = os.path.join(ROOT, "engine/games/ssb64/gen/ssb64_tables.h")
    if os.path.exists(tbl):
        cap, rows = ssb64_specials("fox")
        check("ssb64 gen tables: Fox's specials", any(r["name"] == "SpecialN" and r["status"] == 225 for r in rows))
    # verify (docs/PLAYTEST.md): the testbed's draw, the markers' join, the session's facts
    V = smdev_verify
    for g in V.EMU_GAMES:
        o = V.choose_opponents(g, "fox", 7)
        check(f"verify testbed for {g}: three fighters of three other games", len(o) == 3 and len({x[0] for x in o}) == 3
              and g not in {x[0] for x in o} and all(f in V.WELL_PORTED[x] for x, f in o))
    check("verify testbed: seeded", V.choose_opponents("melee", "fox", 7) == V.choose_opponents("melee", "fox", 7))
    # the rotation's arithmetic: the same table as engine/frontend/rotation.h (tools/playtest/tests/plan_test.c test_rotation)
    check("rotation: batches", [V.rotation_batches(n) for n in (0, 1, 3, 9, 10)] == [0, 1, 1, 3, 4])
    check("rotation: positions wrap, negative too", [V.rotation_batch_of(10, n) for n in (0, 3, 4, 9, -1, -4, -5)] == [0, 3, 0, 1, 3, 0, 3]
          and V.rotation_batch_of(0, 5) == 0)
    lst = list(range(10))
    check("rotation: a batch is three, the last wraps", V.rotation_batch(lst, 0) == [0, 1, 2] and V.rotation_batch(lst, 2) == [6, 7, 8]
          and V.rotation_batch(lst, 3) == [9, 0, 1] and V.rotation_batch(lst, -1) == [9, 0, 1])
    check("rotation: a short list repeats", V.rotation_batch([0, 1], 0) == [0, 1, 0] and V.rotation_batch([0], 7) == [0, 0, 0])
    ro = V.roster_list("melee", exclude="kirby")
    check("rotation: melee's roster, in the manifest's order, without the fighter and the forms",
          len(ro) > 20 and ("melee", "fox") in ro and ("melee", "kirby") not in ro and ("melee", "zelda") in ro)
    check("rotation: the emulator takes only its own game's, one on Smash 4 and Ultimate", V.rotate_emu_ports(
        type("A", (), dict(game="melee", opponent=None))(), [("ssb64", "mario"), ("melee", "fox"), ("melee", "falco")]) == [None, "fox", "falco"]
          and V.rotate_emu_ports(type("A", (), dict(game="ultimate", opponent=None))(), [("ultimate", "fox"), ("ultimate", "mario"), ("melee", "fox")])
          == ["fox", None, None] and V.rotate_emu_ports(type("A", (), dict(game="melee", opponent=None))(), [("ssb64", "mario")] * 3) == ["fox", None, None])
    sess = L.outdir("selftest", "verify_session")
    with open(os.path.join(sess, "router.jsonl"), "w") as f:
        f.write('{"t":0,"ev":"start","mode":"engine"}\n{"t":12.5,"ev":"marker","n":1,"mode":"emu","by":"pad"}\n'
                '{"t":20.25,"ev":"marker","n":2,"mode":"engine","by":"cli","note":"late shield"}\n'
                '{"t":0.7,"ev":"cpus","cpus":"2:off,3:off,4:off"}\n{"t":9.6,"ev":"bot","lanes":"3","op":"toggle","seq":1,"by":"pad"}\n'
                '{"t":9.61,"ev":"cpus","cpus":"2:off,3:on,4:off"}\n{"t":0.9,"ev":"emu_cpus","cpus":"2:off"}\n'
                '{"t":30.5,"ev":"emu_cpus","cpus":"2:on"}\n{"t":31.0,"ev":"place","n":1,"seq":1,"mode":"emu","by":"pad"}\n')
    with open(os.path.join(sess, "engine.smr.markers"), "w") as f:
        f.write("1 700\n2 1200\n")
    mk = V.read_markers(sess)
    check("verify markers: router log + engine ticks", len(mk) == 2 and mk[1]["tick"] == 1200 and mk[1]["note"] == "late shield"
          and mk[0]["mode"] == "emu")
    info = dict(game="melee", fighter="fox", session=sess, emu_cpu=3, emu_cpu_idle=True, record=False)
    facts = V.session_facts(info)
    check("verify session facts: markers, both sides' CPU changes, no recording without --record",
          len(facts["markers"]) == 2 and facts["markers"][1]["tick"] == 1200 and facts["recording"] is None
          and facts["cpus"] == [[0.7, "2:off,3:off,4:off"], [9.61, "2:off,3:on,4:off"]]
          and facts["emu_cpus"] == [[0.9, "2:off"], [30.5, "2:on"]] and facts["places"] == [[31.0, "pad"]] and facts["emu_p2"].startswith("a level-3 CPU, idle"))
    os.remove(os.path.join(sess, "engine.smr.markers"))   # (not recorded: the ticks from the app's log)
    with open(os.path.join(sess, "engine.log"), "w") as f:
        f.write("playtest: P3 CPU on (router) at tick 600\nplaytest: marker 1 at tick 701\nplaytest: marker 2 at tick 1201\n")
    mk = V.read_markers(sess)
    check("verify markers without a recording: the ticks from engine.log", [m["tick"] for m in mk] == [701, 1201])
    a = argparse.Namespace(no_emulator=False, no_engine=False, bots_on=False)
    ins = "\n".join(V.session_instructions(a, "emu", "2,3,4", dict(control=26762)))
    check("verify instructions: both games open, the pad on the emulator, the CPUs idle and their combos",
          "TWO games" in ins and "EMULATOR (the original game) first" in ins and "STANDING STILL" in ins and "X = P3" in ins)
    a = argparse.Namespace(no_emulator=False, no_engine=False, bots_on=False, game="melee", human_ports=[])
    ins = "\n".join(V.session_instructions(a, "emu", "2,3,4", dict(control=26762), 3, True))
    check("verify instructions: the emulator's CPU idle, toggled by the same combo",
          "the emulator's CPU (P2, level 3) is STANDING STILL" in ins and "then B (or A)" in ins)
    a.human_ports = [2]
    ins = "\n".join(V.session_instructions(a, "emu", "3,4", dict(control=26762), 0, False))
    check("verify instructions: --human-port 2 is pad 2 on both sides", "P2 is the router's pad 2 on both sides" in ins)
    print(f"selftest: {'FAIL ' + ', '.join(fails) if fails else 'all passed'}")
    return 1 if fails else 0


# ------------------------------------------------------------------------------------------- main

def main():
    ap = argparse.ArgumentParser(prog="smdev", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    games = list(L.GAMES)

    p = sub.add_parser("env", help="builds, game data, decomps, emulators, trace folder")
    p.set_defaults(fn=cmd_env)

    p = sub.add_parser("moves", help="a fighter's specials: states, scripts, articles, our port's status",
                       description="ssb64/melee from the decomp's status tables (and our generated tables); brawl/sm4sh/ultimate "
                                   "from the game files through our tools.")
    p.add_argument("game", choices=games)
    p.add_argument("fighter")
    p.add_argument("--all", action="store_true", help="every own state / motion, not only Special*")
    p.add_argument("--procs", action="store_true", help="ssb64: each status's decomp procs")
    p.set_defaults(fn=cmd_moves)

    p = sub.add_parser("script", help="a move's script as text, and (--engine) the lines of our port that handle it",
                       description="MOVE: ssb64 a status name (SpecialN) or motion-script array; melee an action name "
                                   "(SpecialNStart) or index; brawl a subaction name or id (or --action 0x112); sm4sh a motion "
                                   "name (SpecialNLoop) or --msc-status / --msc N; ultimate a motion (special_n_loop) or script "
                                   "name (game_specialnloop).")
    p.add_argument("game", choices=games)
    p.add_argument("fighter")
    p.add_argument("move", nargs="?", default="")
    p.add_argument("--engine", action="store_true", help="also grep our engine for the move and its decomp procs")
    p.add_argument("--frames", type=int, help="melee: timeline length")
    p.add_argument("--thread", help="brawl: main|gfx|sfx|other (default all four)")
    p.add_argument("--action", help="brawl: an action id's entry and exit scripts instead (0x112.. are the fighter's own)")
    p.add_argument("--cat", help="sm4sh: game|effect|sound|expression; ultimate: game|effect|sound|expression")
    p.add_argument("--msc-status", action="store_true", help="sm4sh: the fighter's MSC status table (tools/sm4sh_msc_dec.py)")
    p.add_argument("--msc", type=int, help="sm4sh: decompile MSC script N")
    p.add_argument("--agent", help="ultimate: agent (default the fighter; weapons e.g. fox_blaster)")
    p.add_argument("--raw", action="store_true", help="ultimate: the extracted .acmd text instead of our IR")
    p.set_defaults(fn=cmd_script)

    p = sub.add_parser("ref", help="a decomp function's source and our `// ref:` citations of it")
    p.add_argument("game", choices=games)
    p.add_argument("symbol")
    p.add_argument("--max-lines", type=int, default=80)
    p.set_defaults(fn=cmd_ref)

    p = sub.add_parser("extract", help="a game file or archive member as raw bytes (+ hexdump), or a listing",
                       description="PATH: ssb64 a file id (0xD1); melee a disc path (PlFx.dat); brawl/sm4sh a disc or archive "
                                   "path (fighter/fox/FitFox.pac; sm4sh fighter/fox/script/msc/fox.mscsb); ultimate a data.arc "
                                   "path.")
    p.add_argument("game", choices=games)
    p.add_argument("path", nargs="?")
    p.add_argument("--ls", nargs="?", const="", metavar="FILTER", help="list paths (ultimate: a directory)")
    p.add_argument("-o", "--out", help="output file (default /tmp/smashengine/dev/extract/GAME/...)")
    p.add_argument("--hex", type=int, nargs="?", const=256, metavar="N", help="hexdump the first N bytes (default 256)")
    p.add_argument("--offset", help="hexdump from this offset")
    p.add_argument("--arc", action="store_true", help="brawl: list the ARC's children (brawltool arc PATH) instead")
    p.add_argument("--member", metavar="I[/J..]", help="brawl: that ARC child (nested: 1/3), decompressed")
    p.set_defaults(fn=cmd_extract)

    p = sub.add_parser("params", help="a fighter's (or the game's common) parameters as named fields")
    p.add_argument("game", choices=games)
    p.add_argument("fighter", help="fighter, or common")
    p.add_argument("--vl", action="store_true", help="sm4sh/ultimate: also the fighter's vl (special move) params")
    p.add_argument("--struct", help="ssb64: decode another gen/ssb64_data.h struct (WPAttributes, ...)")
    p.add_argument("--file", help="ssb64: file id holding --struct")
    p.add_argument("--offset", help="ssb64: offset of --struct in --file")
    p.set_defaults(fn=cmd_params)

    p = sub.add_parser("stage", help="a stage's collision, blast zones, spawns, ledges and camera as text and a PNG plot")
    p.add_argument("game", choices=games)
    p.add_argument("stage", nargs="?", default="battlefield")
    p.add_argument("--lvd", help="ultimate: the LVD file for a stage outside the table")
    p.add_argument("--list", action="store_true", help="the stages the engine offers (and how to find others)")
    p.add_argument("--no-png", action="store_true")
    p.add_argument("-q", "--quiet", action="store_true", help="summary only (the text still goes to the file)")
    p.set_defaults(fn=cmd_stage)

    p = sub.add_parser("sim", help="one trace scenario (tests/GAME/*.txt) through our sim, then tracediff --strict")
    p.add_argument("game", choices=games)
    p.add_argument("scenario", nargs="?", help="tests/GAME/NAME.txt, NAME, or a path")
    p.add_argument("--list", action="store_true", help="scenarios (and whether their emulator trace is present); SCENARIO filters")
    p.add_argument("--trace", help="expected trace (default: where tools/suite.sh looks, under $SM_TRACES)")
    p.add_argument("--feed", choices=("hits", "collide"), help="oracle feeding (ARCHITECTURE 5.1)")
    p.add_argument("--rollback-fuzz", type=int, metavar="N", help="also resimulate N random rollbacks (seed 1)")
    p.add_argument("--snapshot-test", action="store_true")
    p.add_argument("--ticks", type=int)
    p.add_argument("--exact-all", action="store_true", help="tracediff bit-exact on every shared field")
    p.add_argument("--max", type=int, help="tracediff: stop after N differing ticks")
    p.set_defaults(fn=cmd_sim)

    p = sub.add_parser("shot", help="a headless app screenshot of a quick match (optionally doing a special)")
    p.add_argument("game", choices=games)
    p.add_argument("fighter", help="the game's fighter name as the app takes it (fox, mars, ...)")
    p.add_argument("--fighter2")
    p.add_argument("--special", choices=("n", "s", "hi", "lw"), help="P1 keeps using this special (--demo-shoot)")
    p.add_argument("--stage", help="the app's stage index or name")
    p.add_argument("--ticks", type=int, help="tick of the screenshot (default: past the countdown, 480 SSB64, 300 others)")
    p.add_argument("--no-hud", action="store_true")
    p.add_argument("-o", "--out")
    p.set_defaults(fn=cmd_shot)

    p = sub.add_parser("trace", help="record a scenario's emulator trace headless, then sim + tracediff against it",
                       description="Probes: ssb64 m64probe --headless; melee/brawl Dolphin nogui (probes/dolphin/run_probe.py, "
                                   "module built fresh); sm4sh Cemu and ultimate Eden from background agent copies "
                                   "(run_probe.py --bg: tools/emu_bg.py, private muted settings)."
                                   " --play instead boots a match in the emulator headless and saves a "
                                   "screenshot (tools/emu_match.sh --headless --shot S --shot-exit).")
    p.add_argument("game", choices=games)
    p.add_argument("scenario", help="tests/GAME/NAME.txt or NAME (with --play: P1's fighter)")
    p.add_argument("--ticks", type=int, help="ticks to trace (default: the script's '--ticks N' or 'ticks N', else last input + 240)")
    p.add_argument("--feed", choices=("hits", "collide"))
    p.add_argument("--no-record", action="store_true", help="reuse the last recording in /tmp/smashengine/dev/traces")
    p.add_argument("--no-sim", action="store_true")
    p.add_argument("--play", action="store_true", help="emu_match headless screenshot instead of a trace")
    p.add_argument("--p2")
    p.add_argument("--stage")
    p.add_argument("--shot", type=float, default=5.0)
    p.set_defaults(fn=cmd_trace)

    p = sub.add_parser("claims", help="search research/GAME/claims.toml and divergences.toml (DESIGN 3)")
    p.add_argument("game", choices=games)
    p.add_argument("query", nargs="?")
    p.add_argument("--status", help="unverified | from-decomp | confirmed | contradicted")
    p.add_argument("-v", "--verbose", action="store_true")
    p.add_argument("--template", metavar="ID", help="print a claim and a divergence stub to paste")
    p.set_defaults(fn=cmd_claims)

    smdev_verify.add_parser(sub, lambda a: smdev_verify.cmd_verify(a, game_env))
    smdev_notes.add_parser(sub)

    p = sub.add_parser("desync", help="two peers' desync dumps (.smds, or the report zips holding them): the first differing part",
                       description="Runs smdesync (build it at the dumps' revision: the log header names it). Exit 0 equal, "
                                   "1 a difference (named on the last line), 2 not comparable.")
    p.add_argument("a")
    p.add_argument("b")
    p.set_defaults(fn=cmd_desync)

    p = sub.add_parser("fuzz", help="every fighter's moves against bad states (softlocks, bind poses, stuck objects, NaNs, "
                                    "nondeterminism), headless; a ranked report (docs/FUZZ.md)")
    p.add_argument("game", choices=games + ["all"])
    p.add_argument("--fighters", help="comma-separated kinds (default: the game's roster)")
    p.add_argument("--seeds", type=int, help="seeds per fighter (default 3)")
    p.add_argument("--budget", help="stop starting runs after this long (90s, 10m)")
    p.add_argument("-j", "--jobs", type=int, help="processes at once (default 8)")
    p.add_argument("--out", help="report folder (default $SM_CACHE_DIR/pb_fuzz/reports/GAME)")
    p.add_argument("--max-ticks", type=int)
    p.add_argument("--no-determinism", action="store_true")
    p.add_argument("--replay", help="play a finding's script again with the oracles")
    p.add_argument("--shrink", help="with --replay: ORACLE:STATUS to shorten it toward")
    p.add_argument("--smoke", action="store_true", help="the ctest's short run")
    p.add_argument("--audit", action="store_true", help="Ultimate: the missing-request audit, a ranked table of requests that never "
                                                       "reach the screen or the speakers (docs/FUZZ.md section 9)")
    p.add_argument("--doc", help="with --audit: also write the table here (e.g. a Markdown file)")
    p.set_defaults(fn=cmd_fuzz)

    p = sub.add_parser("selftest", help="check the parsers and writers on built-in samples (no game data; ctest tools_smdev)")
    p.set_defaults(fn=cmd_selftest)

    a = ap.parse_args()
    return a.fn(a)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except BrokenPipeError:
        sys.exit(0)
