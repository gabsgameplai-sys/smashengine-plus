//! Items off and the 1v1 damage multiplier (NOTES.md "Items and the 1v1 multiplier").
//!
//! Where the game decides it (13.0.2):
//! - main+0x1785D30 (x0 = a rule set) writes the melee settings from the rules: item frequency
//!   settings +0x84 = rules +0x30 (main+0x1786B4C..0x1786B60), the item switches settings +0x88.. from
//!   the rules' bitfield at +0x34, and a frequency of 0 when no item is switched on (main+0x17870B0).
//!   The in-game sequence calls it (from main+0x2310C70) just before the match loads, on both routes.
//! - The match setup (main+0x14D91A0, called from main+0x135DD70 with the battle's rule block, a copy
//!   of settings +0x30.., so +0x54 = the item frequency) counts the players whose entry type is not
//!   "none" and whose entry +0x1B6 is 0 (main+0x14DE3B0..0x14DE4F8; CPUs count), then at main+0x14DE5AC
//!   stores FighterManager +0xF0 (`one_on_one_ratio`) = table[min(n, 8) - 2] if the rule block's mode
//!   byte (+1) is in the bitmask 0x2331C07F, n >= 2 and the item frequency (+0x54, signed) is not > 0;
//!   1.0 otherwise. The table (`*(*(*(main+0x52B8540)) + 0x2F8)`) reads 1.2, 1.0, 1.0, ...
use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{dbg, main_base};

/// What the match setup decided: (players counted, item frequency it saw, ratio stored).
pub static mut SETUP: Option<(u32, i8, f32)> = None;

/// FighterManager instance: `*(*(main+0x52B94F8))`; its +0xF0 is the float
/// `FighterManager::one_on_one_ratio` returns (lua_bind main+0x21410B0).
pub unsafe fn one_on_one_ratio() -> Option<f32> {
    let p = *((main_base() + 0x52B94F8) as *const u64);
    if p < 0x1000 {
        return None;
    }
    let fm = *(p as *const u64);
    if fm < 0x1000 {
        return None;
    }
    Some(*((fm + 0xF0) as *const f32))
}

unsafe fn ratio_table() -> Vec<f32> {
    let p = *((main_base() + 0x52B8540) as *const u64);
    if p < 0x1000 {
        return vec![];
    }
    let o = *(p as *const u64);
    if o < 0x1000 {
        return vec![];
    }
    let t = *((o + 0x2F8) as *const u64);
    if t < 0x1000 {
        return vec![];
    }
    (0..7).map(|i| *((t + 4 * i) as *const f32)).collect()
}

/// The in-game sequence applies the rule set to the melee settings (main+0x1785D30 called from
/// main+0x2310C70): with items off scripted, set the rules' item frequency (+0x30) to 0 ("none",
/// the ruleset menu's Off) first, so the game derives everything that follows from it. A script's
/// `stocks N` sets the rule set's rule (+0x3: 0 time, 1 stock, 2 stamina) and stock count (+0x8) the same
/// way, and its time limit (u16 +0x6, seconds; 0 = none) to the script's `time` or none. What the function
/// derives from them (NOTES.md "Stock matches"): settings +0x32 the rule (rules +3: 1 -> 1, 2 -> 2, else 0),
/// +0x7C the stock count (0 under the time rule), +0x78 the time limit in frames (seconds x 60).
#[skyline::hook(offset = 0x1785D30, inline)]
unsafe fn rules_apply(ctx: &mut InlineCtx) {
    if ctx.registers[30].x().wrapping_sub(main_base()) != 0x2310C74 {
        return;
    }
    let rules = ctx.registers[0].x();
    let mut st = ST.lock().unwrap();
    if rules < 0x1000 {
        return;
    }
    if st.items_off_armed {
        let old = *((rules + 0x30) as *const u8);
        *((rules + 0x30) as *mut u8) = 0;
        st.items_off_armed = false;
        dbg(&format!("items: rule set {:#x} item frequency {} -> 0 at poll {}", rules, old, st.polls));
    }
    if let (true, Some(n)) = (st.stocks_armed, st.script.stocks) {
        let (rule, count, secs) = (*((rules + 3) as *const u8), *((rules + 8) as *const u8), *((rules + 6) as *const u16));
        *((rules + 3) as *mut u8) = 1;
        *((rules + 8) as *mut u8) = n as u8;
        *((rules + 6) as *mut u16) = st.script.time_min.map_or(0, |m| (m * 60) as u16);
        st.stocks_armed = false;
        dbg(&format!("stocks: rule set {:#x} rule {} -> 1, stocks {} -> {}, time {} s -> {} s at poll {}", rules, rule, count, n, secs,
            *((rules + 6) as *const u16), st.polls));
    }
}

