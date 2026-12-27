//! Input: player 1 through nn::hid (menus and match), the CPU port through the game's CPU-control step.
use std::sync::atomic::{AtomicI32, AtomicU32, AtomicU64, Ordering};
use std::sync::Mutex;

use crate::script::{Input, MenuStep};
use crate::state::{self, Phase, ST};
use crate::util::dbg;

#[repr(C)]
#[derive(Copy, Clone, Default)]
pub struct NpadState {
    pub sampling: i64,
    pub buttons: u64,
    pub lx: i32,
    pub ly: i32,
    pub rx: i32,
    pub ry: i32,
    pub attrs: u32,
    pub _pad: u32,
}

extern "C" {
    #[link_name = "\u{1}_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj"]
    fn GetNpadStateFullKey(s: *mut NpadState, id: *const u32);
}

/// Script letters (script::BUTTONS order: A B X Y Z R L S u d l r) -> Pro Controller bits, with
/// Ultimate's default Pro Controller layout: Z (grab) = R, R/L (shield) = ZR/ZL, S = +, u d l r the d-pad.
const PRO_BITS: [u64; 12] = [1 << 0, 1 << 1, 1 << 2, 1 << 3, 1 << 7, 1 << 9, 1 << 8, 1 << 10, 1 << 13, 1 << 15, 1 << 12, 1 << 14];

fn to_hid(i: &Input, s: &mut NpadState) {
    s.buttons = (0..12).filter(|b| i.buttons & (1 << b) != 0).fold(i.hid, |a, b| a | PRO_BITS[b]);
    let q = |v: f32| (v.clamp(-1.0, 1.0) * 32767.0).round() as i32;
    s.lx = q(i.stick[0]);
    s.ly = q(i.stick[1]);
    s.rx = q(i.cstick[0]);
    s.ry = q(i.cstick[1]);
}

struct Menu {
    step: usize,
    left: u32,    // polls left in the current timed step
    since: u32,   // polls since the step began
    scenes_at_start: usize,
}
static MENU: Mutex<Menu> = Mutex::new(Menu { step: 0, left: 0, since: 0, scenes_at_start: 0 });

pub fn reset_menu() {
    let mut m = MENU.lock().unwrap();
    m.step = 0;
    m.since = 0;
    m.left = 0;
}

/// Returns the input to present this poll while the menu script runs.
fn menu_poll(st: &mut state::State) -> Input {
    let mut m = MENU.lock().unwrap();
    loop {
        let Some(step) = st.menu.get(m.step).cloned() else {
            return Input::default();
        };
        let first = m.since == 0;
        if first {
            m.scenes_at_start = st.scenes.len();
            dbg(&format!("menu: step {} {:?} at poll {}", m.step, step, st.polls));
        }
        let next = |m: &mut Menu| {
            m.step += 1;
            m.since = 0;
        };
        match step {
            MenuStep::PressUntil { needle, buttons, every } => {
                if st.scenes[m.scenes_at_start..].iter().any(|s| s.contains(&needle)) {
                    next(&mut m);
                    continue;
                }
                let phase = m.since % every.max(8);
                m.since += 1;
                return Input { buttons: if phase < 6 { buttons } else { 0 }, ..Default::default() };
            }
            MenuStep::Wait(n) | MenuStep::Pad { polls: n, .. } => {
                if first {
                    m.left = n;
                }
                if m.left == 0 {
                    next(&mut m);
                    continue;
                }
                m.left -= 1;
                m.since += 1;
                return if let MenuStep::Pad { input, .. } = step { input } else { Input::default() };
            }
            MenuStep::ItemsOff => {
                st.items_off_armed = true;
                next(&mut m);
            }
            MenuStep::Go => {
                st.phase = Phase::Loading;
                st.stocks_armed = st.script.stocks.is_some();

                dbg(&format!("menu: done at poll {}", st.polls));
                next(&mut m);
                return Input::default();
            }
        }
    }
}

