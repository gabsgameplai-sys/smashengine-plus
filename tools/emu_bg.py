"""emu_bg.py: start Cemu or Eden on macOS without taking the keyboard focus (tools/emu_match.py --headless / --shot-exit,
and research capture scripts). Neither has a headless mode, so each runs from an agent copy of itself (LSUIElement: no
Dock icon, never activated on launch) kept in the emulator build cache, launched with `open -g` (in the background; the
window still draws, behind the others, so Cemu's window capture works). Eden hidden (-j) crashes at its first frame, so
it isn't hidden. The copies are refreshed when the emulator's binary is newer; Eden's is re-signed ad hoc."""
import os, plistlib, shutil, subprocess, time

CACHE = os.path.join(os.environ.get('EMU_MATCH_CACHE', os.path.expandvars('$SM_CACHE_DIR/emu')), 'build')


def cemu_bundle():
    src = os.path.expanduser('~/emulator_codebases/cemu/bin')
    app = os.path.join(CACHE, 'CemuBG.app')
    mac = os.path.join(app, 'Contents/MacOS')
    exe = os.path.join(mac, 'Cemu_release')
    # (the cache volume is exFAT: a copy's mtime is truncated, so compare with a margin or every call re-copies the binary)
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(os.path.join(src, 'Cemu_release')) - 2:
        os.makedirs(mac, exist_ok=True)
        # (a new file renamed over the old one: copying into the running binary in place would kill a Cemu running from it)
        shutil.copy2(os.path.join(src, 'Cemu_release'), exe + '.new')
        os.replace(exe + '.new', exe)
        for d in ('resources', 'gameProfiles'):
            link = os.path.join(mac, d)
            if not os.path.islink(link):
                os.symlink(os.path.join(src, d), link)
        with open(os.path.join(app, 'Contents/Info.plist'), 'wb') as f:
            plistlib.dump({'CFBundleExecutable': 'Cemu_release', 'CFBundleIdentifier': 'local.smashengine.cemu-bg',
                           'CFBundleName': 'CemuBG', 'CFBundlePackageType': 'APPL', 'LSUIElement': True}, f)
        # a bundle whose Info.plist the signature does not seal fails to launch (launchd error 162): re-sign ad hoc, as Eden's copy is
        subprocess.run(['codesign', '--force', '--deep', '-s', '-', app], capture_output=True)
    return app


def _secs(t):
    """ps etime/time text ([[dd-]hh:]mm:ss[.cc]) -> seconds."""
    days, _, t = t.rpartition('-') if '-' in t else ('0', '', t)
    n = 0.0
    for part in t.split(':'):
        n = n * 60 + float(part)
    return n + 86400 * float(days or 0)


def live_procs(match):
    """(pid, command) of the running processes whose `ps` command line satisfies match(command), leaving out the stuck ones.
    A process wedged in the kernel (ps state U, or E: exiting) that was reparented to launchd is unkillable and never goes
    away (for example an emulator that hung in macOS's game-controller daemon); counting it would block every later run for
    good. 'Stuck' = state U/E, ppid 1, under 5 s of CPU, and older than a minute (so a fresh launch is not mistaken for one)."""
    out = subprocess.run(['ps', '-axo', 'pid=,ppid=,stat=,etime=,time=,command='], capture_output=True, text=True).stdout
    found = []
    for ln in out.splitlines():
        f = ln.split(None, 5)
        if len(f) < 6 or int(f[0]) == os.getpid() or not match(f[5]):
            continue
        try:
            stuck = f[1] == '1' and (f[2][:1] == 'U' or 'E' in f[2]) and _secs(f[4]) < 5 and _secs(f[3]) > 60
        except ValueError:
            stuck = False
        if not stuck:
            found.append((int(f[0]), f[5]))
    return found


def eden_procs():
    """(pid, command) of the live (not stuck) Eden processes: the installed app, the agent copy, a scratch build."""
    return live_procs(lambda c: os.path.basename(c.split(' -')[0]) == 'eden' or 'eden.app/Contents/MacOS/eden' in c
                      or 'EdenBG.app/Contents/MacOS/eden' in c)


def eden_running():
    """A live (not stuck) Eden on the SHARED profile (~/.local/share/eden: the owner's interactive Eden, a --bg or windowed
    probe run, an emu_match play session). Edens of the isolated slots (eden_slot_*) don't count: they share nothing."""
    slots = eden_slot_pids()
    return any(pid not in slots for pid, _ in eden_procs())


def launch(app, args, env, log, hidden):
    import fcntl
    os.makedirs(SLOT_LOCKS, exist_ok=True)
    # (one launch at a time: the new process is told apart by the pids before and after, so two launches of the same bundle
    # at once, e.g. the warm pool's, could take each other's pid)
    with open(os.path.join(SLOT_LOCKS, 'emu_bg.launch.lock'), 'w') as lk:
        fcntl.flock(lk, fcntl.LOCK_EX)
        return _launch(app, args, env, log, hidden)


def _launch(app, args, env, log, hidden):
    before = set(subprocess.run(['pgrep', '-f', app + '/Contents/MacOS/'], capture_output=True, text=True).stdout.split())
    cmd = ['open', '-g', '-n', '-o', log, '--stderr', log]
    if hidden:
        cmd.append('-j')
    for k, v in env.items():
        cmd += ['--env', f'{k}={v}']
    cmd += ['-a', app, '--args'] + args
    subprocess.run(cmd, check=True)
    for _ in range(100):
        now = set(subprocess.run(['pgrep', '-f', app + '/Contents/MacOS/'], capture_output=True, text=True).stdout.split())
        new = now - before
        if new:
            return int(sorted(new, key=int)[-1])
        time.sleep(0.1)
    return None


def alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def stop(pid, wait=30):
    t0 = time.time()
    while alive(pid) and time.time() - t0 < wait:
        time.sleep(0.2)
    if alive(pid):
        os.kill(pid, 15)
        time.sleep(1)
    if alive(pid):
        os.kill(pid, 9)


def eden_bundle():
    """A copy of Eden's bundle marked LSUIElement (an agent app: never in the Dock, never activated on launch)."""
    src = os.path.expanduser('~/emulator_codebases/eden/build/bin/eden.app')
    app = os.path.join(CACHE, 'EdenBG.app')
    exe_src, exe = os.path.join(src, 'Contents/MacOS/eden'), os.path.join(app, 'Contents/MacOS/eden')
    if not os.path.exists(exe) or os.path.getmtime(exe) < os.path.getmtime(exe_src):
        shutil.rmtree(app, ignore_errors=True)
        shutil.copytree(src, app, symlinks=True)
        pl = os.path.join(app, 'Contents/Info.plist')
        with open(pl, 'rb') as f:
            raw = f.read()
        info = plistlib.loads(raw[raw.find(b'<?xml'):] if b'<?xml' in raw else raw)   # (a licence comment before it)
        info['LSUIElement'] = True
        info['CFBundleExecutable'] = 'eden'   # (empty in Eden's: the bundle's name stands in)
        info['CFBundleIdentifier'] = info.get('CFBundleIdentifier', 'eden') + '.bg'
        with open(pl, 'wb') as f:
            plistlib.dump(info, f)
        subprocess.run(['codesign', '--force', '--deep', '-s', '-', app], capture_output=True)
    return app


class Proc:
    """A launched emulator as subprocess.Popen's callers use it (pid, poll, wait, terminate, kill)."""
    def __init__(self, pid):
        self.pid, self.returncode = pid, None

    def poll(self):
        if alive(self.pid):
            return None
        self.returncode = 0
        return 0

    def wait(self, timeout=None):
        t0 = time.time()
        while alive(self.pid):
            if timeout is not None and time.time() - t0 > timeout:
                import subprocess as sp
                raise sp.TimeoutExpired('emulator', timeout)
            time.sleep(0.2)
        self.returncode = 0
        return 0

    def terminate(self):
        if alive(self.pid):
            os.kill(self.pid, 15)

    def kill(self):
        if alive(self.pid):
            os.kill(self.pid, 9)


# ------------------------------------------------------------------ private, muted settings for traced runs
# probes/cemu/run_probe.py and probes/switch/run_probe.py --bg (tools/dev/smdev.py trace): the emulator runs from the
# agent copy above with a settings folder of its own (never the user's, nor emu_match's play settings), audio at
# volume 0 and the GameCube adapter left alone. The probe feeds every input, so no controller mapping matters.

def _xml_set(text, tag, value):
    import re
    return re.sub(rf"<{tag}>[^<]*</{tag}>", f"<{tag}>{value}</{tag}>", text, count=1)


def _ini_set(text, section, values):
    lines, out, i, found = text.splitlines(), [], 0, False
    while i < len(lines):
        out.append(lines[i])
        if lines[i].strip() == f"[{section}]":
            found, seen = True, set()
            i += 1
            while i < len(lines) and not lines[i].startswith("["):
                k = lines[i].split("=", 1)[0].strip()
                if k in values:
                    out.append(f"{k}={values[k]}")
                    seen.add(k)
                else:
                    out.append(lines[i])
                i += 1
            out += [f"{k}={v}" for k, v in values.items() if k not in seen]
            continue
        i += 1
    if not found:
        out += [f"[{section}]"] + [f"{k}={v}" for k, v in values.items()]
    return "\n".join(out) + "\n"


def cemu_trace_config():
    """CEMU_CONFIG_DIR for traced runs: a copy of emu_match's private Cemu settings (else the user's settings.xml), muted,
    windowed. Returns the folder."""
    root = os.path.dirname(CACHE)
    cfg = os.path.join(root, 'cemu-trace')
    settings = os.path.join(cfg, 'settings.xml')
    if not os.path.exists(settings):
        # settings.xml and the controller profiles only (never a keys.txt, nor anything else in the folder)
        src = os.path.join(root, 'cemu')
        os.makedirs(cfg, exist_ok=True)
        if os.path.exists(os.path.join(src, 'settings.xml')):
            shutil.copy(os.path.join(src, 'settings.xml'), settings)
            if os.path.isdir(os.path.join(src, 'controllerProfiles')):
                shutil.copytree(os.path.join(src, 'controllerProfiles'), os.path.join(cfg, 'controllerProfiles'), dirs_exist_ok=True)
        else:
            shutil.copy(os.path.expanduser('~/Library/Application Support/Cemu/settings.xml'), settings)
    with open(settings) as f:
        text = f.read()
    new = _xml_set(_xml_set(_xml_set(text, 'TVVolume', '0'), 'PadVolume', '0'), 'fullscreen', 'false')
    if new != text:
        with open(settings, 'w') as f:
            f.write(new)
    return cfg


