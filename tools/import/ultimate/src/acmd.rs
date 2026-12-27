//! `ultx acmd`: recover Smash Ultimate's move scripts (ACMD) from the game's compiled lua2cpp
//! modules. A port of tools/ultimate_acmd_extract.py (read its docstring for the method and the
//! output format); the output is byte-identical to it, so every rule below mirrors the Python,
//! including its integer and float semantics (Python ints are modelled as i128 and masked where
//! the Python masks; floats are f64; `repr` and `%g` are reproduced).
//!
//! The disassembler is capstone (the same library the Python used) and names are demangled with
//! cpp_demangle, which agrees with LLVM's c++filt on every name these modules hold (checked by
//! `ultx acmd-demangle`, which prints mangled<TAB>demangled for a comparison).
use std::{
    collections::{HashMap, HashSet},
    fmt::Write as _,
    rc::Rc,
};

use capstone::{
    arch::{
        arm64::{Arm64OperandType, Arm64Shift},
        BuildsCapstone, DetailsArchInsn,
    },
    Capstone, RegId,
};

const STACK_TOP: i128 = 0x7f0000000;
const RET_SLOT: i128 = 0x6f0000000;
const M64: i128 = (1i128 << 64) - 1;
const M32: i128 = 0xffffffff;

pub fn hash40(s: &str) -> i128 {
    ((s.chars().count() as i128) << 32) | crc32(s.as_bytes()) as i128
}

fn crc32(b: &[u8]) -> u32 {
    let mut c = 0xffffffffu32;
    for &x in b {
        c ^= x as u32;
        for _ in 0..8 {
            c = if c & 1 != 0 { (c >> 1) ^ 0xedb88320 } else { c >> 1 };
        }
    }
    !c
}

fn s64(v: i128) -> i128 {
    let v = v & M64;
    if v >> 63 != 0 { v - (1i128 << 64) } else { v }
}

// --- NRO ----------------------------------------------------------------------------------------

pub struct Nro {
    pub text: (u32, u32),
    pub mem: Vec<u8>,
    pub imp_at: HashMap<i128, String>,
    /// mangled name -> (addr, size), in the Python dict's order (first insertion)
    pub defined: Vec<(String, u64, u64)>,
    pub plt: HashMap<u64, String>,
}

fn r32(b: &[u8], o: usize) -> Result<u32, String> {
    b.get(o..o + 4).map(|s| u32::from_le_bytes(s.try_into().unwrap())).ok_or_else(|| "truncated".to_string())
}
fn r64(b: &[u8], o: usize) -> Result<u64, String> {
    b.get(o..o + 8).map(|s| u64::from_le_bytes(s.try_into().unwrap())).ok_or_else(|| "truncated".to_string())
}

impl Nro {
    pub fn parse(b: Vec<u8>, what: &str) -> Result<Nro, String> {
        if b.get(0x10..0x14) != Some(b"NRO0") {
            return Err(format!("{what}: not an NRO"));
        }
        let mod0 = r32(&b, 4)? as usize;
        if b.get(mod0..mod0 + 4) != Some(b"MOD0") {
            return Err(format!("{what}: no MOD0"));
        }
        let text = (r32(&b, 0x20)?, r32(&b, 0x24)?);
        let mut dyn_ = (mod0 as i64 + r32(&b, mod0 + 4)? as i32 as i64) as usize;
        let mut d: HashMap<i64, u64> = HashMap::new();
        loop {
            let tag = r64(&b, dyn_)? as i64;
            let val = r64(&b, dyn_ + 8)?;
            dyn_ += 16;
            if tag == 0 {
                break;
            }
            d.entry(tag).or_insert(val);
        }
        let strtab = *d.get(&5).ok_or("no strtab")? as usize;
        let symtab = *d.get(&6).ok_or("no symtab")? as usize;
        let nsym = match d.get(&4) {
            Some(&h) => r32(&b, h as usize + 4)? as usize,
            None => (strtab - symtab) / 24,
        };
        let mut syms = Vec::with_capacity(nsym);
        for k in 0..nsym {
            let o = symtab + 24 * k;
            let name = r32(&b, o)? as usize;
            let shndx = u16::from_le_bytes(b[o + 6..o + 8].try_into().unwrap());
            let value = r64(&b, o + 8)?;
            let size = r64(&b, o + 16)?;
            let s = strtab + name;
            let e = s + b[s..].iter().position(|&c| c == 0).ok_or("unterminated name")?;
            let nm = String::from_utf8(b[s..e].to_vec()).map_err(|_| "bad symbol name")?;
            syms.push((nm, value, size, shndx));
        }
        let mut mem = b.clone();
        let mut imp_at = HashMap::new();
        for (off, sz) in [(d.get(&7), d.get(&8)), (d.get(&23), d.get(&2))] {
            let Some(&off) = off else { continue };
            let sz = *sz.ok_or("relocation table without a size")?;
            for k in 0..(sz / 24) as usize {
                let p = off as usize + 24 * k;
                let o = r64(&b, p)? as usize;
                let info = r64(&b, p + 8)?;
                let add = r64(&b, p + 16)? as i64;
                let (typ, si) = (info & 0xffffffff, (info >> 32) as usize);
                if typ == 1027 {
                    mem[o..o + 8].copy_from_slice(&(add as u64).to_le_bytes());
                } else if typ == 257 || typ == 1025 || typ == 1026 {
                    let (nm, val, _, shndx) = &syms[si];
                    if *shndx != 0 {
                        mem[o..o + 8].copy_from_slice(&(val.wrapping_add(add as u64)).to_le_bytes());
                    }
                    imp_at.insert(o as i128, nm.clone());
                }
            }
        }
        let mut defined: Vec<(String, u64, u64)> = Vec::new();
        let mut at: HashMap<String, usize> = HashMap::new();
        for (nm, val, size, shndx) in &syms {
            if *shndx != 0 && *val != 0 {
                match at.get(nm) {
                    Some(&i) => defined[i] = (nm.clone(), *val, *size),
                    None => {
                        at.insert(nm.clone(), defined.len());
                        defined.push((nm.clone(), *val, *size));
                    }
                }
            }
        }
        let mut n = Nro { text, mem, imp_at, defined, plt: HashMap::new() };
        n.plt = n.find_plt();
        Ok(n)
    }

    fn find_plt(&self) -> HashMap<u64, String> {
        let mut m = HashMap::new();
        let (t0, tl) = (self.text.0 as u64, self.text.1 as u64);
        let mut a = t0;
        while a + 16 < t0 + tl {
            let w0 = self.u32(a);
            if (w0 & 0x9f00001f) == 0x90000010 && self.u32(a + 12) == 0xd61f0220 {
                let mut imm = (((w0 >> 29) & 3) | (((w0 >> 5) & 0x7ffff) << 2)) as i64;
                if imm & (1 << 20) != 0 {
                    imm -= 1 << 21;
                }
                let slot = (a as i128 & !0xfff) + ((imm as i128) << 12) + (((self.u32(a + 4) >> 10) & 0xfff) as i128) * 8;
                if let Some(nm) = self.imp_at.get(&slot) {
                    m.insert(a, nm.clone());
                }
            }
            a += 4;
        }
        m
    }

    pub fn u32(&self, a: u64) -> u32 {
        r32(&self.mem, a as usize).unwrap_or(0)
    }
}

// --- demangling ---------------------------------------------------------------------------------

pub fn demangle_raw(n: &str) -> String {
    if let Ok(sym) = cpp_demangle::Symbol::new(n.as_bytes()) {
        if let Ok(s) = sym.demangle() {
            // c++filt spells a vtable "vtable for X" (the only difference over every name of the
            // 13.0.2 modules; `ultx acmd-demangle` lists them for a comparison)
            if let Some(inner) = s.strip_prefix("{vtable(").and_then(|r| r.strip_suffix(")}")) {
                return format!("vtable for {inner}");
            }
            return s;
        }
    }
    n.to_string()
}

fn split_params(sig: &str) -> Vec<String> {
    let Some(i) = sig.find('(') else { return vec![] };
    let mut depth = 0i32;
    let mut cur = String::new();
    let mut out = vec![];
    for ch in sig[i + 1..].chars() {
        if ch == '(' || ch == '<' {
            depth += 1;
        } else if ch == ')' || ch == '>' {
            if depth == 0 {
                break;
            }
            depth -= 1;
        }
        if ch == ',' && depth == 0 {
            out.push(cur.trim().to_string());
            cur.clear();
        } else {
            cur.push(ch);
        }
    }
    if !cur.trim().is_empty() {
        out.push(cur.trim().to_string());
    }
    out
}

// --- values -------------------------------------------------------------------------------------

/// The Python's register/memory values. Every variant except Int, Float and None_ is a Python tuple.
#[derive(Clone, Debug)]
enum V {
    Int(i128),
    Float(f64),
    None_,
    Unk,
    Ptr(Rc<str>, i128),
    Lua,
    Boma,
    Bobj,
    Const(i128),
    Ret(i64),
    Excute(Option<i64>),
    Bool(Box<V>),
    Not(Box<V>),
    Cmp(Rc<str>, Box<V>, Box<V>),
    Vl(Vec<V>),
    Global(Rc<str>),
    AgentField(i128),
    QStr(Rc<str>),
    // L2CValue contents: ('i', v) ('f', v) ('b', v) ('h', v) ('p', v) ('nil',) ('?', v) ('r', v)
    LI(Box<V>),
    LF(Box<V>),
    LB(Box<V>),
    LH(Box<V>),
    LP(Box<V>),
    LNil,
    LQ(Box<V>),
    LR(Box<V>),
    Ctor(Rc<str>),
}
use V::*;

fn is_tuple(v: &V) -> bool {
    !matches!(v, Int(_) | Float(_) | None_)
}

fn int_float_eq(i: i128, f: f64) -> bool {
    f.is_finite() && f.fract() == 0.0 && f.abs() < 1.7e38 && (f as i128) == i
}

/// Python `==` (`nested`: inside a container, where an identical object compares equal: NaN).
fn py_eq(a: &V, b: &V, nested: bool) -> bool {
    let e = |x: &V, y: &V| py_eq(x, y, true);
    match (a, b) {
        (Int(x), Int(y)) => x == y,
        (Int(i), Float(f)) | (Float(f), Int(i)) => int_float_eq(*i, *f),
        (Float(x), Float(y)) => x == y || (nested && x.is_nan() && y.is_nan()),
        (None_, None_) | (Unk, Unk) | (Lua, Lua) | (Boma, Boma) | (Bobj, Bobj) | (LNil, LNil) => true,
        (Ptr(a1, a2), Ptr(b1, b2)) => a1 == b1 && a2 == b2,
        (Const(x), Const(y)) | (AgentField(x), AgentField(y)) => x == y,
        (Ret(x), Ret(y)) => x == y,
        (Excute(x), Excute(y)) => x == y,
        (Bool(x), Bool(y)) | (Not(x), Not(y)) => e(x, y),
        (Cmp(o1, a1, b1), Cmp(o2, a2, b2)) => o1 == o2 && e(a1, a2) && e(b1, b2),
        (Vl(x), Vl(y)) => x.len() == y.len() && x.iter().zip(y).all(|(p, q)| e(p, q)),
        (Global(x), Global(y)) | (QStr(x), QStr(y)) | (Ctor(x), Ctor(y)) => x == y,
        (LI(x), LI(y)) | (LF(x), LF(y)) | (LB(x), LB(y)) | (LH(x), LH(y)) | (LP(x), LP(y)) | (LQ(x), LQ(y)) | (LR(x), LR(y)) => {
            e(x, y)
        }
        _ => false,
    }
}

fn num_eq(v: &V, n: i128) -> bool {
    py_eq(v, &Int(n), false)
}

#[derive(Clone, Debug)]
enum Flags {
    Cmp(V, V, u32, Option<Rc<str>>),
    Fcmp(V, V),
    Tst,
}

fn flags_eq(a: &Option<Flags>, b: &Option<Flags>) -> bool {
    match (a, b) {
        (None, None) => true,
        (Some(Flags::Tst), Some(Flags::Tst)) => true,
        (Some(Flags::Fcmp(a1, b1)), Some(Flags::Fcmp(a2, b2))) => py_eq(a1, a2, true) && py_eq(b1, b2, true),
        (Some(Flags::Cmp(a1, b1, w1, r1)), Some(Flags::Cmp(a2, b2, w2, r2))) => {
            py_eq(a1, a2, true) && py_eq(b1, b2, true) && w1 == w2 && r1 == r2
        }
        _ => false,
    }
}

#[derive(Clone, Default)]
struct State {
    r: HashMap<Rc<str>, V>,
    mem: HashMap<i128, V>,
    l2c: HashMap<i128, V>,
    lua: Vec<V>,
    flags: Option<Flags>,
}

