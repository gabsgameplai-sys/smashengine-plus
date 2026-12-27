//! Per-tick trace (probes/TRACE.md §2), written from the once-per-fighter-frame system line.
use std::fmt::Write as _;
use std::fs::File;
use std::io::{BufWriter, Write};
use std::sync::Mutex;

use smash::app::lua_bind::*;
use smash::app::{self, BattleObjectModuleAccessor, FighterEntryID};
use smash::lib::lua_const::*;
use smash::lua2cpp::L2CFighterCommon;

use crate::names;
use crate::state::{fail, Phase, ST};
use crate::util::{dbg, jf, main_base, RUN};

#[allow(improper_ctypes)]
extern "C" {
    #[link_name = "\u{1}_ZN3lib9SingletonIN3app14FighterManagerEE9instance_E"]
    static FIGHTER_MANAGER: *mut app::FighterManager;
    #[link_name = "\u{1}_ZN3app14sv_information8stage_idEv"]
    fn stage_id() -> u32;
    #[link_name = "\u{1}_ZN3app19sv_global_parameter28melee_melee_info_item_appearEv"]
    fn melee_info_item_appear() -> u64;
    // GroundModule's rhombus points (world): a phx::Vector2f in a q register (the crate declares them u64)
    #[link_name = "\u{1}_ZN3app8lua_bind29GroundModule__get_up_pos_implEPNS_26BattleObjectModuleAccessorE"]
    fn ground_up_pos(b: *mut BattleObjectModuleAccessor) -> core::arch::aarch64::float32x4_t;
    #[link_name = "\u{1}_ZN3app8lua_bind31GroundModule__get_down_pos_implEPNS_26BattleObjectModuleAccessorE"]
    fn ground_down_pos(b: *mut BattleObjectModuleAccessor) -> core::arch::aarch64::float32x4_t;
    #[link_name = "\u{1}_ZN3app8lua_bind31GroundModule__get_left_pos_implEPNS_26BattleObjectModuleAccessorE"]
    fn ground_left_pos(b: *mut BattleObjectModuleAccessor) -> core::arch::aarch64::float32x4_t;
    #[link_name = "\u{1}_ZN3app8lua_bind32GroundModule__get_right_pos_implEPNS_26BattleObjectModuleAccessorE"]
    fn ground_right_pos(b: *mut BattleObjectModuleAccessor) -> core::arch::aarch64::float32x4_t;
}

unsafe fn v2s(v: core::arch::aarch64::float32x4_t) -> String {
    let a: [f32; 4] = std::mem::transmute(v);
    format!("[{}, {}]", jf(a[0]), jf(a[1]))
}

/// Gameplay RNG: `app::sv_math::rand` (main+0x2275300) picks one of nine xorshift128 states by the
/// caller's hash and steps it inline; the states live at **(main+0x52C35B0), 0x14 bytes each:
/// x, y, z, w, then a u32 count of draws (NOTES.md "RNG").
const RNG_PTR: u64 = 0x52C35B0;
const RNG_STATES: usize = 9;

pub unsafe fn rng_base() -> *mut u32 {
    let p = *((main_base() + RNG_PTR) as *const u64);
    if p == 0 {
        return std::ptr::null_mut();
    }
    let p = *(p as *const u64);
    if p == 0 {
        return std::ptr::null_mut();
    }
    *(p as *const u64) as *mut u32
}

fn splitmix(x: &mut u64) -> u64 {
    *x = x.wrapping_add(0x9E3779B97F4A7C15);
    let mut z = *x;
    z = (z ^ (z >> 30)).wrapping_mul(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94D049BB133111EB);
    z ^ (z >> 31)
}

const ENERGY_NAMES: [&str; 11] = [
    "motion", "gravity", "control", "stop", "damage", "env_wind", "ground_movement", "jostle",
    "control_no_stop", "damage_no_stop", "stop_no_stop",
];

