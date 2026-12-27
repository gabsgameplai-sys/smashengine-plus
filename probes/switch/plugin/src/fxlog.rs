//! Research (never in traces): a per-tick log of the game's effect requests, `run/fxlog` present.
//! Hooks the EffectModule's own functions (the object at boma+0x140; its vtable slots, read off a running match
//! with research.rs: +0x68 req, +0x70 req_on_joint, +0x78 req_attach_ground, +0x80 req_follow, +0x88 req_continual,
//! +0xA0 req_time, +0xA8 req_time_follow, +0xC0 req_emit, +0xC8 remove, +0xD0 remove_all, +0xD8 kill, +0xE0 kill_kind,
//! +0xE8 kill_joint_id, +0xF0 kill_all, +0xF8 detach_all, +0x100 detach_kind, +0x108 detach, +0x110 end_kind,
//! +0x118 req_after_image). The ACMD effect macros (sv_animcmd::EFFECT ...), the hit and shield effects and the status
//! code all call these, so every effect the game starts or stops is seen at its entry.
//! One line per call in debug.log (copied next to the trace as <out>.log): `fxl {"t":tick,"n":seq,"op":"req_on_joint",
//! "port":0,"hash":"0x...","joint":"0x...","pos":[..],"rot":[..],"size":1.0}`. The handle a request returns is not
//! logged (inline hooks see the entry only); a kill by handle shows the handle number.
use std::sync::atomic::{AtomicU32, Ordering};

use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{dbg, RUN};

static SEQ: AtomicU32 = AtomicU32::new(0);

fn tick() -> i64 {
    match ST.try_lock() {
        Ok(s) => s.tick.map_or(-1, |t| t as i64),
        Err(_) => -2,
    }
}

unsafe fn f3(p: u64) -> String {
    if p < 0x10000 || p % 4 != 0 {
        return "null".into();
    }
    format!("[{:?},{:?},{:?}]", *(p as *const f32), *((p + 4) as *const f32), *((p + 8) as *const f32))
}

/// The fighter whose EffectModule (boma+0x140) is `this`; -1 for any other owner (articles, the stage, the system).
unsafe fn port_of(this: u64) -> i32 {
    for (port, boma) in crate::trace::fighters_pub() {
        if *((boma as u64 + 0x140) as *const u64) == this {
            return port as i32;
        }
    }
    -1
}

/// Research: `run/fxsuppress` (hex hashes, comma or line separated) turns a request for those effects into the `null`
/// placeholder (0x0425cbfc4f), so a recording of the same scene without them can serve as the effect's background
/// (the camera and the fighters are untouched).
fn suppressed(hash: u64) -> bool {
    static LIST: std::sync::OnceLock<Vec<u64>> = std::sync::OnceLock::new();
    let l = LIST.get_or_init(|| {
        std::fs::read_to_string(format!("{}/fxsuppress", RUN))
            .map(|t| {
                t.split(|c: char| c == ',' || c.is_whitespace())
                    .filter_map(|w| u64::from_str_radix(w.trim_start_matches("0x"), 16).ok())
                    .collect()
            })
            .unwrap_or_default()
    });
    l.contains(&(hash & 0xFF_FFFF_FFFF))
}

unsafe fn sup(c: &mut InlineCtx) {
    if suppressed(c.registers[1].x()) {
        c.registers[1].set_x(0x04_25cb_fc4f);
    }
}

unsafe fn log(op: &str, c: &InlineCtx, hash: bool, joint: bool, pos: Option<(usize, usize)>, size: bool, extra: &str) {
    let this = c.registers[0].x();
    let mut s = format!("fxl {{\"t\":{},\"n\":{},\"op\":\"{}\",\"port\":{}", tick(), SEQ.fetch_add(1, Ordering::Relaxed), op, port_of(this));
    if hash {
        s.push_str(&format!(",\"hash\":\"{:#012x}\"", c.registers[1].x() & 0xFF_FFFF_FFFF));
    }
    if joint {
        s.push_str(&format!(",\"joint\":\"{:#012x}\"", c.registers[2].x() & 0xFF_FFFF_FFFF));
    }
    if let Some((p, r)) = pos {
        s.push_str(&format!(",\"pos\":{},\"rot\":{}", f3(c.registers[p].x()), f3(c.registers[r].x())));
    }
    if size {
        s.push_str(&format!(",\"size\":{:?}", c.registers_f[0].s()));
    }
    s.push_str(extra);
    s.push('}');
    dbg(&s);
}