/// A fighter entry (FighterManager +0x20 + 8 entry), the object the standing's step reads: it counts an entry only when its byte +0x5920 is 6
/// and its byte +0x34 is 0 (main+0x1581A5C .. +0x1581A6C; claim ult.info.standing).
pub unsafe fn entry_obj(entry: usize) -> Option<u64> {
    if entry >= 8 {
        return None;
    }
    let p = *((main_base() + 0x52B94F8) as *const u64);
    if p < 0x1000 {
        return None;
    }
    let fm = *(p as *const u64);
    if fm < 0x1000 {
        return None;
    }
    let e = *((fm + 0x20 + 8 * entry as u64) as *const u64);
    (e >= 0x1000).then_some(e)
}

/// A fighter entry's information block (FighterManager +0x20 + 8 entry -> +0xF8, the pointer FighterUtil::get_handi reads):
/// +0xD8 the stocks left (the setter main+0x6600F0 writes it through the object 0x20 below), +0x370 the standing (claim
/// ult.info.standing).
pub unsafe fn info_data(entry: usize) -> Option<u64> {
    let e = entry_obj(entry)?;
    let d = *((e + 0xF8) as *const u64);
    (d >= 0x1000).then_some(d)
}

/// The melee settings' rule (+0x32: 0 time, 1 stock, 2 stamina), stock count (+0x7C) and time limit (+0x78, frames).
pub unsafe fn settings_rule() -> (u8, u32, u32) {
    let s = main_base() + crate::state::MELEE;
    (*((s + 0x32) as *const u8), *((s + 0x7C) as *const u32), *((s + 0x78) as *const u32))
}

/// main+0x14DE564 in the match setup: w21 = players counted, x9 = the rule block.
#[skyline::hook(offset = 0x14DE564, inline)]
unsafe fn setup_1v1(ctx: &mut InlineCtx) {
    let rb = ctx.registers[9].x();
    let n = ctx.registers[21].w();
    let items = if rb > 0x1000 { *((rb + 0x54) as *const i8) } else { i8::MIN };
    SETUP = Some((n, items, f32::NAN));
    dbg(&format!("1v1: setup counts {} players, mode {:#x}, item frequency {}, table {:?}", n,
        ctx.registers[20].w(), items, ratio_table()));
    if rb > 0x1000 {
        // (the rule block is settings +0x30..: rule +0x2, time +0x48, stocks +0x4C)
        dbg(&format!("rules: setup's rule block rule {} time {} stocks {}", *((rb + 2) as *const u8), *((rb + 0x48) as *const u32),
            *((rb + 0x4C) as *const u32)));
    }
}

#[skyline::hook(offset = 0x14DE5B0, inline)]
unsafe fn setup_1v1_done(_ctx: &mut InlineCtx) {
    let r = one_on_one_ratio();
    if let (Some((_, _, x)), Some(r)) = (SETUP.as_mut(), r) {
        *x = r;
    }
    dbg(&format!("1v1: one_on_one_ratio set to {:?}", r));
}

pub fn install() {
    skyline::install_hooks!(rules_apply, setup_1v1, setup_1v1_done);
}
