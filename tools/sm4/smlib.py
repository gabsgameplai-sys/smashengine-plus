"""Shared helpers of tools/sm4 (smdiff, smfit, sminfo): repo root, scenario and trace lookup, the suite.sh run of one
sm4sh scenario, and the cached index of claims / divergences / doc sections / suite.sh lines / fighters.

Scratch usually lives outside the repo (it may also be in it): SM4_OUT (default /tmp/smashengine/smdiff/<root hash>) for the runs, and
SM4_CACHE (default /tmp/smashengine/sminfo) for the index. Expected traces: SM_TRACES (default as tools/suite.sh)."""
import fnmatch, hashlib, json, os, re, subprocess

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", ".."))
TR = os.environ.get("SM_TRACES", os.path.join(ROOT, "build-sim"))
HASH = hashlib.md5(ROOT.encode()).hexdigest()[:8]
OUT = os.environ.get("SM4_OUT", f"/tmp/smashengine/smdiff/{HASH}")
CACHE_DIR = os.environ.get("SM4_CACHE", "/tmp/smashengine/sminfo")
STATE_DIR = os.environ.get("SM4_STATE", "/tmp/smashengine/smfit")
GAME = "sm4sh"

SRC = {
    "claims": "research/sm4sh/claims.toml",
    "divs": "research/sm4sh/divergences.toml",
    "suite": "tools/suite.sh",
    "fighters": "data/fighters.toml",
}
# markdown files whose `#` sections sminfo searches (heading level 1-3), in the order they are listed
DOCS = ["docs/porting/sm4sh.md", "research/sm4sh/status_log.md", "research/sm4sh/graphics.md", "docs/PORTING.md", "DESIGN.md"]


def p(rel):
    return os.path.join(ROOT, rel)


def scenarios():
    d = p(f"tests/{GAME}")
    return sorted(f[:-4] for f in os.listdir(d) if f.endswith(".txt"))


def trace_path(n):
    """The expected trace suite.sh uses for sm4sh scenario n."""
    if n.startswith("hits_"):
        return f"{TR}/{GAME}/hits/{n}.jsonl"
    if n.startswith(("ledge_", "rebirth")):
        return f"{TR}/{GAME}/ledge/{n}.jsonl"
    if n.startswith("proj_"):
        return f"{TR}/{GAME}/projectiles/{n}.jsonl"
    return f"{TR}/{GAME}/{n}.jsonl"


def run_suite(build, only, out=None, jobs="1", extra_env=None):
    """tools/suite.sh for the sm4sh scenarios matching the regex `only`, with SUITE_DIFFS=1 (keeps .diff / .diffx / .jsonl / .log
    under out/sm4sh/). Returns (stdout lines, CompletedProcess)."""
    out = out or OUT
    env = dict(os.environ, SUITE_DIFFS="1", SUITE_ONLY=only)
    env.update(extra_env or {})
    r = subprocess.run([p("tools/suite.sh"), "-j", jobs, "-b", build, "-o", out, GAME], env=env, capture_output=True, text=True, cwd=ROOT)
    return r.stdout.splitlines(), r


def default_build():
    return os.environ.get("SM4_BUILD", os.path.join(ROOT, "build"))


# ---------------------------------------------------------------- index (sminfo)

def _stamp():
    parts = []
    for rel in list(SRC.values()) + DOCS:
        try:
            st = os.stat(p(rel))
            parts.append(f"{rel}:{st.st_mtime_ns}:{st.st_size}")
        except OSError:
            parts.append(rel + ":-")
    parts.append("n=%d" % len(scenarios()))
    return "|".join(parts)


def _read(rel):
    try:
        return open(p(rel), errors="replace").read().splitlines()
    except OSError:
        return []


def toml_blocks(lines, header):
    """[{_line, key: raw value text}] of the [[header]] tables (strings unquoted; arrays kept as text)."""
    out, cur = [], None
    for i, ln in enumerate(lines, 1):
        if ln.startswith("[["):
            if ln.strip() == f"[[{header}]]":
                cur = {"_line": i}
                out.append(cur)
            else:
                cur = None
            continue
        if cur is None:
            continue
        m = re.match(r"(\w+)\s*=\s*(.*)$", ln)
        if m:
            v = m.group(2).strip()
            if v.startswith('"') and v.endswith('"') and len(v) >= 2:
                v = v[1:-1].replace('\\"', '"')
            cur[m.group(1)] = v
    return out


