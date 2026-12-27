//! Scene-table registrations: which menu flow the game has entered (the menu script waits on them).
//!
//! main+0x37230E0 is called with a manager and a list of {scene name, factory} pairs whenever a
//! sequence registers the UI scenes it can move between (Title/MainMenu at boot, CharaSelect/
//! StageSelect/MeleeRule on entering Smash, Practice/Melee when a match is about to load); +0x37234C0
//! unregisters them. Found from the users of the "TitleScene" string (NOTES.md "Scenes").
use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{cstr, dbg, main_base};

unsafe fn table(ctx: &InlineCtx) -> String {
    let list = ctx.registers[1].x() as *const u64;
    let text = main_base();
    let mut names = Vec::new();
    for i in 0..32 {
        let p = *list.add(i);
        if p == 0 {
            break;
        }
        // entries alternate name / factory; keep what looks like a name
        if p >= text && p < text + 0x6000000 && (*(p as *const u8)).is_ascii_uppercase() {
            names.push(cstr(p as *const u8));
        }
    }
    names.join(" ")
}

#[skyline::hook(offset = 0x37230E0, inline)]
unsafe fn scene_attach(ctx: &mut InlineCtx) {
    let t = table(ctx);
    let mut st = ST.lock().unwrap();
    dbg(&format!("scene+ [{}] poll {}", t, st.polls));
    st.scenes.push(t);
}

#[skyline::hook(offset = 0x37234C0, inline)]
unsafe fn scene_detach(ctx: &mut InlineCtx) {
    let t = table(ctx);
    let st = ST.lock().unwrap();
    dbg(&format!("scene- [{}] poll {}", t, st.polls));
}

/// FixedString<64> as the scene code passes names: {u32 FNV-1a hash, u32 length, char[64]}.
unsafe fn fixed(p: u64) -> String {
    if p < 0x1000 {
        return format!("{:#x}", p);
    }
    cstr((p + 8) as *const u8)
}

// ref: main+0x3725890 (research): (scene manager, next sequence name, next scene name, arg) -- called
// when the game moves between sequences (68 callers; the main menu's mode dispatch is one).
#[skyline::hook(offset = 0x3725890, inline)]
unsafe fn scene_request(ctx: &mut InlineCtx) {
    let r = |i: usize| ctx.registers[i].x();
    let st = ST.lock().unwrap();
    dbg(&format!("request mgr {:#x} [{}] [{}] x3 {:#x} lr main+{:#x} poll {}", r(0), fixed(r(1)), fixed(r(2)), r(3),
        r(30).wrapping_sub(main_base()), st.polls));
}

/// Research: name-looking FixedString arguments of a scene-framework call.
unsafe fn probe_args(tag: &str, ctx: &InlineCtx) {
    let r = |i: usize| ctx.registers[i].x();
    let mut parts = Vec::new();
    for i in 1..4 {
        let p = r(i);
        if p > 0x1000_0000 && (p & 7) == 0 {
            let c = *((p + 8) as *const u8);
            if c.is_ascii_uppercase() {
                parts.push(format!("x{}=[{}]", i, cstr((p + 8) as *const u8)));
            }
        }
    }
    if !parts.is_empty() {
        let st = ST.lock().unwrap();
        dbg(&format!("{} x0 {:#x} {} lr main+{:#x} poll {}", tag, r(0), parts.join(" "), r(30).wrapping_sub(main_base()), st.polls));
    }
}
#[skyline::hook(offset = 0x3725D20, inline)]
unsafe fn f3725d20(ctx: &mut InlineCtx) {
    probe_args("f3725d20", ctx);
    let p = ctx.registers[1].x();
    if p > 0x1000_0000 {
        let name = cstr((p + 8) as *const u8);
        if name == "IngameCallSequenceScene" && std::path::Path::new("sd:/smashprobe/run/menu_dump").exists() {
            crate::util::dump_cmd("m+52C5180", "48000", "menu_handover");
        }
        if !std::path::Path::new("sd:/smashprobe/run/research").exists() {
            return;
        }
        if name == "IngameCallSequenceScene" || name == "MeleeRuleScene" || name == "StageSelectScene" || name == "CharaSelectScene" || name == "MeleeScene" {
            // the game-settings global only (melee settings through the per-player records)
            crate::util::dump_cmd("m+52C5180", "48000", &format!("gs_at_{}", name));
        }
    }
}
#[skyline::hook(offset = 0x3726140, inline)]
unsafe fn f3726140(ctx: &mut InlineCtx) { probe_args("f3726140", ctx); }
#[skyline::hook(offset = 0x3726510, inline)]
unsafe fn f3726510(ctx: &mut InlineCtx) { probe_args("f3726510", ctx); }
#[skyline::hook(offset = 0x3726EF0, inline)]
unsafe fn f3726ef0(ctx: &mut InlineCtx) { probe_args("f3726ef0", ctx); }
#[skyline::hook(offset = 0x3726290, inline)]
unsafe fn f3726290(ctx: &mut InlineCtx) { probe_args("f3726290", ctx); }
#[skyline::hook(offset = 0x37263D0, inline)]
unsafe fn f37263d0(ctx: &mut InlineCtx) { probe_args("f37263d0", ctx); }
#[skyline::hook(offset = 0x3726830, inline)]
unsafe fn f3726830(ctx: &mut InlineCtx) { probe_args("f3726830", ctx); }

static mut LAST_KIND: u8 = 0xAA;
static mut LAST_STAGE: u32 = 0xAAAA;

/// Research: log when the melee settings' P1 kind / stage change, at the entry of any hooked function.
unsafe extern "C" fn watch(ctx: &mut InlineCtx) {
    let b = main_base() + crate::state::MELEE;
    let k = *((b + 0x5B8) as *const u8);
    let s = *((b + 0x450) as *const u32);
    if k != LAST_KIND || s != LAST_STAGE {
        dbg(&format!("watch: kind {:#x} stage {:#x} at entry, lr main+{:#x}", k, s,
            ctx.registers[30].x().wrapping_sub(main_base())));
        LAST_KIND = k;
        LAST_STAGE = s;
    }
}

pub fn install() {
    if let Ok(list) = std::fs::read_to_string("sd:/smashprobe/run/hooklist.txt") {
        let mut n = 0;
        for l in list.lines() {
            if let Ok(off) = u64::from_str_radix(l.trim(), 16) {
                unsafe {
                    skyline::hooks::A64InlineHook((main_base() + off) as *const _, watch as *const _);
                }
                n += 1;
            }
        }
        dbg(&format!("research: {} watch hooks", n));
    }
    skyline::install_hooks!(scene_attach, scene_detach);
    if std::path::Path::new("sd:/smashprobe/run/menu_dump").exists() {
        skyline::install_hooks!(f3725d20);
    }
    if std::path::Path::new("sd:/smashprobe/run/research").exists() {
        crate::direct::install_research();
        skyline::install_hooks!(scene_request, f3725d20, f3726140, f3726510, f3726ef0, f3726290, f37263d0, f3726830);
    }
}
