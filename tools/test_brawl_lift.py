#!/usr/bin/env python3
"""tools/brawl_lift.py without a dump: the PowerPC decoder on hand-encoded instruction words, and the lifter on
small synthetic functions in a fake RAM image (module slot calls named from a fake vtable, a float constant, a
work variable, the frame and its saved registers dropped, a compare tree folded to a switch; a getter-named call
whose result goes unused inside a nested list walk, two struct-returning calls side by side, r2 small-data and
table loads with their # data lines), the function index of an unnamed REL module, and the CLI's usage message.
Run by ctest (tools_brawl_lift)."""
import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import brawl_lift as B  # noqa: E402
import brawl_relimg  # noqa: E402,F401

FAILS = []


def check(what, got, want):
    if got != want:
        FAILS.append("%s: got %r, want %r" % (what, got, want))


# --- encoders (the architecture's instruction formats) ---
def D(op, rt, ra, imm):
    return (op << 26) | (rt << 21) | (ra << 16) | (imm & 0xFFFF)


def X(op, rs, ra, rb, xo, rc=0):
    return (op << 26) | (rs << 21) | (ra << 16) | (rb << 11) | (xo << 1) | rc


def A(op, fd, fa, fb, fc, xo):
    return (op << 26) | (fd << 21) | (fa << 16) | (fb << 11) | (fc << 6) | (xo << 1)


def BC(bo, bi, disp):
    return (16 << 26) | (bo << 21) | (bi << 16) | (disp & 0xFFFC)


