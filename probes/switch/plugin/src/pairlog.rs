//! Research (never used by traces): the game's hit loop (main+0x3E65D0, claim ult.hit.pair-loop). With
//! run/pair.txt holding "<t0> <t1>", inline hooks log, on those ticks, which stage of the loop each
//! (attack shape, victim shape) pair reaches: the part-level filters (`pa` .. `pf`), the shape loop (`s0`),
//! the bounding box pass (`s1`), the mask pass (`mp`), the capsule test (`cp` pass / `cf` fail), the
//! callbacks (`kp`), the record-writing phase (`f`, `rw`, `rs`), the duplicate list skip (`d`, `l`)
//! and the break (`b`). A line is `pl <tag> t<tick> p<part x28>/<part x22> a<shape x24> v<shape x26>
//! ...`. Which side is the attacker is read from the registers (x25 = shape A, x21 = shape B).
use std::sync::Mutex;

use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{dbg, RUN};

static RANGE: Mutex<Option<(u32, u32)>> = Mutex::new(None);

fn tick() -> u32 {
    match ST.try_lock() {
        Ok(s) => s.tick.unwrap_or(u32::MAX - 1),
        Err(_) => u32::MAX,
    }
}

unsafe fn rd32(a: u64) -> u32 {
    if a < 0x1000 { 0 } else { *(a as *const u32) }
}
unsafe fn rd8(a: u64) -> u8 {
    if a < 0x1000 { 0 } else { *(a as *const u8) }
}
unsafe fn rdf(a: u64) -> f32 {
    f32::from_bits(rd32(a))
}

unsafe fn f4(a: u64) -> String {
    format!("{:?} {:?} {:?} {:?}", rdf(a), rdf(a + 4), rdf(a + 8), rdf(a + 12))
}

unsafe fn geom(a: u64) -> String {
    if a < 0x1000 {
        return "null".into();
    }
    let cb = |o: u64| { let q = rd32(a + o) as u64 | ((rd32(a + o + 4) as u64) << 32); if q < 0x1000 { q } else { q.wrapping_sub(crate::util::main_base()) } };
    format!("cb28 {:#x} cb30 {:#x} ty{} p[{}] q90[{}] qa0[{}] vb0[{}] s100[{}]", cb(0x28), cb(0x30), rd32(a + 0x80), f4(a + 0x10), f4(a + 0x90), f4(a + 0xa0), f4(a + 0xb0), f4(a + 0x100))
}

unsafe fn shape(a: u64) -> String {
    if a < 0x1000 {
        return "null".into();
    }
    format!(
        "{:#x}[en{} f85 {} m {:x} {:x} {:x} {:x} bb {:?} {:?} {:?} {:?} pen {:?} sc {:?}]",
        a, rd8(a + 0x84), rd8(a + 0x85), rd32(a + 8), rd32(a + 0xc), rd32(a + 0x10), rd32(a + 0x14),
        rdf(a + 0x40), rdf(a + 0x44), rdf(a + 0x50), rdf(a + 0x54), rdf(a + 0x70), rdf(a + 0x100))
}

unsafe fn log(tag: &str, c: &InlineCtx, full: bool) {
    let Some((t0, t1)) = *RANGE.lock().unwrap() else { return };
    let t = tick();
    if t < t0 || t > t1 {
        return;
    }
    let r = |i: usize| c.registers[i].x();
    let sp = c.sp.x();
    let mut s = format!(
        "pl {} t{} x28 {} x22 {} x24 {} x26 {} w0 {} w2 {} w4 {} w8 {} w18 {} o {:#x} this {:#x}",
        tag, t, r(28) as i32, r(22) as i32, r(24) as i32, r(26) as i32, r(0) as u32, r(2) as u32, r(4) as u32,
        r(8) as u32, r(18) as u32, r(20), rd32(sp + 0x90) as u64 | ((rd32(sp + 0x94) as u64) << 32));
    if full {
        s.push_str(&format!(" A {} B {}", shape(r(25)), shape(r(21))));
        if tag == "cf" || tag == "cp" || tag == "s2" {
            s.push_str(&format!(" GA {} GB {}", geom(r(25)), geom(r(21))));
        }
    }
    dbg(&s);
}