fn excute_of(v: &V) -> Option<V> {
    match v {
        Bool(x) if matches!(**x, Excute(_)) => Some(Bool(Box::new(Excute(None)))),
        LR(x) if matches!(**x, Excute(_)) => Some(LR(Box::new(Excute(None)))),
        _ => None,
    }
}

fn meet_map<K: std::hash::Hash + Eq + Clone>(d: &mut HashMap<K, V>, od: &HashMap<K, V>) {
    let unk = Unk;
    let keys: Vec<K> = d.keys().cloned().collect();
    for k in keys {
        let o = od.get(&k).unwrap_or(&unk);
        let cur = &d[&k];
        if !py_eq(o, cur, false) {
            let e = excute_of(cur);
            match (e, excute_of(o)) {
                (Some(e), Some(eo)) if py_eq(&e, &eo, false) => {
                    d.insert(k, e);
                }
                _ => {
                    d.remove(&k);
                }
            }
        }
    }
}

fn meet(states: &[State]) -> State {
    let mut s = states[0].clone();
    for o in &states[1..] {
        meet_map(&mut s.r, &o.r);
        meet_map(&mut s.mem, &o.mem);
        meet_map(&mut s.l2c, &o.l2c);
        let lua_eq = s.lua.len() == o.lua.len() && s.lua.iter().zip(&o.lua).all(|(a, b)| py_eq(a, b, true));
        if !lua_eq {
            s.lua.clear();
        }
        if !flags_eq(&s.flags, &o.flags) {
            s.flags = None;
        }
    }
    s
}

/// Canonical register: x0/w0 -> x0, s0/d0/q0/v0 -> v0, sp/wsp -> sp, xzr/wzr -> zr.
fn reg(name: &str) -> String {
    match name {
        "sp" | "wsp" => return "sp".into(),
        "xzr" | "wzr" => return "zr".into(),
        "fp" => return "x29".into(),
        "lr" => return "x30".into(),
        _ => {}
    }
    let c = name.chars().next().unwrap_or(' ');
    if c == 'x' || c == 'w' {
        return format!("x{}", &name[1..]);
    }
    if "sdqvbh".contains(c) {
        return format!("v{}", name[1..].split('.').next().unwrap_or(""));
    }
    name.to_string()
}

const CC_OP: &[(&str, &str)] = &[
    ("eq", "=="), ("ne", "!="), ("lt", "<"), ("lo", "<"), ("cc", "<"), ("le", "<="), ("ls", "<="), ("gt", ">"), ("hi", ">"),
    ("ge", ">="), ("hs", ">="), ("cs", ">="),
];
const FCC_OP: &[(&str, &str)] = &[
    ("eq", "=="), ("ne", "!="), ("mi", "<"), ("lt", "<"), ("ls", "<="), ("le", "<="), ("gt", ">"), ("hi", ">"), ("ge", ">="),
    ("pl", ">="),
];
const COND_INV: &[&str] = &["eq", "ne", "lt", "ge", "le", "gt", "lo", "hs", "ls", "hi", "mi", "pl", "cc", "cs"];

fn lookup<'a>(t: &[(&str, &'a str)], k: &'a str) -> &'a str {
    t.iter().find(|(a, _)| *a == k).map(|(_, b)| *b).unwrap_or(k)
}

fn eval_cond(cc: &str, a: i128, b: i128, width: u32) -> bool {
    let mask = (1i128 << width) - 1;
    let (ua, ub) = (a & mask, b & mask);
    let sa = if ua >> (width - 1) != 0 { ua - (1i128 << width) } else { ua };
    let sb = if ub >> (width - 1) != 0 { ub - (1i128 << width) } else { ub };
    match cc {
        "eq" => ua == ub,
        "ne" => ua != ub,
        "lt" => sa < sb,
        "ge" => sa >= sb,
        "le" => sa <= sb,
        "gt" => sa > sb,
        "lo" | "cc" => ua < ub,
        "hs" | "cs" => ua >= ub,
        "ls" => ua <= ub,
        "hi" => ua > ub,
        "mi" => ((ua - ub) & mask) >> (width - 1) == 1,
        "pl" => ((ua - ub) & mask) >> (width - 1) == 0,
        _ => false,
    }
}

// --- float formatting ---------------------------------------------------------------------------

/// Python's repr() of a float.
pub fn py_repr(f: f64) -> String {
    if f.is_nan() {
        return "nan".into();
    }
    if f.is_infinite() {
        return if f > 0.0 { "inf".into() } else { "-inf".into() };
    }
    if f == 0.0 {
        return if f.is_sign_negative() { "-0.0".into() } else { "0.0".into() };
    }
    let s = format!("{:e}", f);
    let (neg, s) = match s.strip_prefix('-') {
        Some(r) => (true, r),
        None => (false, s.as_str()),
    };
    let (m, e) = s.split_once('e').unwrap();
    let e: i32 = e.parse().unwrap();
    let digits: String = m.chars().filter(|c| *c != '.').collect();
    let decpt = e + 1;
    let mut out = String::new();
    if neg {
        out.push('-');
    }
    if decpt <= -4 || decpt > 16 {
        out.push_str(&digits[..1]);
        if digits.len() > 1 {
            out.push('.');
            out.push_str(&digits[1..]);
        }
        let x = decpt - 1;
        let _ = write!(out, "e{}{:02}", if x < 0 { '-' } else { '+' }, x.abs());
    } else if decpt <= 0 {
        out.push_str("0.");
        for _ in 0..(-decpt) {
            out.push('0');
        }
        out.push_str(&digits);
    } else if decpt as usize >= digits.len() {
        out.push_str(&digits);
        for _ in 0..(decpt as usize - digits.len()) {
            out.push('0');
        }
        out.push_str(".0");
    } else {
        out.push_str(&digits[..decpt as usize]);
        out.push('.');
        out.push_str(&digits[decpt as usize..]);
    }
    out
}

/// The Python's fmt_float: the shortest '%.*g' that reads back as the same f32, as repr().
fn fmt_float(f: f64) -> String {
    if f.is_nan() || f.is_infinite() {
        return py_repr(f);
    }
    let f32v = f as f32;
    for p in 1..10usize {
        let s = format!("{:.*e}", p - 1, f32v as f64);
        let v: f64 = s.parse().unwrap();
        if v as f32 == f32v {
            return py_repr(v);
        }
    }
    py_repr(f32v as f64)
}

fn hex010(v: i128) -> String {
    if v < 0 {
        format!("-{:09x}", -v)
    } else {
        format!("{:010x}", v)
    }
}

// --- instructions -------------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq)]
enum OpT {
    Reg,
    Imm,
    Mem,
    Fp,
    Other,
}

#[derive(Clone)]
struct Op {
    t: OpT,
    reg: Option<Rc<str>>, // the union read as a register (its name)
    imm: i64,             // the union read as an immediate
    base: Option<Rc<str>>,
    index: Option<Rc<str>>,
    disp: i32,
    fp: f64,
    shift_t: u8,
    shift_v: u32,
    vector_index: i32,
}

struct Ins {
    address: u64,
    m: String,
    op_str: String,
    ops: Vec<Op>,
    writeback: bool,
    written: Vec<Rc<str>>,
}

impl Ins {
    fn rn(&self, k: usize) -> Rc<str> {
        self.ops[k].reg.clone().unwrap_or_else(|| Rc::from(""))
    }
    fn op(&self, k: isize) -> &Op {
        let i = if k < 0 { self.ops.len() as isize + k } else { k } as usize;
        &self.ops[i]
    }
    fn is_branch(&self) -> bool {
        matches!(self.m.as_str(), "b" | "ret" | "udf" | "br" | "cbz" | "cbnz" | "tbz" | "tbnz") || self.m.starts_with("b.")
    }
}

enum Cond {
    None,
    B(bool),
    S(V),
}

#[derive(Clone)]
enum Part {
    Str(String),
    Int(i64),
    Tgt(bool, u64), // (is @body, block)
    Val(V),
}

struct OpRec {
    key: (i64, i64, i64),
    seq: i64,
    parts: Vec<Part>,
}

struct Script {
    cat: String,
    name: String,
    agent: String,
    hash: i128,
    body: u64,
    ops: Vec<OpRec>,
    notes: Vec<String>,
    unknown: i64,
    pos: HashMap<u64, usize>,
}

type Blocks = HashMap<u64, (u64, Vec<(bool, u64)>)>; // start -> (end, [(taken, succ)])

struct Interp<'a> {
    n: &'a Nro,
    consts: &'a [String],
    cs: Capstone,
    cache: HashMap<u64, Rc<Ins>>,
    regnames: HashMap<u16, Rc<str>>,
    dm: HashMap<String, String>,
    local_names: HashSet<u64>,
    bodies: HashMap<u64, String>,
    vtable: Option<i128>,
    last_ret: Option<i64>,
    last_sym: V,
    depth: i32,
    // per script
    sc: Script,
    seq: i64,
    pos: i64,
    top: i64,
    loops: HashMap<u64, Vec<u64>>,
    markers: HashMap<u64, usize>,
}

type R<T> = Result<T, String>;

fn new_script() -> Script {
    Script {
        cat: String::new(),
        name: String::new(),
        agent: String::new(),
        hash: 0,
        body: 0,
        ops: vec![],
        notes: vec![],
        unknown: 0,
        pos: HashMap::new(),
    }
}