def RLW(rs, ra, sh, mb, me):
    return (21 << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (mb << 6) | (me << 1)


MFLR, MTLR, MTCTR, BCTRL, BLR = 0x7C0802A6, 0x7C0803A6, 0x7D8903A6, 0x4E800421, 0x4E800020


def decoder():
    cases = [
        (D(37, 1, 1, -48), 0, "stwu r1, -48(r1)"),
        (MFLR, 0, "mflr r0"),
        (X(31, 3, 30, 3, 444), 0, "mr r30, r3"),
        (D(11, 0, 3, 282), 0, "cmpwi cr0, r3, 282"),
        (D(10, 7 << 2, 4, 5), 0, "cmplwi cr7, r4, 5"),
        (BC(4, 0, 16), 0x80001000, "bge 0x80001010"),
        (BC(12, 2, 20), 0x80001000, "beq 0x80001014"),
        (BC(4, 6, -8), 0x80001000, "bne cr1, 0x80000ff8"),
        (BC(16, 0, -4), 0x80001000, "bdnz 0x80000ffc"),
        (0x48000001 | 0x100, 0x80001000, "bl 0x80001100"),
        (BCTRL, 0, "bctrl"),
        (BLR, 0, "blr"),
        (D(14, 4, 0, 4026), 0, "li r4, 4026"),
        (D(15, 3, 0, 0x2000), 0, "lis r3, 8192"),
        (D(14, 4, 3, 2), 0, "addi r4, r3, 2"),
        (D(13, 0, 30, -1), 0, "addic. r0, r30, -1"),
        (D(24, 4, 4, 0x80), 0, "ori r4, r4, 0x80"),
        (D(24, 0, 0, 0), 0, "nop"),
        (RLW(3, 0, 2, 0, 29), 0, "slwi r0, r3, 2"),
        (RLW(3, 0, 27, 5, 31), 0, "srwi r0, r3, 5"),
        (RLW(3, 0, 0, 24, 31), 0, "clrlwi r0, r3, 24"),
        (RLW(4, 3, 3, 31, 31), 0, "rlwinm r3, r4, 3, 31, 31"),
        (D(32, 12, 3, 0), 0, "lwz r12, 0(r3)"),
        (D(48, 0, 3, -7672), 0, "lfs f0, -7672(r3)"),
        (D(54, 31, 1, 48), 0, "stfd f31, 48(r1)"),
        (D(34, 0, 31, 5), 0, "lbz r0, 5(r31)"),
        (D(44, 0, 1, 8), 0, "sth r0, 8(r1)"),
        (A(59, 1, 2, 1, 0, 18), 0, "fdivs f1, f2, f1"),
        (A(59, 0, 31, 0, 1, 25), 0, "fmuls f0, f31, f1"),
        (A(59, 1, 2, 3, 4, 29), 0, "fmadds f1, f2, f4, f3"),
        (X(63, 0, 0, 1, 40), 0, "fneg f0, f1"),
        (X(63, 30, 0, 1, 72), 0, "fmr f30, f1"),
        (X(63, 0, 0, 30, 32), 0, "fcmpo cr0, f0, f30"),
        (X(19, 2, 0, 2, 449), 0, "cror 2, 0, 2"),
        (X(31, 0, 30, 0, 26), 0, "cntlzw r30, r0"),
        (X(31, 3, 0, 5, 824), 0, "srawi r0, r3, 5"),
        (X(31, 4, 3, 0, 235), 0, "mullw r4, r3, r0"),
        (X(31, 0, 3, 4, 23), 0, "lwzx r0, r3, r4"),
        # paired singles (Gekko): psq_st / psq_l / ps_add / ps_merge01
        ((60 << 26) | (31 << 21) | (1 << 16) | 56, 0, "psq_st f31, 56(r1), 0, qr0"),
        ((56 << 26) | (31 << 21) | (1 << 16) | 56, 0, "psq_l f31, 56(r1), 0, qr0"),
        ((56 << 26) | (2 << 21) | (3 << 16) | (1 << 15) | (2 << 12) | 8, 0, "psq_l f2, 8(r3), 1, qr2"),
        (A(4, 1, 2, 3, 0, 21), 0, "ps_add f1, f2, f3"),
        (X(4, 1, 2, 3, 560), 0, "ps_merge01 f1, f2, f3"),
        (0, 0, ".long 0x00000000"),
    ]
    for w, a, want in cases:
        check("decode %08x" % w, B.asm_text(B.decode(w, a)), want)
    # use/def sets drive liveness
    u, d = B.ud(B.decode(D(32, 12, 3, 0)))
    check("ud lwz", (sorted(u), sorted(d)), (["r3"], ["r12"]))
    u, d = B.ud(B.decode(X(19, 2, 0, 2, 449)))
    check("ud cror", (sorted(u), sorted(d)), (["cr0"], ["cr0"]))
    check("fmt_f32", [B.fmt_f32(x) for x in (B.f32_of(0x3F300000), B.f32_of(0x3DCCCCCD), 2.0)], ["0.6875", "0.1", "2.0"])


# --- a fake RAM image and name tables ---
CODE, VT, FN_GETINT, FN_GETKIND, CONST = 0x80008000, 0x80009000, 0x80009800, 0x80009900, 0x8000A000
FN_CHECK, FN_NEXT, FN_POS, SDA2, TABLE = 0x80009A00, 0x80009A80, 0x80009B00, 0x8000B800, 0x8000A100


class FakeImage(B.Image):
    def __init__(self):
        self.m1 = bytearray(0x10000)
        self.m2 = b""
        self.modules = []
        self.headers = {}

    def put(self, a, words):
        for k, w in enumerate(words):
            struct.pack_into(">I", self.m1, a - 0x80000000 + 4 * k, w & 0xFFFFFFFF)


def fake_names(img):
    nm = B.Names.__new__(B.Names)
    nm.img = img
    nm.syms = [(FN_GETINT, 0x20, "getInt/[soWorkManageModuleImpl]/so_work_manage_module_impl.o"),
               (FN_GETKIND, 0x20, "getStatusKind/[soStatusModuleImpl]/so_status_module_impl.o"),
               (FN_CHECK, 0x20, "check/[soJostle]/so_jostle.o"),
               (FN_NEXT, 0x20, "List_GetNext/[nw4r2utFPCQ34nw4r2ut4Lis]/ut_list.o"),
               (FN_POS, 0x20, "getPos/[ftThing]/ft_thing.o")]
    nm.by_addr = {a: (n, f) for a, n, f in nm.syms}
    nm.starts = [s[0] for s in nm.syms]
    nm.globals, nm.ic, nm.rtti_vt, nm.vt_cache = {}, {3121: "Turn Sensitivity"}, {}, {}
    nm.enums = {"fighter.h::Fighter::Status::Kind": {0x10: "Fall_Special"}}
    nm.sigs = {("soWorkManageModuleImpl", "getInt"): [("int", ["u32 index"], True, False)],
               ("soStatusModuleImpl", "getStatusKind"): [("int", [], True, False)],
               ("ftThing", "getPos"): [("Vec3f", [], False, True)]}
    nm.bases, nm.vorder = {}, {}
    nm.fighter, nm.live = None, []
    nm.module_vts = {25: VT, 28: VT + 0x100}
    nm.module_objs = {}
    nm.status_names = {0x115: "SpecialLwStart", 0x11A: "SpecialLwLoop"}
    nm.motion_names, nm.names_for = {}, "test"
    nm._catalog, nm._layouts = None, None       # no class catalog or struct file: the plain lifter
    return nm


class Opts:
    sites = False
    fighter_ctx = None


def lift(img, nm, words, data=False):
    img.put(CODE, words + [0] * 8)
    lf = B.Lifter(img, nm, img.__dict__.get("sda") or (None, None))
    lf.regions = set()
    lf.lift(CODE, None, "ftTestStatusUniqProcessX", "execStatus")
    pr = B.Printer(lf, Opts())
    out = pr.lines()
    return out + pr.data_lines() if data else out


def bl(frm, to):
    return 0x48000001 | ((to - frm) & 0x03FFFFFC)


def b_(frm, to):
    return 0x48000000 | ((to - frm) & 0x03FFFFFC)


def lifter():
    img = FakeImage()
    img.put(VT + 0x18, [FN_GETINT])                 # Work vtable +0x18: getInt
    img.put(VT + 0x100 + 0x48, [FN_GETKIND])        # Status vtable +0x48: getStatusKind
    img.put(CONST, [0x40200000])                    # 2.5f
    nm = fake_names(img)
    prologue = [D(37, 1, 1, -32), MFLR, D(36, 0, 1, 36), D(36, 31, 1, 28), X(31, 4, 31, 4, 444)]   # mr r31, r4
    epilogue = [D(32, 0, 1, 36), D(32, 31, 1, 28), MTLR, D(14, 1, 1, 32), BLR]
    vcall = [D(32, 12, 3, 0), D(32, 12, 12, 0x18), MTCTR, BCTRL]
    # if (Work.getInt(RA-Basic 2) > 0) [ma+0x10].f = 2.5f
    body = [D(32, 3, 31, 0xD8), D(32, 3, 3, 25 * 4), D(15, 4, 0, 0x2000), D(14, 4, 4, 2)] + vcall + [
        D(11, 0, 3, 0), BC(4, 1, 16),                                   # ble +16
        D(15, 3, 0, 0x8001), D(48, 1, 3, -0x6000), D(52, 1, 31, 0x10)]  # lfs f1, 2.5; stfs f1, 0x10(r31)
    out = lift(img, nm, prologue + body + epilogue)
    check("lift if/work/const", out, ["if RA_Basic[2]>0 {", " [ma+0x10].f = 2.5", "}"])

    # a compare tree over the status kind (a compiled switch) -> switch with named statuses
    st = [D(32, 3, 31, 0xD8), D(32, 3, 3, 28 * 4), D(32, 12, 3, 0), D(32, 12, 12, 0x48), MTCTR, BCTRL]
    tree = [D(11, 0, 3, 0x11A), BC(12, 2, 4 * 6),     # 0,1: cmpwi 0x11A; beq -> A (7)
            BC(12, 0, 4 * 3),                         # 2: blt -> 5
            BC(4, 0, 4 * 7),                          # 3: bge -> exit (10)
            0x48000000 | (4 * 6),                     # 4: b exit
            D(11, 0, 3, 0x115), BC(4, 2, 4 * 4),      # 5,6: cmpwi 0x115; bne exit
            D(14, 0, 0, 1), D(36, 0, 31, 0x20),       # 7,8: A: li r0,1; stw r0,0x20(r31)
            0x48000004]                               # 9: b exit (next)
    out = lift(img, nm, prologue + st + tree + epilogue)
    check("lift compare tree", out, ["switch Status.getStatusKind() {  /* soStatusModuleImpl @80009900 */",
                                     " 0x115:SpecialLwStart,0x11A:SpecialLwLoop:", "  [ma+0x20] = 1", "}"])


def lifter2():
    img = FakeImage()
    img.sda = (SDA2 + 0x8000, None)                  # r2 = SDA2 + 0x8000
    img.put(SDA2, [0x3F000000, 0, 0x3FF80000, 0])   # 0.5f; 1.5 (double)
    img.put(TABLE, [0x3F800000, 0x40000000, 0x40400000])    # a float table 1, 2, 3
    nm = fake_names(img)
    pro = [D(37, 1, 1, -64), MFLR, D(36, 0, 1, 68), D(36, 31, 1, 60), D(36, 22, 1, 56), D(36, 24, 1, 52),
           D(36, 29, 1, 48), X(31, 4, 31, 4, 444)]
    epi = [D(32, 0, 1, 68), MTLR, D(14, 1, 1, 64), BLR]

    # a list walk inside a list walk (soJostleManager::processEffect): the inner body calls check(), a
    # getter-named call whose result nothing reads; it must print
    a = CODE + 4 * len(pro)
    body = [D(14, 22, 0, 0)]                                            # r22 = 0
    outer = a + 4 * len(body)
    body += [X(31, 29, 3, 29, 444), X(31, 22, 4, 22, 444), bl(outer + 8, FN_NEXT),   # r3 = GetNext(r29, r22)
             D(11, 0, 3, 0), X(31, 3, 22, 3, 444)]                                   # cmpwi r3,0; mr r22,r3
    beq_at = a + 4 * len(body)
    body += [None, X(31, 22, 24, 22, 444)]                              # beq done; mr r24, r22
    jmp_at = a + 4 * len(body)
    body += [None]                                                      # b test
    inner = a + 4 * len(body)
    body += [X(31, 22, 3, 22, 444), X(31, 24, 4, 24, 444), D(14, 5, 0, 1), bl(inner + 12, FN_CHECK)]
    test = a + 4 * len(body)
    body += [X(31, 29, 3, 29, 444), X(31, 24, 4, 24, 444), bl(test + 8, FN_NEXT), D(11, 0, 3, 0),
             X(31, 3, 24, 3, 444)]
    bne_at = a + 4 * len(body)
    body += [BC(4, 2, inner - bne_at)]                                  # bne inner
    body += [b_(a + 4 * len(body), outer)]                              # b outer
    done = a + 4 * len(body)
    body[(beq_at - a) // 4] = BC(12, 2, done - beq_at)
    body[(jmp_at - a) // 4] = b_(jmp_at, test)
    out = lift(img, nm, pro + body + epi)
    check("nested list walk keeps check()", any("check(" in l for l in out), True)

    # two Vec3f returned through hidden pointers into neighbouring locals (sp+20, then sp+8): each keeps its own
    # fields (a 16-byte return wrote over the first one's x)
    body = [D(14, 3, 1, 20), bl(CODE + 4 * len(pro) + 4, FN_POS)]
    body += [D(14, 3, 1, 8), bl(CODE + 4 * (len(pro) + 3), FN_POS)]
    body += [D(48, 1, 1, 20), D(48, 3, 1, 24), D(48, 2, 1, 8), A(59, 1, 2, 1, 0, 20),   # f1 = (B.x - A.x) * A.y
             A(59, 1, 1, 0, 3, 25), D(52, 1, 31, 0x10)]
    out = lift(img, nm, pro + body + epi)
    check("two struct returns", out, ["t1 = ftThing::getPos()", "[ma+0x10].f = (ftThing::getPos().x-t1.x)*t1.y"])

    # r2 small-data constants (lfs, lfd) resolve to their values; a static table indexed by a value prints as
    # tbl_ADDR[i] with its words in a # data line
    body = [D(48, 1, 2, -0x8000), D(50, 2, 2, -0x8000 + 8), A(59, 1, 1, 2, 0, 21), D(52, 1, 31, 0x10),  # .5+1.5
            D(15, 5, 0, 0x8001), D(14, 5, 5, TABLE - 0x80010000), D(32, 4, 31, 0x20), RLW(4, 0, 2, 0, 29),
            X(31, 1, 5, 0, 535), D(52, 1, 31, 0x14)]                   # lfsx f1, r5, r0
    out = lift(img, nm, pro + body + epi, data=True)
    check("sda and table", out, ["[ma+0x10].f = 0.5+1.5", "[ma+0x14].f = tbl_8000a100[[ma+0x20]].f",
                                 "# data tbl_8000a100 dol, stride 4: 1.0, 2.0, 3.0, 0.0, 0.0, 0.0, 0.0, 0.0 ..."])


def funcindex():
    """An unnamed REL module: a function with a jump table, its bl callee, one only a vtable-like data word
    points at, one nothing references (after the last one's blr), and a data word pointing past a bl (a value
    that only looks like a code pointer): four functions."""
    img = FakeImage()
    T, DT = 0x8000C000, 0x8000D000
    img.modules = [(91, [(0, 0, 0), (T, 0x60, 1), (0, 0, 0), (0, 0, 0), (0, 0, 0), (DT, 0x40, 0)])]
    code = [D(15, 5, 0, 0x8001), D(14, 5, 5, DT - 0x80010000), RLW(4, 0, 2, 0, 29), X(31, 0, 5, 0, 23),
            0x7C0903A6, 0x4E800420,                                     # lis/addi table; lwzx; mtctr; bctr
            bl(T + 0x18, T + 0x40), BLR, D(14, 3, 0, 1), BLR]           # case 0: bl B; case 1: li r3,1
    code += [0] * ((0x40 - 4 * len(code)) // 4)
    code += [BLR, D(14, 3, 0, 2), BLR, D(14, 3, 0, 3), BLR]             # B (0x40), C (0x44), D (0x4c)
    img.put(T, code)
    img.put(DT, [T + 0x18, T + 0x20, 0, 0, T + 0x44, 0, T + 0x1C])     # jump table, a vtable slot, a stray word
    fi = B.FuncIndex(img, 91)
    check("function starts", [hex(a - T) for a in fi.starts], ["0x0", "0x40", "0x44", "0x4c"])
    check("containing", fi.containing(T + 0x20), (T, T + 0x28))
    check("jump table", fi.tables.get(T + 0x14), [T + 0x18, T + 0x20])
    check("parse_addr m91:44", B.parse_addr(img, "m91:44"), T + 0x44)
    check("parse_range", B.parse_range(img, "m91:44:0x10", 4), (T + 0x44, 0x10))


def relimg():
    """brawl_relimg.py: a one-function REL laid into a fake dump, its relocations applied (ADDR32 to itself, REL24 to the DOL) and its header linked."""
    import brawl_relimg as R
    m1 = bytearray(0x4000)
    struct.pack_into(">I", m1, 0x30C8, 0)          # an empty module list
    # REL: header 0x4C bytes, section table (3 sections), .text 8 bytes (bl 0 placeholder, a word), .data 4 bytes, relocs
    text = struct.pack(">II", 0x48000001, 0)
    data = struct.pack(">I", 0)
    hdr_len, sit = 0x4C, 0x4C
    toff = 0x70
    doff = toff + 8
    rel_imp = doff + 4
    relocs0 = struct.pack(">HBBI", 0, 202, 1, 0) + struct.pack(">HBBI", 0, 10, 0, 0x80004000) + struct.pack(">HBBI", 0, 203, 0, 0)
    relocs1 = struct.pack(">HBBI", 0, 202, 2, 0) + struct.pack(">HBBI", 0, 1, 1, 4) + struct.pack(">HBBI", 0, 203, 0, 0)
    impoff = rel_imp
    reloff = impoff + 16
    r0 = reloff
    r1 = reloff + len(relocs0)
    imp = struct.pack(">II", 0, r0) + struct.pack(">II", 7, r1)
    b = bytearray(0x200)
    struct.pack_into(">IIIII", b, 0, 7, 0, 0, 3, sit)
    struct.pack_into(">IIII", b, 0x1C, 1, 0, reloff, impoff)
    struct.pack_into(">I", b, 0x2C, 16)
    struct.pack_into(">II", b, sit, 0, 0)
    struct.pack_into(">II", b, sit + 8, toff | 1, 8)
    struct.pack_into(">II", b, sit + 16, doff, 4)
    b[toff:toff + 8] = text
    b[doff:doff + 4] = data
    b[impoff:impoff + 16] = imp
    b[r0:r0 + len(relocs0)] = relocs0
    b[r1:r1 + len(relocs1)] = relocs1
    d = R.Dump.__new__(R.Dump)
    d.m1, d.m2 = m1, bytearray(0x100)
    h, secs = R.parse_rel(bytes(b))
    base, end = R.layout(h, secs, 0x80001000)
    check("relimg sections laid in order", (base[1] < base[2], base[1] >= 0x80001000), (True, True))
    d.write(base[1], bytes(b[toff:toff + 8]))
    d.write(base[2], bytes(b[doff:doff + 4]))
    R.apply_relocs(d, bytes(b), h, secs, base, {})
    # the data word, ADDR32 to section 1 + 4 of itself; the bl REL24 to the DOL's 0x80004000 from its own address
    check("relimg ADDR32 self", d.w32(base[2]), base[1] + 4)
    w = d.w32(base[1])
    check("relimg REL24 DOL", (w >> 26, (w & 0x03FFFFFC) == ((0x80004000 - base[1]) & 0x03FFFFFC)), (18, True))


def cli():
    """A subcommand missing its argument prints a usage line, not a traceback (no dump needed)."""
    r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "brawl_lift.py"),
                        "/nonexistent/dump", "vtable"], capture_output=True, text=True)
    check("vtable usage", (r.returncode, r.stderr.strip()), (2, "usage: brawl_lift.py DUMP vtable 0xADDR [-n N]"))
    r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "brawl_lift.py"),
                        "/nonexistent/dump", "xref", "field"], capture_output=True, text=True)
    check("xref usage", (r.returncode, r.stderr.strip().split(" | ")[0]),
          (2, "usage: brawl_lift.py DUMP xref func NAME|0xADDR"))