def eden_trace_config():
    """XDG_CONFIG_HOME for traced runs: a copy of the user's qt-config.ini with audio muted at volume 0 on the user's own
    output engine (Eden's null sink stalls the match load) and no rumble. Returns the folder."""
    import re
    xdg = os.path.join(os.path.dirname(CACHE), 'eden-trace-config')
    ini = os.path.join(xdg, 'eden/qt-config.ini')
    user_ini = os.path.expanduser('~/.config/eden/qt-config.ini')
    if not os.path.exists(ini):
        os.makedirs(os.path.dirname(ini), exist_ok=True)
        shutil.copy(user_ini, ini)
    with open(ini) as f:
        text = f.read()
    with open(user_ini) as f:
        engine = re.search(r'^output_engine=(\d+)$', f.read(), re.M)
    text = _ini_set(text, 'Audio', {'output_engine\\default': 'false', 'output_engine': engine.group(1) if engine else '0',
                                    'volume\\default': 'false', 'volume': '0',
                                    'audio_muted\\default': 'false', 'audio_muted': 'true'})
    text = _ini_set(text, 'Controls', {'vibration_enabled\\default': 'false', 'vibration_enabled': 'false'})
    with open(ini, 'w') as f:
        f.write(text)
    return xdg


def eden_shaderdump_config():
    """XDG_CONFIG_HOME for a windowed (--bg) Eden that also dumps the SPIR-V of every shader it builds (gpu_log_shader_dumps):
    eden_trace_config's settings, one more key, in its own folder. Returns the folder."""
    src = eden_trace_config()
    xdg = os.path.join(os.path.dirname(CACHE), 'eden-shaderdump-config')
    ini = os.path.join(xdg, 'eden/qt-config.ini')
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(os.path.join(src, 'eden/qt-config.ini')) as f:
        text = f.read()
    text = _ini_set(text, 'Debugging', {'gpu_log_shader_dumps\\default': 'false', 'gpu_log_shader_dumps': 'true'})
    with open(ini, 'w') as f:
        f.write(text)
    return xdg


def eden_qt_headless_config(gpu=False):
    """XDG_CONFIG_HOME for the Qt Eden app run with QT_QPA_PLATFORM=offscreen (probes/switch/run_probe.py --headless): the settings
    of eden_trace_config (a muted copy of the user's qt-config.ini) with the null renderer backend and audio on SDL's sink
    (SDL_AUDIODRIVER=dummy) overridden. gpu=True (run_probe --headless --gpu): the Vulkan backend instead, for the probes build's
    window-less renderer (EDEN_HEADLESS_VK=1: a VK_EXT_headless_surface swapchain; draw log, screenshots). Returns the folder."""
    src = eden_trace_config()
    xdg = os.path.join(os.path.dirname(CACHE), 'eden-headless-qt-gpu' if gpu else 'eden-headless-qt')
    ini = os.path.join(xdg, 'eden/qt-config.ini')
    os.makedirs(os.path.dirname(ini), exist_ok=True)
    with open(os.path.join(src, 'eden/qt-config.ini')) as f:
        text = f.read()
    backend = 1 if gpu else 2   # Settings::RendererBackend::Vulkan / Null
    text = _ini_set(text, 'Renderer', {'backend\\default': 'false', 'backend': backend})
    text = _ini_set(text, 'Audio', {'output_engine\\default': 'false', 'output_engine': 2})
    with open(ini, 'w') as f:
        f.write(text)
    return xdg


# ------------------------------------------------------------------ isolated Eden slots (parallel headless runs)
# Every Eden run used to share one user profile (~/.local/share/eden: NAND, SD card, the probe's run folder, the installed
# plugin), so only one could run at a time, under the global lock /tmp/smashengine/eden.lock.d. A slot is a profile of its
# own: XDG_DATA_HOME / XDG_CONFIG_HOME / XDG_CACHE_HOME under SLOTS/<n>, the NAND an APFS clone of the shared one (cp -c:
# no data copied until a block is written), the keys folder a symlink to the shared one (never copied), its own SD card
# (plugins, smashprobe/run), load folder, shader cache, log and config, and the gdb stub on a port of its own. Each slot has
# a lock, /tmp/smashengine/eden.slot<n>.lock.d (the owner's pid, the Eden pid, a note), so up to EDEN_SLOTS runs (default
# 3, probes/switch/NOTES.md "Slots") go at once. The shared profile and its lock are untouched: the owner's interactive
# Eden and the runs on the shared profile (--bg, windowed, emu_match play mode) still keep to eden.lock.d, one at a time.

SHARED_EDEN = os.path.expanduser('~/.local/share/eden')
# (on the Data volume like the shared NAND, so the clone is a clone; the cache drive is exFAT and could not hold one)
SLOTS = os.environ.get('EDEN_SLOTS_DIR', os.path.expanduser('~/emulator_codebases/probe-build/switch/slots'))
SLOT_LOCKS = '/tmp/smashengine'
GLOBAL_LOCK = '/tmp/smashengine/eden.lock.d'
SLOT_SHADER_LAYOUT = 'own-1'   # a slot's pipeline cache: its own, started empty (eden_slot_prepare)


def eden_slot_count():
    """How many slots may run at once: EDEN_SLOTS (default 3; NOTES.md "Slots" has the measurement behind it)."""
    try:
        return max(1, int(os.environ.get('EDEN_SLOTS', '3')))
    except ValueError:
        return 3


def eden_slot_lock(n):
    return os.path.join(SLOT_LOCKS, f'eden.slot{n}.lock.d')


def _read_int(path):
    try:
        with open(path) as f:
            return int(f.read().split()[0])
    except (OSError, ValueError, IndexError):
        return None


def eden_slot_pids():
    """The Eden pids recorded by the slot locks that exist now."""
    pids = set()
    try:
        names = os.listdir(SLOT_LOCKS)
    except OSError:
        return pids
    for name in names:
        if name.startswith('eden.slot') and name.endswith('.lock.d'):
            pid = _read_int(os.path.join(SLOT_LOCKS, name, 'eden'))
            if pid:
                pids.add(pid)
    return pids


