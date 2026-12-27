//! Demo route (NOTES.md "Demo route"): the title's attract-demo launch, taken over as the scripted VS
//! match straight from boot. No menus.
use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{cstr, dbg, main_base, RUN};

pub fn demo_enabled() -> bool {
    std::path::Path::new(&format!("{}/demo", RUN)).exists()
}

/// Game mode word (main+0x53050F0): 0x01000000 title, 0x01010000 attract demo, 0x02010000 Smash (VS)
/// (the title's demo handler writes the demo value; the Smash menu writes the VS one).
pub const MODE: u64 = 0x53050F0;
pub const MODE_VS: u32 = 0x0201_0000;
pub const MODE_DEMO: u32 = 0x0101_0000;

unsafe fn apply_patch(file: &str) -> Option<(usize, usize)> {
    let d = std::fs::read(file).ok()?;
    let base = main_base() + crate::state::MELEE;
    let (mut i, mut n, mut bytes) = (0usize, 0, 0);
    while i + 8 <= d.len() {
        let off = u32::from_le_bytes(d[i..i + 4].try_into().unwrap()) as u64;
        let len = u32::from_le_bytes(d[i + 4..i + 8].try_into().unwrap()) as usize;
        std::ptr::copy_nonoverlapping(d[i + 8..].as_ptr(), (base + off) as *mut u8, len);
        i += 8 + len;
        n += 1;
        bytes += len;
    }
    Some((n, bytes))
}

/// The character select's ui_chara name for a fighter kind name: the same but for the three whose
/// select slot is named apart (ParamLabels' ui_chara_* labels).
fn ui_chara(name: &str) -> String {
    let ui = match name {
        "popo" => "ice_climber",
        "eflame" => "flame_first",
        "elight" => "light_first",
        n => n,
    };
    format!("ui_chara_{}", ui)
}

fn kind_of(name: &str) -> Option<u8> {
    (0..0x100).find(|k| crate::names::kind_name(*k) == Some(name)).map(|k| k as u8)
}

/// The character select's per-player results in the game settings, as it leaves them for the match:
/// record i at +0x43620 + 0x1C8*i, copy at +0x444C0 + 0x240*i; each has the fighter's ui_chara hash40
/// at +0x8 and +0x10, each followed by (fighter kind + 1).
unsafe fn write_records() {
    let fighters = ST.lock().unwrap().script.fighters.clone();
    let base = main_base() + crate::state::MELEE;
    for (i, name) in fighters.iter().enumerate().take(8) {
        let Some(kind) = kind_of(name) else { continue };
        if i >= 2 {
            // a third or fourth player: the patch's records come from a two-player menu run (records 2.. say "no player", +0x0 = 3),
            // so the player's records start as a copy of player 2's (the CPU's) and get the fighter below (NOTES.md "More than two players")
            std::ptr::copy_nonoverlapping((base + 0x43620 + 0x1C8) as *const u8, (base + 0x43620 + 0x1C8 * i as u64) as *mut u8, 0x1C8);
            std::ptr::copy_nonoverlapping((base + 0x444C0 + 0x240) as *const u8, (base + 0x444C0 + 0x240 * i as u64) as *mut u8, 0x240);
        }
        let h = hash40(&ui_chara(name));
        for rec in [base + 0x43620 + 0x1C8 * i as u64, base + 0x444C0 + 0x240 * i as u64] {
            for f in [0x8u64, 0x10] {
                crate::util::put40(rec + f, h);
                *((rec + f + 5) as *mut u8) = kind + 1;
            }
        }
    }
}

static mut DEMO_ARMED: bool = true;

/// Idle title (handler index 3): make the next frame run handler 6, whose first frame launches the
/// attract demo (main+0x235C310, path at +0xD8), instead of waiting for the idle timeout.
#[skyline::hook(offset = 0x235AA60, inline)]
unsafe fn title_idle(ctx: &mut InlineCtx) {
    if !DEMO_ARMED {
        return;
    }
    let t = ctx.registers[0].x();
    let state = *((t + 0x10C) as *const u32) as u64;
    if state < 0x13 {
        *((t + 0xC0 + state * 4) as *mut u32) = 6;
        *((t + 0x114) as *mut u32) = 0;
        DEMO_ARMED = false;
        let polls = ST.lock().unwrap().polls;
        dbg(&format!("demo: title {:#x} state {} -> demo handler at poll {}", t, state, polls));
    }
}

