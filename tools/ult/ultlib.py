"""Shared helpers of tools/ult: repo root, the cached index of claims / divergences / status_interpreter.md sections /
suite.sh case lines / scenarios. The cache lives in /tmp/smashengine/ultinfo/<root hash>.json (never in the repo) and is
rebuilt when any source file's mtime or size changes."""
import fnmatch, hashlib, json, os, re

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.realpath(__file__)), "..", ".."))
SRC = {
    "claims": "research/ultimate/claims.toml",
    "divs": "research/ultimate/divergences.toml",
    "interp": "research/ultimate/status_interpreter.md",
    "suite": "tools/suite.sh",
    "fighters": "data/fighters.toml",
}
CACHE_DIR = "/tmp/smashengine/ultinfo"


def p(rel):
    return os.path.join(ROOT, rel)


def scenarios():
    d = p("tests/ultimate")
    return sorted(f[:-4] for f in os.listdir(d) if f.endswith(".txt"))


def _stamp():
    parts = []
    for rel in SRC.values():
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


def _toml_blocks(lines, header):
    """[(first line number, {key: value-text})] of the [[header]] tables; values are the raw text after '=' (strings unquoted)."""
    out, cur = [], None
    for i, ln in enumerate(lines, 1):
        if ln.startswith("[["):
            cur = {"_line": i}
            out.append(cur) if ln.strip() == f"[[{header}]]" else None
            if ln.strip() != f"[[{header}]]":
                cur = None
            continue
        if cur is None:
            continue
        m = re.match(r'(\w+)\s*=\s*(.*)$', ln)
        if m:
            v = m.group(2).strip()
            if v.startswith('"') and v.endswith('"') and len(v) >= 2:
                v = v[1:-1].replace('\\"', '"')
            cur[m.group(1)] = v
    return out


def _sections(lines):
    out = []
    for i, ln in enumerate(lines, 1):
        m = re.match(r"##\s+(\S+?)\.?\s+(.*)$", ln)
        if m and ln.startswith("## "):
            out.append({"line": i, "num": m.group(1), "title": m.group(2)})
    for k, s in enumerate(out):
        s["end"] = out[k + 1]["line"] - 1 if k + 1 < len(out) else len(lines)
    return out


def build_index():
    suite = _read(SRC["suite"])
    claims = _toml_blocks(_read(SRC["claims"]), "claim")
    divs = _toml_blocks(_read(SRC["divs"]), "divergence")
    interp = _read(SRC["interp"])
    secs = _sections(interp)
    names = scenarios()
    nameset = set(names)
    word = re.compile(r"[a-z][a-z0-9_]{3,}")
    for s in secs:
        seen = []
        for ln in interp[s["line"] - 1:s["end"]]:
            for w in word.findall(ln):
                if w in nameset and w not in seen:
                    seen.append(w)
        s["scen"] = seen
    # suite.sh case arms: "pat|pat) ..." lines (the DIFFX arms and the skip arms)
    arms = []
    for i, ln in enumerate(suite, 1):
        m = re.match(r"\s*([A-Za-z0-9_*?|\-\[\]]+)\)", ln)
        if m and ("DIFFX" in ln or "continue" in ln or "SX=" in ln):
            arms.append({"line": i, "pats": m.group(1).split("|"), "skip": "continue" in ln and "DIFFX" not in ln})
        # 'case $n in a|b|c) continue ;; esac' on one line
        m2 = re.match(r"\s*case \$n in (.*?)\) continue ;; esac", ln)
        if m2:
            arms.append({"line": i, "pats": m2.group(1).split("|"), "skip": True})
    fighters = []
    cur = None
    for i, ln in enumerate(_read(SRC["fighters"]), 1):
        m = re.match(r"\[fighter\.(\w+)\]", ln)
        if m:
            cur = m.group(1)
            continue
        m = re.match(r'ultimate\s*=\s*\{\s*kind\s*=\s*"(\w+)"', ln)
        if m and cur:
            fighters.append({"id": cur, "kind": m.group(1), "line": i, "text": ln.strip()})
    return {"stamp": _stamp(), "claims": claims, "divs": divs, "secs": secs, "arms": arms, "fighters": fighters, "n_interp": len(interp)}


def index():
    os.makedirs(CACHE_DIR, exist_ok=True)
    f = os.path.join(CACHE_DIR, hashlib.md5(ROOT.encode()).hexdigest()[:8] + ".json")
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
    lit = re.compile(r"(?<![A-Za-z0-9_])" + re.escape(name) + r"(?![A-Za-z0-9_])")
    for i, ln in enumerate(suite, 1):
        if lit.search(ln):
            hit[i] = ln
    for a in idx["arms"]:
        if a["line"] not in hit and any(fnmatch.fnmatchcase(name, q) for q in a["pats"] if q and q != "*"):
            hit[a["line"]] = suite[a["line"] - 1]
    return [(i, hit[i].strip()[:200]) for i in sorted(hit)]


def toc_lines(idx):
    out = []
    secs = idx["secs"]
    seen = {}
    notes = []
    prev = None
    for s in secs:
        m = re.match(r"(\d+)([a-z]?)$", s["num"])
        key = (int(m.group(1)), m.group(2)) if m else None
        if s["num"] in seen:
            notes.append(f"duplicate number {s['num']} at lines {seen[s['num']]} and {s['line']}")
        seen[s["num"]] = s["line"]
        if key and prev and key < prev:
            notes.append(f"out of order: {s['num']} (line {s['line']}) after {prev[0]}{prev[1]}")
        if key:
            prev = key
        sc = s["scen"]
        out.append(f"{s['line']:>5}-{s['end']:<5} {s['num']:>5}  {s['title'][:62]:62}  {len(sc):>3} scen" + (": " + ", ".join(sc[:2]) if sc else ""))
    out.append(f"{len(secs)} sections, {idx['n_interp']} lines." + ("" if not notes else " Notes: " + "; ".join(notes[:10])))
    return out