def _slot_stale(lock):
    """A slot lock whose owner is gone and whose Eden (if it recorded one) is gone too. A lock whose owner died while its Eden
    still runs stays taken: that Eden belongs to someone else's run, and only its starter may kill it."""
    owner = _read_int(os.path.join(lock, 'pid'))
    if owner is None:
        try:   # (being created this instant: give the owner a moment to write its pid)
            if time.time() - os.stat(lock).st_mtime < 10:
                return False
        except OSError:
            return False
    elif alive(owner):
        return False
    emu = _read_int(os.path.join(lock, 'eden')) or _read_int(os.path.join(lock, 'emu'))
    return not (emu and alive(emu))


def eden_slot_acquire(slot=None, wait=1800.0, note=''):
    """Take a free slot (or the given one), waiting up to `wait` seconds; returns its number, or None. The lock records this
    process as the owner; eden_slot_release frees it (a lock whose owner died is taken over once its Eden is gone too)."""
    want = [slot] if slot is not None else list(range(eden_slot_count()))
    return _slot_acquire(eden_slot_lock, want, wait, note, 'Eden')


def _slot_acquire(lock_of, want, wait, note, what):
    import sys
    os.makedirs(SLOT_LOCKS, exist_ok=True)
    t0, said = time.time(), False
    while True:
        for n in want:
            lock = lock_of(n)
            try:
                os.mkdir(lock)
            except FileExistsError:
                if not _slot_stale(lock):
                    continue
                shutil.rmtree(lock, ignore_errors=True)
                try:
                    os.mkdir(lock)
                except FileExistsError:
                    continue
            with open(os.path.join(lock, 'pid'), 'w') as f:
                f.write(f'{os.getpid()}\n')
            with open(os.path.join(lock, 'owner'), 'w') as f:
                f.write(f'{note or " ".join(sys.argv)[:300]}\n{time.strftime("%Y-%m-%d %H:%M:%S")}\n')
            return n
        if time.time() - t0 >= wait:
            return None
        if not said:
            print(f'emu_bg: {what} slot(s) {want} busy; waiting', flush=True)
            said = True
        time.sleep(2)


def eden_slot_set_pid(n, pid):
    """Record the slot's Eden pid in its lock (eden_running leaves it out; a dead owner's lock stays while it lives)."""
    with open(os.path.join(eden_slot_lock(n), 'eden'), 'w') as f:
        f.write(f'{pid}\n')


def eden_slot_release(n):
    lock = eden_slot_lock(n)
    if _read_int(os.path.join(lock, 'pid')) == os.getpid():
        shutil.rmtree(lock, ignore_errors=True)


def eden_slot_paths(n):
    root = os.path.join(SLOTS, str(n))
    data = os.path.join(root, 'data', 'eden')
    return {'root': root, 'xdg_data': os.path.join(root, 'data'), 'xdg_config': os.path.join(root, 'config'),
            'xdg_cache': os.path.join(root, 'cache'), 'eden': data, 'sd': os.path.join(data, 'sdmc'),
            'nand': os.path.join(data, 'nand'), 'load': os.path.join(data, 'load'), 'dump': os.path.join(data, 'dump'),
            'probe': os.path.join(data, 'sdmc', 'smashprobe'), 'gdb_port': 6581 + n}


def _nand_signature(nand):
    """The installed content of a NAND (title NCAs, system content): names, sizes, mtimes. Saves are left out (they change
    with play; run_probe restores the probe's save every run)."""
    sig = []
    for part in ('user/Contents', 'system/Contents'):
        for dp, _, fs in os.walk(os.path.join(nand, part)):
            for fn in fs:
                st = os.stat(os.path.join(dp, fn))
                sig.append(f'{os.path.relpath(os.path.join(dp, fn), nand)} {st.st_size} {int(st.st_mtime)}')
    return '\n'.join(sorted(sig))


def eden_slot_prepare(n):
    """Make slot n's profile ready (cheap when it already is). Returns eden_slot_paths(n)."""
    p = eden_slot_paths(n)
    for d in ('eden', 'xdg_cache', 'sd', 'load'):
        os.makedirs(p[d], exist_ok=True)
    os.makedirs(os.path.join(p['xdg_config'], 'eden'), exist_ok=True)
    keys = os.path.join(p['eden'], 'keys')
    if not os.path.islink(keys):   # the shared keys, by reference only (never copied)
        os.symlink(os.path.join(SHARED_EDEN, 'keys'), keys)
    master = os.path.join(SHARED_EDEN, 'nand')
    stamp = os.path.join(p['root'], 'nand.sig')
    sig = _nand_signature(master)
    try:
        with open(stamp) as f:
            current = f.read() == sig and os.path.isdir(p['nand'])
    except OSError:
        current = False
    if not current:
        shutil.rmtree(p['nand'], ignore_errors=True)
        subprocess.run(['cp', '-c', '-R', master, p['nand']], check=True)   # APFS clone: no data copied
        with open(stamp, 'w') as f:
            f.write(sig)
    # The pipeline cache (--gpu runs; the null renderer of the trace mode has none) is the slot's own and starts empty: Eden
    # builds every pipeline in it at boot, before the game starts, so the owner's 12232-pipeline cache cost each --gpu boot
    # 1.9 s with every cache warm and 65 s whenever the Metal compiler cache was cold for the executable (a new bundle path);
    # a slot's own cache holds what the probe scenarios draw (about 450 pipelines for a stage and two fighters: 0.3 s), and
    # a pipeline it lacks is built when first drawn (NOTES.md "Load time"). Slots made before that held a clone of the
    # owner's cache: dropped once (SLOT_SHADER_LAYOUT), under the slot lock the caller holds.
    shader = os.path.join(p['xdg_cache'], 'eden', 'shader')
    stamp = os.path.join(p['root'], 'shader.layout')
    try:
        with open(stamp) as f:
            layout = f.read().strip()
    except OSError:
        layout = None
    if layout != SLOT_SHADER_LAYOUT:
        shutil.rmtree(shader, ignore_errors=True)
        with open(stamp, 'w') as f:
            f.write(SLOT_SHADER_LAYOUT + '\n')
    return p