/// The demo's scene change (main+0x3725D20 from main+0x235C54C: mgr, next "IngameCallSequenceScene",
/// previous, parameter with the mode at +0x50): turn it into a VS match before the in-game sequence
/// builds the match from the settings.
#[skyline::hook(offset = 0x3725D20, inline)]
unsafe fn demo_change(ctx: &mut InlineCtx) {
    let a = ctx.registers[1].x();
    if a < 0x1000_0000 || cstr((a + 8) as *const u8) != "IngameCallSequenceScene" {
        return;
    }
    if ctx.registers[30].x().wrapping_sub(main_base()) != 0x235C550 {
        return; // not the title's demo launch
    }
    if std::path::Path::new(&format!("{}/baseline", RUN)).exists() {
        crate::util::dump_cmd("m+52C5180", "48000", "baseline");
    }
    let patch = apply_patch(&format!("{}/vs_patch.bin", RUN));
    write_records();
    let mode = (main_base() + MODE) as *mut u32;
    let old = *mode;
    *mode = MODE_VS;
    let param = ctx.registers[3].x();
    let pmode = if param > 0x1000_0000 { *((param + 0x50) as *const u32) } else { 0 };
    if param > 0x1000_0000 && pmode == MODE_DEMO {
        *((param + 0x50) as *mut u32) = MODE_VS;
    }
    let mut st = ST.lock().unwrap();
    if st.phase != crate::state::Phase::Play {
        st.phase = crate::state::Phase::Loading;
    }
    st.items_off_armed = st.script.items_off;
    st.stocks_armed = st.script.stocks.is_some();
    dbg(&format!("demo: launch taken over: mode {:#x} -> {:#x}, param mode {:#x}, patch {:?}, poll {}", old, MODE_VS, pmode, patch, st.polls));
}

fn crc32(data: &[u8]) -> u32 {
    let mut c = 0xFFFF_FFFFu32;
    for &b in data {
        c ^= b as u32;
        for _ in 0..8 {
            c = if c & 1 != 0 { (c >> 1) ^ 0xEDB8_8320 } else { c >> 1 };
        }
    }
    !c
}

pub fn hash40(s: &str) -> u64 {
    crc32(s.as_bytes()) as u64 | (s.len() as u64) << 32
}

/// At the match's MeleeScene change (after the in-game sequence built the match descriptor, before
/// anything loads): undo what the demo's own setup leaves in the player entries.
#[skyline::hook(offset = 0x3725D20, inline)]
unsafe fn demo_melee_scene(ctx: &mut InlineCtx) {
    let a = ctx.registers[1].x();
    if a < 0x1000_0000 || cstr((a + 8) as *const u8) != "MeleeScene" {
        return;
    }
    let (fighters, play, script) = {
        let st = ST.lock().unwrap();
        (st.script.fighters.clone(), st.phase == crate::state::Phase::Play, st.script.clone())
    };
    let base = main_base() + crate::state::MELEE;
    for i in 0..8u64 {
        let e = base + 0x5B0 + i * 0x260;
        *((e + 0x228) as *mut u8) = 0;
        match fighters.get(i as usize).filter(|n| *n != "-") {
            Some(name) => crate::util::put40(e, hash40(&ui_chara(name))),
            None => crate::util::put40(e, 0), // empty slot, as the character select leaves it
        }
    }
    let ent = |i: u64| base + 0x5B0 + i * 0x260;
    for i in 1..8u64 {
        if script.human[i as usize] {
            let was = *((ent(i) + 0xA) as *const u8);
            *((ent(i) + 0xA) as *mut u8) = 0;
            // the rest of what makes the demo's CPU entry a CPU: no controller (-1 at +0x1C, +0x40, +0xA0; the human's
            // hold its own port), the CPU level word (+0x78), the control flags (+0x48, +0xA4)
            let w = |o: u64| (ent(i) + o) as *mut u32;
            for o in [0x1Cu64, 0x40, 0xA0] {
                *w(o) = i as u32;
            }
            *w(0x48) = *((ent(0) + 0x48) as *const u32);
            *w(0x78) = *((ent(0) + 0x78) as *const u32);
            *w(0xA4) = *((ent(0) + 0xA4) as *const u32);
            dbg(&format!("play: player {} entry type {} -> 0 (human)", i + 1, was));
        }
    }
    if let Some(n) = script.stocks {
        // a stock match: each player's own stock count, entry +0x18 (signed byte; the character select writes it from the rule
        // set, the timed menu run behind the VS patch left 0). The battle's setup hands it to the fighter information's stock
        // setter (main+0x14EC384: entry +0x18 read as [x26 - 0x240], x26 = settings +0x808 + 0x260 i; NOTES.md "Stock matches")
        for (i, name) in fighters.iter().enumerate().take(8) {
            if name != "-" {
                *((ent(i as u64) + 0x18) as *mut i8) = n.min(99) as i8;
            }
        }
    }
    if play {
        play_rules(base, &script);
    } else if script.stage.as_deref().map_or(false, |s| s != "end") {
        // a trace on another stage than the patch's Final Destination (tests/ultimate/platforms_*):
        // the stage only; FD traces leave the patch's settings untouched
        play_stage(base, &script);
    }
    let types: Vec<u8> = (0..4u64).map(|i| *((ent(i) + 0xA) as *const u8)).collect();
    dbg(&format!("demo: player entries fixed at MeleeScene (types {:?})", types));
}