# --- cross-references, the class catalog and struct layouts (tools/brawl_xref.py) ---
CT, CD = 0x80008000, 0x8000D000          # a fake sora_melee: .text and .data


def class_image():
    """ftThing (RTTI base soBase) with its vtable pointer at +0x3C, as MWCC places it after a base's members; its
    ctor stores the vtable there and a pointer 8 bytes before it at +0x8 (soGroundModuleImpl's +8); getLr reads
    +0x38; update calls vtable slot +0xC through +0x3C, stores getLr()'s result at +0x40 and reads a static word."""
    img = FakeImage()
    img.modules = [(27, [(0, 0, 0), (CT, 0x400, 1), (0, 0, 0), (0, 0, 0), (0, 0, 0), (CD, 0x400, 0)])]
    vt, vtb, rt, rtb = CD + 0x200, CD + 0x240, CD + 0x188, CD + 0x180
    img.put(CD + 0x100, [0x66745468, 0x696E6700])                       # "ftThing"
    img.put(CD + 0x110, [0x736F4261, 0x73650000])                       # "soBase"
    img.put(rtb, [CD + 0x110, 0])
    img.put(rt, [CD + 0x100, CD + 0x190])
    img.put(CD + 0x190, [rtb, 0, 0, 0])
    img.put(vt, [rt, 0, CT + 0x100, CT + 0x110, CT + 0x120, 0, 0])
    img.put(vtb, [rtb, 0, CT + 0x130, CT + 0x140, 0, 0])
    img.put(CD + 0x300, [1234])
    hi, lo = (vt + 0x8000) >> 16, vt & 0xFFFF
    img.put(CT, [D(15, 4, 0, hi), D(14, 4, 4, lo), D(36, 4, 3, 0x3C), D(14, 5, 4, -8), D(36, 5, 3, 8), BLR])
    img.put(CT + 0x100, [D(48, 1, 3, 0x38), BLR])                       # getLr: lfs f1, 0x38(r3)
    for k in range(4):
        img.put(CT + 0x110 + 0x10 * k, [BLR])
    u = CT + 0x200
    hd = (CD + 0x300 + 0x8000) >> 16
    img.put(u, [D(37, 1, 1, -16), MFLR, D(36, 0, 1, 20), D(36, 31, 1, 12), X(31, 3, 31, 3, 444),
                D(32, 12, 3, 0x3C), D(32, 12, 12, 0xC), MTCTR, BCTRL,               # this->vt(+0x3C)[0xC]()
                X(31, 31, 3, 31, 444), bl(u + 40, CT + 0x100), D(52, 1, 31, 0x40),  # [this+0x40].f = getLr()
                D(15, 4, 0, hd), D(32, 5, 4, (CD + 0x300) & 0xFFFF),                 # a static word
                D(32, 0, 1, 20), D(32, 31, 1, 12), MTLR, D(14, 1, 1, 16), BLR])
    nm = B.Names.__new__(B.Names)
    nm.img = img
    nm.syms = [(CT, 0x18, "__ct/[ftThing]/thing.o"), (CT + 0x100, 8, "getLr/[ftThing]/thing.o"),
               (CT + 0x110, 4, "f2/[ftThing]/thing.o"), (CT + 0x120, 4, "f3/[ftThing]/thing.o"),
               (CT + 0x130, 4, "g1/[soBase]/thing.o"), (CT + 0x140, 4, "g2/[soBase]/thing.o"),
               (u, 0x4C, "update/[ftThing]/thing.o")]
    nm.by_addr = {a: (n, f) for a, n, f in nm.syms}
    nm.starts = [s_[0] for s_ in nm.syms]
    nm.globals, nm.ic, nm.rtti_vt, nm.vt_cache, nm.enums = {}, {}, {}, {}, {}
    nm.sigs, nm.bases, nm.vorder = {}, {}, {}
    nm.fighter, nm.live, nm.module_vts, nm.module_objs, nm.findex = None, [], {}, {}, {}
    nm.status_names, nm.motion_names, nm.names_for = {}, {}, "test"
    nm._catalog, nm._layouts = None, None
    return img, nm, vt


