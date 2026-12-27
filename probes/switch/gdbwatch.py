#!/usr/bin/env python3
"""GDB-remote client for the headless Eden run (run_probe.py --gdb): waits for the plugin's mark file
(<probe dir>/gdbmark.txt: `<addr> <len> <tick> <main base>`, written by research.rs tick_gdb at the tick the
rgdb line names), interrupts the game, puts a write watchpoint on [addr, addr+len), lets the plugin go on
(<probe dir>/gdbgo) and logs every hit: pc, lr, the frame-pointer chain (as main-module offsets), the stored
value and the plugin-visible tick is not known here, so the hits are numbered; the log is read next to the
trace's own ticks (hit k of the n between the mark and the end).

    gdbwatch.py PORT PROBE_DIR OUT [MAXHITS]

Nothing from the game is written but addresses of its code (offsets into main); they stay out of the repo.
"""
import os
import socket
import sys
import time


def cs(d):
    return sum(d) & 0xFF


class Gdb:
    def __init__(self, port, wait=240):
        t0 = time.time()
        while True:
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError:
                if time.time() - t0 > wait:
                    raise
                time.sleep(0.5)
        self.s.settimeout(None)
        self.buf = b""

    def send(self, data):
        b = data.encode()
        self.s.sendall(b"$" + b + b"#%02x" % cs(b))

    def recv(self, timeout=None):
        self.s.settimeout(timeout)
        while True:
            i = self.buf.find(b"$")
            j = self.buf.find(b"#", i + 1) if i >= 0 else -1
            if i >= 0 and j >= 0 and len(self.buf) >= j + 3:
                body = self.buf[i + 1:j]
                self.buf = self.buf[j + 3:]
                self.s.sendall(b"+")
                return body.decode(errors="replace")
            d = self.s.recv(65536)
            if not d:
                raise EOFError
            self.buf += d

    def cmd(self, c):
        self.send(c)
        return self.recv()

    def regs(self):
        r = self.cmd("g")
        return [int.from_bytes(bytes.fromhex(r[i:i + 16]), "little") for i in range(0, 33 * 16, 16)]

    def mem(self, a, n):
        r = self.cmd("m%x,%x" % (a, n))
        return bytes.fromhex(r) if not r.startswith("E") else b""


import select


def pending(g, t):
    """True when a packet is (or becomes within t seconds) readable."""
    if b"#" in g.buf:
        return True
    return bool(select.select([g.s], [], [], t)[0])


def setreg(g, n, v):
    g.cmd("P%x=%s" % (n, v.to_bytes(8, "little").hex()))


def skip_fault(g, w, regs, base):
    """Dynarmic halts on an unmapped access once the stub is on (the game does a few harmlessly): step over the
    instruction, a load returning zero as Eden does without the stub."""
    pc = regs[32]
    ins = int.from_bytes(g.mem(pc, 4), "little")
    rt = ins & 31
    zeroed = []
    if ins & 0x3B000000 == 0x28000000 and ins & (1 << 22):   # LDP: Rt and Rt2
        zeroed = [rt, (ins >> 10) & 31]
    elif ins & 0x3B000000 == 0x39000000 or ins & 0x3B200C00 == 0x38000000 or ins & 0x3B000000 == 0x18000000:
        if ins & 0x04000000 == 0 and (ins & (1 << 22) or ins & 0x3B000000 == 0x18000000):   # an integer load
            zeroed = [rt]
    for r in zeroed:
        if r < 31:
            setreg(g, r, 0)
    setreg(g, 32, pc + 4)
    w("fault pc %x lr %x ins %08x zeroed %s x0-3,19 %s" % (pc - base, regs[30] - base, ins, zeroed, " ".join("%x" % regs[i] for i in (0, 1, 2, 3, 19))))