pub static NP_READS: [AtomicU32; 8] = [const { AtomicU32::new(0) }; 8];
pub static NP_BTN: [AtomicU64; 8] = [const { AtomicU64::new(0) }; 8];
pub static NP_LX: [AtomicI32; 8] = [const { AtomicI32::new(0) }; 8];

#[skyline::hook(replace = GetNpadStateFullKey)]
unsafe fn h_full(s: *mut NpadState, id: *const u32) {
    call_original!(s, id);
    if *id < 8 {
        // (the evidence log's raw reads of each id: count, last buttons and left stick)
        let k = *id as usize;
        NP_READS[k].fetch_add(1, Ordering::Relaxed);
        NP_BTN[k].store((*s).buttons, Ordering::Relaxed);
        NP_LX[k].store((*s).lx, Ordering::Relaxed);
    }
    if *id != 0 {
        return;
    }
    let mut st = ST.lock().unwrap();
    st.polls += 1;
    if st.polls % 30 == 0 {
        state::poll_ctl(&mut st);
    }
    let input = match st.phase {
        Phase::Idle => match st.dev_input() {
            Some(i) => i,
            None => return, // research mode: pass the host pad through
        },
        Phase::Menu if st.menu.is_empty() => st.dev_input().unwrap_or_default(),
        Phase::Menu => menu_poll(&mut st),
        Phase::Loading => Input::default(),
        // In the match player 1's input goes in at the input mapping (fim below), which runs once per
        // game tick; the raw pad read is not tied to ticks when the host is loaded (NOTES.md).
        Phase::Match => Input::default(),
        Phase::Done => st.dev_input().unwrap_or_default(),
        Phase::Play => {
            // (a human player 2 or a stock match: the evidence log, NOTES.md "Human player 2", "Stock matches")
            if (st.script.human.iter().any(|h| *h) || st.script.stocks.is_some()) && st.polls % 15 == 0 {
                crate::trace::play_log();
            }
            return; // the host's controllers
        }
    };
    to_hid(&input, &mut *s);
}

/// The game's CPU input block (training modpack's `ControlModuleInternal`, NOTES.md).
#[repr(C)]
pub struct CpuControl {
    pub vtable: u64,
    pub controller_index: i32,
    pub buttons: u32,
    pub stick_x: f32,
    pub stick_y: f32,
    pub padding: [f32; 2],
    pub unk: [u32; 8],
    pub clamped_lstick_x: f32,
    pub clamped_lstick_y: f32,
    pub padding2: [f32; 2],
    pub clamped_rstick_x: f32,
    pub clamped_rstick_y: f32,
}

/// Script letters -> the game's command buttons for a CPU (A attack, B special, X/Y jump, R/L guard, Z catch).
fn cpu_buttons(b: u32) -> u32 {
    let map = [0x1u32, 0x2, 0x4, 0x4, 0x10, 0x8, 0x8, 0, 0, 0, 0, 0];
    (0..12).filter(|i| b & (1 << i) != 0).fold(0, |a, i| a | map[i])
}

// ref: main+0x2DA180, runs after the AI has written a CPU's controls (training modpack
// OFFSET_SET_CPU_CONTROLS; its byte pattern is unique in 13.0.2 main, NOTES.md)
#[skyline::hook(offset = 0x2DA180)]
unsafe fn set_cpu_controls(p_data: *mut *mut u8) {
    call_original!(p_data);
    let c = *(p_data.add(1)) as *mut CpuControl;
    if c.is_null() {
        return;
    }
    let st = ST.lock().unwrap();
    if st.phase == Phase::Idle || st.phase == Phase::Menu || st.phase == Phase::Play {
        return; // play: the CPUs play themselves
    }
    let port = (*c).controller_index as usize;
    if port >= 8 {
        return;
    }
    let tick = st.next_tick();
    let i = if st.script.dummy[port] { Input::default() } else { st.script.input_at(port, tick) };
    (*c).buttons = cpu_buttons(i.buttons);
    (*c).stick_x = i.stick[0];
    (*c).stick_y = i.stick[1];
    (*c).clamped_lstick_x = i.stick[0];
    (*c).clamped_lstick_y = i.stick[1];
    (*c).clamped_rstick_x = i.cstick[0];
    (*c).clamped_rstick_y = i.cstick[1];
}