def xref_catalog():
    import brawl_xref as X
    img, nm, vt = class_image()
    cat = X.Catalog.build(img, nm)
    check("catalog classes", sorted(cat.by_cls), ["ftThing", "soBase"])
    check("catalog bases", cat.bases.get("ftThing"), [("soBase", 0)])
    check("vptr from the ctor", (cat.vptr.get(("ftThing", 0x3C)), cat.vtable_at("ftThing", 0x3C)), (vt, vt))
    check("slot through +0x3C", cat.entry("ftThing", 0x3C, 0xC), CT + 0x110)
    check("shifted pointer at +8", cat.entry("ftThing", 8, 0x14), CT + 0x110)
    check("primary vptr offset", cat.primary_voff("ftThing"), 0x3C)
    check("slots", sorted(o for v, o in cat.slots.get(CT + 0x110, []) if v == vt), [0xC])
    nm._catalog = cat
    lay = X.Layouts("/nonexistent/structs.toml")
    lay.cat = cat
    ix = X.Scanner(img, nm, cat, lay).build()
    f38 = ix.fields.get("ftThing", {}).get(0x38, [])
    check("field read by getLr", [(x[2], x[3]) for x in f38], [("R", "f")])
    f40 = ix.fields.get("ftThing", {}).get(0x40, [])
    check("field written from getLr()", [(x[2], x[3], x[4]) for x in f40], [("W", "f", "getLr")])
    check("virtual call", [a - CT for a, f in ix.vcalls.get(("ftThing", 0x3C, 0xC), [])], [0x220])
    check("direct call", [a - CT for a, f in ix.calls.get(CT + 0x100, [])], [0x228])
    check("static read", [(a - CT, rw) for a, f, rw, k in ix.data.get(CD + 0x300, [])], [(0x234, "R")])
    check("getter name", {o: sorted(n for n, e in v) for o, v in X.method_names(ix, "ftThing", img).items()},
          {0x38: ["lr"]})
    L = X.recover(img, nm, ix, cat, {}, "ftThing")
    check("recovered", [(o, fd.get("ty"), fd.get("name"), fd.get("src")) for o, fd in sorted(L["fields"].items())],
          [(0x8, "vptr", None, None), (0x38, "f32", "lr", "method"), (0x3C, "vptr", None, None),
           (0x40, "f32", "lr", "guess")])
    # the toml round trip, and the lifter printing a named field
    d = os.path.join("/tmp/smashengine", "lift_xref_test")
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, "structs.toml")
    X.write_structs(path, {"ftThing": L, "ftTestStatusUniqProcessX": {"bases": [], "fields": {
        0x10: {"off": 0x10, "ty": "f32", "name": "speed", "src": "manual", "nr": 1, "nw": 1}}}}, "test")
    back = X.Layouts(path)
    check("toml round trip", (back.name("ftThing", 0x38), back.ptr("ftThing", 0x38), back.classes["ftThing"]["bases"],
                              back.field("ftTestStatusUniqProcessX", 0x10)["src"]), ("lr", None, [("soBase", 0)], "manual"))
    img2 = FakeImage()
    img2.put(CONST, [0x40200000])
    nm2 = fake_names(img2)
    nm2._layouts = back
    out = lift(img2, nm2, [D(15, 4, 0, 0x8001), D(48, 1, 4, -0x6000), D(52, 1, 3, 0x10), D(52, 1, 3, 0x14), BLR])
    check("named field", out, ["this->speed/*+0x10*/ = 2.5", "[this+0x14].f = 2.5"])