#[skyline::hook(offset = 0x44DE70, inline)]
unsafe fn h_req(c: &mut InlineCtx) { log("req", c, true, false, Some((2, 3)), true, ""); sup(c); }
#[skyline::hook(offset = 0x44E200, inline)]
unsafe fn h_req_on_joint(c: &mut InlineCtx) { log("req_on_joint", c, true, true, Some((3, 4)), true, ""); sup(c); }
#[skyline::hook(offset = 0x44F4C0, inline)]
unsafe fn h_req_attach_ground(c: &mut InlineCtx) { log("req_attach_ground", c, true, false, Some((3, 4)), true, ""); sup(c); }
#[skyline::hook(offset = 0x44F880, inline)]
unsafe fn h_req_follow(c: &mut InlineCtx) { log("req_follow", c, true, true, Some((3, 4)), true, ""); sup(c); }
#[skyline::hook(offset = 0x44FEE0, inline)]
unsafe fn h_req_continual(c: &mut InlineCtx) { log("req_continual", c, true, true, None, false, ""); }
#[skyline::hook(offset = 0x4502D0, inline)]
unsafe fn h_req_time(c: &mut InlineCtx) { log("req_time", c, true, false, None, false, &format!(",\"time\":{}", c.registers[2].x() as i32)); }
#[skyline::hook(offset = 0x450390, inline)]
unsafe fn h_req_time_follow(c: &mut InlineCtx) { log("req_time_follow", c, true, true, None, false, &format!(",\"time\":{}", c.registers[3].x() as i32)); }
#[skyline::hook(offset = 0x450840, inline)]
unsafe fn h_req_emit(c: &mut InlineCtx) { log("req_emit", c, true, false, None, false, ""); }
#[skyline::hook(offset = 0x457B30, inline)]
unsafe fn h_remove(c: &mut InlineCtx) { log("remove", c, false, false, None, false, &format!(",\"arg\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x457BB0, inline)]
unsafe fn h_remove_all(c: &mut InlineCtx) { log("remove_all", c, false, false, None, false, &format!(",\"arg\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x457C60, inline)]
unsafe fn h_kill(c: &mut InlineCtx) { log("kill", c, false, false, None, false, &format!(",\"handle\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x450920, inline)]
unsafe fn h_kill_kind(c: &mut InlineCtx) { log("kill_kind", c, true, false, None, false, ""); }
#[skyline::hook(offset = 0x457D20, inline)]
unsafe fn h_kill_joint_id(c: &mut InlineCtx) { log("kill_joint_id", c, true, false, None, false, ""); }
#[skyline::hook(offset = 0x457DF0, inline)]
unsafe fn h_kill_all(c: &mut InlineCtx) { log("kill_all", c, false, false, None, false, &format!(",\"arg\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x450950, inline)]
unsafe fn h_detach_all(c: &mut InlineCtx) { log("detach_all", c, false, false, None, false, &format!(",\"arg\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x450A90, inline)]
unsafe fn h_detach_kind(c: &mut InlineCtx) { log("detach_kind", c, true, false, None, false, ""); }
#[skyline::hook(offset = 0x450C00, inline)]
unsafe fn h_detach(c: &mut InlineCtx) { log("detach", c, false, false, None, false, &format!(",\"handle\":{}", c.registers[1].x() as u32)); }
#[skyline::hook(offset = 0x450D20, inline)]
unsafe fn h_end_kind(c: &mut InlineCtx) { log("end_kind", c, true, false, None, false, ""); }
#[skyline::hook(offset = 0x450D50, inline)]
unsafe fn h_req_after_image(c: &mut InlineCtx) { log("req_after_image", c, true, true, None, false, ""); }

pub fn install() {
    if !std::path::Path::new(&format!("{}/fxlog", RUN)).exists() && !std::path::Path::new(&format!("{}/fxsuppress", RUN)).exists() {
        return;
    }
    dbg("fxlog: logging EffectModule requests and kills");
    skyline::install_hooks!(
        h_req, h_req_on_joint, h_req_attach_ground, h_req_follow, h_req_continual, h_req_time, h_req_time_follow, h_req_emit,
        h_remove, h_remove_all, h_kill, h_kill_kind, h_kill_joint_id, h_kill_all, h_detach_all, h_detach_kind, h_detach,
        h_end_kind, h_req_after_image
    );
}
