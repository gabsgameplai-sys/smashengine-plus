"""ultlc.py FILE.lc: the calls of a compiled Lua script (an item / assist / boss ACMD file such as
item/simonholywater/script/animcmd/body/game.lc, extracted with `ultx extract <data.arc> <arc path> <out>`), with the values of
their arguments: sv_animcmd.ATTACK(id, part, bone, damage, angle, kbg, fkb, bkb, size, x, y, z, x2, y2, z2, hitlag, sdi, setoff,
lr_check, set_weight, shield_damage, trip, rehit, reflectable, absorbable, flinchless, disable_hitlag, direct, ga, category, part,
friendly, attr, sound_level, sound_attr, region), sv_animcmd.frame(n), AttackModule.*. The game's Lua is 5.3 with 32-bit float
numbers (lua_Number 4 bytes); nothing is decompiled, constants are tracked through LOADK / GETTABUP / GETTABLE / MOVE only.
lua2cpp_item.nro holds only the items' status registrations (tools/ultimate_lift.py status reads its factory); their scripts are these files.
Nothing from the game is written."""
import struct, sys
# summarise the calls of a Lua 5.3 (f32 numbers) ACMD script: every CALL with the values of its arguments
d = open(sys.argv[1], 'rb').read()
p = 12 + 5 + 12
def u8():
    global p
    v = d[p]; p += 1; return v
def u32():
    global p
    v = struct.unpack_from('<I', d, p)[0]; p += 4; return v
def string():
    global p
    n = u8()
    if n == 0: return None
    if n == 0xff:
        n = struct.unpack_from('<Q', d, p)[0]; p += 8
    s = d[p:p + n - 1]; p += n - 1
    return s.decode('latin1')
p += 1
OPS = ["MOVE","LOADK","LOADKX","LOADBOOL","LOADNIL","GETUPVAL","GETTABUP","GETTABLE","SETTABUP","SETUPVAL","SETTABLE","NEWTABLE","SELF","ADD","SUB","MUL","MOD","POW","DIV","IDIV","BAND","BOR","BXOR","SHL","SHR","UNM","BNOT","NOT","LEN","CONCAT","JMP","EQ","LT","LE","TEST","TESTSET","CALL","TAILCALL","RETURN","FORLOOP","FORPREP","TFORCALL","TFORLOOP","SETLIST","CLOSURE","VARARG","EXTRAARG"]
names = ['', 'dmg', 'angle', 'kbg', 'fkb', 'bkb', 'size']
def fmt(v):
    if isinstance(v, float): return '%g' % v
    return str(v)
def func(depth):
    global p
    string(); ls, le = u32(), u32(); u8(); u8(); u8()
    n = u32(); code = [u32() for _ in range(n)]
    nk = u32(); ks = []
    for _ in range(nk):
        t = u8()
        if t == 0: ks.append(None)
        elif t == 1: ks.append(bool(u8()))
        elif t == 3: ks.append(struct.unpack_from('<f', d, p)[0]); p += 4
        elif t == 0x13: ks.append(struct.unpack_from('<q', d, p)[0]); p += 8
        elif t in (4, 0x14): ks.append(string())
    nup = u32()
    for _ in range(nup): u8(); u8()
    nf = u32()
    print('%sfunction lines %d-%d' % ('  ' * depth, ls, le))
    regs = {}
    for ins in code:
        op = ins & 0x3f; a = (ins >> 6) & 0xff; c = (ins >> 14) & 0x1ff; b = (ins >> 23) & 0x1ff; bx = ins >> 14
        name = OPS[op]
        def K(x): return ks[x & 0xff] if x & 0x100 else regs.get(x)
        if name == 'LOADK': regs[a] = ks[bx]
        elif name == 'GETTABUP': regs[a] = ks[c & 0xff]
        elif name == 'GETTABLE': regs[a] = '%s.%s' % (regs.get(b), K(c))
        elif name == 'LOADBOOL': regs[a] = bool(b)
        elif name == 'LOADNIL':
            for r in range(a, a + b + 1): regs[r] = None
        elif name == 'MOVE': regs[a] = regs.get(b)
        elif name == 'CALL':
            fn = regs.get(a)
            args = [regs.get(a + 1 + i) for i in range(b - 1)] if b else []
            print('%s  %s(%s)' % ('  ' * depth, fn, ', '.join(fmt(x) for x in args)))
        elif name == 'ADD' or name == 'SUB' or name == 'MUL' or name == 'DIV':
            regs[a] = '(%s %s %s)' % (K(b), name, K(c))
    for _ in range(nf): func(depth + 1)
    nl = u32(); p += 4 * nl
    nlv = u32()
    for _ in range(nlv): string(); u32(); u32()
    nu = u32()
    for _ in range(nu): string()
func(0)