# ------------------------------------------------------------------ the playtest's warm pool (docs/PLAYTEST.md "Warm pool")
# Pooled Edens run in slots of their own, above the agents' trace slots (0 .. EDEN_SLOTS-1), so a warm pool never makes a trace
# run wait and the agents' runs never take a pool slot: EDEN_POOL_SLOT_BASE (default 3) and EDEN_POOL_SLOTS (default 3: the
# session's Eden and two warm ones). The stop line: a pooled Eden is started only with more than POOL_MIN_FREE_GB free on the
# slots' volume.

POOL_MIN_FREE_GB = 20


def eden_pool_slots():
    def env_int(k, d):
        try:
            return max(0, int(os.environ.get(k, d)))
        except ValueError:
            return d
    base = env_int('EDEN_POOL_SLOT_BASE', 3)
    return list(range(base, base + max(1, env_int('EDEN_POOL_SLOTS', 3))))


def eden_pool_disk_ok():
    """(ok, free GB) of the volume the slots live on."""
    os.makedirs(SLOTS, exist_ok=True)
    st = os.statvfs(SLOTS)
    free = st.f_bavail * st.f_frsize / 1e9
    return free > POOL_MIN_FREE_GB, free


# The window park's current form (probes/switch/eden-window-park.patch): shown invisible and inert. The first one (Eden 0cc075e)
# moved the window off screen, which macOS does not allow: it kept 40 points of it on the display (measured 2026-11-21).
WINDOW_PARK_MARK = 'probe: window parked invisible'


def eden_has_window_park(exe, current=False):
    """True when the Eden binary has the warm pool's window park (probes/switch/eden-window-park.patch: EDEN_PROBE_PARK_WINDOW and
    window.req); current: its present form (WINDOW_PARK_MARK), not the off-screen one."""
    cache = eden_has_window_park.__dict__.setdefault('cache', {})
    try:
        key = (exe, os.path.getmtime(exe))
    except OSError:
        return False
    if key not in cache:
        with open(exe, 'rb') as f:
            data = f.read()
        cache[key] = (b'EDEN_PROBE_PARK_WINDOW' in data, WINDOW_PARK_MARK.encode() in data)
    return cache[key][1 if current else 0]


def eden_pool_bundle():
    """(bundle, why) for a windowed pooled Eden: an agent copy (LSUIElement, launched with `open -g`: never activated, no Dock
    icon) whose binary has the window park; each slot runs from its own copy of it (eden_pool_slot_bundle). EDEN_POOL_BUNDLE
    when set (tests, a bundle built with build_pool_eden.py --out), else EdenBG.app once eden.app has the current park
    (Eden's probes branch), else EdenPool.app (probes/switch/build_pool_eden.py); (None, why) when none has a park. `why` is
    also set for a bundle with the old, off-screen park (usable, but macOS keeps a strip of it on the display)."""
    src = os.path.expanduser('~/emulator_codebases/eden/build/bin/eden.app/Contents/MacOS/eden')
    rebuild = 'run probes/switch/build_pool_eden.py once the pool is stopped (or rebuild eden.app from the probes branch)'
    if os.environ.get('EDEN_POOL_BUNDLE'):
        app = os.environ['EDEN_POOL_BUNDLE']
        exe = os.path.join(app, 'Contents/MacOS/eden')
        if not eden_has_window_park(exe):
            return None, f'EDEN_POOL_BUNDLE {app} has no window park'
        return app, '' if eden_has_window_park(exe, current=True) else f'{app} has the old off-screen window park'
    if eden_has_window_park(src, current=True):
        return eden_bundle(), ''
    app = os.path.join(CACHE, 'EdenPool.app')
    exe = os.path.join(app, 'Contents/MacOS/eden')
    if not eden_has_window_park(exe):
        return None, 'no Eden with the window park: ' + rebuild
    if not eden_has_window_park(exe, current=True):
        return app, 'EdenPool.app has the old off-screen window park (macOS keeps a strip of the window on the display): ' + rebuild
    if os.path.getmtime(exe) < os.path.getmtime(src) - 2:
        return app, 'EdenPool.app is older than eden.app: ' + rebuild
    return app, ''


