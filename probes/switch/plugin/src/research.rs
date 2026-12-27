//! Research dumps (never used by traces): `run/rdump.txt` lines `<tick> <port> <expr> <len hex> <name>`
//! copy guest memory to `sd:/smashprobe/rd/<name>_<tick>_p<port>.bin` (8-byte address header, then the
//! bytes). `<tick>` may be `a-b` for a range. `<expr>` is `/`-separated: the first token `B` (the
//! fighter's module accessor), `M` (main base), `K<n>` (kinetic energy n) or a hex address; then `+<hex>` adds, `*` dereferences.
use std::sync::Mutex;

use crate::util::{dbg, main_base, DIR, RUN};

struct Line { t0: u32, t1: u32, port: usize, wid: u32, expr: String, len: usize, name: String }
static LINES: Mutex<Vec<Line>> = Mutex::new(Vec::new());

struct Search { t: u32, port: usize, v: [f32; 3], tol: f32, depth: u32, scan: usize }
static SEARCH: Mutex<Vec<Search>> = Mutex::new(Vec::new());

struct Gdb { t: u32, port: usize, wid: u32, expr: String, len: usize }
static GDB: Mutex<Vec<Gdb>> = Mutex::new(Vec::new());

pub fn load() {
    if let Ok(s) = std::fs::read_to_string(format!("{}/rgdb.txt", RUN)) {
        let mut v = GDB.lock().unwrap();
        for l in s.lines() {
            let f: Vec<&str> = l.split('#').next().unwrap().split_whitespace().collect();
            if f.len() < 4 { continue; }
            // a port column `w<hex id>` names a weapon's battle object (wave 52b): `B` is then that weapon's accessor
            let wid = f[1].strip_prefix('w').map_or(0, |h| u32::from_str_radix(h, 16).unwrap_or(0));
            v.push(Gdb { t: f[0].parse().unwrap_or(0), port: f[1].parse().unwrap_or(0), wid, expr: f[2].into(),
                         len: usize::from_str_radix(f[3], 16).unwrap_or(8) });
        }
    }
    if let Ok(s) = std::fs::read_to_string(format!("{}/rsearch.txt", RUN)) {
        let mut v = SEARCH.lock().unwrap();
        for l in s.lines() {
            let f: Vec<&str> = l.split('#').next().unwrap().split_whitespace().collect();
            if f.len() < 8 { continue; }
            v.push(Search { t: f[0].parse().unwrap_or(0), port: f[1].parse().unwrap_or(0),
                v: [f[2].parse().unwrap_or(0.0), f[3].parse().unwrap_or(0.0), f[4].parse().unwrap_or(0.0)],
                tol: f[5].parse().unwrap_or(0.01), depth: f[6].parse().unwrap_or(2),
                scan: usize::from_str_radix(f[7], 16).unwrap_or(0x400) });
        }
    }
    let Ok(s) = std::fs::read_to_string(format!("{}/rdump.txt", RUN)) else { return };
    let mut v = LINES.lock().unwrap();
    for l in s.lines() {
        let f: Vec<&str> = l.split('#').next().unwrap().split_whitespace().collect();
        if f.len() < 5 { continue; }
        let (t0, t1) = match f[0].split_once('-') {
            Some((a, b)) => (a.parse().unwrap_or(0), b.parse().unwrap_or(0)),
            None => { let t = f[0].parse().unwrap_or(0); (t, t) }
        };
        let wid = f[1].strip_prefix('w').map_or(0, |h| u32::from_str_radix(h, 16).unwrap_or(0));
        v.push(Line { t0, t1, port: f[1].parse().unwrap_or(0), wid, expr: f[2].into(),
                      len: usize::from_str_radix(f[3], 16).unwrap_or(0), name: f[4].into() });
    }
    let _ = std::fs::create_dir_all(format!("{}/rd", DIR));
    dbg(&format!("research: {} dump lines", v.len()));
}

/// The module accessor of an active weapon battle object, 0 when it does not exist (wave 52b).
unsafe fn weapon_boma(id: u32) -> u64 {
    if !smash::app::sv_battle_object::is_active(id) { return 0; }
    let wb = smash::app::sv_battle_object::module_accessor(id);
    if wb.is_null() || (*wb).battle_object_id != id { return 0; }
    wb as u64
}

pub unsafe fn eval(expr: &str, boma: u64) -> u64 {
    let mut v = 0u64;
    for (i, t) in expr.split('/').enumerate() {
        if i == 0 {
            v = match t {
                "B" => boma,
                "M" => main_base(),
                // K<n>: KineticModule::get_energy(n)
                _ if t.starts_with('K') => smash::app::lua_bind::KineticModule::get_energy(
                    boma as *mut smash::app::BattleObjectModuleAccessor, t[1..].parse().unwrap_or(0)) as u64,
                _ => u64::from_str_radix(t, 16).unwrap_or(0),
            };
        } else if t == "*" {
            if v < 0x1000 { return 0; }
            v = *(v as *const u64);
        } else if let Some(h) = t.strip_prefix('+') {
            v = v.wrapping_add(u64::from_str_radix(h, 16).unwrap_or(0));
        } else if let Some(h) = t.strip_prefix('-') {
            v = v.wrapping_sub(u64::from_str_radix(h, 16).unwrap_or(0));
        }
    }
    v
}