def main():
    port, pdir, out = int(sys.argv[1]), sys.argv[2], sys.argv[3]
    maxhits = int(sys.argv[4]) if len(sys.argv) > 4 else 6000
    maxfaults = 6
    log = open(out, "w")

    def w(s):
        log.write(s + "\n")
        log.flush()

    g = Gdb(port)
    w("connected")
    g.s.sendall(b"+")
    g.send("?")
    w("stop " + g.recv(30))
    g.send("c")
    mark = os.path.join(pdir, "gdbmark.txt")
    t0 = time.time()
    armed, base, a, n, hits, faults, last = False, 0x80d97000, 0, 0, 0, 0, None
    wa = 0   # GDBWATCH_WATCH: the write watch placed after the first breakpoint stop
    while time.time() - t0 < 900 and hits < maxhits:
        if not armed and os.path.exists(mark):
            time.sleep(0.2)
            f = open(mark).read().split()
            if len(f) == 4:
                a, n, base = int(f[0], 16), int(f[1], 16), int(f[3], 16)
                w("mark addr %x len %x tick %s base %x" % (a, n, f[2], base))
                g.s.sendall(b"\x03")
                # the interrupt's stop reply (any earlier fault replies are handled below)
                while True:
                    r = g.recv(60)
                    if "watch" not in r:
                        break
                w("interrupt -> " + r[:60])
                bpo = os.environ.get("GDBWATCH_BP")
                if bpo:
                    # a breakpoint at main+<hex> instead of the watch (GDBWATCH_BP): every stop dumps the registers, the stack's
                    # first 0x40 bytes and what GDBWATCH_BPMEM names (`<reg>+<off>:<len>[,...]`, hex, a dereference with `*`)
                    a = base + int(bpo, 16)
                    w("Z0 -> " + g.cmd("Z0,%x,4" % a))
                else:
                    w("Z2 -> " + g.cmd("Z2,%x,%x" % (a, n)))
                    w("value " + g.mem(a, n).hex())
                open(os.path.join(pdir, "gdbgo"), "w").close()
                armed = True
                g.send("c")
                continue
        if not pending(g, 0.05):
            continue
        try:
            r = g.recv(60)
        except socket.timeout:
            continue
        except (EOFError, OSError):
            w("end")
            return
        regs = g.regs()
        if "watch:" not in r and not os.environ.get("GDBWATCH_BP"):
            faults += 1
            if faults > maxfaults:
                w('too many faults')
                return
            skip_fault(g, w, regs, base)
            g.send("c")
            continue
        if os.environ.get("GDBWATCH_BP") and wa and "watch:" in r:
            # GDBWATCH_WATCH (`<reg>+<hex off>`, e.g. 21+10): after the first breakpoint stop a 4-byte write watch goes on the address
            # that register + offset named (a stack or heap place that differs from boot to boot, so it cannot be named beforehand);
            # a stop on it logs the writer: pc, lr, the frame chain, the value before and after
            hits += 1
            fp, lr = regs[29], regs[30]
            chain = [regs[32] - base, lr - base]
            f = fp
            for _ in range(8):
                fr = g.mem(f, 16)
                if len(fr) < 16:
                    break
                nf = int.from_bytes(fr[:8], "little")
                chain.append(int.from_bytes(fr[8:], "little") - base)
                if nf <= f:
                    break
                f = nf
            before = g.mem(wa, 4).hex()
            g.cmd("z2,%x,4" % wa)
            g.send("s")
            g.recv(60)
            g.cmd("Z2,%x,4" % wa)
            w("wwrite %d pc/lr/chain %s before %s after %s x0-3 %x %x %x %x x19-22 %x %x %x %x" % (hits, " ".join("%x" % c for c in chain), before, g.mem(wa, 4).hex(), regs[0], regs[1], regs[2], regs[3], regs[19], regs[20], regs[21], regs[22]))
            g.send("c")
            continue
        if os.environ.get("GDBWATCH_BP"):
            flt = os.environ.get("GDBWATCH_BPX1")
            if flt and regs[1] != int(flt, 16):
                g.cmd("z0,%x,4" % a)
                g.send("s")
                g.recv(60)
                g.cmd("Z0,%x,4" % a)
                g.send("c")
                continue
            hits += 1
            w("bp %d pc %x lr %x regs x0 %x x1 %x x8 %x (main+%x) x19 %x x20 %x x21 %x x22 %x sp %x" % (hits, regs[32] - base, regs[30] - base, regs[0], regs[1], regs[8], regs[8] - base, regs[19], regs[20], regs[21], regs[22], regs[31]))
            w("  stack " + g.mem(regs[31], 0x40).hex())
            if os.environ.get("GDBWATCH_BPV"):
                # the float registers (v0 = gdb register 34): a float argument of the stopped call is s0
                for rn in range(34, 34 + int(os.environ["GDBWATCH_BPV"])):
                    w("  v%d %s" % (rn - 34, g.cmd("p%x" % rn)))
            for spec in filter(None, os.environ.get("GDBWATCH_BPMEM", "").split(",")):
                # `x22:78*:1b8*:1000` = start from register 22, +0x78 dereferenced, +0x1b8 dereferenced, read 0x1000 bytes
                parts = spec.split(":")
                v = regs[int(parts[0].lstrip("x"))]
                for p in parts[1:-1]:
                    v += int(p.rstrip("*"), 16)
                    if p.endswith("*"):
                        v = int.from_bytes(g.mem(v, 8), "little")
                w("  mem %s @%x %s" % (spec, v, g.mem(v, int(parts[-1], 16)).hex()))
            g.cmd("z0,%x,4" % a)
            g.send("s")
            g.recv(60)
            g.cmd("Z0,%x,4" % a)
            ws = os.environ.get("GDBWATCH_WATCH")
            x19lo = os.environ.get("GDBWATCH_X19LOW")   # arm only for the stop whose x19 ends in these hex digits (the second fighter of a pair: its object's low bits repeat between boots)
            if ws and not wa and (not x19lo or ("%x" % regs[19]).endswith(x19lo)):
                rn, off = ws.split("+")
                wa = regs[int(rn)] + int(off, 16)
                w("watch armed at %x (value %s): Z2 -> %s" % (wa, g.mem(wa, 4).hex(), g.cmd("Z2,%x,4" % wa)))
            g.send("c")
            continue
        hits += 1
        val = g.mem(a, n).hex()
        pc = regs[32]
        quiet = hits > 12 and (val, pc) == last and hits % 100
        last = (val, pc)
        if quiet:
            g.cmd("z2,%x,%x" % (a, n))
            g.send("s")
            g.recv(60)
            g.cmd("Z2,%x,%x" % (a, n))
            g.send("c")
            continue
        fp, lr = regs[29], regs[30]
        chain = [pc - base, lr - base]
        f = fp
        for _ in range(8):
            fr = g.mem(f, 16)
            if len(fr) < 16:
                break
            nf = int.from_bytes(fr[:8], "little")
            chain.append(int.from_bytes(fr[8:], "little") - base)
            if nf <= f:
                break
            f = nf
        if os.environ.get("GDBWATCH_DUMP") and chain[1] == int(os.environ["GDBWATCH_DUMP"], 16):
            # the stop's caller: its frame (locals just below its frame record) and the object in x19
            w("dump x19-21 %x %x %x x29 %x" % (regs[19], regs[20], regs[21], fp))
            w("dump frame %s" % g.mem(fp - 0x30, 0x40).hex())
            w("dump obj %s" % g.mem(regs[19], 0x90).hex())
        # the watchpoint stops before the store: take the watch off, step the store, put it back
        g.cmd("z2,%x,%x" % (a, n))
        g.send("s")
        g.recv(60)
        g.cmd("Z2,%x,%x" % (a, n))
        w("hit %d pc/lr/chain %s before %s after %s x0-2 %x %x %x" % (hits, " ".join("%x" % c for c in chain), val, g.mem(a, n).hex(), regs[0], regs[1], regs[2]))
        g.send("c")
    w("done hits %d faults %d" % (hits, faults))


if __name__ == "__main__":
    try:
        main()
    except BaseException:
        import traceback
        with open(sys.argv[3] + ".err", "w") as f:
            f.write(traceback.format_exc())