struct Tracer {
    out: Option<BufWriter<File>>,
    seen: Vec<u32>,
    rng_counts: [u32; RNG_STATES],
    /// battle object id -> the fighter's lua agent (for its global table), captured as each fighter runs
    agents: Vec<(u32, u64)>,
    /// the run's `flush` flag file exists: flush every tick (a host following the trace's length at a slowed-down emulation speed: frame capture)
    flush_each: bool,
    /// the run's `hold` file ("<tick> <ms>", host frame capture): from that tick on every traced tick is followed by a wait of ms (the host
    /// photographs the screen meanwhile; the file `release` cuts the waits short); u32::MAX none
    hold_from: u32,
    hold_ms: u32,
}
static TR: Mutex<Tracer> = Mutex::new(Tracer { out: None, seen: Vec::new(), rng_counts: [0; RNG_STATES], agents: Vec::new(), flush_each: false, hold_from: u32::MAX, hold_ms: 0 });

unsafe fn fighters() -> Vec<(usize, *mut BattleObjectModuleAccessor)> {
    let mut v = Vec::new();
    let mgr = FIGHTER_MANAGER;
    if mgr.is_null() {
        return v;
    }
    for e in 0..8 {
        let entry = FighterManager::get_fighter_entry(mgr, FighterEntryID(e)) as *mut app::FighterEntry;
        if entry.is_null() {
            continue;
        }
        let id = FighterEntry::current_fighter_id(entry) as u32;
        let boma = app::sv_battle_object::module_accessor(id);
        if !boma.is_null() && (*boma).battle_object_id == id {
            v.push((e as usize, boma));
        }
    }
    v
}

/// Play mode with a human player 2 or stocks: every 15 polls the player entries' types (melee settings +0x5B0 + 0x260 i, +0xA)
/// and each fighter's position, status and stocks left, into debug.log, to show the second pad moving player 2's fighter and a stock match counting down.
pub unsafe fn play_log() {
    let base = main_base() + crate::state::MELEE;
    let types: Vec<u8> = (0..4u64).map(|i| *((base + 0x5B0 + i * 0x260 + 0xA) as *const u8)).collect();
    use std::sync::atomic::Ordering::Relaxed;
    let np = |k: usize| format!("{}/{:x}/{}", crate::pad::NP_READS[k].load(Relaxed), crate::pad::NP_BTN[k].load(Relaxed), crate::pad::NP_LX[k].load(Relaxed));
    let mut s = format!("playlog types {:?} npad0 {} npad1 {}", types, np(0), np(1));
    for (port, boma) in fighters() {
        let pos = PostureModule::pos(boma);
        let _ = write!(s, " | p{} {} x {:.3} y {:.3} status {}", port + 1, kind_name(boma), (*pos).x, (*pos).y, StatusModule::status_kind(boma));
        if let Some(d) = crate::rules::info_data(port) {
            let _ = write!(s, " stocks {}", *((d + 0xD8) as *const i32));   // (the fighter information's stocks left: a stock match)
        }
    }
    dbg(&s);
}

/// The entries' second fighter objects (the Ice Climbers' Nana): FighterEntry::get_fighter_id(entry, 1) when the entry has two. Listed after the
/// players' own records, with the entry's port (2026-10-30, claim ult.nana.record).
unsafe fn subs() -> Vec<(usize, *mut BattleObjectModuleAccessor)> {
    let mut v = Vec::new();
    let mgr = FIGHTER_MANAGER;
    if mgr.is_null() {
        return v;
    }
    for e in 0..8 {
        let entry = FighterManager::get_fighter_entry(mgr, FighterEntryID(e)) as *mut app::FighterEntry;
        if entry.is_null() {
            continue;
        }
        if FighterEntry::fighter_num(entry) < 2 {
            continue;
        }
        let id = FighterEntry::get_fighter_id(entry, 1, false) as u32;
        let boma = app::sv_battle_object::module_accessor(id);
        if !boma.is_null() && (*boma).battle_object_id == id && id != FighterEntry::current_fighter_id(entry) as u32 {
            v.push((e as usize, boma));
        }
    }
    v
}