CLANG_SAMPLE = """
*** Dumping AST Record Layout
         0 | class gfTask
         0 |   (gfTask vtable pointer)
         4 |   const char * m_taskName
         8 |   u32 m_taskId
           | [sizeof=12, dsize=12, align=4,
           |  nvsize=12, nvalign=4]

*** Dumping AST Record Layout
         0 | class soThing
         0 |   class soNullable (primary base)
         0 |     (soNullable vtable pointer)
         4 |     _Bool m_isNull
         8 |   struct Vec2f m_speed
         8 |     float m_x
        12 |     float m_y
        16 |   char[8] _spacer
           | [sizeof=24, dsize=24, align=4,
           |  nvsize=24, nvalign=4]
"""


def xref_headers():
    """clang's record layouts -> members (bases and nested members flattened), moved to MWCC's vptr placement."""
    import brawl_xref as X
    lay = X.parse_layouts(CLANG_SAMPLE)
    check("clang gfTask", (lay["gfTask"]["fields"], lay["gfTask"]["vptrs"], lay["gfTask"]["size"]),
          ([(4, "const char*", "m_taskName", "gfTask"), (8, "u32", "m_taskId", "gfTask")], [(0, "gfTask")], 12))
    check("clang nested", lay["soThing"]["fields"],
          [(4, "_Bool", "m_isNull", "soNullable"), (8, "float", "m_speed.m_x", "soThing"),
           (12, "float", "m_speed.m_y", "soThing"), (16, "char[8]", "_spacer", "soThing")])

    class Cat:
        @staticmethod
        def primary_voff(c):
            return 8 if c == "gfTask" else 0
    check("MWCC vptr after the members", X.mwcc_fields(lay["gfTask"], Cat()),
          [(0, "const char*", "m_taskName", "gfTask"), (4, "u32", "m_taskId", "gfTask")])
    hf = X.expand_header(lay["soThing"]["fields"])
    check("spacers dropped", sorted(hf), [4, 8, 12])
    check("kind fits", [X.kind_fits(k, t) for k, t in (("f", "float"), ("w", "float"), ("b", "float"),
                                                         ("h", "s16"), ("ps", "float"), ("f", "u32*"))],
          [True, True, False, True, True, False])