pub unsafe fn tick(tick: u32, fighters: &[(usize, *mut smash::app::BattleObjectModuleAccessor)]) {
    let v = LINES.lock().unwrap();
    for l in v.iter() {
        if tick < l.t0 || tick > l.t1 { continue; }
        if l.wid != 0 {
            let wb = weapon_boma(l.wid);
            if wb != 0 {
                let a = eval(&l.expr, wb);
                if a >= 0x1000 && l.len != 0 {
                    let mut out = a.to_le_bytes().to_vec();
                    out.extend_from_slice(std::slice::from_raw_parts(a as *const u8, l.len));
                    let _ = std::fs::write(format!("{}/rd/{}_{}_w{:x}.bin", DIR, l.name, tick, l.wid), out);
                }
            }
            continue;
        }
        for (p, b) in fighters {
            if *p != l.port { continue; }
            let a = eval(&l.expr, *b as u64);
            if a < 0x1000 || l.len == 0 { continue; }
            let mut out = a.to_le_bytes().to_vec();
            out.extend_from_slice(std::slice::from_raw_parts(a as *const u8, l.len));
            let _ = std::fs::write(format!("{}/rd/{}_{}_p{}.bin", DIR, l.name, tick, p), out);
        }
    }
}

fn plausible(p: u64) -> bool { p & 7 == 0 && p >= 0x1_0000_0000 && p < 0x20_0000_0000 }

/// Research: breadth-first walk of the pointers in the object at `boma` (depth levels, `scan` bytes
/// per object) for three consecutive floats within `tol` of `v`; the hits go to debug.log as the
/// chain of offsets.
unsafe fn search(s: &Search, boma: u64) {
    use std::collections::HashSet;
    let mut seen: HashSet<u64> = HashSet::new();
    let mut level: Vec<(u64, String)> = vec![(boma, "B".to_string())];
    seen.insert(boma);
    let mut hits = 0;
    for d in 0..=s.depth {
        let mut next = Vec::new();
        for (a, chain) in &level {
            let n = s.scan / 4;
            let p = *a as *const u32;
            for i in 0..n.saturating_sub(2) {
                let f = |k: usize| f32::from_bits(*p.add(i + k));
                if (f(0) - s.v[0]).abs() < s.tol && (f(1) - s.v[1]).abs() < s.tol && (f(2) - s.v[2]).abs() < s.tol {
                    dbg(&format!("rsearch hit {}/+{:x} = [{} {} {}]", chain, i * 4, f(0), f(1), f(2)));
                    hits += 1;
                }
            }
            if d < s.depth {
                for i in 0..s.scan / 8 {
                    let q = *((*a + 8 * i as u64) as *const u64);
                    if plausible(q) && seen.insert(q) { next.push((q, format!("{}/+{:x}/*", chain, i * 8))); }
                }
            }
        }
        dbg(&format!("rsearch level {} objects {} hits {}", d, level.len(), hits));
        next.truncate(60000);
        level = next;
        if hits > 40 { break; }
    }
}

pub unsafe fn tick_search(tick: u32, fighters: &[(usize, *mut smash::app::BattleObjectModuleAccessor)]) {
    let v = SEARCH.lock().unwrap();
    for s in v.iter() {
        if s.t != tick { continue; }
        for (p, b) in fighters {
            if *p == s.port { search(s, *b as u64); }
        }
    }
}

/// Research (a GDB stub client on the host, probes/switch/gdbwatch.py): `run/rgdb.txt` lines `<tick> <port> <expr> <len hex>`
/// write `sd:/smashprobe/gdbmark.txt` (`<addr hex> <len hex> <tick> <main base hex>`) at that tick and hold the game thread until the client
/// has set its write watchpoint and created `sd:/smashprobe/gdbgo` (60 s at most).
pub unsafe fn tick_gdb(tick: u32, fighters: &[(usize, *mut smash::app::BattleObjectModuleAccessor)]) {
    let v = GDB.lock().unwrap();
    for g in v.iter() {
        if g.t != tick { continue; }
        let mut targets: Vec<(usize, u64)> = Vec::new();
        if g.wid != 0 {
            let wb = weapon_boma(g.wid);
            if wb != 0 { targets.push((g.port, wb)); } else { dbg(&format!("rgdb: tick {} weapon {:x} not active", tick, g.wid)); }
        } else {
            for (p, b) in fighters { targets.push((*p, *b as u64)); }
        }
        for (p, b) in &targets {
            if *p != g.port { continue; }
            let a = eval(&g.expr, *b);
            dbg(&format!("rgdb: tick {} {} -> {:x}", tick, g.expr, a));
            // every prefix of the chain, to see where a pointer walk goes wrong
            let parts: Vec<&str> = g.expr.split('/').collect();
            for i in 1..parts.len() {
                dbg(&format!("rgdb:   {} = {:x}", parts[..=i].join("/"), eval(&parts[..=i].join("/"), *b)));
            }
            let _ = std::fs::remove_file(format!("{}/gdbgo", DIR));
            let _ = std::fs::write(format!("{}/gdbmark.txt", DIR), format!("{:x} {:x} {} {:x}\n", a, g.len, tick, main_base()));
            for _ in 0..3000 {
                if std::fs::metadata(format!("{}/gdbgo", DIR)).is_ok() { break; }
                std::thread::sleep(std::time::Duration::from_millis(20));
            }
            dbg("rgdb: go");
        }
    }
}