def md_sections(lines):
    out = []
    fence = False
    for i, ln in enumerate(lines, 1):
        if ln.startswith("```"):
            fence = not fence
        m = None if fence else re.match(r"(#{1,3})\s+(.*\S)\s*$", ln)
        if m:
            out.append({"line": i, "level": len(m.group(1)), "title": m.group(2)})
    for k, s in enumerate(out):
        s["end"] = len(lines)
        for t in out[k + 1:]:
            if t["level"] <= s["level"]:
                s["end"] = t["line"] - 1
                break
    return out


def build_index():
    suite = _read(SRC["suite"])
    arms = []
    for i, ln in enumerate(suite, 1):
        m = re.match(r"\s*([A-Za-z0-9_*?|\-\[\]]+)\)", ln)
        if m and ("DIFFX" in ln or "continue" in ln or "SX=" in ln):
            arms.append({"line": i, "pats": m.group(1).split("|"), "skip": "continue" in ln and "DIFFX" not in ln})
        m2 = re.match(r"\s*case \$n in (.*?)\) continue ;; esac", ln)
        if m2:
            arms.append({"line": i, "pats": m2.group(1).split("|"), "skip": True})
    # lines inside `if [ $g = ultimate ]; then ... fi` blocks never apply to sm4sh runs
    ult, start = [], None
    for i, ln in enumerate(suite, 1):
        if re.match(r"\s*if \[ \$g = ultimate \]; then", ln):
            start = i
        elif start and re.match(r"            fi$", ln):
            ult.append([start, i])
            start = None
    fighters, cur = [], None
    for i, ln in enumerate(_read(SRC["fighters"]), 1):
        m = re.match(r"\[fighter\.(\w+)\]", ln)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r'sm4sh\s*=\s*\{\s*kind\s*=\s*"(\w+)"(.*)\}', ln)
        if m and cur:
            st = re.search(r'status\s*=\s*"(\w+)"', m.group(2))
            sp = re.search(r'specials\s*=\s*"(\w+)"', m.group(2))
            fighters.append({"id": cur, "kind": m.group(1), "line": i, "text": ln.strip(),
                             "status": st.group(1) if st else "-", "specials": sp.group(1) if sp else "-"})
    docs = {}
    for rel in DOCS:
        lines = _read(rel)
        docs[rel] = {"secs": md_sections(lines), "n": len(lines)}
    return {"stamp": _stamp(), "claims": toml_blocks(_read(SRC["claims"]), "claim"), "divs": toml_blocks(_read(SRC["divs"]), "divergence"),
            "arms": arms, "ult_blocks": ult, "fighters": fighters, "docs": docs}


def index():
    os.makedirs(CACHE_DIR, exist_ok=True)
    f = os.path.join(CACHE_DIR, HASH + ".json")
    try:
        d = json.load(open(f))
        if d.get("stamp") == _stamp():
            return d
    except (OSError, ValueError):
        pass
    d = build_index()
    json.dump(d, open(f, "w"))
    return d


def suite_lines_for(idx, name):
    """[(line number, text[:200])] of tools/suite.sh lines that name the scenario literally or by a case glob."""
    suite = _read(SRC["suite"])
    hit = {}
    ult = idx.get("ult_blocks", [])
    inult = lambda i: any(a <= i <= b for a, b in ult)
    lit = re.compile(r"(?<![A-Za-z0-9_])" + re.escape(name) + r"(?![A-Za-z0-9_])")
    for i, ln in enumerate(suite, 1):
        if lit.search(ln) and not inult(i):
            hit[i] = ln
    for a in idx["arms"]:
        if a["line"] not in hit and not inult(a["line"]) and any(fnmatch.fnmatchcase(name, q) for q in a["pats"] if q and q != "*"):
            hit[a["line"]] = suite[a["line"] - 1]
    return [(i, hit[i].strip()[:200]) for i in sorted(hit)]