pub unsafe fn fighters_pub() -> Vec<(usize, *mut BattleObjectModuleAccessor)> {
    fighters()
}

pub fn kind_name_pub(boma: *mut BattleObjectModuleAccessor) -> String {
    kind_name(boma)
}

fn kind_name(boma: *mut BattleObjectModuleAccessor) -> String {
    let k = unsafe { app::utility::get_kind(&mut *boma) };
    names::kind_name(k).map(|s| s.to_string()).unwrap_or_else(|| format!("kind{}", k))
}

/// Raw read of the fighter's lua global table (L2CFighterBase.global_table at +0xC8; a table value's
/// array part holds 0x10-byte L2CValues {u32 type, u32, u64 value}). Reads nothing it can't bounds-check.
unsafe fn global_slot(agent: u64, i: usize) -> Option<(u32, u64)> {
    let gt = agent + 0xC8;
    if *(gt as *const u32) != 5 {
        return None;
    }
    let table = *((gt + 8) as *const u64);
    if table < 0x1000 {
        return None;
    }
    let begin = *((table + 8) as *const u64);
    let end = *((table + 0x10) as *const u64);
    if begin < 0x1000 || end < begin || (end - begin) % 0x10 != 0 || (end - begin) / 0x10 <= i as u64 {
        return None;
    }
    let e = begin + i as u64 * 0x10;
    Some((*(e as *const u32), *((e + 8) as *const u64)))
}

unsafe fn global_int(agent: u64, i: usize) -> Option<i64> {
    match global_slot(agent, i)? {
        (2, v) => Some(v as i64),
        (3, v) => Some(f32::from_bits(v as u32) as i64),
        _ => None,
    }
}

