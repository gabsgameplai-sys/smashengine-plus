//! Research (never in traces): a per-tick log of the game's sound requests, `run/soundlog` present.
//! The scripts' sound ops (sv_animcmd::PLAY_SE ...), the status code and the hit and damage sounds all call the sound
//! module object at boma+0x148 through its vtable, so the functions are not named by any symbol. The vtable's slots
//! (offsets read off the lua_bind SoundModule__*_impl wrappers: +0xA8 play_se, +0xB0 play_se_no3d, +0xB8 play_se_pos,
//! +0xC0 play_status_se, +0xC8 stop_status_se, +0xD0 play_sequence, +0xF8 play_hit_se, +0x100 play_damage_se, +0x108
//! play_step, +0x110 play_step_flippable, +0x120 play_landing_se, +0x128 play_down_se, +0x130 play_fly_voice, +0x190
//! stop_se, +0x1D8 play_landing_se_registered, +0x240 play_takeout_se) are read from the first fighter's object once it
//! exists and the functions they point at are hooked at run time (A64HookFunction). One line per call in debug.log:
//! `snd {"t":tick,"n":seq,"op":"play_se","port":0,"a":["0x...","0x..",..]}` with the argument registers x1..x4 raw (a hash40
//! is crc32 | length << 32); play_hit_se logs the float in s0, the AttackData's first 0x90 bytes as words and the int.
//! Nothing is played or changed: every replacement calls the original with the registers it got.
use std::collections::HashMap;
use std::sync::atomic::{AtomicU32, AtomicUsize, Ordering};
use std::sync::Mutex;

use crate::util::{dbg, main_base, RUN};

static SEQ: AtomicU32 = AtomicU32::new(0);
static ON: AtomicUsize = AtomicUsize::new(0);
static HOOKED: Mutex<Option<HashMap<usize, u64>>> = Mutex::new(None);

const SLOTS: [(u64, &str); 16] = [
    (0xA8, "play_se"), (0xB0, "play_se_no3d"), (0xB8, "play_se_pos"), (0xC0, "play_status_se"), (0xC8, "stop_status_se"),
    (0xD0, "play_sequence"), (0xF8, "play_hit_se"), (0x100, "play_damage_se"), (0x108, "play_step"), (0x110, "play_step_flippable"),
    (0x120, "play_landing_se"), (0x128, "play_down_se"), (0x130, "play_fly_voice"), (0x190, "stop_se"),
    (0x1D8, "play_landing_se_registered"), (0x240, "play_takeout_se"),
];

fn tick() -> i64 {
    match crate::state::ST.try_lock() {
        Ok(s) => s.tick.map_or(-1, |t| t as i64),
        Err(_) => -2,
    }
}

unsafe fn port_of(this: u64) -> i32 {
    for (port, boma) in crate::trace::fighters_pub() {
        if *((boma as u64 + 0x148) as *const u64) == this {
            return port as i32;
        }
    }
    -1
}

unsafe fn log(i: usize, this: u64, a: [u64; 4]) {
    dbg(&format!(
        "snd {{\"t\":{},\"n\":{},\"op\":\"{}\",\"port\":{},\"a\":[\"{:#x}\",\"{:#x}\",\"{:#x}\",\"{:#x}\"]}}",
        tick(), SEQ.fetch_add(1, Ordering::Relaxed), SLOTS[i].1, port_of(this), a[0], a[1], a[2], a[3]
    ));
}

type Gen = unsafe extern "C" fn(u64, u64, u64, u64, u64, u64, u64) -> u64;
static mut ORIG: [usize; 16] = [0; 16];

macro_rules! repl {
    ($($name:ident = $i:expr),*) => {$(
        unsafe extern "C" fn $name(this: u64, a1: u64, a2: u64, a3: u64, a4: u64, a5: u64, a6: u64) -> u64 {
            log($i, this, [a1, a2, a3, a4]);
            let f: Gen = std::mem::transmute(ORIG[$i]);
            f(this, a1, a2, a3, a4, a5, a6)
        }
    )*};
}
repl!(r0 = 0, r1 = 1, r2 = 2, r3 = 3, r4 = 4, r5 = 5, r7 = 7, r8 = 8, r9 = 9, r10 = 10, r11 = 11, r12 = 12, r13 = 13, r14 = 14, r15 = 15);