def eden_pool_slot_bundle(n, base):
    """The bundle a windowed pooled Eden of slot n runs from: a copy of `base` (eden_pool_bundle's) of the slot's own, at a
    path that never changes (CACHE/EdenPool-slot<n>.app) and with a bundle identifier of its own (<base id>.slot<n>).
    macOS's Metal compiler cache lives per bundle identifier ($(getconf DARWIN_USER_CACHE_DIR)/<id>/com.apple.metal) and a
    second process of the same identifier running at the same time gets a second cache file of its own (functions1.data,
    libraries1.data, ...), cold the first time: with one bundle for the whole pool, which file a boot got depended on how many
    pooled Edens were up, and each got rebuilt (65 s or more per boot, probes/switch/NOTES.md "Warm pool"). One identifier
    per slot (a slot runs one Eden at a time, under its lock) keeps every slot on one cache that stays warm. Refreshed only
    when base's binary changes (same path: the cache stays warm across a rebuild, NOTES.md "Load time"); the caller holds the
    slot's lock, so no Eden runs from it while it is replaced."""
    app = os.path.join(CACHE, f'EdenPool-slot{n}.app')
    src_exe, exe = os.path.join(base, 'Contents/MacOS/eden'), os.path.join(app, 'Contents/MacOS/eden')

    def stamp(p):
        st = os.stat(p)
        return f'{st.st_size} {int(st.st_mtime)}'
    mark = app[:-4] + '.base'   # (beside the bundle: a file inside it would break its signature)
    try:
        with open(mark) as f:
            current = f.read() == stamp(src_exe) and os.path.exists(exe)
    except OSError:
        current = False
    if current:
        return app
    tmp = app + '.new'
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(base, tmp, symlinks=True)
    pl = os.path.join(tmp, 'Contents/Info.plist')
    with open(pl, 'rb') as f:
        raw = f.read()
    info = plistlib.loads(raw[raw.find(b'<?xml'):] if b'<?xml' in raw else raw)
    ident = info.get('CFBundleIdentifier', 'eden')
    for suffix in ('.bg', '.pool'):
        if ident.endswith(suffix):
            ident = ident[:-len(suffix)]
    info.update(LSUIElement=True, CFBundleExecutable='eden', CFBundleIdentifier=f'{ident}.pool.slot{n}')
    with open(pl, 'wb') as f:
        plistlib.dump(info, f)
    subprocess.run(['codesign', '--force', '--deep', '-s', '-', tmp], capture_output=True)
    shutil.rmtree(app, ignore_errors=True)
    os.rename(tmp, app)
    with open(mark, 'w') as f:
        f.write(stamp(src_exe))
    try:   # (a new binary: its Metal cache is taken as cold until a boot has built the pipelines again)
        os.remove(_metal_mark(n))
    except OSError:
        pass
    return app


def _metal_mark(n):
    return os.path.join(eden_slot_paths(n)['root'], 'metal.warm')


def eden_pool_metal_warm(n, app, mark=False):
    """Whether slot n's windowed Eden (bundle `app`, eden_pool_slot_bundle) has booted far enough to build every pipeline of its
    cache, i.e. macOS's Metal compiler cache for its bundle is warm (a boot then reaches the match in 15-20 s; the first takes
    65-110 s more). mark=True records that it has (tools/emu_match.py --park, once the plugin is in: the pipelines come first)."""
    path = _metal_mark(n)
    if mark:
        with open(path, 'w') as f:
            f.write(app + '\n')
        return True
    try:
        with open(path) as f:
            return f.read().strip() == app
    except OSError:
        return False


def eden_pool_seed_shaders(n):
    """A windowed pool slot plays with the owner's pipeline cache (a copy of the shared profile's vulkan.bin and the driver's
    vulkan_pipelines.bin, when the slot's is smaller): a slot's own starts empty and would build every pipeline while the owner
    plays (stutter). The copy is read from the cache files only; the boot then builds them all (1.9 s warm, NOTES.md "Load
    time"), which the pool hides."""
    src = os.path.join(os.path.expanduser('~/.cache'), 'eden', 'shader', '01006a800016e000')
    dst = os.path.join(eden_slot_paths(n)['xdg_cache'], 'eden', 'shader', '01006a800016e000')
    copied = []
    for name in ('vulkan.bin', 'vulkan_pipelines.bin'):
        s, d = os.path.join(src, name), os.path.join(dst, name)
        try:
            if os.path.getsize(s) > (os.path.getsize(d) if os.path.exists(d) else -1):
                os.makedirs(dst, exist_ok=True)
                shutil.copyfile(s, d + '.tmp')
                os.replace(d + '.tmp', d)
                copied.append(name)
        except OSError:
            pass
    return copied


def eden_has_fast(exe):
    """True when the Eden binary has the probes branch's trace mode and paced null audio sink (EDEN_TRACE_FAST, 2026-11-19);
    an older build stalls the match load on the null sink, so its runs keep SDL's dummy driver."""
    cache = eden_has_fast.__dict__.setdefault('cache', {})
    try:
        key = (exe, os.path.getmtime(exe))
    except OSError:
        return False
    if key not in cache:
        with open(exe, 'rb') as f:
            cache[key] = b'EDEN_TRACE_FAST' in f.read()
    return cache[key]


def eden_slot_config(n, gpu=False, fast=True, extra=None):
    """XDG_CONFIG_HOME of slot n: eden_qt_headless_config's settings (a muted copy of the user's qt-config.ini) with the slot's
    own NAND / SD / load / dump folders, no Vulkan check, no cemuhook client; with fast (a build that has it: eden_has_fast)
    the probes build's paced null audio sink (no SDL: nothing can sound), and without gpu also the null renderer and no frame
    limiter (EDEN_TRACE_FAST forces the same at boot). gpu: the Vulkan backend, the frame limiter on (screenshots and the draw
    log keep their timing). extra: {section: {key: value}} more settings (the gdb stub, shader dumps). Returns the folder."""
    p = eden_slot_paths(n)
    with open(os.path.join(eden_qt_headless_config(gpu=gpu), 'eden/qt-config.ini')) as f:
        text = f.read()
    dirs = {}
    for k in ('nand', 'sdmc', 'load', 'dump'):
        dirs[f'{k}_directory\\default'] = 'false'
        dirs[f'{k}_directory'] = p['sd'] if k == 'sdmc' else p[k]
    text = _ini_set(text, 'Data%20Storage', dirs)
    text = _ini_set(text, 'Debugging', {'perform_vulkan_check\\default': 'false', 'perform_vulkan_check': 'false'})
    text = _ini_set(text, 'Controls', {'enable_udp_controller\\default': 'false', 'enable_udp_controller': 'false'})
    if fast:
        text = _ini_set(text, 'Audio', {'output_engine\\default': 'false', 'output_engine': 3})   # AudioEngine::Null
        if not gpu:
            text = _ini_set(text, 'Core', {'use_speed_limit\\default': 'false', 'use_speed_limit': 'false'})
    for section, values in (extra or {}).items():
        text = _ini_set(text, section, values)
    with open(os.path.join(p['xdg_config'], 'eden/qt-config.ini'), 'w') as f:
        f.write(text)
    return p['xdg_config']