macro_rules! pt {
    ($name:ident, $off:literal, $tag:literal, $full:expr) => {
        #[skyline::hook(offset = $off, inline)]
        unsafe fn $name(c: &mut InlineCtx) {
            log($tag, c, $full);
        }
    };
}

pt!(h_pa, 0x3E6710, "pa", false);
pt!(h_pb, 0x3E6770, "pb", false);
pt!(h_pc, 0x3E67C4, "pc", false);
pt!(h_pd, 0x3E6824, "pd", false);
pt!(h_pe, 0x3E6878, "pe", false);
pt!(h_pf, 0x3E6974, "pf", false);
pt!(h_s0, 0x3E6B60, "s0", false);
pt!(h_s1, 0x3E6BD8, "s1", true);
pt!(h_s2, 0x3E7168, "s2", true);   // every enabled victim shape, before the bounding box prefilter
pt!(h_mp, 0x3E6C0C, "mp", true);
pt!(h_cp, 0x3E6C64, "cp", true);
pt!(h_cf, 0x3E6D3C, "cf", true);
pt!(h_kp, 0x3E6CDC, "kp", true);
pt!(h_d, 0x3E6D10, "d", true);
pt!(h_f, 0x3E6D5C, "f", true);
pt!(h_rw, 0x3E6DC0, "rw", true);
pt!(h_rs, 0x3E6ED0, "rs", true);
pt!(h_l, 0x3E7060, "l", true);
pt!(h_b, 0x3E6B48, "b", true);

unsafe fn fl(tag: &str, c: &InlineCtx, regs: &[usize], vregs: &[usize]) {
    let Some((t0, t1)) = *RANGE.lock().unwrap() else { return };
    let t = tick();
    if t < t0 || t > t1 {
        return;
    }
    let mut s = format!("cap {} t{} B {:#x} A {:#x}", tag, t, c.registers[20].x(), c.registers[19].x());
    for r in regs {
        s.push_str(&format!(" s{}={:?}", r, c.registers_f[*r].s()));
    }
    for r in vregs {
        s.push_str(&format!(" v{}={:?}", r, c.registers_f[*r].as_vec().s()));
    }
    dbg(&s);
}

#[skyline::hook(offset = 0x51EF38, inline)]
unsafe fn h_c1(c: &mut InlineCtx) { fl("c1", c, &[0, 6, 8, 9, 10, 11], &[3, 4, 21]); }
#[skyline::hook(offset = 0x51EFDC, inline)]
unsafe fn h_c2(c: &mut InlineCtx) { fl("c2", c, &[0, 1, 22], &[17, 23, 21, 20]); }
#[skyline::hook(offset = 0x51F300, inline)]
unsafe fn h_c3(c: &mut InlineCtx) { fl("c3", c, &[0, 1, 3, 22], &[4, 18, 20, 21]); }
#[skyline::hook(offset = 0x51F340, inline)]
unsafe fn h_c4(c: &mut InlineCtx) { fl("c4", c, &[1, 0, 3, 22], &[]); }
#[skyline::hook(offset = 0x51F030, inline)]
unsafe fn h_c5(c: &mut InlineCtx) { fl("c5", c, &[22, 11], &[]); }

pub fn install() {
    let Ok(s) = std::fs::read_to_string(format!("{}/pair.txt", RUN)) else { return };
    let v: Vec<u32> = s.split_whitespace().filter_map(|x| x.parse().ok()).collect();
    if v.len() < 2 {
        return;
    }
    *RANGE.lock().unwrap() = Some((v[0], v[1]));
    dbg(&format!("pairlog: logging the hit loop on ticks {}..{}", v[0], v[1]));
    // (the set of hooks is chosen by a mode word in pair.txt's third field: 0 = all (the old behaviour), 1 = s2 only, 2 = s2 + s1 + cp)
    let mode = v.get(2).copied().unwrap_or(0);
    match mode {
        1 => { skyline::install_hooks!(h_s2); }
        2 => { skyline::install_hooks!(h_s2, h_s1, h_cp); }
        _ => { skyline::install_hooks!(h_pa, h_pb, h_pc, h_pd, h_pe, h_pf, h_s0, h_s1, h_s2, h_mp, h_cp, h_cf, h_kp, h_d, h_f, h_rw, h_rs, h_l, h_b, h_c1, h_c2, h_c3, h_c4, h_c5); }
    }
}