// play_hit_se(this, float level, const AttackData&, int)
unsafe extern "C" fn r6(this: u64, lv: f32, ad: u64, k: i32) -> u64 {
    let mut words = String::new();
    if ad > 0x10000 && ad % 4 == 0 {
        for w in 0..36 {
            words.push_str(&format!("{}{:#x}", if w > 0 { "," } else { "" }, *((ad + w * 4) as *const u32)));
        }
    }
    dbg(&format!(
        "snd {{\"t\":{},\"n\":{},\"op\":\"play_hit_se\",\"port\":{},\"level\":{:?},\"int\":{},\"ad\":[{}]}}",
        tick(), SEQ.fetch_add(1, Ordering::Relaxed), port_of(this), lv, k,
        words.split(',').map(|w| format!("\"{}\"", w)).collect::<Vec<_>>().join(",")
    ));
    let f: unsafe extern "C" fn(u64, f32, u64, i32) -> u64 = std::mem::transmute(ORIG[6]);
    f(this, lv, ad, k)
}

/// Called every traced tick: the first time a fighter's sound module exists, hook the vtable's functions.
pub unsafe fn poll(fs: &[(usize, *mut smash::app::BattleObjectModuleAccessor)]) {
    if ON.load(Ordering::Relaxed) == 0 {
        ON.store(if std::path::Path::new(&format!("{}/soundlog", RUN)).exists() { 1 } else { 2 }, Ordering::Relaxed);
    }
    if ON.load(Ordering::Relaxed) != 1 {
        return;
    }
    // the fighters' model rotation (PostureModule::rot(0): the object at boma+0x38, vtable +0xD8, three floats)
    for (port, boma) in fs {
        let obj = *((*boma as u64 + 0x38) as *const u64);
        if obj < 0x10000 {
            continue;
        }
        let vt = *(obj as *const u64);
        let f: unsafe extern "C" fn(u64, i32) -> *const f32 = std::mem::transmute(*((vt + 0xD8) as *const u64));
        let r = f(obj, 0);
        if !r.is_null() {
            dbg(&format!("rot {{\"t\":{},\"port\":{},\"r\":[{:?},{:?},{:?}]}}", tick(), port, *r, *r.add(1), *r.add(2)));
        }
    }
    let mut g = HOOKED.lock().unwrap();
    let hooked = g.get_or_insert_with(HashMap::new);
    let fns: [usize; 16] = [r0 as usize, r1 as usize, r2 as usize, r3 as usize, r4 as usize, r5 as usize, r6 as usize, r7 as usize,
                            r8 as usize, r9 as usize, r10 as usize, r11 as usize, r12 as usize, r13 as usize, r14 as usize, r15 as usize];
    for (_, boma) in fs {
        let obj = *((*boma as u64 + 0x148) as *const u64);
        if obj < 0x10000 {
            continue;
        }
        let vt = *(obj as *const u64);
        if vt < 0x10000 {
            continue;
        }
        for (i, (slot, name)) in SLOTS.iter().enumerate() {
            let f = *((vt + slot) as *const u64);
            if f < 0x10000 {
                continue;
            }
            if let Some(&prev) = hooked.get(&i) {
                if prev != f {
                    dbg(&format!("soundlog: slot {:#x} of another class differs (main+{:#x}); not hooked", slot, f.wrapping_sub(main_base() as u64)));
                    hooked.insert(i, prev);
                }
                continue;
            }
            hooked.insert(i, f);
            let mut orig: *mut std::ffi::c_void = std::ptr::null_mut();
            skyline::hooks::A64HookFunction(f as *const _, fns[i] as *const _, &mut orig);
            ORIG[i] = orig as usize;
            dbg(&format!("soundlog: hooked {} at main+{:#x} (vtable {:#x})", name, f.wrapping_sub(main_base() as u64), vt.wrapping_sub(main_base() as u64)));
        }
    }
}