impl<'a> Interp<'a> {
    fn new(n: &'a Nro, consts: &'a [String]) -> Interp<'a> {
        let cs = Capstone::new()
            .arm64()
            .mode(capstone::arch::arm64::ArchMode::Arm)
            .detail(true)
            .build()
            .expect("capstone");
        let mut dm = HashMap::new();
        for nm in n.plt.values().chain(n.imp_at.values()).chain(n.defined.iter().map(|d| &d.0)) {
            if !dm.contains_key(nm) {
                dm.insert(nm.clone(), demangle_raw(nm));
            }
        }
        let local_names = n.defined.iter().map(|d| d.1).collect();
        Interp {
            n,
            consts,
            cs,
            cache: HashMap::new(),
            regnames: HashMap::new(),
            dm,
            local_names,
            bodies: HashMap::new(),
            vtable: None,
            last_ret: None,
            last_sym: None_,
            depth: 0,
            sc: new_script(),
            seq: 0,
            pos: 0,
            top: 0,
            loops: HashMap::new(),
            markers: HashMap::new(),
        }
    }

    fn demangle(&self, n: &str) -> String {
        match self.dm.get(n) {
            Some(s) => s.clone(),
            None => demangle_raw(n),
        }
    }

    fn regname(&mut self, id: u32) -> Option<Rc<str>> {
        if id == 0 {
            return None;
        }
        let id16 = id as u16;
        if let Some(s) = self.regnames.get(&id16) {
            return Some(s.clone());
        }
        let s: Rc<str> = Rc::from(self.cs.reg_name(RegId(id16)).unwrap_or_default());
        self.regnames.insert(id16, s.clone());
        Some(s)
    }

    fn insn(&mut self, a: u64) -> R<Rc<Ins>> {
        if let Some(i) = self.cache.get(&a) {
            return Ok(i.clone());
        }
        let undecodable = || format!("undecodable instruction at {:x}", a);
        let bytes = self.n.mem.get(a as usize..(a as usize).saturating_add(4)).ok_or_else(undecodable)?;
        let insns = self.cs.disasm_count(bytes, a, 1).map_err(|_| undecodable())?;
        let i = insns.iter().next().ok_or_else(undecodable)?;
        let detail = self.cs.insn_detail(i).map_err(|_| undecodable())?;
        let arch = detail.arch_detail();
        let d = arch.arm64().ok_or_else(undecodable)?;
        let written_ids: Vec<RegId> = detail.regs_write().to_vec();
        let mut raw = vec![];
        for o in d.operands() {
            let (st, sv) = match o.shift {
                Arm64Shift::Invalid => (0, 0),
                Arm64Shift::Lsl(v) => (1, v),
                Arm64Shift::Msl(v) => (2, v),
                Arm64Shift::Lsr(v) => (3, v),
                Arm64Shift::Asr(v) => (4, v),
                Arm64Shift::Ror(v) => (5, v),
            };
            let vi = o.vector_index.map(|v| v as i32).unwrap_or(-1);
            let (t, regid, imm, base, index, disp, fp) = match o.op_type {
                Arm64OperandType::Reg(r) => (OpT::Reg, r.0 as u32, r.0 as i64, r.0 as u32, 0u32, 0i32, 0.0),
                Arm64OperandType::Imm(v) => (OpT::Imm, 0, v, 0, 0, 0, 0.0),
                Arm64OperandType::Mem(m) => {
                    let (b, x) = (m.base().0 as u32, m.index().0 as u32);
                    (OpT::Mem, b, (b as i64) | ((x as i64) << 32), b, x, m.disp(), 0.0)
                }
                Arm64OperandType::Fp(f) => (OpT::Fp, 0, f.to_bits() as i64, 0, 0, 0, f),
                Arm64OperandType::Cimm(v) => (OpT::Other, 0, v, 0, 0, 0, 0.0),
                _ => (OpT::Other, 0, 0, 0, 0, 0, 0.0),
            };
            raw.push((t, regid, imm, base, index, disp, fp, st, sv, vi));
        }
        let writeback = d.writeback();
        let m = i.mnemonic().unwrap_or("").to_string();
        let op_str = i.op_str().unwrap_or("").to_string();
        drop(insns);
        let mut ops = vec![];
        for (t, regid, imm, base, index, disp, fp, st, sv, vi) in raw {
            ops.push(Op {
                t,
                reg: self.regname(regid),
                imm,
                base: self.regname(base),
                index: self.regname(index),
                disp,
                fp,
                shift_t: st,
                shift_v: sv,
                vector_index: vi,
            });
        }
        let mut written = vec![];
        for r in written_ids {
            if let Some(n) = self.regname(r.0 as u32) {
                written.push(n);
            }
        }
        let ins = Rc::new(Ins { address: a, m, op_str, ops, writeback, written });
        self.cache.insert(a, ins.clone());
        Ok(ins)
    }

    // -- CFG -------------------------------------------------------------------------------------

    fn is_unwind(&self, i: &Ins) -> bool {
        i.m == "bl" && self.n.plt.get(&(i.ops[0].imm as u64)).map(|s| s == "_Unwind_Resume").unwrap_or(false)
    }

    fn is_tail(&self, t: u64) -> bool {
        self.n.plt.contains_key(&t) || self.local_names.contains(&t)
    }

    fn cfg(&mut self, entry: u64) -> R<Blocks> {
        let mut leaders: HashSet<u64> = HashSet::from([entry]);
        let mut seen: HashSet<u64> = HashSet::new();
        let mut todo = vec![entry];
        while let Some(mut a) = todo.pop() {
            while !seen.contains(&a) {
                seen.insert(a);
                let i = self.insn(a)?;
                let m = i.m.as_str();
                if m == "ret" || m == "udf" || m == "br" || self.is_unwind(&i) {
                    break;
                }
                if m == "b" {
                    let t = i.ops[0].imm as u64;
                    if self.is_tail(t) {
                        break;
                    }
                    leaders.insert(t);
                    todo.push(t);
                    break;
                }
                if i.is_branch() {
                    let t = i.op(-1).imm as u64;
                    leaders.insert(t);
                    leaders.insert(a + 4);
                    todo.push(t);
                }
                a += 4;
            }
        }
        let mut blocks = HashMap::new();
        for &start in &leaders {
            let mut a = start;
            loop {
                let i = self.insn(a)?;
                let m = i.m.as_str();
                let succ;
                if m == "ret" || m == "udf" || m == "br" || self.is_unwind(&i) {
                    succ = vec![];
                } else if m == "b" {
                    let t = i.ops[0].imm as u64;
                    succ = if self.is_tail(t) { vec![] } else { vec![(true, t)] };
                } else if i.is_branch() {
                    succ = vec![(true, i.op(-1).imm as u64), (false, a + 4)];
                } else if leaders.contains(&(a + 4)) {
                    succ = vec![(false, a + 4)];
                } else {
                    a += 4;
                    continue;
                }
                blocks.insert(start, (a + 4, succ));
                break;
            }
        }
        Ok(blocks)
    }

    fn rpo(entry: u64, blocks: &Blocks) -> Vec<u64> {
        let mut order = vec![];
        let mut seen = HashSet::from([entry]);
        let succs = |b: u64| -> Vec<u64> { blocks[&b].1.iter().map(|s| s.1).collect() };
        let mut stack: Vec<(u64, Vec<u64>, usize)> = vec![(entry, succs(entry), 0)];
        while let Some(top) = stack.last_mut() {
            let b = top.0;
            if top.2 >= top.1.len() {
                order.push(b);
                stack.pop();
                continue;
            }
            let nxt = top.1[top.2];
            top.2 += 1;
            if !seen.contains(&nxt) {
                seen.insert(nxt);
                stack.push((nxt, succs(nxt), 0));
            }
        }
        order.reverse();
        order
    }

    fn run_script(&mut self, agent_reg: &str) -> R<()> {
        let body = self.sc.body;
        let blocks = self.cfg(body)?;
        let order = Self::rpo(body, &blocks);
        let pos: HashMap<u64, usize> = order.iter().enumerate().map(|(k, b)| (*b, k)).collect();
        self.sc.pos = pos.clone();
        self.seq = 0;
        let mut st = State::default();
        st.r.insert("sp".into(), Int(STACK_TOP));
        st.r.insert("x29".into(), Int(STACK_TOP));
        st.r.insert("x0".into(), Int(RET_SLOT));
        st.r.insert("x8".into(), Int(RET_SLOT));
        st.r.insert(agent_reg.into(), Ptr("agent".into(), 0));
        let mut incoming: HashMap<u64, Vec<State>> = HashMap::from([(body, vec![st])]);
        self.loops = natural_loops(&blocks, &pos);
        self.markers.clear();
        let mut entry_state: HashMap<u64, State> = HashMap::new();
        let mut dead_calls = 0;
        for (k, &b) in order.iter().enumerate() {
            let (end, succ) = blocks[&b].clone();
            let ins = incoming.remove(&b).unwrap_or_default();
            if ins.is_empty() {
                let mut a = b;
                while a < end {
                    let i = self.insn(a)?;
                    if i.m == "bl" {
                        let t = i.ops[0].imm as u64;
                        if let Some(nm) = self.n.plt.get(&t) {
                            if !self.demangle(nm).starts_with("lib::") {
                                dead_calls += 1;
                            }
                        }
                    }
                    a += 4;
                }
                continue;
            }
            let mut cur = if ins.len() == 1 { ins[0].clone() } else { meet(&ins) };
            entry_state.insert(b, cur.clone());
            self.pos = k as i64;
            let mut a = b;
            while a + 4 < end {
                self.top = a as i64;
                let i = self.insn(a)?;
                self.exec(&mut cur, &i)?;
                a += 4;
            }
            self.top = (end - 4) as i64;
            let last = self.insn(end - 4)?;
            if !last.is_branch() && !self.is_unwind(&last) {
                self.exec(&mut cur, &last)?;
            }
            let nxt = order.get(k + 1).copied();
            self.leave(cur, b, &last, &succ, &pos, nxt, &mut incoming, &entry_state)?;
        }
        if dead_calls > 0 && agent_reg == "x1" {
            self.sc.notes.push(format!("{} commands in code that constants rule out", dead_calls));
        }
        self.sc.ops.sort_by_key(|o| o.key);
        Ok(())
    }

    fn unknown(&mut self, what: String) {
        self.emit(vec![Part::Str("unknown".into()), Part::Str(what)]);
        self.sc.unknown += 1;
    }

    fn emit(&mut self, parts: Vec<Part>) -> i64 {
        self.seq += 1;
        self.sc.ops.push(OpRec { key: (self.pos, self.top, self.seq), seq: self.seq, parts });
        self.seq
    }

    fn marker(&mut self, header: u64, count: i64) {
        match self.markers.get(&header) {
            None => {
                let p = self.sc.pos[&header] as i64;
                self.sc.ops.push(OpRec { key: (p, -1, 0), seq: -1, parts: vec![Part::Str("loop".into()), Part::Int(count)] });
                self.markers.insert(header, self.sc.ops.len() - 1);
            }
            Some(&ix) => {
                if count != 0 {
                    if let Part::Int(0) = self.sc.ops[ix].parts[1] {
                        self.sc.ops[ix].parts[1] = Part::Int(count);
                    }
                }
            }
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn leave(
        &mut self,
        st: State,
        b: u64,
        last: &Ins,
        succ: &[(bool, u64)],
        pos: &HashMap<u64, usize>,
        nxt: Option<u64>,
        incoming: &mut HashMap<u64, Vec<State>>,
        entry_state: &HashMap<u64, State>,
    ) -> R<()> {
        let m = last.m.as_str();
        if m == "b" && succ.is_empty() {
            let mut st = st;
            self.call(&mut st, last.ops[0].imm as u64, last.address)?;
            return Ok(());
        }
        if succ.is_empty() {
            return Ok(());
        }
        let cond = if m == "b" {
            Cond::B(true)
        } else if last.is_branch() {
            self.branch_cond(&st, last)
        } else {
            Cond::None
        };
        let back: Vec<(bool, u64)> = succ.iter().copied().filter(|(_, t)| pos[t] <= pos[&b]).collect();
        if !back.is_empty() && matches!(cond, Cond::B(_)) && succ.len() == 2 {
            let (k, h) = back[0];
            match self.trip_count(&st, entry_state.get(&h), last, k) {
                None => {
                    let what = format!("backward branch at {:x} to {:x} ({} {}): no trip count", last.address, h, m, last.op_str);
                    self.unknown(what);
                }
                Some(n) => {
                    self.marker(h, n);
                    self.emit(vec![Part::Str("endloop".into())]);
                }
            }
            for &(_, t) in succ {
                if pos[&t] > pos[&b] {
                    incoming.entry(t).or_default().push(st.clone());
                    if Some(t) != nxt {
                        self.emit(vec![Part::Str("goto".into()), Part::Tgt(false, t)]);
                    }
                }
            }
            return Ok(());
        }
        for &(taken, t) in succ {
            let c = if taken {
                match &cond {
                    Cond::None => Cond::None,
                    Cond::B(x) => Cond::B(*x),
                    Cond::S(v) => Cond::S(v.clone()),
                }
            } else {
                match &cond {
                    Cond::None => Cond::None,
                    Cond::B(x) => Cond::B(!*x),
                    Cond::S(v) => Cond::S(Not(Box::new(v.clone()))),
                }
            };
            if let Cond::B(false) = c {
                continue;
            }
            let plain = matches!(c, Cond::None | Cond::B(true));
            if pos[&t] > pos[&b] {
                incoming.entry(t).or_default().push(st.clone());
                if Some(t) == nxt && !taken {
                    continue;
                }
                if plain {
                    self.emit(vec![Part::Str("goto".into()), Part::Tgt(false, t)]);
                } else if let Cond::S(v) = c {
                    self.emit(vec![Part::Str("jmp_if".into()), Part::Val(v), Part::Tgt(false, t)]);
                }
                continue;
            }
            self.marker(t, 0);
            let latches = &self.loops[&t];
            let mut last_latch = latches[0];
            for &x in latches {
                if pos[&x] > pos[&last_latch] {
                    last_latch = x;
                }
            }
            if plain && b != last_latch {
                self.emit(vec![Part::Str("goto".into()), Part::Tgt(true, t)]);
            } else if plain {
                self.emit(vec![Part::Str("endloop".into())]);
            } else if let Cond::S(v) = c {
                if b == last_latch {
                    let other: Vec<u64> = succ.iter().filter(|(kk, _)| *kk != taken).map(|x| x.1).collect();
                    if let Some(&o) = other.first() {
                        self.emit(vec![Part::Str("jmp_if".into()), Part::Val(Not(Box::new(v))), Part::Tgt(false, o)]);
                    }
                    self.emit(vec![Part::Str("endloop".into())]);
                } else {
                    self.emit(vec![Part::Str("jmp_if".into()), Part::Val(v), Part::Tgt(true, t)]);
                }
            }
        }
        Ok(())
    }

    fn trip_count(&mut self, st: &State, hs: Option<&State>, i: &Ins, taken: bool) -> Option<i64> {
        let hs = hs?;
        let Some(Flags::Cmp(a, b, width, regname)) = &st.flags else { return None };
        if !i.m.starts_with("b.") {
            return None;
        }
        let (Int(a), Int(b)) = (a, b) else { return None };
        let regname = regname.as_ref()?;
        let Int(r0) = self.get(hs, regname) else { return None };
        let step = a - r0;
        if step == 0 {
            return None;
        }
        let cc = &i.m[2..];
        let (mut v, mut n) = (*a, 1i64);
        while eval_cond(cc, v, *b, *width) == taken {
            n += 1;
            v = v.wrapping_add(step);
            if n > 100000 {
                return None;
            }
        }
        Some(n)
    }

    // -- values ----------------------------------------------------------------------------------

    fn get(&self, st: &State, name: &str) -> V {
        let r = reg(name);
        if r == "zr" {
            return Int(0);
        }
        let v = st.r.get(r.as_str()).cloned().unwrap_or(Unk);
        let c = name.chars().next().unwrap_or(' ');
        if let Int(x) = v {
            if c == 'w' {
                return Int(x & M32);
            }
        }
        if c == 's' || c == 'd' {
            if let Vl(l) = &v {
                return l[0].clone();
            }
        }
        v
    }

    fn set(&self, st: &mut State, name: &str, v: V) {
        let r = reg(name);
        if r == "zr" {
            return;
        }
        let v = match v {
            Int(x) => Int(x & if name.starts_with('w') { M32 } else { M64 }),
            o => o,
        };
        st.r.insert(Rc::from(r.as_str()), v);
    }

    fn op_val(&self, st: &State, op: &Op) -> V {
        match op.t {
            OpT::Reg => {
                let v = self.get(st, op.reg.as_deref().unwrap_or(""));
                if let Int(x) = v {
                    if op.shift_t != 0 && op.shift_v != 0 {
                        return match op.shift_t {
                            1 => Int(x.wrapping_shl(op.shift_v) & M64),
                            2 => Int(x >> op.shift_v),
                            _ => Unk,
                        };
                    }
                }
                v
            }
            OpT::Imm => {
                let mut v = op.imm as i128;
                if op.shift_t == 1 && op.shift_v != 0 {
                    v = v.wrapping_shl(op.shift_v);
                }
                Int(v & M64)
            }
            OpT::Fp => Float(op.fp),
            _ => Unk,
        }
    }

    fn addr_of(&self, st: &State, op: &Op) -> V {
        let base = match &op.base {
            Some(b) => self.get(st, b),
            None => Int(0),
        };
        let off = if let Some(ix) = &op.index {
            let Int(mut idx) = self.get(st, ix) else { return Unk };
            if op.shift_t == 1 && op.shift_v != 0 {
                idx = idx.wrapping_shl(op.shift_v);
            }
            idx + op.disp as i128
        } else {
            op.disp as i128
        };
        add(&base, &Int(off))
    }

    fn load(&self, st: &State, a: &V, size: usize, fp: bool) -> V {
        match a {
            Int(a) => {
                if let Some(v) = st.mem.get(a) {
                    if let (Int(x), true) = (v, size < 8) {
                        return Int(x & ((1i128 << (8 * size)) - 1));
                    }
                    return v.clone();
                }
                if *a >= 0 && *a < self.n.mem.len() as i128 - 8 {
                    if let Some(nm) = self.n.imp_at.get(a) {
                        if nm.contains("const_value_table") {
                            return Ptr("ctab".into(), 0);
                        }
                        if nm == "_ZN3lib8L2CValue3NILE" {
                            return Ptr("nil".into(), 0);
                        }
                        return Ptr(Rc::from(format!("import:{nm}").as_str()), 0);
                    }
                    let o = *a as usize;
                    let m = &self.n.mem;
                    if fp {
                        return if size == 4 {
                            Float(f32::from_le_bytes(m[o..o + 4].try_into().unwrap()) as f64)
                        } else {
                            Float(f64::from_le_bytes(m[o..o + 8].try_into().unwrap()))
                        };
                    }
                    let mut v: i128 = 0;
                    for k in 0..size {
                        v |= (*m.get(o + k).unwrap_or(&0) as i128) << (8 * k);
                    }
                    return Int(v);
                }
                Unk
            }
            Ptr(base, off) => {
                if &**base == "agent" {
                    if *off == 0 {
                        if let Some(vt) = self.vtable {
                            return Int(vt);
                        }
                    }
                    return match *off {
                        8 => Lua,
                        0x40 => Boma,
                        o => AgentField(o),
                    };
                }
                if &**base == "ctab" {
                    return Const(off.div_euclid(4));
                }
                if let Some(nm) = base.strip_prefix("import:") {
                    if *off == 0 {
                        return Global(Rc::from(nm));
                    }
                }
                Unk
            }
            _ => Unk,
        }
    }

    fn store(&self, st: &mut State, a: &V, v: V) {
        if let Int(a) = a {
            st.mem.insert(*a, v);
        }
    }

    fn branch_cond(&self, st: &State, i: &Ins) -> Cond {
        let m = i.m.as_str();
        let q = |s: String| Cond::S(QStr(Rc::from(s.as_str())));
        if matches!(m, "cbz" | "cbnz" | "tbz" | "tbnz") {
            let v = self.get(st, &i.rn(0));
            if m.starts_with('t') {
                let bit = i.ops[1].imm;
                if let Int(x) = v {
                    let z = (x >> (bit as u32).min(127)) & 1 == 0;
                    return Cond::B(if m == "tbz" { z } else { !z });
                }
                if bit == 0 {
                    if let Bool(x) = &v {
                        return Cond::S(if m == "tbz" { Not(x.clone()) } else { (**x).clone() });
                    }
                }
                return q(format!("{} {}", m, i.op_str));
            }
            if let Int(x) = v {
                return Cond::B((x == 0) == (m == "cbz"));
            }
            if matches!(v, Boma | Bobj | Lua | Ptr(..) | Global(_)) {
                return Cond::B(m == "cbnz");
            }
            if let Bool(x) = &v {
                return Cond::S(if m == "cbz" { Not(x.clone()) } else { (**x).clone() });
            }
            return q(format!("{} {}", m, i.op_str));
        }
        let cc = &m[2..];
        match &st.flags {
            None => q(format!("{} (no flags)", m)),
            Some(Flags::Cmp(a, b, width, _)) => {
                if let (Int(a), Int(b)) = (a, b) {
                    return Cond::B(eval_cond(cc, *a, *b, *width));
                }
                Cond::S(Cmp(Rc::from(lookup(CC_OP, cc)), Box::new(a.clone()), Box::new(b.clone())))
            }
            Some(Flags::Fcmp(a, b)) => {
                if let (Float(a), Float(b)) = (a, b) {
                    let (a, b) = (*a, *b);
                    let r = match cc {
                        "eq" => a == b,
                        "ne" => a != b,
                        "gt" => a > b,
                        "ge" => a >= b,
                        "mi" => a < b,
                        "lt" => !(a >= b),
                        "ls" => a <= b,
                        "le" => !(a > b),
                        "hi" => !(a <= b),
                        "pl" => !(a < b),
                        _ => return q(m.to_string()),
                    };
                    return Cond::B(r);
                }
                Cond::S(Cmp(Rc::from(lookup(FCC_OP, cc)), Box::new(a.clone()), Box::new(b.clone())))
            }
            Some(Flags::Tst) => q(format!("{} tst", m)),
        }
    }

    fn lanes(&self, v: &V) -> Vec<V> {
        match v {
            Vl(l) => l.clone(),
            o => vec![o.clone(), Unk, Unk, Unk],
        }
    }

    fn exec(&mut self, st: &mut State, i: &Ins) -> R<()> {
        let m = i.m.as_str();
        let ops = &i.ops;
        let g = |s: &Self, st: &State, k: usize| s.op_val(st, &ops[k]);
        if m == "bl" {
            return self.call(st, ops[0].imm as u64, i.address);
        }
        if m == "blr" {
            let t = self.get(st, &i.rn(0));
            match &t {
                Ptr(b, 0) if b.starts_with("import:") => {
                    let nm = b["import:".len()..].to_string();
                    self.import_call(st, &nm, i.address)?;
                }
                Int(x) if *x != 0 => self.call(st, *x as u64, i.address)?,
                _ => {
                    self.sc.unknown += 1;
                    self.emit(vec![Part::Str("unknown".into()), Part::Str(format!("indirect call at {:x}", i.address))]);
                    clobber(st);
                }
            }
            return Ok(());
        }
        if (m == "mov" || m == "ins") && ops.len() == 2 && ops[0].vector_index != -1 {
            let d = reg(&i.rn(0));
            let mut lanes = self.lanes(st.r.get(d.as_str()).unwrap_or(&Unk));
            let v = if ops[1].t == OpT::Reg && ops[1].vector_index != -1 {
                let src = self.lanes(st.r.get(reg(&i.rn(1)).as_str()).unwrap_or(&Unk));
                src.get(ops[1].vector_index as usize).cloned().unwrap_or(Unk)
            } else {
                as_float(g(self, st, 1))
            };
            if ops[0].vector_index < 4 {
                lanes[ops[0].vector_index as usize] = v;
            }
            st.r.insert(Rc::from(d.as_str()), Vl(lanes));
            return Ok(());
        }
        if m == "movi" {
            let v = g(self, st, 1);
            let d = reg(&i.rn(0));
            st.r.insert(Rc::from(d.as_str()), if num_eq(&v, 0) { Vl(vec![Float(0.0); 4]) } else { Unk });
            return Ok(());
        }
        if matches!(m, "mov" | "movz" | "fmov" | "orr") && ops.len() == 2 {
            let mut v = g(self, st, 1);
            let d = i.rn(0);
            let d0 = d.chars().next().unwrap_or(' ');
            if m == "fmov" && matches!(v, Int(_)) && (d0 == 's' || d0 == 'd') && ops[1].t == OpT::Reg {
                let Int(x) = v else { unreachable!() };
                v = if d0 == 's' { Float(f32::from_bits((x & M32) as u32) as f64) } else { Float(f64::from_bits(x as u64)) };
            } else if m == "fmov" && matches!(v, Float(_)) && (d0 == 'w' || d0 == 'x') {
                let Float(f) = v else { unreachable!() };
                v = if d0 == 'w' { Int((f as f32).to_bits() as i128) } else { Int(f.to_bits() as i128) };
            } else if ops[1].t == OpT::Imm && (d0 == 's' || d0 == 'd') {
                if let Int(x) = v {
                    v = Float(x as f64);
                }
            }
            self.set(st, &d, v);
            return Ok(());
        }
        if m == "movk" {
            let d = i.rn(0);
            let old = self.get(st, &d);
            let sh = if ops[1].shift_t != 0 { ops[1].shift_v } else { 0 };
            let v = match old {
                Int(o) => Int((o & !(0xffffi128 << sh)) | ((ops[1].imm as i128) << sh)),
                _ => Unk,
            };
            self.set(st, &d, v);
            return Ok(());
        }
        if m == "movn" {
            let v = match g(self, st, 1) {
                Int(x) => Int(!x),
                _ => Unk,
            };
            self.set(st, &i.rn(0), v);
            return Ok(());
        }
        if m == "adrp" || m == "adr" {
            self.set(st, &i.rn(0), Int(ops[1].imm as i128));
            return Ok(());
        }
        if matches!(m, "add" | "sub" | "adds" | "subs" | "cmp" | "cmn") {
            let (a, b, d) = if m == "cmp" || m == "cmn" {
                (g(self, st, 0), g(self, st, 1), None)
            } else {
                (g(self, st, 1), g(self, st, 2), Some(i.rn(0)))
            };
            let neg = m.starts_with("sub") || m == "cmp";
            let r = if neg {
                match (&a, &b) {
                    (Int(x), Int(y)) => Int((x - y) & M64),
                    (_, Int(y)) => add(&a, &Int(-y)),
                    _ => Unk,
                }
            } else {
                add(&a, &b)
            };
            if let Some(d) = &d {
                self.set(st, d, r);
            }
            if matches!(m, "adds" | "subs" | "cmp" | "cmn") {
                let width = if i.rn(0).starts_with('w') { 32 } else { 64 };
                let first = if m == "cmp" || m == "cmn" { &ops[0] } else { &ops[1] };
                let regname = if first.t == OpT::Reg { first.reg.clone() } else { None };
                let bb = if neg {
                    b
                } else {
                    match b {
                        Int(y) => Int((-y) & M64),
                        _ => Unk,
                    }
                };
                st.flags = Some(Flags::Cmp(a, bb, width, regname));
            }
            return Ok(());
        }
        if matches!(m, "and" | "ands" | "orr" | "eor" | "tst" | "lsl" | "lsr" | "asr" | "mul" | "udiv" | "sdiv" | "bic" | "orn") {
            let (a, b, d) = if m == "tst" { (g(self, st, 0), g(self, st, 1), None) } else { (g(self, st, 1), g(self, st, 2), Some(i.rn(0))) };
            let mut r = Unk;
            if (m == "and" || m == "ands") && num_eq(&b, 1) && is_tuple(&a) {
                r = a.clone();
            }
            if let (Int(x), Int(y)) = (&a, &b) {
                let (x, y) = (*x, *y);
                r = match m {
                    "and" | "ands" | "tst" => Int(x & y),
                    "orr" => Int(x | y),
                    "eor" => Int(x ^ y),
                    "lsl" => Int(x.wrapping_shl((y & 63) as u32)),
                    "lsr" => Int(x >> (y & 63)),
                    "asr" => Int(s64(x) >> (y & 63)),
                    "mul" => Int(x.wrapping_mul(y)),
                    "bic" => Int(x & !y),
                    "orn" => Int(x | !y),
                    _ => Unk,
                };
            }
            if let Some(d) = &d {
                self.set(st, d, r.clone());
            }
            if m == "ands" || m == "tst" {
                let width = if i.rn(0).starts_with('w') { 32 } else { 64 };
                st.flags = Some(if matches!(r, Int(_)) { Flags::Cmp(r, Int(0), width, None) } else { Flags::Tst });
            }
            return Ok(());
        }
        if matches!(m, "sxtw" | "uxtw" | "sxtb" | "uxtb" | "sxth" | "uxth") {
            let mut v = g(self, st, 1);
            if let Int(x) = v {
                let bits = match m.as_bytes()[3] {
                    b'w' => 32,
                    b'b' => 8,
                    _ => 16,
                };
                let mut x = x & ((1i128 << bits) - 1);
                if m.starts_with('s') && x >> (bits - 1) != 0 {
                    x -= 1i128 << bits;
                }
                v = Int(x);
            }
            self.set(st, &i.rn(0), v);
            return Ok(());
        }
        if m == "scvtf" || m == "ucvtf" {
            let v = g(self, st, 1);
            let r = match v {
                Int(x) => {
                    let s = m.starts_with('s');
                    let x = if s && i.rn(1).starts_with('x') {
                        s64(x)
                    } else if s && x >> 31 != 0 {
                        x - (1i128 << 32)
                    } else {
                        x
                    };
                    Float(x as f64)
                }
                o => o,
            };
            self.set(st, &i.rn(0), r);
            return Ok(());
        }
        if m == "fcvtzs" || m == "fcvtzu" {
            let r = match g(self, st, 1) {
                Float(f) => Int(f.trunc() as i128),
                _ => Unk,
            };
            self.set(st, &i.rn(0), r);
            return Ok(());
        }
        if matches!(m, "fadd" | "fsub" | "fmul" | "fdiv") && ops.len() == 3 {
            let (a, b) = (g(self, st, 1), g(self, st, 2));
            let mut r = Unk;
            if let (Float(a), Float(b)) = (a, b) {
                let x = match m {
                    "fadd" => Some(a + b),
                    "fsub" => Some(a - b),
                    "fmul" => Some(a * b),
                    _ => {
                        if b != 0.0 { Some(a / b) } else { None }
                    }
                };
                if let Some(mut x) = x {
                    if i.rn(0).starts_with('s') {
                        x = x as f32 as f64;
                    }
                    r = Float(x);
                }
            }
            self.set(st, &i.rn(0), r);
            return Ok(());
        }
        if m == "fneg" {
            let r = match g(self, st, 1) {
                Float(f) => Float(-f),
                _ => Unk,
            };
            self.set(st, &i.rn(0), r);
            return Ok(());
        }
        if m == "fcmp" || m == "fcmpe" {
            let b = if ops[1].t != OpT::Fp { g(self, st, 1) } else { Float(ops[1].fp) };
            st.flags = Some(Flags::Fcmp(g(self, st, 0), b));
            return Ok(());
        }
        if matches!(m, "csel" | "csinc" | "cset" | "cinc" | "csetm" | "csneg" | "csinv" | "fcsel") {
            let cc = i.op_str.rsplit(',').next().unwrap_or("").trim().to_string();
            let mut c = None;
            if let Some(Flags::Cmp(Int(a), Int(b), w, _)) = &st.flags {
                if COND_INV.contains(&cc.as_str()) {
                    c = Some(eval_cond(&cc, *a, *b, *w));
                }
            }
            let d = i.rn(0);
            match c {
                None => self.set(st, &d, Unk),
                Some(c) => {
                    if m == "cset" {
                        self.set(st, &d, Int(c as i128));
                    } else if m == "csetm" {
                        self.set(st, &d, Int(if c { M64 } else { 0 }));
                    } else if m == "cinc" {
                        let v = g(self, st, 1);
                        let r = match (&v, c) {
                            (Int(x), true) => Int(x + 1),
                            _ => v,
                        };
                        self.set(st, &d, r);
                    } else {
                        let (a, b) = (g(self, st, 1), g(self, st, 2));
                        if c {
                            self.set(st, &d, a);
                        } else if m == "csel" || m == "fcsel" {
                            self.set(st, &d, b);
                        } else if m == "csinc" {
                            let r = match b {
                                Int(x) => Int(x + 1),
                                _ => Unk,
                            };
                            self.set(st, &d, r);
                        } else {
                            self.set(st, &d, Unk);
                        }
                    }
                }
            }
            return Ok(());
        }
        if matches!(m, "ldr" | "ldur" | "ldrb" | "ldrh" | "ldrsw" | "ldrsb" | "ldrsh" | "ldarb" | "ldar" | "ldurb" | "ldursw" | "ldp" | "ldpsw") {
            let mem_op = if i.op(-1).t == OpT::Mem { i.op(-1) } else { i.op(-2) };
            let post = i.op(-1).t == OpT::Imm;
            let ea = self.addr_of(st, mem_op);
            let mut dests = vec![i.rn(0)];
            if m.starts_with("ldp") {
                dests.push(i.rn(1));
            }
            let base = mem_op.base.clone().unwrap_or_else(|| Rc::from(""));
            let addr = if post { self.get(st, &base) } else { ea.clone() };
            for (k, d) in dests.iter().enumerate() {
                let d0 = d.chars().next().unwrap_or(' ');
                let size = if m.ends_with('b') {
                    1
                } else if m.ends_with('h') {
                    2
                } else if d0 == 'w' || d0 == 's' || matches!(m, "ldrsw" | "ldursw" | "ldpsw") {
                    4
                } else if d0 == 'q' {
                    16
                } else {
                    8
                };
                let step = if d0 == 'w' || d0 == 's' { 4 } else if d0 == 'q' { 16 } else { 8 };
                let a2 = if k > 0 { add(&addr, &Int((k * step) as i128)) } else { addr.clone() };
                let mut v = if d0 == 'q' {
                    Vl((0..4).map(|j| self.load(st, &add(&a2, &Int(4 * j)), 4, true)).collect())
                } else {
                    self.load(st, &a2, size, d0 == 's' || d0 == 'd' || d0 == 'q')
                };
                if m == "ldrsw" || m == "ldursw" {
                    if let Int(x) = v {
                        if x >> 31 != 0 {
                            v = Int(x - (1i128 << 32));
                        }
                    }
                }
                self.set(st, d, v);
            }
            if i.writeback {
                let nv = if post { add(&self.get(st, &base), &Int(i.op(-1).imm as i128)) } else { ea };
                self.set(st, &base, nv);
            }
            return Ok(());
        }
        if matches!(m, "str" | "stur" | "strb" | "strh" | "stp" | "sturb" | "stlr" | "stlrb") {
            let mem_op = if i.op(-1).t == OpT::Mem { i.op(-1) } else { i.op(-2) };
            let post = i.op(-1).t == OpT::Imm;
            let ea = self.addr_of(st, mem_op);
            let base = mem_op.base.clone().unwrap_or_else(|| Rc::from(""));
            let addr = if post { self.get(st, &base) } else { ea.clone() };
            let n = if m == "stp" { 2 } else { 1 };
            for k in 0..n {
                let nm = ops[k].reg.clone().unwrap_or_else(|| Rc::from(""));
                let d0 = nm.chars().next().unwrap_or(' ');
                let step = if d0 == 'w' || d0 == 's' { 4 } else if d0 == 'q' { 16 } else { 8 };
                let a2 = if k > 0 { add(&addr, &Int((k * step) as i128)) } else { addr.clone() };
                let v = self.get(st, &nm);
                match (d0, &v) {
                    ('q', Vl(l)) => {
                        for (j, lane) in l.iter().enumerate() {
                            self.store(st, &add(&a2, &Int(4 * j as i128)), lane.clone());
                        }
                    }
                    _ => self.store(st, &a2, v),
                }
            }
            if i.writeback {
                let nv = if post { add(&self.get(st, &base), &Int(i.op(-1).imm as i128)) } else { ea };
                self.set(st, &base, nv);
            }
            return Ok(());
        }
        if matches!(m, "nop" | "prfm" | "hint" | "dmb") {
            return Ok(());
        }
        for r in &i.written {
            self.set(st, r, Unk);
        }
        Ok(())
    }

    // -- calls -------------------------------------------------------------------------------------

    fn l2c(&self, st: &State, p: &V) -> V {
        match p {
            Ptr(b, _) if &**b == "nil" => LNil,
            Int(a) => st.l2c.get(a).cloned().unwrap_or_else(|| LQ(Box::new(Unk))),
            _ => LQ(Box::new(Unk)),
        }
    }

    fn call(&mut self, st: &mut State, t: u64, site: u64) -> R<()> {
        if let Some(nm) = self.n.plt.get(&t) {
            let nm = nm.clone();
            self.import_call(st, &nm, site)?;
        } else if let Some(name) = self.bodies.get(&t) {
            let k = self.emit(vec![Part::Str("callscript".into()), Part::Str(name.clone())]);
            clobber(st);
            st.r.insert("x0".into(), Ret(k));
        } else {
            self.inline(st, t)?;
        }
        Ok(())
    }

    fn inline(&mut self, st: &mut State, entry: u64) -> R<()> {
        if self.depth > 8 {
            return Err(format!("helper nesting too deep at {:x}", entry));
        }
        self.depth += 1;
        let r = self.inline_body(st, entry);
        self.depth -= 1;
        r
    }

    fn inline_body(&mut self, st: &mut State, entry: u64) -> R<()> {
        let mut names: Vec<String> = (19..31).map(|k| format!("x{k}")).collect();
        names.push("sp".into());
        names.extend((8..16).map(|k| format!("v{k}")));
        let saved: Vec<(String, V)> = names.into_iter().map(|r| {
            let v = st.r.get(r.as_str()).cloned().unwrap_or(Unk);
            (r, v)
        }).collect();
        st.r.insert("x30".into(), Int(0xdead0000));
        let mut a = entry;
        let mut done = false;
        for _ in 0..200000 {
            let i = self.insn(a)?;
            let m = i.m.as_str();
            if m == "ret" {
                done = true;
                break;
            }
            if m == "b" {
                let t = i.ops[0].imm as u64;
                if self.is_tail(t) {
                    self.call(st, t, a)?;
                    done = true;
                    break;
                }
                a = t;
                continue;
            }
            if m.starts_with("b.") || matches!(m, "cbz" | "cbnz" | "tbz" | "tbnz") {
                match self.branch_cond(st, &i) {
                    Cond::B(true) => {
                        a = i.op(-1).imm as u64;
                        continue;
                    }
                    Cond::B(false) => {
                        a += 4;
                        continue;
                    }
                    _ => return Err(format!("helper {:x} branches on an unknown value at {:x}", entry, a)),
                }
            }
            if matches!(m, "udf" | "br" | "blr") {
                return Err(format!("helper {:x}: {} at {:x}", entry, m, a));
            }
            self.exec(st, &i)?;
            a += 4;
        }
        if !done {
            return Err(format!("helper {:x} does not return", entry));
        }
        for (r, v) in saved {
            st.r.insert(Rc::from(r.as_str()), v);
        }
        Ok(())
    }

    fn import_call(&mut self, st: &mut State, mangled: &str, site: u64) -> R<()> {
        let name = self.demangle(mangled);
        let x = |s: &Self, st: &State, k: usize| s.get(st, &format!("x{k}"));
        let base = name.split('(').next().unwrap_or("").to_string();
        let set_x0 = |st: &mut State, v: V| {
            st.r.insert("x0".into(), v);
        };
        if base == "lib::L2CValue::L2CValue" {
            let params = split_params(&name);
            let dst = x(self, st, 0);
            let p = params.first().cloned().unwrap_or_default();
            let x1 = x(self, st, 1);
            let lv = match p.as_str() {
                "int" | "unsigned int" => LI(Box::new(match x1 {
                    Int(v) => {
                        let v = v & M32;
                        Int(if v >> 31 != 0 { v - (1i128 << 32) } else { v })
                    }
                    o => o,
                })),
                "long" | "unsigned long" | "long long" | "unsigned long long" => LI(Box::new(match x1 {
                    Int(v) => Int(s64(v)),
                    o => o,
                })),
                "float" => LF(Box::new(self.get(st, "s0"))),
                "double" => LF(Box::new(self.get(st, "d0"))),
                "bool" => LB(Box::new(match x1 {
                    Int(v) => Int(v & 1),
                    o => o,
                })),
                "phx::Hash40" => LH(Box::new(x1)),
                "lib::L2CValue const&" => self.l2c(st, &x1),
                "" => LNil,
                p if p.ends_with('*') => LP(Box::new(x1)),
                p => LQ(Box::new(Ctor(Rc::from(p)))),
            };
            if let Int(d) = dst {
                st.l2c.insert(d, lv);
            }
            clobber(st);
            set_x0(st, dst);
            return Ok(());
        }
        if base == "lib::L2CValue::~L2CValue" {
            clobber(st);
            return Ok(());
        }
        if base == "lib::L2CValue::operator=" {
            let dst = x(self, st, 0);
            if let Int(d) = dst {
                let v = self.l2c(st, &x(self, st, 1));
                st.l2c.insert(d, v);
            }
            clobber(st);
            set_x0(st, dst);
            return Ok(());
        }
        if matches!(
            base.as_str(),
            "lib::L2CValue::as_number" | "lib::L2CValue::as_integer" | "lib::L2CValue::as_bool" | "lib::L2CValue::as_hash" | "lib::L2CValue::as_pointer"
        ) {
            let lv = self.l2c(st, &x(self, st, 0));
            let v = val_of(&lv);
            clobber(st);
            if base.ends_with("as_number") {
                let r = match (&v, &lv) {
                    (Int(i), l) if !matches!(l, LH(_)) => Float(*i as f64),
                    _ => v,
                };
                st.r.insert("v0".into(), r);
            } else {
                let r = match v {
                    Float(f) => {
                        if base.ends_with("integer") { Int(f.trunc() as i128) } else { Unk }
                    }
                    o => o,
                };
                set_x0(st, r);
            }
            return Ok(());
        }
        if base == "lib::L2CValue::operator bool" {
            let lv = self.l2c(st, &x(self, st, 0));
            let v = val_of(&lv);
            clobber(st);
            let r = match v {
                Int(i) => Int((i != 0) as i128),
                Float(f) => Int((f != 0.0) as i128),
                o => Bool(Box::new(o)),
            };
            set_x0(st, r);
            return Ok(());
        }
        if base.starts_with("lib::L2CValue::operator") && name.ends_with("const") {
            let opname = base["lib::L2CValue::operator".len()..].to_string();
            let a = self.l2c(st, &x(self, st, 0));
            let b = if !split_params(&name).is_empty() { self.l2c(st, &x(self, st, 1)) } else { None_ };
            let res = Cmp(Rc::from(opname.as_str()), Box::new(a), Box::new(b));
            if matches!(opname.as_str(), "==" | "<" | "<=" | "!") || opname.starts_with("==") {
                clobber(st);
                set_x0(st, Bool(Box::new(res)));
            } else {
                if let Int(d) = x(self, st, 8) {
                    st.l2c.insert(d, LQ(Box::new(res)));
                }
                clobber(st);
            }
            return Ok(());
        }
        if base == "lib::L2CAgent::clear_lua_stack" {
            st.lua.clear();
            clobber(st);
            return Ok(());
        }
        if base == "lib::L2CAgent::push_lua_stack" {
            let v = self.l2c(st, &x(self, st, 1));
            st.lua.push(v);
            clobber(st);
            return Ok(());
        }
        if base == "lib::L2CAgent::pop_lua_stack" {
            if let Int(d) = x(self, st, 8) {
                let v = if self.last_ret.is_some() { LR(Box::new(self.last_sym.clone())) } else { LNil };
                st.l2c.insert(d, v);
            }
            clobber(st);
            return Ok(());
        }
        if base == "app::sv_system::battle_object" || base == "app::sv_system::battle_object_module_accessor" {
            clobber(st);
            set_x0(st, if base.ends_with("accessor") { Boma } else { Bobj });
            return Ok(());
        }
        if matches!(base.as_str(), "lib::utility::Variadic::get_format" | "__cxa_guard_acquire" | "__cxa_guard_release") {
            clobber(st);
            set_x0(st, Int(0));
            return Ok(());
        }
        self.command(st, &name, site);
        Ok(())
    }

    fn command(&mut self, st: &mut State, name: &str, _site: u64) {
        let base = name.split('(').next().unwrap_or("").to_string();
        let params = split_params(name);
        if base.starts_with("lua2cpp::L2CFighterAnimcmd") && base.contains("Common::") {
            let short = base.rsplit("::").next().unwrap_or("").to_string();
            let k = self.emit(vec![Part::Str("common".into()), Part::Str(short)]);
            self.last_ret = Some(k);
            clobber(st);
            return;
        }
        let lua_only = params.len() == 1 && params[0] == "lua_State*";
        let out: Vec<String>;
        if base.starts_with("app::sv_animcmd::") || (base.starts_with("app::sv_") && lua_only) {
            let short = base.rsplit("::").next().unwrap_or("").to_string();
            let args: Vec<String> =
                if lua_only { st.lua.iter().map(|v| self.fmt(v)).collect() } else { self.reg_args(st, &params[1.min(params.len())..], 1) };
            if base.starts_with("app::sv_animcmd::") {
                if (short == "frame" || short == "wait") && args.len() == 1 {
                    out = vec![short, args[0].clone()];
                } else if short != "is_excute" && py_islower(&short) {
                    out = [vec!["call".into(), short, "self".into()], args].concat();
                } else {
                    out = [vec!["call".into(), format!("macros::{short}"), "self".into()], args].concat();
                }
            } else if base.starts_with("app::sv_module_access::") || base == "app::sv_battle_object::notify_event_msc_cmd" {
                out = [vec!["call".into(), format!("{short}!"), "self".into()], args].concat();
            } else {
                out = [vec!["call".into(), base["app::".len()..].to_string(), "self".into()], args].concat();
            }
        } else if let Some(nm) = base.strip_prefix("app::lua_bind::") {
            let (md, fnn) = match nm.find("__") {
                Some(p) => (&nm[..p], &nm[p + 2..]),
                None => (nm, ""),
            };
            let fnn = fnn.strip_suffix("_impl").unwrap_or(fnn);
            let first = if params.first().map(|p| p == "app::BattleObjectModuleAccessor*").unwrap_or(false) { 1 } else { 0 };
            let args = self.reg_args(st, &params[first..], first);
            let mut o = vec!["call".to_string(), if first == 1 { format!("{md}::{fnn}") } else { format!("lua_bind::{md}::{fnn}") }];
            if first == 1 {
                o.push("self".into());
            }
            o.extend(args);
            out = o;
        } else {
            let nm = base.strip_prefix("app::").unwrap_or(&base).to_string();
            let args = self.reg_args(st, &params, 0);
            out = [vec!["call".into(), nm], args].concat();
        }
        let is_excute = out.get(1).map(|s| s == "macros::is_excute").unwrap_or(false);
        let k = self.emit(out.into_iter().map(Part::Str).collect());
        self.last_ret = Some(k);
        self.last_sym = if is_excute { Excute(Some(k)) } else { Ret(k) };
        clobber(st);
        st.r.insert("x0".into(), self.last_sym.clone());
        st.r.insert("v0".into(), self.last_sym.clone());
    }

    fn reg_args(&self, st: &State, params: &[String], first_x: usize) -> Vec<String> {
        let (mut xi, mut vi, mut stk) = (first_x, 0usize, 0i128);
        let sp = st.r.get("sp").cloned();
        let mut out = vec![];
        let stack_arg = |stk: &mut i128| -> V {
            let v = match &sp {
                Some(Int(s)) => st.mem.get(&(s + 8 * *stk)).cloned().unwrap_or(Unk),
                _ => Unk,
            };
            *stk += 1;
            v
        };
        for p in params {
            if p == "float" || p == "double" {
                let v = if vi < 8 { self.get(st, &format!("v{vi}")) } else { as_float(stack_arg(&mut stk)) };
                out.push(self.fmt(&LF(Box::new(v))));
                vi += 1;
                continue;
            }
            if let Some(k) = vector_nf(p) {
                let lanes = self.lanes(st.r.get(format!("v{vi}").as_str()).unwrap_or(&Unk));
                let parts: Vec<String> = (0..k).map(|j| self.fmt(&LF(Box::new(lanes.get(j).cloned().unwrap_or(Unk))))).collect();
                out.push(format!("(vec {})", parts.join(" ")));
                vi += 1;
                continue;
            }
            let v = if xi < 8 { self.get(st, &format!("x{xi}")) } else { stack_arg(&mut stk) };
            xi += 1;
            let pp = p.as_str();
            if pp == "bool" {
                out.push(self.fmt(&LB(Box::new(match v {
                    Int(x) => Int(x & 1),
                    o => o,
                }))));
            } else if pp == "phx::Hash40" {
                out.push(self.fmt(&LH(Box::new(v))));
            } else if pp == "lib::L2CValue const&" {
                out.push(self.fmt(&self.l2c(st, &v)));
            } else if pp == "lua_State*" {
                out.push("lua".into());
            } else if pp == "app::BattleObjectModuleAccessor*" {
                out.push(if matches!(v, Boma) { "self".into() } else { self.fmt(&LQ(Box::new(v))) });
            } else if pp.ends_with("const&") && pp.contains("Vector") {
                let n = vector_digit(pp);
                let vals: Vec<V> = (0..n)
                    .map(|k| match &v {
                        Int(a) => st.mem.get(&(a + 4 * k as i128)).cloned().unwrap_or(Unk),
                        _ => Unk,
                    })
                    .collect();
                let parts: Vec<String> = vals.into_iter().map(|x| self.fmt(&LF(Box::new(as_float(x))))).collect();
                out.push(format!("(vec {})", parts.join(" ")));
            } else if (pp.ends_with('*') || pp.ends_with('&')) && matches!(v, Boma | Bobj) {
                out.push("self".into());
            } else if pp.ends_with('*') || pp.ends_with('&') {
                out.push(self.fmt(&LQ(Box::new(v))));
            } else if matches!(pp, "unsigned long" | "long" | "unsigned long long" | "long long") {
                match v {
                    Int(x) if 0xffffffff < x && x < (1i128 << 40) => out.push(self.fmt(&LH(Box::new(Int(x))))),
                    Int(x) => out.push(self.fmt(&LI(Box::new(Int(s64(x)))))),
                    o => out.push(self.fmt(&LI(Box::new(o)))),
                }
            } else {
                let v = match v {
                    Int(x) => {
                        let x = x & M32;
                        Int(if x >> 31 != 0 && !pp.starts_with("unsigned") { x - (1i128 << 32) } else { x })
                    }
                    o => o,
                };
                out.push(self.fmt(&LI(Box::new(v))));
            }
        }
        out
    }

    // -- formatting --------------------------------------------------------------------------------

    fn fmt(&self, lv: &V) -> String {
        let (ty, v): (char, &V) = match lv {
            LNil => return "nil".into(),
            LI(v) => ('i', v),
            LF(v) => ('f', v),
            LB(v) => ('b', v),
            LH(v) => ('h', v),
            LP(v) => ('p', v),
            LQ(v) => ('?', v),
            LR(v) => ('r', v),
            _ => return "?".into(),
        };
        if is_tuple(v) {
            return self.fmt_sym(v);
        }
        match (ty, v) {
            ('i', Int(x)) => format!("i:{x}"),
            ('f', Int(x)) => format!("f:{}", fmt_float(*x as f64)),
            ('f', Float(f)) => format!("f:{}", fmt_float(*f)),
            ('b', Int(x)) => format!("b:{}", x & 1),
            ('h', Int(x)) => format!("h:0x{}", hex010(*x)),
            _ => "?".into(),
        }
    }

    fn fmt_sym(&self, v: &V) -> String {
        match v {
            Const(i) => {
                let nm = if *i >= 0 && (*i as usize) < self.consts.len() { Some(self.consts[*i as usize].clone()) } else { None };
                match nm {
                    Some(mut nm) if !nm.is_empty() => {
                        if nm.contains(':') && !nm.contains("::") {
                            nm = nm.replace(':', "::");
                        }
                        format!("c:{nm}")
                    }
                    _ => format!("c#{i}"),
                }
            }
            Ret(k) => format!("(r {k})"),
            Excute(k) => match k {
                Some(k) => format!("(r {k})"),
                None => "(excute)".into(),
            },
            Bool(x) => {
                if is_tuple(x) { self.fmt_sym(x) } else { "?".into() }
            }
            Not(x) => format!("(not {})", self.fmt_any(x)),
            Cmp(op, a, b) => {
                let f = |x: &V| -> String {
                    if matches!(x, LI(_) | LF(_) | LB(_) | LH(_) | LNil | LQ(_) | QStr(_) | LR(_)) { self.fmt(x) } else { self.fmt_any(x) }
                };
                format!("(cmp {} {} {})", op, f(a), f(b))
            }
            Ptr(b, 0) if &**b == "agent" => "self".into(),
            Global(nm) => {
                let dm = self.demangle(nm);
                match singleton(&dm) {
                    Some(s) => format!("(g {s})"),
                    None => format!("(g {})", dm.replace(' ', "")),
                }
            }
            Lua => "lua".into(),
            Boma => "boma".into(),
            _ => "?".into(),
        }
    }

    fn fmt_any(&self, v: &V) -> String {
        match v {
            Float(f) => format!("f:{}", fmt_float(*f)),
            Int(x) => {
                if x >> 63 != 0 { format!("i:{}", s64(*x)) } else { format!("i:{x}") }
            }
            None_ => "?".into(),
            t => self.fmt_sym(t),
        }
    }
}

fn val_of(lv: &V) -> V {
    match lv {
        LNil => Int(0),
        LI(v) | LF(v) | LB(v) | LH(v) | LP(v) | LQ(v) | LR(v) => (**v).clone(),
        _ => Unk,
    }
}

fn as_float(v: V) -> V {
    match v {
        Int(x) => Float(f32::from_bits((x & M32) as u32) as f64),
        o => o,
    }
}

fn add(a: &V, b: &V) -> V {
    match (a, b) {
        (Int(x), Int(y)) => Int((x + y) & M64),
        (Ptr(base, o), Int(y)) | (Int(y), Ptr(base, o)) => Ptr(base.clone(), s64(o + y)),
        _ => Unk,
    }
}

fn clobber(st: &mut State) {
    for k in 0..19 {
        st.r.remove(format!("x{k}").as_str());
    }
    for k in (0..8).chain(16..32) {
        st.r.remove(format!("v{k}").as_str());
    }
}

fn py_islower(s: &str) -> bool {
    let mut cased = false;
    for c in s.chars() {
        if c.is_uppercase() {
            return false;
        }
        if c.is_lowercase() {
            cased = true;
        }
    }
    cased
}

/// re.match(r'phx::Vector(\d)f$', p): the digit.
fn vector_nf(p: &str) -> Option<usize> {
    let r = p.strip_prefix("phx::Vector")?;
    let b = r.as_bytes();
    if b.len() == 2 && b[0].is_ascii_digit() && b[1] == b'f' {
        return Some((b[0] - b'0') as usize);
    }
    None
}

/// {'2': 2, '3': 3, '4': 4}.get(re.sub(r'.*Vector(\d).*', r'\1', p), 4)
fn vector_digit(p: &str) -> usize {
    let bytes = p.as_bytes();
    let mut best = None;
    let mut i = 0;
    while let Some(k) = p[i..].find("Vector") {
        let at = i + k + 6;
        if at < bytes.len() && bytes[at].is_ascii_digit() {
            best = Some(bytes[at]);
        }
        i = i + k + 1;
    }
    // re.sub replaces the whole (single-line) string with the digit only when it matched
    match best {
        Some(b'2') if !p.contains('\n') => 2,
        Some(b'3') if !p.contains('\n') => 3,
        Some(b'4') if !p.contains('\n') => 4,
        _ => 4,
    }
}

/// re.match(r'lib::Singleton<(?:app::|lib::)?(\w+)>::instance_', dm)
fn singleton(dm: &str) -> Option<String> {
    let r = dm.strip_prefix("lib::Singleton<")?;
    let r = r.strip_prefix("app::").or_else(|| r.strip_prefix("lib::")).unwrap_or(r);
    let n = r.bytes().take_while(|c| c.is_ascii_alphanumeric() || *c == b'_').count();
    if n == 0 || !r[n..].starts_with(">::instance_") {
        // (?:app::|lib::)? could also match empty when the prefix branch fails; \w can't hold ':'
        let r2 = dm.strip_prefix("lib::Singleton<")?;
        let n2 = r2.bytes().take_while(|c| c.is_ascii_alphanumeric() || *c == b'_').count();
        if n2 > 0 && r2[n2..].starts_with(">::instance_") {
            return Some(r2[..n2].to_string());
        }
        return None;
    }
    Some(r[..n].to_string())
}

fn natural_loops(blocks: &Blocks, pos: &HashMap<u64, usize>) -> HashMap<u64, Vec<u64>> {
    let mut loops: HashMap<u64, Vec<u64>> = HashMap::new();
    for (b, (_, succ)) in blocks {
        for (_, t) in succ {
            if let (Some(pb), Some(pt)) = (pos.get(b), pos.get(t)) {
                if pt <= pb {
                    loops.entry(*t).or_default().push(*b);
                }
            }
        }
    }
    loops
}

// --- script discovery ---------------------------------------------------------------------------

/// (agent hash, script hash, wrapper, vtable) for every sv_set_function_hash in an agent factory.
type Reg = (Option<i128>, Option<i128>, Option<i128>, Option<i128>);

fn walk_registrations(it: &mut Interp, entry: u64, agent0: Option<i128>, depth: i32) -> R<Vec<Reg>> {
    let mut out = vec![];
    let mut todo: Vec<(u64, HashMap<String, i128>, Option<i128>, Option<i128>)> = vec![(entry, HashMap::new(), agent0, None)];
    let mut seen = HashSet::new();
    let mut vtable: Option<i128> = None;
    while let Some((mut a, mut regs, mut agent, mut cmpv)) = todo.pop() {
        while !seen.contains(&a) {
            seen.insert(a);
            let i = it.insn(a)?;
            let m = i.m.as_str();
            let ops = &i.ops;
            if (m == "mov" || m == "movz") && ops[1].t == OpT::Imm {
                regs.insert(reg(&i.rn(0)), (ops[1].imm as i128) & M64);
            } else if m == "movk" {
                let r = reg(&i.rn(0));
                let sh = if ops[1].shift_t != 0 { ops[1].shift_v } else { 0 };
                let old = *regs.get(&r).unwrap_or(&0);
                regs.insert(r, (old & !(0xffffi128 << sh)) | ((ops[1].imm as i128) << sh));
            } else if m == "adrp" || m == "adr" {
                regs.insert(reg(&i.rn(0)), ops[1].imm as i128);
            } else if m == "add" && ops[2].t == OpT::Imm && regs.contains_key(&reg(&i.rn(1))) {
                let v = regs[&reg(&i.rn(1))] + ops[2].imm as i128;
                regs.insert(reg(&i.rn(0)), v);
            } else if m == "cmp" {
                cmpv = if ops[1].t == OpT::Reg { regs.get(&reg(&i.rn(1))).copied() } else { Some(ops[1].imm as i128) };
            } else if m == "b.eq" {
                todo.push((ops[0].imm as u64, regs.clone(), cmpv, cmpv));
            } else if m == "b.ne" {
                todo.push((ops[0].imm as u64, regs.clone(), agent, cmpv));
                agent = cmpv;
            } else if m.starts_with("b.") || matches!(m, "cbz" | "cbnz" | "tbz" | "tbnz") {
                todo.push((i.op(-1).imm as u64, regs.clone(), agent, cmpv));
            } else if m == "b" {
                if it.n.plt.contains_key(&(ops[0].imm as u64)) {
                    break;
                }
                a = ops[0].imm as u64;
                continue;
            } else if m == "ret" || m == "udf" {
                break;
            } else if m == "str"
                && ops[1].t == OpT::Mem
                && ops[1].disp == 0
                && ops[1].base.as_deref().map(reg).as_deref() == Some("x19")
                && regs.contains_key(&reg(&i.rn(0)))
            {
                vtable = Some(regs[&reg(&i.rn(0))]);
            } else if m == "bl" {
                let t = ops[0].imm as u64;
                let nm = it.n.plt.get(&t).cloned().unwrap_or_default();
                if nm.contains("sv_set_function_hash") {
                    out.push((agent, regs.get("x2").copied(), regs.get("x1").copied(), vtable));
                } else if nm.is_empty() && depth < 2 && !it.local_names.contains(&t) {
                    out.extend(walk_registrations(it, t, agent, depth + 1)?);
                }
            }
            a += 4;
        }
    }
    Ok(out)
}

fn body_of(it: &mut Interp, wrapper: u64) -> R<Option<u64>> {
    let mut a = wrapper;
    for _ in 0..64 {
        let i = it.insn(a)?;
        if i.m == "bl" && !it.n.plt.contains_key(&(i.ops[0].imm as u64)) {
            return Ok(Some(i.ops[0].imm as u64));
        }
        if i.m == "ret" || i.m == "b" {
            break;
        }
        a += 4;
    }
    Ok(None)
}

fn word_run(s: &str) -> usize {
    s.bytes().take_while(|c| c.is_ascii_alphanumeric() || *c == b'_').count()
}

/// r'lua2cpp::create_agent_fighter_animcmd_(game|effect|sound|expression)(_share)?_(\w+)\('
fn match_factory(dm: &str) -> Option<(String, bool, String)> {
    let r = dm.strip_prefix("lua2cpp::create_agent_fighter_animcmd_")?;
    for cat in ["game", "effect", "sound", "expression"] {
        let Some(rest) = r.strip_prefix(cat) else { continue };
        let tail = |s: &str| -> Option<String> {
            let s = s.strip_prefix('_')?;
            let n = word_run(s);
            if n > 0 && s[n..].starts_with('(') { Some(s[..n].to_string()) } else { None }
        };
        if let Some(s) = rest.strip_prefix("_share") {
            if let Some(f) = tail(s) {
                return Some((cat.to_string(), true, f));
            }
        }
        if let Some(f) = tail(rest) {
            return Some((cat.to_string(), false, f));
        }
    }
    None
}

/// r'lua2cpp::L2CFighterAnimcmd(Game|Effect|Sound|Expression)Common::((game|effect|sound|expression)_\w+)\(\)$'
fn match_common(dm: &str) -> Option<(String, String)> {
    let r = dm.strip_prefix("lua2cpp::L2CFighterAnimcmd")?;
    for cat in ["Game", "Effect", "Sound", "Expression"] {
        let Some(rest) = r.strip_prefix(cat).and_then(|s| s.strip_prefix("Common::")) else { continue };
        for c2 in ["game", "effect", "sound", "expression"] {
            let Some(s) = rest.strip_prefix(c2).and_then(|s| s.strip_prefix('_')) else { continue };
            let n = word_run(s);
            if n > 0 && (&s[n..] == "()" || &s[n..] == "()\n") {
                return Some((cat.to_string(), format!("{c2}_{}", &s[..n])));
            }
        }
    }
    None
}

struct Found {
    cat: String,
    agent: String,
    name: String,
    hash: i128,
    body: u64,
    areg: &'static str,
    vt: Option<i128>,
}

fn discover(it: &mut Interp, labels: &dyn Fn(i128) -> Option<String>) -> R<Vec<Found>> {
    let mut defs: Vec<(String, u64)> = it.n.defined.iter().map(|d| (d.0.clone(), d.1)).collect();
    defs.sort_by_key(|d| d.1);
    let mut found = vec![];
    for (mangled, addr) in defs {
        let dm = it.demangle(&mangled);
        if let Some((cat, share, fighter)) = match_factory(&dm) {
            if fighter == "common" {
                continue;
            }
            for (agent, h, w, vt) in walk_registrations(it, addr, None, 0)? {
                let (Some(w), Some(h)) = (w, h) else { continue };
                let body = body_of(it, w as u64)?;
                let mut aname = match agent {
                    Some(a) => labels(a).unwrap_or_else(|| format!("0x{}", hex010(a))),
                    None => "?".to_string(),
                };
                if share {
                    aname.push_str(".share");
                }
                let sname = labels(h).unwrap_or_else(|| format!("0x{}", hex010(h)));
                found.push(Found {
                    cat: format!("{cat}{}", if share { "_share" } else { "" }),
                    agent: aname,
                    name: sname,
                    hash: h,
                    body: body.unwrap_or(w as u64),
                    areg: if body.is_some() { "x1" } else { "x0" },
                    vt,
                });
            }
            continue;
        }
        if let Some((cat, name)) = match_common(&dm) {
            let h = hash40(&name.to_lowercase());
            found.push(Found { cat: cat.to_lowercase(), agent: "common".into(), name, hash: h, body: addr, areg: "x0", vt: None });
        }
    }
    Ok(found)
}

// --- labels -------------------------------------------------------------------------------------

fn parse_py_hex(s: &str) -> Option<i128> {
    let s = s.trim();
    let (neg, s) = match s.strip_prefix('-') {
        Some(r) => (true, r),
        None => (false, s.strip_prefix('+').unwrap_or(s)),
    };
    let s = s.strip_prefix("0x").or_else(|| s.strip_prefix("0X")).unwrap_or(s);
    if s.is_empty() || s.starts_with('_') || s.ends_with('_') || s.contains("__") {
        return None;
    }
    let v = i128::from_str_radix(&s.replace('_', ""), 16).ok()?;
    Some(if neg { -v } else { v })
}

fn read_lossy(path: &std::path::Path) -> Option<String> {
    std::fs::read(path).ok().map(|b| String::from_utf8_lossy(&b).into_owned())
}

/// const_value_table__ entry names by index (load_consts).
pub fn load_consts(path: &std::path::Path) -> Vec<String> {
    let mut names = vec![];
    if let Some(t) = read_lossy(path) {
        for line in t.split_inclusive('\n') {
            let p: Vec<&str> = line.trim().split(',').collect();
            if p.len() >= 2 {
                names.push(p[1].to_string());
            }
        }
    }
    names
}

/// hash40 -> name from ParamLabels.csv (load_labels).
pub fn load_labels(dir: &std::path::Path) -> HashMap<i128, String> {
    let mut lab = HashMap::new();
    if let Some(t) = read_lossy(&dir.join("ParamLabels.csv")) {
        for line in t.split_inclusive('\n') {
            let l = line.trim();
            let (h, s) = l.split_once(',').unwrap_or((l, ""));
            if let Some(h) = parse_py_hex(h) {
                lab.entry(h).or_insert_with(|| s.to_string());
            }
        }
    }
    lab
}

// --- one module ---------------------------------------------------------------------------------

pub struct Stats {
    pub scripts: usize,
    pub ops: usize,
    pub with_unknown: usize,
    pub failed: usize,
}

fn resolve(it: &Interp, sc: &Script) -> Vec<String> {
    let mut ops: Vec<&OpRec> = sc.ops.iter().collect();
    let target = |ops: &Vec<&OpRec>, body: bool, blk: u64| -> usize {
        let p = sc.pos[&blk] as i64;
        let key = if body { (p, 0, 0) } else { (p, -1, -1) };
        ops.iter().position(|o| o.key >= key).unwrap_or(ops.len())
    };
    loop {
        let mut drop = HashSet::new();
        for (k, o) in ops.iter().enumerate() {
            if let Part::Str(s) = &o.parts[0] {
                if s == "goto" || s == "jmp_if" {
                    if let Some(Part::Tgt(b, t)) = o.parts.last() {
                        if target(&ops, *b, *t) == k + 1 {
                            drop.insert(k);
                        }
                    }
                }
            }
        }
        if drop.is_empty() {
            break;
        }
        ops = ops.into_iter().enumerate().filter(|(k, _)| !drop.contains(k)).map(|(_, o)| o).collect();
    }
    let mut index: HashMap<i64, usize> = HashMap::new();
    for (k, o) in ops.iter().enumerate() {
        index.insert(o.seq, k);
    }
    let mut out = vec![];
    for o in &ops {
        let mut txt: Vec<String> = vec![];
        for p in &o.parts {
            txt.push(match p {
                Part::Tgt(b, t) => target(&ops, *b, *t).to_string(),
                Part::Str(s) => s.clone(),
                Part::Int(n) => n.to_string(),
                Part::Val(v) => it.fmt_any(v),
            });
        }
        out.push(remap_refs(&txt.join(" "), &index));
    }
    out
}

/// re.sub(r'\(r (\d+)\)', ...) with op indices.
fn remap_refs(line: &str, index: &HashMap<i64, usize>) -> String {
    let mut out = String::with_capacity(line.len());
    let b = line.as_bytes();
    let mut i = 0;
    while i < b.len() {
        if b[i..].starts_with(b"(r ") {
            let s = i + 3;
            let n = b[s..].iter().take_while(|c| c.is_ascii_digit()).count();
            if n > 0 && s + n < b.len() && b[s + n] == b')' {
                let k: i64 = line[s..s + n].parse().unwrap_or(i64::MAX);
                let v = index.get(&k).map(|x| *x as i64).unwrap_or(-1);
                let _ = write!(out, "(r {v})");
                i = s + n + 1;
                continue;
            }
        }
        let ch = line[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }
    out
}

/// Extract one module (bytes of lua2cpp_<fighter>.nro) to the text the Python writes.
pub fn extract_module(bytes: Vec<u8>, fighter: &str, consts: &[String], labels: &HashMap<i128, String>) -> Result<(String, Stats), String> {
    let n = Nro::parse(bytes, &format!("lua2cpp_{fighter}.nro"))?;
    let mut it = Interp::new(&n, consts);
    let fh = hash40(fighter);
    let lab = |h: i128| if h == fh { Some(fighter.to_string()) } else { labels.get(&h).cloned() };
    let found = discover(&mut it, &lab)?;
    for f in &found {
        if f.areg == "x1" {
            it.bodies.insert(f.body, f.name.clone());
        }
    }
    let mut stats = Stats { scripts: 0, ops: 0, with_unknown: 0, failed: 0 };
    let mut text = format!("# ultimate_acmd_extract: lua2cpp_{fighter}.nro\n");
    for f in found {
        it.sc = Script {
            cat: f.cat.clone(),
            name: f.name.clone(),
            agent: f.agent.clone(),
            hash: f.hash,
            body: f.body,
            ..new_script()
        };
        it.last_ret = None;
        it.vtable = f.vt;
        if let Err(e) = it.run_script(f.areg) {
            it.sc.notes.push(format!("FAIL {e}"));
            it.sc.unknown += 1;
            stats.failed += 1;
        }
        stats.scripts += 1;
        stats.ops += it.sc.ops.len();
        if it.sc.unknown != 0 {
            stats.with_unknown += 1;
        }
        let sc = &it.sc;
        let _ = write!(text, "script {} {} 0x{} {} 0x{:x}", sc.cat, sc.name, hex010(sc.hash), sc.agent, sc.body);
        if sc.unknown != 0 {
            let _ = write!(text, " unknown={}", sc.unknown);
        }
        text.push('\n');
        for note in &sc.notes {
            let _ = writeln!(text, "  # {note}");
        }
        for (k, line) in resolve(&it, sc).iter().enumerate() {
            let _ = writeln!(text, "  {k} {line}");
        }
        text.push_str("end\n");
    }
    Ok((text, stats))
}

/// Every name these modules demangle (plt, imports, definitions): mangled \t demangled.
pub fn demangle_list(bytes: Vec<u8>) -> Result<Vec<(String, String)>, String> {
    let n = Nro::parse(bytes, "module")?;
    let mut names: Vec<String> = n.plt.values().chain(n.imp_at.values()).cloned().chain(n.defined.iter().map(|d| d.0.clone())).collect();
    names.sort();
    names.dedup();
    Ok(names.into_iter().map(|m| {
        let d = demangle_raw(&m);
        (m, d)
    }).collect())
}

// --- the constant table's names (ultx consts) ---------------------------------------------------

/// The key array of lua2cpp's const_value_table__, from lua2cpp_common.nro: its
/// construct_bind_const_value_table loops over the array (adrp + add: its address; a mov: its length)
/// calling lib::lua_bind_get_value<int>(key) for each entry (claim ult.acmd.consts). The scan is
/// tools/ultimate_acmd_extract.py check_const_keys's.
pub fn const_keys(bytes: Vec<u8>) -> Result<Vec<u64>, String> {
    let n = Nro::parse(bytes, "lua2cpp_common.nro")?;
    let f = n.defined.iter().find(|d| d.0.contains("construct_bind_const_value_table")).map(|d| d.1);
    let Some(f) = f else { return Err("lua2cpp_common.nro: no construct_bind_const_value_table".into()) };
    let mut it = Interp::new(&n, &[]);
    let mut regs: HashMap<String, i64> = HashMap::new();
    let (mut table, mut count): (Option<u64>, Option<u64>) = (None, None);
    let mut a = f;
    while a < f + 0x100 {
        let i = it.insn(a)?;
        a += 4;
        let ops = &i.ops;
        let rn = |k: usize| reg(ops.get(k).and_then(|o| o.reg.as_deref()).unwrap_or(""));
        if i.m == "adrp" && ops.len() >= 2 {
            regs.insert(rn(0), ops[1].imm);
        } else if i.m == "add" && ops.len() == 3 && matches!(ops[2].t, OpT::Imm) && regs.contains_key(&rn(1)) {
            let v = regs.remove(&rn(1)).unwrap() + ops[2].imm;
            if table.is_none() && (n.text.1 as i64) <= v && v < n.mem.len() as i64 {
                table = Some(v as u64); // the key array
            }
        } else if i.m.starts_with("ld") && !ops.is_empty() && matches!(ops[0].t, OpT::Reg) {
            regs.remove(&rn(0));
        } else if (i.m == "mov" || i.m == "movz") && ops.len() >= 2 && matches!(ops[1].t, OpT::Imm) && ops[1].imm > 0x100 {
            count = Some(ops[1].imm as u64);
        } else if i.m == "ret" {
            break;
        }
    }
    let (Some(t), Some(c)) = (table, count) else { return Err("lua2cpp_common.nro: the key array of const_value_table__ not found".into()) };
    (0..c).map(|k| r64(&n.mem, (t + 8 * k) as usize)).collect()
}

/// The hash the game keys its lua constants by (lib::lua_bind_get_value's key): xxHash64 with the
/// seed 0xFFFFFFFFFFFFFFFF, as ultimate-research/lua-bind-hash-rs (MIT) computes lua_bind_hash.
/// Checked against the 19457 named keys of the 13.0.2 table (claim ult.acmd.const-key-hash).
pub fn lua_bind_hash(b: &[u8]) -> u64 {
    const P1: u64 = 0x9E3779B185EBCA87;
    const P2: u64 = 0xC2B2AE3D27D4EB4F;
    const P3: u64 = 0x165667B19E3779F9;
    const P4: u64 = 0x85EBCA77C2B2AE63;
    const P5: u64 = 0x27D4EB2F165667C5;
    let seed = u64::MAX;
    let rd = |o: usize| u64::from_le_bytes(b[o..o + 8].try_into().unwrap());
    let round = |acc: u64, x: u64| acc.wrapping_add(x.wrapping_mul(P2)).rotate_left(31).wrapping_mul(P1);
    let (n, mut p) = (b.len(), 0usize);
    let mut h = if n >= 32 {
        let mut v = [seed.wrapping_add(P1).wrapping_add(P2), seed.wrapping_add(P2), seed, seed.wrapping_sub(P1)];
        while p + 32 <= n {
            for (k, x) in v.iter_mut().enumerate() {
                *x = round(*x, rd(p + 8 * k));
            }
            p += 32;
        }
        let mut h = v[0].rotate_left(1).wrapping_add(v[1].rotate_left(7)).wrapping_add(v[2].rotate_left(12)).wrapping_add(v[3].rotate_left(18));
        for x in v {
            h = (h ^ round(0, x)).wrapping_mul(P1).wrapping_add(P4);
        }
        h
    } else {
        seed.wrapping_add(P5)
    };
    h = h.wrapping_add(n as u64);
    while p + 8 <= n {
        h = (h ^ round(0, rd(p))).rotate_left(27).wrapping_mul(P1).wrapping_add(P4);
        p += 8;
    }
    if p + 4 <= n {
        let x = u32::from_le_bytes(b[p..p + 4].try_into().unwrap()) as u64;
        h = (h ^ x.wrapping_mul(P1)).rotate_left(23).wrapping_mul(P2).wrapping_add(P3);
        p += 4;
    }
    while p < n {
        h = (h ^ (b[p] as u64).wrapping_mul(P5)).rotate_left(11).wrapping_mul(P1);
        p += 1;
    }
    h ^= h >> 33;
    h = h.wrapping_mul(P2);
    h ^= h >> 29;
    h = h.wrapping_mul(P3);
    h ^ (h >> 32)
}

/// Every constant name in skyline-smash's lua_const.rs: "NAME" for the top-level ones, "Module:NAME"
/// for those in a `pub mod Module { lua_consts!(...) }` (the table's spelling of the enum-like ones).
pub fn lua_const_names(text: &str) -> Vec<String> {
    let mut out = vec![];
    let mut module: Option<&str> = None;
    for line in text.lines() {
        if let Some(r) = line.strip_prefix("pub mod ") {
            let m = r.trim_end().trim_end_matches('{').trim();
            module = if m == "const_vals" { None } else { Some(m) };
            continue;
        }
        if line.starts_with('}') {
            module = None;
            continue;
        }
        let t = line.trim_start();
        if t.len() == line.len() {
            continue; // (names are indented)
        }
        let Some((name, rest)) = t.split_once(':') else { continue };
        let ident = !name.is_empty() && name.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_') && !name.as_bytes()[0].is_ascii_digit();
        let v = rest.trim_start().trim_start_matches('-');
        let num = v.starts_with("0x") && v[2..].starts_with(|c: char| c.is_ascii_hexdigit()) || v.starts_with(|c: char| c.is_ascii_digit());
        if ident && num {
            out.push(match module {
                Some(m) => format!("{m}:{name}"),
                None => name.to_string(),
            });
        }
    }
    out
}