unsafe fn fighter_json(port: usize, boma: *mut BattleObjectModuleAccessor, agent: Option<u64>, fs: &[(usize, *mut BattleObjectModuleAccessor)]) -> String {
    let mut s = String::with_capacity(1024);
    let ch = kind_name(boma);
    let status = StatusModule::status_kind(boma);
    let sit = StatusModule::situation_kind(boma);
    let pos = PostureModule::pos(boma);
    let _ = write!(s, "{{\"port\": {}, \"char\": \"{}\", \"state\": {}", port, ch, status);
    if let Some(n) = names::status_name(&ch, status) {
        let _ = write!(s, ", \"state_name\": \"{}\"", n);
    }
    if let Some(a) = agent {
        // slot 0xE: frames since the status began (a float in the table; NOTES.md "status frame")
        if let Some(v) = global_int(a, 0xE) {
            let _ = write!(s, ", \"state_frame\": {}", v);
        }
    }
    let _ = write!(
        s,
        ", \"anim_frame\": {}, \"anim_rate\": {}, \"pos\": [{}, {}, {}], \"facing\": {}, \"ground\": {}",
        jf(MotionModule::frame(boma)),
        jf(MotionModule::rate(boma)),
        jf((*pos).x),
        jf((*pos).y),
        jf((*pos).z),
        jf(PostureModule::lr(boma)),
        sit == *SITUATION_KIND_GROUND
    );
    s.push_str(", \"vel\": {");
    let mut first = true;
    for (i, name) in ENERGY_NAMES.iter().enumerate() {
        let e = KineticModule::get_energy(boma, i as i32) as *mut app::KineticEnergy;
        if e.is_null() {
            continue;
        }
        let _ = write!(
            s,
            "{}\"{}\": [{}, {}]",
            if first { "" } else { ", " },
            name,
            jf(KineticEnergy::get_speed_x(e)),
            jf(KineticEnergy::get_speed_y(e))
        );
        first = false;
    }
    let _ = write!(
        s,
        ", \"sum\": [{}, {}]}}",
        jf(KineticModule::get_sum_speed_x(boma, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN)),
        jf(KineticModule::get_sum_speed_y(boma, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN))
    );
    let _ = write!(
        s,
        ", \"jumps_used\": {}, \"percent\": {}, \"hitlag\": {}, \"hitstun\": {}, \"stick\": [{}, {}], \"buttons\": {}",
        WorkModule::get_int(boma, *FIGHTER_INSTANCE_WORK_ID_INT_JUMP_COUNT),
        jf(DamageModule::damage(boma, 0)),
        crate::hits::hitlag(boma),
        jf(WorkModule::get_float(boma, *FIGHTER_INSTANCE_WORK_ID_FLOAT_DAMAGE_REACTION_FRAME)),
        jf(ControlModule::get_stick_x(boma)),
        jf(ControlModule::get_stick_y(boma)),
        ControlModule::get_button(boma)
    );
    s.push_str(&crate::hits::fighter_fields(port, boma, fs));
    s.push_str(&crate::items::reflect_json(boma));
    let mut en = 0u32;
    for i in 0..ENERGY_NAMES.len() {
        if KineticModule::is_enable_energy(boma, i as i32) {
            en |= 1 << i;
        }
    }
    // ledges (probes/TRACE.md, NOTES.md "Ledges"): the instance work the cliff statuses keep, the status
    // work ints 4..7 (the cliff statuses' START / CATCH_REST_TIME / WAIT_FRAME / TERM), and the held
    // ledge's point while GroundModule says the fighter hangs
    let mut cl = String::with_capacity(160);
    let _ = write!(
        cl,
        "{{\"count\": {}, \"no_catch\": {}, \"catch\": {}, \"xlu\": {}, \"air_frame\": {}, \"w\": [{}, {}, {}, {}]",
        WorkModule::get_int(boma, *FIGHTER_INSTANCE_WORK_ID_INT_CLIFF_COUNT),
        WorkModule::get_int(boma, *FIGHTER_INSTANCE_WORK_ID_INT_CLIFF_NO_CATCH_FRAME),
        WorkModule::is_flag(boma, *FIGHTER_INSTANCE_WORK_ID_FLAG_CATCH_CLIFF),
        WorkModule::is_flag(boma, *FIGHTER_INSTANCE_WORK_ID_FLAG_CLIFF_XLU),
        WorkModule::get_int(boma, *FIGHTER_INSTANCE_WORK_ID_INT_FRAME_IN_AIR),
        WorkModule::get_int(boma, 0x11000004),
        WorkModule::get_int(boma, 0x11000005),
        WorkModule::get_int(boma, 0x11000006),
        WorkModule::get_int(boma, 0x11000007)
    );
    let _ = write!(cl, ", \"ecb\": [{}, {}, {}, {}]", v2s(ground_up_pos(boma)), v2s(ground_down_pos(boma)),
                   v2s(ground_left_pos(boma)), v2s(ground_right_pos(boma)));
    // the ground collision's cliff-check box inputs (GroundModule +0x28: +0x4C0 the box origin, +0x508 lr,
    // +0x510 the check kind, +0x520/+0x530/+0x540 the box vectors; main+0x460900 can_entry_cliff)
    let gm = *((boma as u64 + 0x58) as *const u64);
    let gc = if gm > 0x1000 { *((gm + 0x28) as *const u64) } else { 0 };
    if gc > 0x1000 {
        let f = |o: u64| *((gc + o) as *const f32);
        let _ = write!(cl, ", \"box\": {{\"org\": [{}, {}], \"lr\": {}, \"kind\": {}, \"a\": [{}, {}], \"b\": [{}, {}], \"c\": [{}, {}], \
                            \"cmode\": {}, \"cvec\": [{}, {}], \"coff\": [{}, {}], \"found\": {}}}",
                       jf(f(0x4C0)), jf(f(0x4C4)), jf(f(0x508)), *((gc + 0x510) as *const i32),
                       jf(f(0x520)), jf(f(0x524)), jf(f(0x530)), jf(f(0x534)), jf(f(0x540)), jf(f(0x544)),
                       *((gc + 0x39C) as *const i32), jf(f(0x3C0)), jf(f(0x3C4)), jf(f(0x3D0)), jf(f(0x3E4)),
                       *((gm + 0x30) as *const u64) != 0);
    }
    if GroundModule::is_status_cliff(boma) {
        let p = GroundModule::hang_cliff_pos_3f(boma);
        let _ = write!(cl, ", \"pos\": [{}, {}]", jf(p.x), jf(p.y));
    }
    cl.push('}');
    // a stock match (the script's `stocks`): the fighter information's stocks left and standing (rules.rs info_data); left out
    // otherwise, so the timed traces stay as they were
    let mut rules = String::new();
    if ST.lock().unwrap().script.stocks.is_some() {
        if let Some(d) = crate::rules::info_data(port) {
            let _ = write!(rules, ", \"stocks\": {}, \"standing\": {}", *((d + 0xD8) as *const i32), jf(*((d + 0x370) as *const f32)));
        }
        // the two entry bytes the standing's step tests (counted when +0x5920 is 6 and +0x34 is 0)
        if let Some(e) = crate::rules::entry_obj(port) {
            let _ = write!(rules, ", \"standing_marks\": [{}, {}]", *((e + 0x5920) as *const u8), *((e + 0x34) as *const u8));
        }
    }
    let _ = write!(
        s,
        ", \"x\": {{\"ultimate\": {{\"situation\": {},\"motion\": \"{:#x}\", \"motion_end\": {}, \"kinetic_type\": {}, \
         \"energy_enabled\": {}, \"cstick\": [{}, {}], \"jumps_max\": {}, \"prev_state\": {}, \"motion_weight\": {}, \"motion_prev_weight\": {}, \"motion_changing\": {}, \"cliff\": {}, \"atk_raw\": {}{}}}}}}}",
        sit,
        MotionModule::motion_kind(boma),
        jf(MotionModule::end_frame(boma)),
        KineticModule::get_kinetic_type(boma),
        en,
        jf(ControlModule::get_sub_stick_x(boma)),
        jf(ControlModule::get_sub_stick_y(boma)),
        WorkModule::get_int(boma, *FIGHTER_INSTANCE_WORK_ID_INT_JUMP_COUNT_MAX),
        StatusModule::prev_status_kind(boma, 0),
        jf(MotionModule::weight(boma)),
        jf(MotionModule::prev_weight(boma)),
        MotionModule::is_changing(boma),
        cl,
        crate::hits::atk_raw(boma),
        rules
    );
    s
}