// ---- The stage's sounds (PB-FD-SND, research/ultimate/stage_exe.md section 10) ----
// A stage's sounds go through a per-stage sound object (Final Destination's: 0x868 bytes; its event handler is the
// vtable slot at +0x58) that the stage's code reaches at [[stage+0x338]]+8 and calls with (event, slot); the object
// plays a label through the shared stage sound play (main+0x2404F40: x1 the object, x2 a request {hash40 label,
// pointer to the slot's 3D emitter or 0}). Inline hooks (entry only, nothing changed):
//   `stg {"t","sf","op":"ev","ev","slot","em"}`    FD's event handler (main+0x2429EC0); em = the slot's emitter
//   `stg {"t","sf","op":"play","label","em","lr"}`  the shared play (every stage), lr = the caller (main offset)
//   `stg {"t","sf","op":"pos","em","p","lr"}`       an emitter's position set from FD's world controller (main+0x3736340)
//   `stg {"t","sf","op":"stop","h","fade","lr"}`    a handle's stop called from the stage sound classes (main+0x373AB90)
// sf counts FD's world controller steps (main+0x2838040), the stage's own clock (from the stage's start, before tick 0).
static SF: AtomicU32 = AtomicU32::new(0);

#[skyline::hook(offset = 0x2838040, inline)]
unsafe fn h_fd_step(_c: &mut skyline::hooks::InlineCtx) {
    SF.fetch_add(1, Ordering::Relaxed);
}

unsafe fn em_of(this: u64, slot: u64) -> u64 {
    if this < 0x10000 || slot > 0x18 {
        return 0;
    }
    *((this + 0x68 + slot * 0x50) as *const u64)
}

#[skyline::hook(offset = 0x2429EC0, inline)]
unsafe fn h_fd_ev(c: &mut skyline::hooks::InlineCtx) {
    let this = c.registers[0].x();
    let ev = c.registers[1].x() as u32;
    let slot = c.registers[2].x() as u32;
    dbg(&format!(
        "stg {{\"t\":{},\"sf\":{},\"op\":\"ev\",\"ev\":{},\"slot\":{},\"em\":\"{:#x}\"}}",
        tick(), SF.load(Ordering::Relaxed), ev, slot as i32, em_of(this, slot as u64)
    ));
}

#[skyline::hook(offset = 0x2404F40, inline)]
unsafe fn h_stage_play(c: &mut skyline::hooks::InlineCtx) {
    let req = c.registers[2].x();
    if req < 0x10000 {
        return;
    }
    let label = *(req as *const u64) & 0xFF_FFFF_FFFF;
    let pp = *((req + 8) as *const u64);
    let em = if pp > 0x10000 { *(pp as *const u64) } else { 0 };
    dbg(&format!(
        "stg {{\"t\":{},\"sf\":{},\"op\":\"play\",\"label\":\"{:#012x}\",\"em\":\"{:#x}\",\"lr\":\"{:#x}\"}}",
        tick(), SF.load(Ordering::Relaxed), label, em, c.registers[30].x().wrapping_sub(main_base() as u64)
    ));
}

#[skyline::hook(offset = 0x3736340, inline)]
unsafe fn h_em_pos(c: &mut skyline::hooks::InlineCtx) {
    let lr = c.registers[30].x().wrapping_sub(main_base() as u64);
    if !(0x2838000..0x2839200).contains(&lr) {
        return;
    }
    let p = c.registers[1].x();
    if p < 0x10000 || p % 4 != 0 {
        return;
    }
    let f = p as *const f32;
    dbg(&format!(
        "stg {{\"t\":{},\"sf\":{},\"op\":\"pos\",\"em\":\"{:#x}\",\"p\":[{:?},{:?},{:?}],\"lr\":\"{:#x}\"}}",
        tick(), SF.load(Ordering::Relaxed), c.registers[0].x(), *f, *f.add(1), *f.add(2), lr
    ));
}

#[skyline::hook(offset = 0x373AB90, inline)]
unsafe fn h_stop(c: &mut skyline::hooks::InlineCtx) {
    let lr = c.registers[30].x().wrapping_sub(main_base() as u64);
    if !(0x2404000..0x242B000).contains(&lr) {
        return;
    }
    dbg(&format!(
        "stg {{\"t\":{},\"sf\":{},\"op\":\"stop\",\"h\":\"{:#x}\",\"fade\":{},\"lr\":\"{:#x}\"}}",
        tick(), SF.load(Ordering::Relaxed), c.registers[0].x(), c.registers[1].x() as i32, lr
    ));
}

/// At load, `run/soundlog` present: the stage sound hooks (the fighters' are installed by poll once they exist).
pub fn install() {
    if !std::path::Path::new(&format!("{}/soundlog", RUN)).exists() {
        return;
    }
    dbg("soundlog: stage sound hooks");
    skyline::install_hooks!(h_fd_step, h_fd_ev, h_stage_play, h_em_pos, h_stop);
}