def eden_slot_env(n, gpu=False, fast=True, extra=None):
    """Environment for a headless (offscreen Qt) Eden on slot n: the slot's XDG folders and probe folder, no GameCube adapter,
    SDL's dummy audio driver should anything still open SDL audio, EDEN_TRACE_FAST when fast and not gpu."""
    p = eden_slot_paths(n)
    env = {'XDG_DATA_HOME': p['xdg_data'], 'XDG_CACHE_HOME': p['xdg_cache'],
           'XDG_CONFIG_HOME': eden_slot_config(n, gpu=gpu, fast=fast, extra=extra), 'EDEN_PROBE_DIR': p['probe'],
           'EDEN_NO_GC_ADAPTER': '1', 'SDL_JOYSTICK_HIDAPI': '0', 'SDL_AUDIODRIVER': 'dummy', 'QT_QPA_PLATFORM': 'offscreen'}
    if fast and not gpu:
        env['EDEN_TRACE_FAST'] = '1'
    return env


# ------------------------------------------------------------------ Smash 4's warm pool (Cemu; docs/PLAYTEST.md "Warm pool")
# A pooled Cemu runs in a slot of its own: its own settings (CEMU_CONFIG_DIR), user folder (CEMU_USER_DIR: a copy of the
# owner's mlc01, so no save file is written by two Cemus at once; log.txt, the title list) and cache folder (CEMU_CACHE_DIR:
# the shader and pipeline caches, which two Cemus on one folder corrupt, probes/cemu/ADDRESSES.md), and runs from a bundle of
# its own (CemuPool-slot<n>.app, its own Metal compiler cache as Eden's pool slots have). Slots CEMU_POOL_SLOT_BASE (default 0)
# .. + CEMU_POOL_SLOTS (default 3: the session's Cemu and up to two warm ones, the launcher keeping one warm by default; each
# holds about 1.6 GB, probes/cemu/ADDRESSES.md "Warm pool"). Their Cemus share nothing with the owner's Cemu or the agents' trace runs, so tools/cemulock.py leaves them out.

CEMU_POOL_ROOT = os.environ.get('CEMU_POOL_DIR', os.path.join(os.path.dirname(CACHE), 'cemupool'))
CEMU_USER = os.path.expanduser('~/Library/Application Support/Cemu')
CEMU_SHARED_CACHE = os.path.expanduser('~/Library/Caches/Cemu')


def cemu_pool_slots():
    def env_int(k, d):
        try:
            return max(0, int(os.environ.get(k, d)))
        except ValueError:
            return d
    base = env_int('CEMU_POOL_SLOT_BASE', 0)
    return list(range(base, base + max(1, env_int('CEMU_POOL_SLOTS', 3))))


def cemu_slot_lock(n):
    return os.path.join(SLOT_LOCKS, f'cemu.pool{n}.lock.d')


def cemu_slot_acquire(slots, wait=20.0, note=''):
    """Take the first free pool slot of `slots`, waiting up to `wait` seconds; its number, or None."""
    return _slot_acquire(cemu_slot_lock, list(slots), wait, note, 'Cemu pool')


def cemu_slot_set_pid(n, pid):
    with open(os.path.join(cemu_slot_lock(n), 'emu'), 'w') as f:
        f.write(f'{pid}\n')


def cemu_slot_release(n):
    lock = cemu_slot_lock(n)
    if _read_int(os.path.join(lock, 'pid')) == os.getpid():
        shutil.rmtree(lock, ignore_errors=True)


def cemu_slot_pids():
    """The Cemu pids the pool slots' locks record now."""
    pids = set()
    try:
        names = os.listdir(SLOT_LOCKS)
    except OSError:
        return pids
    for name in names:
        if name.startswith('cemu.pool') and name.endswith('.lock.d'):
            pid = _read_int(os.path.join(SLOT_LOCKS, name, 'emu'))
            if pid:
                pids.add(pid)
    return pids


def cemu_slot_paths(n):
    root = os.path.join(CEMU_POOL_ROOT, f'slot{n}')
    return {'root': root, 'config': os.path.join(root, 'config'), 'user': os.path.join(root, 'user'),
            'cache': os.path.join(root, 'cache'), 'probe': os.path.join(root, 'probe'), 'cwd': os.path.join(root, 'cwd')}


def cemu_slot_prepare(n):
    """Make pool slot n's folders ready (the caller holds its lock): the owner's mlc01 and sdcard copied in (saves and system
    files, a few MB; refreshed every boot, so a pooled session starts from the owner's save as a cold one does; without the SD
    card's album file Smash 4 never gets past its boot scenes), the probe folder emptied. Never keys or anything else of the
    owner's user folder. Returns cemu_slot_paths(n)."""
    p = cemu_slot_paths(n)
    for d in ('config', 'user', 'cache', 'cwd'):
        os.makedirs(p[d], exist_ok=True)
    shutil.rmtree(p['probe'], ignore_errors=True)
    os.makedirs(p['probe'])
    for d in ('mlc01', 'sdcard'):
        src = os.path.join(CEMU_USER, d)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(p['user'], d), dirs_exist_ok=True)
    return p


def cemu_shared_running():
    """A Cemu on the shared folders (the owner's, a trace run, a cold playtest session): not one of the pool slots'."""
    import cemulock
    slots = cemu_slot_pids()
    return [pid for pid in cemulock.cemu_processes() if pid not in slots]