/// Tick 0: check the match is the scripted one, seed the RNG.
unsafe fn start_match(tr: &mut Tracer) -> bool {
    if std::path::Path::new(&format!("{}/research", RUN)).exists() {
        crate::util::dump_cmd("m+52C5180", "48000", "gs_at_tick0");
    }
    let st = ST.lock().unwrap();
    let fs = fighters();
    // research: the GroundModule implementation's vtable (the cliff checks behind its lua_bind wrappers)
    if let Some((_, b)) = fs.first() {
        let gm = *((*b as u64 + 0x58) as *const u64);
        if gm > 0x1000 {
            dbg(&format!("ground module vtable main+{:#x}", (*(gm as *const u64)).wrapping_sub(main_base())));
        }
    }
    let got: Vec<String> = fs.iter().map(|(_, b)| kind_name(*b)).collect();
    let want: Vec<String> = st.script.fighters.iter().filter(|f| *f != "-").cloned().collect();
    let stage = names::stage_name(stage_id()).unwrap_or("?").to_string();
    let items = melee_info_item_appear();
    dbg(&format!("match: fighters {:?} stage {} ({}) item_appear {:#x} one_on_one_ratio {:?}", got, stage, stage_id(), items,
                 crate::rules::one_on_one_ratio()));
    drop(st);
    if got != want {
        fail(&format!("match has fighters {:?}, script wants {:?} (menu script out of step?)", got, want));
        return false;
    }
    let st = ST.lock().unwrap();
    if let Some(s) = st.script.stage.clone() {
        if s != stage {
            drop(st);
            fail(&format!("match is on stage {}, script wants {}", stage, s));
            return false;
        }
    }
    // hash40("itemappear_s8::none"), NOTES.md
    if st.script.items_off && items != 0x13661207cd {
        drop(st);
        fail(&format!("items are on (item_appear {:#x})", items));
        return false;
    }
    // what the match setup saw (rules.rs): with items off it must have seen frequency none
    let setup = crate::rules::SETUP;
    if st.script.items_off && !matches!(setup, Some((_, f, _)) if f <= 0) {
        drop(st);
        fail(&format!("the match setup saw items on ({:?})", setup));
        return false;
    }
    // a script's stock rule (rules.rs): the settings must say stock with its count
    let (rule, stocks, time) = crate::rules::settings_rule();
    dbg(&format!("match: rule {} stocks {} time {} frames", rule, stocks, time));
    if let Some(n) = st.script.stocks {
        // and each fighter's information its stocks (direct.rs: the player entries' +0x18)
        let have: Vec<i32> = fs.iter().map(|(p, _)| crate::rules::info_data(*p).map_or(-1, |d| *((d + 0xD8) as *const i32))).collect();
        if rule != 1 || stocks != n || have.iter().any(|s| *s != n as i32) {
            drop(st);
            fail(&format!("the match has rule {} with {} stocks (fighters {:?}), script wants the stock rule with {}", rule, stocks, have, n));
            return false;
        }
    }
    let seed = st.seed;
    drop(st);
    let rng = rng_base();
    if rng.is_null() {
        fail("RNG states not found");
        return false;
    }
    if let Some(seed) = seed {
        seed_rng(rng, seed);
    }
    for i in 0..RNG_STATES {
        tr.rng_counts[i] = *rng.add(i * 5 + 4);
    }
    let path = format!("{}/trace_{}.jsonl", RUN, ST.lock().unwrap().index);
    match File::create(&path) {
        Ok(f) => {
            tr.out = Some(BufWriter::with_capacity(1 << 16, f));
            tr.flush_each = std::path::Path::new(&format!("{}/flush", RUN)).exists();
            let hold = std::fs::read_to_string(format!("{}/hold", RUN)).unwrap_or_default();
            let mut it = hold.split_whitespace().map(|t| t.parse::<u32>().unwrap_or(0));
            tr.hold_from = it.next().unwrap_or(u32::MAX);
            tr.hold_ms = it.next().unwrap_or(0);
        }
        Err(e) => {
            fail(&format!("can't create {}: {}", path, e));
            return false;
        }
    }
    true
}