def xref_dumps():
    """The worked examples of research/brawl/lift.md on the dumps that have them (skipped without them)."""
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "brawl_lift.py")
    C = os.path.expandvars("$SM_CACHE_DIR")
    runs = [("foxmarth", C + "/brawllift/foxmarth", ["xref", "field", "ftKineticEnergyMotion", "0x38"],
             ["W f32   @808684e0  stfs f1, 56(r27)         ftKineticEnergyMotion::resetEnergy  <- getLr()",
              " R f32   @808687c0  lfs f1, 56(r28)          ftKineticEnergyMotion::updateEnergy",
              "     | f1 = this->lr/*+0x38*/", "     | t5->lr/*+0x38*/ = a2"]),
            ("foxmarth", C + "/brawllift/foxmarth", ["func", "Fighter::notifyEventTurn"],
             ["t5 = cast<soKineticEnergy>(Kinetic.getEnergy(KE_Motion))"]),
            ("jolt", C + "/brawl_jolt/pika", ["func", "0x80A331F4"],
             ["Ground.isTouch(255,0)  /* soGroundModuleImpl @80732324 */",
              "t1.updateNodeSRT()  /* StageObject @8070f340 */", "deactivate(0)  /* Weapon @808e39dc */"]),
            ("jolt", C + "/brawl_jolt/pika", ["xref", "func", "soGroundModuleImpl::isTouch", "-n", "200"],
             ["virtual @807332ac  soGroundModuleImpl::ignoreTouchLine"]),
            ("luigi", C + "/lift_xref/dumps/luigimissile", ["xref", "data", "0x805a29b8", "--no-lift"],
             ["@80124548  lfs f0, -26984(r2)       grCollisionTest::testCollisionMainAir"]),
            ("luigi", C + "/lift_xref/dumps/luigimissile", ["func", "m99:bfb0"],
             ["f30 = IC[4016]+(float)t5*IC[4017]"])]
    for what, dump, args, wants in runs:
        if not os.path.exists(dump + ".mem1"):
            print("brawl_lift: no %s dump, skipping its xref checks" % what)
            continue
        r = subprocess.run([sys.executable, tool, dump] + args, capture_output=True, text=True, timeout=600)
        for w in wants:
            if w not in r.stdout:
                FAILS.append("%s %s: no line %r in\n%s" % (what, " ".join(args), w, r.stdout[:3000] + r.stderr[-2000:]))


def main():
    decoder()
    lifter()
    lifter2()
    funcindex()
    cli()
    relimg()
    xref_catalog()
    xref_headers()
    if "--no-dumps" not in sys.argv:
        xref_dumps()
    if FAILS:
        print("\n".join(FAILS))
        sys.exit(1)
    print("brawl_lift: decoder and lifter checks pass")


if __name__ == "__main__":
    main()