def cemu_pool_seed_shaders(n):
    """Slot n's shader caches seeded from the shared ones (~/Library/Caches/Cemu/shaderCache: transferable/ and precompiled/),
    each file copied when the shared one is larger, so a pooled boot loads what the owner's Cemu has compiled instead of
    compiling it while the owner plays. Skipped while a Cemu on the shared folders runs (it may be writing them). The names
    copied."""
    if cemu_shared_running():
        return []
    copied = []
    for sub in ('transferable', 'precompiled'):
        sd = os.path.join(CEMU_SHARED_CACHE, 'shaderCache', sub)
        dd = os.path.join(cemu_slot_paths(n)['cache'], 'shaderCache', sub)
        try:
            names = os.listdir(sd)
        except OSError:
            continue
        for name in names:
            s, d = os.path.join(sd, name), os.path.join(dd, name)
            if not name.endswith('.bin'):
                continue
            try:
                if os.path.getsize(s) > (os.path.getsize(d) if os.path.exists(d) else -1):
                    os.makedirs(dd, exist_ok=True)
                    shutil.copyfile(s, d + '.tmp')
                    os.replace(d + '.tmp', d)
                    copied.append(f'{sub}/{name}')
            except OSError:
                pass
    return copied


def cemu_pool_recover_cache(n):
    """Slot n's pipeline caches moved aside (a killed boot can leave them corrupt, and Cemu then hangs before the title):
    the names moved."""
    moved = []
    d = os.path.join(cemu_slot_paths(n)['cache'], 'shaderCache', 'transferable')
    for name in (os.listdir(d) if os.path.isdir(d) else []):
        if name.endswith('_vkpipeline.bin'):
            os.replace(os.path.join(d, name), os.path.join(d, name + '.corrupt-' + time.strftime('%Y%m%d-%H%M%S')))
            moved.append(name)
    return moved


def cemu_pool_slot_bundle(n):
    """The bundle pool slot n's Cemu runs from: a copy of the agent copy (cemu_bundle: LSUIElement, launched with `open -g`)
    with a bundle identifier of its own (local.smashengine.cemu-pool.slot<n>) at a path that never changes, so each slot keeps
    one Metal compiler cache of its own warm (eden_pool_slot_bundle says why). Refreshed when Cemu's binary changes."""
    base = cemu_bundle()
    app = os.path.join(CACHE, f'CemuPool-slot{n}.app')
    mac = os.path.join(app, 'Contents/MacOS')
    exe, src = os.path.join(mac, 'Cemu_release'), os.path.join(base, 'Contents/MacOS/Cemu_release')
    plist = os.path.join(app, 'Contents/Info.plist')
    # LSUIElement: no Dock icon while parked (the probe also makes it a prohibited app at once, and the probes build skips
    # wx's activation at launch, so a booting pool Cemu never takes the front). The go (CEMU_PROBE_WINDOW_REQ "show") makes
    # it a regular app like a cold Cemu: Dock icon, app switcher, its window stays on screen when unfocused. Not
    # LSBackgroundOnly: it did nothing the probe doesn't, and a cold Cemu isn't one.
    info = {'CFBundleExecutable': 'Cemu_release', 'CFBundleIdentifier': f'local.smashengine.cemu-pool.slot{n}',
            'CFBundleName': f'CemuPool{n}', 'CFBundlePackageType': 'APPL', 'LSUIElement': True}
    try:
        with open(plist, 'rb') as f:
            same_info = plistlib.load(f) == info
    except (OSError, plistlib.InvalidFileException):
        same_info = False
    if os.path.exists(exe) and os.path.getmtime(exe) >= os.path.getmtime(src) - 2 and same_info:
        return app
    os.makedirs(mac, exist_ok=True)
    if not (os.path.exists(exe) and os.path.getmtime(exe) >= os.path.getmtime(src) - 2):
        shutil.copy2(src, exe + '.new')
        os.replace(exe + '.new', exe)
    for d in ('resources', 'gameProfiles'):
        link = os.path.join(mac, d)
        if not os.path.islink(link):
            os.symlink(os.readlink(os.path.join(base, 'Contents/MacOS', d)), link)
    with open(plist, 'wb') as f:
        plistlib.dump(info, f)
    subprocess.run(['codesign', '--force', '--deep', '-s', '-', app], capture_output=True)
    return app


def cemu_has_pool(exe):
    """True when the Cemu binary has what the pool needs from the probes branch (CEMU_USER_DIR, CEMU_MUTE_REQ,
    CEMU_PROBE_WINDOW_REQ, CEMU_GPU_IDLE_NAP, CEMU_DSU_KEEPALIVE)."""
    cache = cemu_has_pool.__dict__.setdefault('cache', {})
    try:
        key = (exe, os.path.getmtime(exe))
        if key not in cache:
            with open(exe, 'rb') as f:
                data = f.read()
            cache[key] = all(k in data for k in (b'CEMU_USER_DIR', b'CEMU_MUTE_REQ', b'CEMU_PROBE_WINDOW_REQ', b'CEMU_GPU_IDLE_NAP',
                                                       b'CEMU_DSU_KEEPALIVE'))
    except OSError:
        return False
    return cache[key]


def cemu_pool_disk_ok():
    """(ok, free GB) of the volume the Cemu pool slots live on."""
    os.makedirs(CEMU_POOL_ROOT, exist_ok=True)
    st = os.statvfs(CEMU_POOL_ROOT)
    free = st.f_bavail * st.f_frsize / 1e9
    return free > POOL_MIN_FREE_GB, free