/// Overwrite all nine RNG states from `seed` (splitmix64), counts zeroed.
pub unsafe fn seed_rng(rng: *mut u32, seed: u64) {
    let mut x = seed;
    for i in 0..RNG_STATES {
        let p = rng.add(i * 5);
        for j in 0..4 {
            let mut v = splitmix(&mut x) as u32;
            if v == 0 {
                v = 1;
            }
            *p.add(j) = v;
        }
        *p.add(4) = 0;
    }
}

unsafe fn apply_percent(tick: u32) {
    let st = ST.lock().unwrap();
    let todo: Vec<(usize, f32)> = st.script.percent.iter().filter(|p| p.0 == tick).map(|p| (p.1, p.2)).collect();
    drop(st);
    for (port, val) in todo {
        for (p, boma) in fighters() {
            if p == port {
                let cur = DamageModule::damage(boma, 0);
                DamageModule::add_damage(boma, val - cur, 0);
                crate::hits::note_percent(port, val);
            }
        }
    }
}

// The polls (the game's controller reads, one a frame) at the last record, for a stock script's cadence log.
static mut REC_POLL: u64 = 0;

unsafe fn on_tick(tr: &mut Tracer, tick: u32) {
    apply_percent(tick);
    {
        // a stock script: every record that did not come one poll after the one before (the match's end slows the
        // fighters' frames under GAME!: NOTES.md "Stock matches", the end's cadence), as `rec: tick T poll P (+d)`
        let st = ST.lock().unwrap();
        if st.script.stocks.is_some() {
            let d = st.polls.wrapping_sub(REC_POLL);
            if tick > 0 && d != 1 {
                dbg(&format!("rec: tick {} poll {} (+{})", tick, st.polls, d));
            }
            REC_POLL = st.polls;
        }
    }
    let mut line = String::with_capacity(4096);
    let _ = write!(line, "{{\"tick\": {}, \"game\": \"ultimate\"", tick);
    let rng = rng_base();
    if !rng.is_null() {
        let mut parts = Vec::new();
        for i in 0..RNG_STATES {
            let c = *rng.add(i * 5 + 4);
            let n = c.wrapping_sub(tr.rng_counts[i]);
            tr.rng_counts[i] = c;
            if n > 0 {
                parts.push(format!("{{\"site\": \"state{}\", \"count\": {}}}", i, n));
            }
        }
        if !parts.is_empty() {
            let _ = write!(line, ", \"rng\": [{}]", parts.join(", "));
        }
        if tick == 0 {
            let st: Vec<String> = (0..RNG_STATES * 5).map(|i| (*rng.add(i)).to_string()).collect();
            // the match's 1v1 damage multiplier as the match setup stored it (rules.rs)
            let ratio = crate::rules::one_on_one_ratio().map_or("null".to_string(), jf);
            let _ = write!(line, ", \"x\": {{\"ultimate\": {{\"rng_state\": [{}], \"one_on_one_ratio\": {}}}}}",
                           st.join(", "), ratio);
        }
    }
    line.push_str(", \"fighters\": [");
    let mut fs = fighters();
    let nmain = fs.len();
    fs.extend(subs()); // (the second fighter objects follow the players' own; weapons and hits know them by their battle object)
    for (i, (port, boma)) in fs.iter().enumerate() {
        if i > 0 {
            line.push_str(", ");
        }
        let agent = tr.agents.iter().find(|a| a.0 == (**boma).battle_object_id).map(|a| a.1);
        line.push_str(&fighter_json(*port, *boma, agent, &fs[..nmain]));
    }
    line.push(']');
    let ws = crate::items::weapons(&fs);
    line.push_str(&crate::items::items_json(&ws, &fs));
    line.push_str(&crate::hits::events(&fs, &ws));
    line.push_str("}\n");
    crate::research::tick(tick, &fs);
    crate::research::tick_search(tick, &fs);
    crate::research::tick_gdb(tick, &fs);
    crate::wlog::tick_watch(tick, &fs);
    crate::soundlog::poll(&fs);
    if let Some(out) = tr.out.as_mut() {
        let _ = out.write_all(line.as_bytes());
        if tick % 120 == 0 || tr.flush_each {
            let _ = out.flush();
        }
    }
    if tr.hold_from != u32::MAX && tick >= tr.hold_from {
        // slow down from here: wait `hold_ms` after every traced tick (a host asking Eden for screenshots meanwhile; the file `release` ends the wait)
        let release = format!("{}/release", RUN);
        for _ in 0..(tr.hold_ms / 25) {
            if std::path::Path::new(&release).exists() {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(25));
        }
    }
}