/// Play mode, the match rules in the melee settings: "stage <name>" (+0x450 the StageID, +0x458 the
/// hash40 of its "stage/<name>/normal" form) and "time <minutes>" (+0x78, frames). The VS patch
/// otherwise carries Final Destination and the save's ruleset. Player entries are left as the patch
/// makes them (player 1 human, player 2 CPU): writing a third player's type, or a colour at entry +0x9,
/// here leaves the match loading forever (NOTES.md "Play mode").
unsafe fn play_rules(base: u64, script: &crate::script::Script) {
    play_stage(base, script);
    if let Some(min) = script.time_min {
        *((base + 0x78) as *mut u32) = min * 3600;
    }
}

unsafe fn play_stage(base: u64, script: &crate::script::Script) {
    if let Some(stage) = script.stage.as_deref() {
        match (0..1000u32).find(|id| crate::names::stage_name(*id) == Some(stage)) {
            Some(id) => {
                *((base + 0x450) as *mut u32) = id;
                // a form's StageID is end_<stage> (Omega) or battle_<stage> (Battlefield form); its resource path is the stage's
                // `battle` folder (both forms: the archive has no `end` folder), `normal` for the stages that have no battle folder
                // (PB-U-FORMS; names.rs lists the pairs next to the stage's own id). With the stage's `normal` path the game loads the
                // normal form's collision whatever the id says.
                let folder = stage.strip_prefix("end_").or_else(|| stage.strip_prefix("battle_")).unwrap_or(stage);
                let is_form = folder.len() != stage.len();
                let form = if is_form && !matches!(folder, "battlefield" | "battlefield_s" | "battlefield_l" | "end") { "battle" } else { "normal" };
                crate::util::put40(base + 0x458, hash40(&format!("stage/{}/{}", folder, form)));
                dbg(&format!("play: stage {} (id {})", stage, id));
            }
            None => dbg(&format!("play: unknown stage {}", stage)),
        }
    }
}

pub fn install() {
    if demo_enabled() {
        skyline::install_hooks!(title_idle, demo_change, demo_melee_scene);
    }
}

// ---- research: TitleScene state handlers (member-function pointers stored at scene +0x30..+0xB0 by
// main+0x2363468; +0x10C is the state index) ----
static mut TLAST: (u64, u32, u32) = (0, 0, 0);
unsafe fn title_log(which: u64, ctx: &InlineCtx) {
    let t = ctx.registers[0].x();
    let st = *((t + 0x10C) as *const u32);
    let idle = *((t + 0x114) as *const u32);
    if TLAST != (which, st, idle) {
        TLAST = (which, st, idle);
        let subs: Vec<String> = (0..0x13).map(|i| (*((t + 0xC0 + i * 4) as *const u32)).to_string()).collect();
        let polls = ST.lock().unwrap().polls;
        dbg(&format!("title h{:x} obj {:#x} state {} +114 {} sub [{}] poll {}", which, t, st, idle, subs.join(","), polls));
    }
}
#[skyline::hook(offset = 0x235A700, inline)] unsafe fn th30(c: &mut InlineCtx) { title_log(0x30, c); }
#[skyline::hook(offset = 0x235AA10, inline)] unsafe fn th40(c: &mut InlineCtx) { title_log(0x40, c); }
#[skyline::hook(offset = 0x235AA20, inline)] unsafe fn th50(c: &mut InlineCtx) { title_log(0x50, c); }
#[skyline::hook(offset = 0x235AA60, inline)] unsafe fn th60(c: &mut InlineCtx) { title_log(0x60, c); }
#[skyline::hook(offset = 0x235BF10, inline)] unsafe fn th70(c: &mut InlineCtx) { title_log(0x70, c); }
#[skyline::hook(offset = 0x235C110, inline)] unsafe fn th80(c: &mut InlineCtx) { title_log(0x80, c); }
#[skyline::hook(offset = 0x235C310, inline)] unsafe fn th90(c: &mut InlineCtx) { title_log(0x90, c); }
#[skyline::hook(offset = 0x235C690, inline)] unsafe fn tha0(c: &mut InlineCtx) { title_log(0xA0, c); }
#[skyline::hook(offset = 0x235C920, inline)] unsafe fn thb0(c: &mut InlineCtx) { title_log(0xB0, c); }

pub fn install_research() {
    skyline::install_hooks!(th30, th40, th50, th70, th80, th90, tha0, thb0);
    if !demo_enabled() {
        skyline::install_hooks!(th60);
    }
}
