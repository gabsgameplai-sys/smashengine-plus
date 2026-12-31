#!/usr/bin/env python3
"""One Cemu at a time: the lock directory, the "is any Cemu running" check and the shader-cache recovery.

Parallel Cemu runs share ~/Library/Caches/Cemu/shaderCache/transferable/*_vkpipeline.bin and can corrupt it
(probes/cemu/ADDRESSES.md, "Running several probes at once"). Like Eden's lock (tools/ult/edenwait), a run takes
the directory /tmp/smashengine/cemu.lock.d (mkdir is the atomic test), holds it for the launch only and removes
it afterwards, also on failure. The directory holds `owner` (pid and command of the taker); a lock whose owner
pid is gone is stale and is removed. Since another user of the machine may run a Cemu of their own without the
lock, `wait_idle` also waits for no Cemu process to exist (a Cemu this tool did not start is never killed).

As a library (probes/cemu/run_probe.py, probes/cemu/dev.py):
    import cemulock
    with cemulock.held("run_probe fox proj_laser_hit"):
        ...launch Cemu, wait for it...
    cemulock.recover_shader_cache(log_text)   # after a run whose log says the pipeline cache is corrupted
"""
import contextlib
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
LOCK = "/tmp/smashengine/cemu.lock.d"
CACHE = os.environ.get("CEMU_SHADER_CACHE_DIR") or os.path.expanduser("~/Library/Caches/Cemu/shaderCache/transferable")
CORRUPT_MARKERS = ("Cached Vulkan pipeline corrupted", "pipeline cache corrupted")


def _pid_alive(pid):
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


def owner():
    """(pid, text) of the lock's owner, or (None, '')."""
    try:
        t = open(os.path.join(LOCK, "owner")).read().strip()
    except OSError:
        return None, ""
    try:
        return int(t.split()[0]), t
    except (ValueError, IndexError):
        return None, t


def info():
    st = os.stat(LOCK)
    age = int(time.time() - st.st_mtime)
    return f"held, age {age}s ({age // 60} min), owner {owner()[1]!r}"


def _clear_stale():
    pid, _ = owner()
    if pid is not None and not _pid_alive(pid):
        subprocess.run(["rm", "-rf", LOCK])
        return True
    return False


def cemu_processes():
    """PIDs of running Cemu processes (Cemu.app, the bin/Cemu_release build, the CemuBG agent copy). Processes stuck in the
    kernel (state U/E, reparented to launchd, no CPU: unkillable, see emu_bg.live_procs) are not counted."""
    import emu_bg

    def is_cemu(c):
        # a run_probe.py waiting for the lock carries `--cemu .../Cemu_release` in its arguments: with several queued
        # runs each counted the others as a running Cemu and none ever started (S4-25). Only the executable counts.
        # and a shell's command line can name Cemu in its text (an agent's script: `# ... Cemu frames (hidden ...`), which held every
        # queued run back while no Cemu ran (PT1219): only the executable's own path is read
        # (the executable: the line up to its first option, so a path with spaces still counts)
        exe = re.split(r"\s-", c, maxsplit=1)[0]
        if "python" in exe.split(None, 1)[0].lower():
            return False
        if os.path.basename(c.split(None, 1)[0]) in ("zsh", "bash", "sh", "-zsh", "-bash"):   # (a shell naming Cemu in its text: S4P-FX)
            return False
        if "/CemuPool-slot" in exe:   # (the playtest's warm pool: its own settings, user and cache folders; tools/emu_bg.py)
            return False
        return re.search(r"Cemu(_release)?\)?\s*$|Contents/MacOS/Cemu", exe) is not None
    return [pid for pid, cmd in emu_bg.live_procs(is_cemu)]