// ref: lua2cpp_common.nro L2CFighterCommon::sys_line_system_control_fighter, the once-per-fighter-frame
// line mods hook ("opff"); it runs for every fighter once per game frame, hitlag included.
#[skyline::hook(replace = smash::lua2cpp::L2CFighterCommon_sys_line_system_control_fighter)]
unsafe fn sys_line(fighter: &mut L2CFighterCommon) -> smash::lib::L2CValue {
    frame_hook(fighter);
    call_original!(fighter)
}

unsafe fn frame_hook(fighter: &mut L2CFighterCommon) {
    crate::park::gate();   // (the warm pool's wait at the match's start: nothing unless the run has `park`)
    let boma = fighter.module_accessor;
    let id = (*boma).battle_object_id;
    let phase = ST.lock().unwrap().phase;
    if phase == Phase::Play {
        crate::place::frame(boma, None);   // (the router's place command: nothing unless the run has marks)
        return;
    }
    if phase != Phase::Loading && phase != Phase::Match {
        return;
    }
    let mut tr = TR.lock().unwrap();
    match tr.agents.iter_mut().find(|a| a.0 == id) {
        Some(a) => a.1 = fighter as *mut _ as u64,
        None => tr.agents.push((id, fighter as *mut _ as u64)),
    }
    let new_frame = tr.seen.is_empty() || tr.seen.contains(&id);
    if !new_frame {
        tr.seen.push(id);
        let tick = ST.lock().unwrap().tick;
        drop(tr);
        if let Some(t) = tick {
            crate::place::frame(boma, Some(t));   // (a script's `place` lines; nothing without them)
        }
        return;
    }
    tr.seen.clear();
    tr.seen.push(id);
    let tick = {
        let mut st = ST.lock().unwrap();
        let t = st.next_tick();
        st.tick = Some(t);
        if st.phase == Phase::Loading {
            st.phase = Phase::Match;
            st.items_off_armed = false;
            st.stocks_armed = false;
        }
        t
    };
    if tick == 0 && !start_match(&mut tr) {
        ST.lock().unwrap().phase = Phase::Done;
        return;
    }
    let total = ST.lock().unwrap().ticks;
    if tick < total {
        on_tick(&mut tr, tick);
        crate::place::frame(boma, Some(tick));   // (after the record: record t shows the state before a place at t)
    }
    if tick + 1 >= total {
        if let Some(mut out) = tr.out.take() {
            let _ = out.flush();
        }
        dbg(&format!("done: {} ticks", total));
        tr.seen.clear();
        tr.agents.clear();
        crate::hits::reset();
        crate::items::reset();
        let mut st = ST.lock().unwrap();
        crate::state::next_script(&mut st);
    }
}

// ref: main+0x13454B0, in the match setup: `ldr w19, [x21, #0xf8]` loads the match seed, which then
// seeds all nine RNG states (sead::Random init, constant 0x6C078965). Replacing it here fixes the
// start positions and entrances, which are drawn before tick 0 (NOTES.md "RNG").
#[skyline::hook(offset = 0x13454B0, inline)]
unsafe fn match_seed(ctx: &mut skyline::hooks::InlineCtx) {
    let p = (ctx.registers[21].x() + 0xF8) as *mut u32;
    let seed = ST.lock().unwrap().seed;
    if std::path::Path::new(&format!("{}/research", RUN)).exists() {
        crate::util::dump_cmd("m+52C5180", "48000", "gs_at_seed");
    }
    let old = *p;
    if let Some(seed) = seed {
        *p = (seed ^ (seed >> 32)) as u32;
    }
    dbg(&format!("match seed {:#x} -> {:#x} (x21 {:#x}, main+{:#x})", old, *p, ctx.registers[21].x(),
        ctx.registers[21].x().wrapping_sub(main_base())));
}

pub fn install() {
    skyline::install_hooks!(match_seed);
}

pub fn install_common() {
    skyline::install_hooks!(sys_line);
}
