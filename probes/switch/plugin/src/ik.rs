//! Research (never used by traces): the two-bone IK operator's apply (main+0x36C8310; the operators
//! come from fighter/<name>/motion/body/c00/ik.prc, parsed at main+0x36C6400..0x36C8300). With
//! run/ik.txt holding "<t0> <t1>", every call during those ticks is logged to debug.log: the
//! operator's fields (joints +0x24/+0x28/+0x2C, pole +0x40, target +0x70, weight +0x80, flags) and
//! the three joints' matrices (x2 + 64 * joint) as the call finds and leaves them.
use std::sync::Mutex;

use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{dbg, main_base, RUN};

static RANGE: Mutex<Option<(u32, u32)>> = Mutex::new(None);
/// calls in flight: (operator, matrices, tick)
static PENDING: Mutex<Vec<(u64, u64, u32)>> = Mutex::new(Vec::new());

fn tick() -> u32 {
    match ST.try_lock() {
        Ok(s) => s.tick.unwrap_or(u32::MAX - 1),
        Err(_) => u32::MAX,
    }
}

unsafe fn f32s(a: u64, n: usize) -> String {
    let v: Vec<String> = (0..n).map(|i| format!("{:?}", *((a + 4 * i as u64) as *const f32))).collect();
    v.join(" ")
}

unsafe fn joints(op: u64) -> [u32; 3] {
    [*((op + 0x24) as *const u32), *((op + 0x28) as *const u32), *((op + 0x2C) as *const u32)]
}

unsafe fn log_mats(tag: &str, t: u32, op: u64, m: u64) {
    for j in joints(op) {
        if j < 1024 && m > 0x1000 {
            dbg(&format!("ik{} t{} op {:#x} j{} {}", tag, t, op, j, f32s(m + 64 * j as u64, 16)));
        }
    }
}

#[skyline::hook(offset = 0x36C8310, inline)]
unsafe fn ik_enter(ctx: &mut InlineCtx) {
    let Some((t0, t1)) = *RANGE.lock().unwrap() else { return };
    let t = tick();
    if t < t0 || t > t1 {
        return;
    }
    let op = ctx.registers[0].x();
    let m = ctx.registers[2].x();
    if op < 0x1000 {
        return;
    }
    let en = *((op + 0x90) as *const u8);
    if en == 0 {
        // disabled operators: one short line (the joints, weight and target) and no matrices
        dbg(&format!("ik- t{} op {:#x} j {:?} w {:?} tgt [{}]", t, op, joints(op), *((op + 0x80) as *const f32),
            f32s(op + 0x70, 3)));
        return;
    }
    let raw: Vec<String> = (0..0xA0 / 4).map(|i| format!("{:08x}", *((op + 4 * i) as *const u32))).collect();
    dbg(&format!(
        "ik> t{} lr {:#x} op {:#x} x1 {:#x} m {:#x} j {:?} en {} f30 {} f58 {} f5a {} pole [{}] lim [{}] tgt [{}] w {:?} raw {}",
        t, ctx.registers[30].x().wrapping_sub(main_base()), op, ctx.registers[1].x(), m, joints(op),
        *((op + 0x90) as *const u8), *((op + 0x30) as *const u8), *((op + 0x58) as *const u8),
        *((op + 0x5A) as *const u8), f32s(op + 0x40, 4), f32s(op + 0x50, 2), f32s(op + 0x70, 4),
        *((op + 0x80) as *const f32), raw.join(" ")));
    log_mats("<", t, op, m);
    let mut p = PENDING.lock().unwrap();
    if p.len() > 64 {
        p.clear();
    }
    p.push((op, m, t));
}

/// main+0x36C8B9C: the common exit (x20 is the operator on every path past the first check).
#[skyline::hook(offset = 0x36C8B9C, inline)]
unsafe fn ik_exit(ctx: &mut InlineCtx) {
    let op = ctx.registers[20].x();
    let found = {
        let mut p = PENDING.lock().unwrap();
        match p.iter().position(|e| e.0 == op) {
            Some(i) => Some(p.remove(i)),
            None => None,
        }
    };
    if let Some((op, m, t)) = found {
        log_mats(">", t, op, m);
    }
}

pub fn install() {
    let Ok(s) = std::fs::read_to_string(format!("{}/ik.txt", RUN)) else { return };
    let v: Vec<u32> = s.split_whitespace().filter_map(|x| x.parse().ok()).collect();
    if v.len() < 2 {
        return;
    }
    *RANGE.lock().unwrap() = Some((v[0], v[1]));
    dbg(&format!("ik: logging the two-bone IK operator on ticks {}..{}", v[0], v[1]));
    skyline::install_hooks!(ik_enter, ik_exit);
}