def take(owner_text, wait_s=2400):
    """Take the lock (waiting up to wait_s seconds); True on success."""
    t0 = time.time()
    os.makedirs(os.path.dirname(LOCK), exist_ok=True)
    while True:
        try:
            os.mkdir(LOCK)
            with open(os.path.join(LOCK, "owner"), "w") as f:
                f.write(f"{os.getpid()} {owner_text}\n")
            return True
        except FileExistsError:
            if _clear_stale():
                continue
            if time.time() - t0 > wait_s:
                return False
            time.sleep(0.5)


def release():
    subprocess.run(["rm", "-rf", LOCK])


def wait_idle(wait_s=2400):
    """Wait until no Cemu process exists (a user's own Cemu, or a run that skipped the lock)."""
    t0 = time.time()
    while cemu_processes():
        if time.time() - t0 > wait_s:
            return False
        time.sleep(1)
    return True


@contextlib.contextmanager
def held(owner_text, wait_s=2400):
    """Lock held and no foreign Cemu running, for the with-block. Raises SystemExit when Cemu stays busy."""
    t0 = time.time()
    while True:
        if not take(owner_text, max(0, wait_s - (time.time() - t0))):
            sys.exit("cemulock: Cemu is busy (lock held: %s)" % (info() if os.path.exists(LOCK) else "?"))
        if not cemu_processes():
            break
        # a Cemu this lock does not know (the user's): give the lock back while waiting, then retry
        release()
        if time.time() - t0 > wait_s:
            sys.exit("cemulock: a Cemu process (pid %s) is running and was not started by this tool; not touching it"
                     % cemu_processes())
        time.sleep(2)
    try:
        yield
    finally:
        release()
        time.sleep(0.2)


def _front():
    """(asn, bundle id) of the frontmost app, or (None, None)."""
    out = subprocess.run(["lsappinfo", "front"], capture_output=True, text=True).stdout.strip()
    if not out:
        return None, None
    bid = subprocess.run(["lsappinfo", "info", "-only", "bundleid", out], capture_output=True, text=True).stdout
    return out, (bid.split("=")[-1].strip().strip('"') if "=" in bid else None)


class FocusGuard:
    """Cemu (even the LSUIElement copy launched with `open -g`) makes itself the frontmost app for 0.4-5 s while it starts,
    which would take the keyboard from whoever is typing. This hands the focus straight back to the app that had it (`open -b`
    of its bundle id: it only re-activates, nothing else changes). Use as a context manager around the launch and the wait."""

    def __init__(self, bundle="local.smashengine.cemu-bg", seconds=25):
        self.bundle, self.seconds, self.stop = bundle, seconds, False
        self.prev = _front()[1]
        self.gives_back = 0

    def _run(self):
        t0 = time.time()
        while not self.stop and time.time() - t0 < self.seconds:
            asn, bid = _front()
            if bid == self.bundle and self.prev and self.prev != self.bundle:
                subprocess.run(["open", "-b", self.prev], capture_output=True)
                self.gives_back += 1
            time.sleep(0.02)

    def __enter__(self):
        import threading
        self.t = threading.Thread(target=self._run, daemon=True)
        self.t.start()
        return self

    def __exit__(self, *a):
        self.stop = True
        self.t.join(timeout=2)


def log_corrupt(log_text):
    return any(m in log_text for m in CORRUPT_MARKERS)


def recover_shader_cache(log_text=None):
    """If the log (or, without one, nothing) shows the pipeline cache is corrupted, move the *_vkpipeline.bin files aside
    (Cemu rebuilds them). Returns the list of moved files. Call with the lock held."""
    if log_text is not None and not log_corrupt(log_text):
        return []
    moved = []
    if os.path.isdir(CACHE):
        stamp = time.strftime("%Y%m%d-%H%M%S")
        for fn in os.listdir(CACHE):
            if fn.endswith("_vkpipeline.bin"):
                src = os.path.join(CACHE, fn)
                dst = src + ".corrupt-" + stamp
                os.rename(src, dst)
                moved.append(dst)
    return moved


def main():
    a = sys.argv[1:]
    if "-h" in a or "--help" in a:
        print(__doc__)
        return 0
    return 0


if __name__ == "__main__":
    sys.exit(main())