/// The game's per-controller state handed to the input mapping (training modpack's `Controller`):
/// +0x8 current buttons, +0xC previous, +0x10 left stick x/y, +0x18 left trigger, +0x20 right stick
/// x/y, +0x28 right trigger, +0x88 just pressed, +0x8C just released, +0x9C controller style.
const C_CUR: usize = 0x8;
const C_PREV: usize = 0xC;
const C_LSTICK: usize = 0x10;
const C_LTRIG: usize = 0x18;
const C_RSTICK: usize = 0x20;
const C_RTRIG: usize = 0x28;
const C_DOWN: usize = 0x88;
const C_UP: usize = 0x8C;

/// Script letters -> the controller's button bitfield (Pro Controller names, default Ultimate layout):
/// A->a, B->b, X->x, Y->y, Z (grab)->R, R/L (shield)->ZR/ZL, S->plus, u/d/l/r->d-pad up/down/left/right.
const CTRL_BITS: [u32; 12] = [1 << 5, 1 << 6, 1 << 4, 1 << 7, 1 << 9, 1 << 11, 1 << 10, 1 << 18, 1 << 0, 1 << 2, 1 << 3, 1 << 1];

static mut FIM_PREV: [u32; 8] = [0; 8];
static mut FIM_LOG: u32 = 0;

// ref: main+0x1750F70 (13.0.2), the final input mapping: (mapping config, player index, out mapped
// inputs, controller holder whose +0x10 is the controller) -- training modpack OFFSET_FIM, its byte
// pattern found once in our main (the modpack's own offset, 0x1750DD0, is 13.0.3's).
#[skyline::hook(offset = 0x1750F70)]
unsafe fn fim(mappings: u64, player: i32, out: u64, holder: u64, arg: bool) {
    let st = ST.lock().unwrap();
    // player 1's input, and in a trace a `human <port>`'s too (its input lines, as port 0's: a human entry reads a controller,
    // not the CPU block; NOTES.md "Stock matches")
    let scripted = player == 0 || (player > 0 && player < 8 && st.script.human[player as usize] && st.phase != Phase::Play);
    if scripted && holder != 0 && (st.phase == Phase::Match || st.phase == Phase::Loading) {
        let port = player as usize;
        let c = *((holder + 0x10) as *const u64);
        if c != 0 {
            let tick = st.next_tick();
            let i = if st.phase == Phase::Match { st.script.input_at(port, tick) } else { Input::default() };
            let cur = (0..12).filter(|b| i.buttons & (1 << b) != 0).fold(0u32, |a, b| a | CTRL_BITS[b]);
            let w = |o: usize, v: u32| *((c as usize + o) as *mut u32) = v;
            let f = |o: usize, v: f32| *((c as usize + o) as *mut f32) = v;
            w(C_CUR, cur);
            w(C_PREV, FIM_PREV[port]);
            w(C_DOWN, cur & !FIM_PREV[port]);
            w(C_UP, FIM_PREV[port] & !cur);
            f(C_LSTICK, i.stick[0].clamp(-1.0, 1.0));
            f(C_LSTICK + 4, i.stick[1].clamp(-1.0, 1.0));
            f(C_RSTICK, i.cstick[0].clamp(-1.0, 1.0));
            f(C_RSTICK + 4, i.cstick[1].clamp(-1.0, 1.0));
            f(C_LTRIG, i.trig[0]);
            f(C_RTRIG, i.trig[1]);
            FIM_PREV[port] = cur;
            if FIM_LOG < 12 && tick >= 298 && port == 0 {
                FIM_LOG += 1;
                dbg(&format!("fim: tick {} poll {} buttons {:#x}", tick, st.polls, cur));
            }
        }
    }
    drop(st);
    call_original!(mappings, player, out, holder, arg)
}

pub fn install() {
    skyline::install_hooks!(h_full, set_cpu_controls, fim);
}
