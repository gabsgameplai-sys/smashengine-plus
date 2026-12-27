//! Research (never in traces): `run/wlog` present. Logs to debug.log (copied next to the trace as <out>.log):
//!  - `wl.pms {"t":tick,"this":..,"v":..,"lr":"main+0x.."|"nro+0x.."}` for every AttackModule power_mul_status write
//!    (the vtable function at main+0x3E0E40: str s0,[x0,#0x1E0]; vtable +0x1F0);
//!  - `wl.pf {"t":..,"port":..,"name":..,"h2":..,"v":..,"lr":..}` for every WorkModule::get_param_float whose first hash
//!    is one of the names listed in run/wlog (whitespace separated), with the value the game got back; the name `*` logs every
//!    distinct (boma, hash, hash2, value) with the first hash in hex.
//! The lr of a call from a module is given as `<nro name>+offset` once the nro hook has seen the module load.
use std::sync::Mutex;

use skyline::hooks::InlineCtx;

use crate::state::ST;
use crate::util::{dbg, main_base, RUN};

static NAMES: Mutex<Vec<(u64, String)>> = Mutex::new(Vec::new());
static SEEN: Mutex<std::collections::BTreeSet<(u64, u64, u64, u32)>> = Mutex::new(std::collections::BTreeSet::new());
pub static NROS: Mutex<Vec<(String, u64)>> = Mutex::new(Vec::new());

fn tick() -> i64 {
    match ST.try_lock() {
        Ok(s) => s.tick.map_or(-1, |t| t as i64),
        Err(_) => -2,
    }
}

fn where_is(pc: u64) -> String {
    let mb = main_base();
    if pc >= mb && pc < mb + 0x0400_0000 {
        return format!("main+{:#x}", pc - mb);
    }
    if let Ok(n) = NROS.try_lock() {
        let mut best: Option<(&String, u64)> = None;
        for (name, base) in n.iter() {
            if pc >= *base && pc - *base < 0x0200_0000 && best.map_or(true, |(_, b)| *base > b) {
                best = Some((name, *base));
            }
        }
        if let Some((name, base)) = best {
            return format!("{}+{:#x}", name, pc - base);
        }
    }
    format!("{:#x}", pc)
}

pub fn nro_loaded(name: &str, base: u64) {
    if let Ok(mut n) = NROS.lock() {
        n.push((name.to_string(), base));
    }
}

#[skyline::hook(offset = 0x3E0E40, inline)]
unsafe fn h_pms(c: &mut InlineCtx) {
    dbg(&format!(
        "wl.pms {{\"t\":{},\"this\":\"{:#x}\",\"v\":{:?},\"lr\":\"{}\"}}",
        tick(), c.registers[0].x(), c.registers_f[0].s(), where_is(c.registers[30].x())
    ));
}

#[skyline::hook(offset = 0x208de30)]
unsafe fn h_gpf(a: u64, h1: u64, h2: u64) -> f32 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    static ONCE: std::sync::Once = std::sync::Once::new();
    ONCE.call_once(|| {
        let wm = *((a + 0x50) as *const u64);
        let vt = *(wm as *const u64);
        let f = *((vt + 0x268) as *const u64);
        for s in [0x260u64, 0x268, 0x270, 0x278, 0x280] {
            dbg(&format!("wl.vt slot {:#x} = main+{:#x}", s, (*((vt + s) as *const u64)).wrapping_sub(main_base())));
        }
        let o3 = *((wm + 0x38) as *const u64);
        let v3 = *(o3 as *const u64);
        for s in [0x28u64, 0x30, 0x38, 0x40] {
            dbg(&format!("wl.vt obj+0x38 {:#x} vtable main+{:#x} slot {:#x} = main+{:#x}", o3, v3.wrapping_sub(main_base()), s, (*((v3 + s) as *const u64)).wrapping_sub(main_base())));
        }
        dbg(&format!("wl.vt WorkModule {:#x} vtable main+{:#x} get_param_float main+{:#x}", wm, vt.wrapping_sub(main_base()), f.wrapping_sub(main_base())));
    });
    let r = original!()(a, h1, h2);
    let name = NAMES.lock().ok().and_then(|n| {
        if n.iter().any(|(_, s)| s == "*") {
            // "*": every distinct (boma, hash, hash2, value)
            let mut seen = SEEN.lock().unwrap();
            if seen.insert((a, h1, h2, r.to_bits())) { Some(format!("{:#x}", h1)) } else { None }
        } else {
            n.iter().find(|(h, _)| *h == h1).map(|(_, s)| s.clone())
        }
    });
    if let Some(name) = name {
        let mut port = -1i32;
        for (p, b) in crate::trace::fighters_pub() {
            if b as u64 == a {
                port = p as i32;
            }
        }
        dbg(&format!(
            "wl.pf {{\"t\":{},\"port\":{},\"boma\":\"{:#x}\",\"name\":\"{}\",\"h2\":\"{:#x}\",\"v\":{:?},\"lr\":\"{}\"}}",
            tick(), port, a, name, h2, r, where_is(lr)
        ));
    }
    r
}

fn port_of(a: u64) -> i32 {
    let mut port = -1i32;
    for (p, b) in unsafe { crate::trace::fighters_pub() } {
        if b as u64 == a {
            port = p as i32;
        }
    }
    port
}

// `--wlog @natives`: the return values of single-call natives the status interpreter needed (wave 7): ControlModule::get_attack_air_stick_dir / _x / _y
// (lua_bind main+0x2001740 / 0x2001720 / 0x2001730: float, the module's virtual slots 0x3d8 / 0x3c8 / 0x3d0) and GroundModule::get_rhombus (main+0x2029910: a pointer
// to the Rhombus2, eight floats of its up / down / left / right corners are logged with the fighter's position).
#[skyline::hook(offset = 0x2001740)]
unsafe fn h_asd(b: u64) -> f32 {
    let r = original!()(b);
    dbg(&format!("wl.asd {{\"t\":{},\"port\":{},\"v\":{:?}}}", tick(), port_of(b), r));
    r
}
#[skyline::hook(offset = 0x2001720)]
unsafe fn h_asx(b: u64) -> f32 {
    let r = original!()(b);
    dbg(&format!("wl.asx {{\"t\":{},\"port\":{},\"v\":{:?}}}", tick(), port_of(b), r));
    r
}
#[skyline::hook(offset = 0x2001730)]
unsafe fn h_asy(b: u64) -> f32 {
    let r = original!()(b);
    dbg(&format!("wl.asy {{\"t\":{},\"port\":{},\"v\":{:?}}}", tick(), port_of(b), r));
    r
}
#[skyline::hook(offset = 0x2029910)]
unsafe fn h_rh(b: u64, d: bool) -> u64 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    let r = original!()(b, d);
    let mut v = String::new();
    if r != 0 {
        for i in 0..8 {
            v.push_str(&format!("{:?},", *((r + 4 * i) as *const f32)));
        }
    }
    let pos = smash::app::lua_bind::PostureModule::pos(b as *mut smash::app::BattleObjectModuleAccessor);
    dbg(&format!(
        "wl.rh {{\"t\":{},\"port\":{},\"d\":{},\"ptr\":\"{:#x}\",\"f\":[{}],\"pos\":[{:?},{:?},{:?}],\"lr\":\"{}\"}}",
        tick(), port_of(b), d, r, v, (*pos).x, (*pos).y, (*pos).z, where_is(lr)
    ));
    r
}

// `--wlog @kin`: the fighter kinetic energies' own step. `wl.ku` = the stop energy's (KineticEnergy id 3) update (main+0x6D6650, the vtable slot 0x18 of its class), the speed
// vector before and after; `wl.ks` = every KineticEnergyNormal::set_speed (main+0x20F8300) the lua makes (the energy object, its id when it is a fighter's, the Vector2f); `wl.kc` =
// KineticModule::change_kinetic (main+0x2043A90). Claim ult.yoshi.roll-ground-notes (the Egg Roll's stop speed).
fn energy_port(e: u64) -> (i32, i32) {
    for (p, b) in unsafe { crate::trace::fighters_pub() } {
        for id in 0..11 {
            let en = unsafe { smash::app::lua_bind::KineticModule::get_energy(b as *mut smash::app::BattleObjectModuleAccessor, id) } as u64;
            if en == e {
                return (p as i32, id);
            }
        }
    }
    (-1, -1)
}
#[skyline::hook(offset = 0x6D6650)]
unsafe fn h_ku(e: u64, boma: u64) {
    let (p, id) = energy_port(e);
    let pre = (*((e + 0x10) as *const f32), *((e + 0x14) as *const f32));
    original!()(e, boma);
    if p >= 0 {
        let post = (*((e + 0x10) as *const f32), *((e + 0x14) as *const f32));
        dbg(&format!("wl.ku {{\"t\":{},\"port\":{},\"id\":{},\"pre\":[{:?},{:?}],\"post\":[{:?},{:?}],\"acl\":{:?}}}", tick(), p, id, pre.0, pre.1, post.0, post.1, *((e + 0x40) as *const f32)));
    }
}
#[skyline::hook(offset = 0x20F8300)]
unsafe fn h_ks(e: u64, v: *const f32) {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    let (p, id) = energy_port(e);
    if p >= 0 {
        dbg(&format!("wl.ks {{\"t\":{},\"port\":{},\"id\":{},\"v\":[{:?},{:?}],\"lr\":\"{}\"}}", tick(), p, id, *v, *v.add(1), where_is(lr)));
    }
    original!()(e, v)
}
#[skyline::hook(offset = 0x2043A90)]
unsafe fn h_kc(b: u64, t: i32) -> u64 {
    let p = port_of(b);
    if p >= 0 {
        dbg(&format!("wl.kc {{\"t\":{},\"port\":{},\"type\":{}}}", tick(), p, t));
    }
    original!()(b, t)
}

// ref: FighterSpecializer_Brave::special_lw_open_command (main+0x855DB0) fills the four menu entries; get_special_lw_command_from_index
// (main+0x85C200) reads entry i. `@menu` logs `wl.menu {"t":tick,"cmds":[c0,c1,c2,c3]}` after every open (Hero's whole menu per open).
#[skyline::hook(offset = 0x855DB0)]
unsafe fn h_menu(f: u64) -> u64 {
    *OPENS.lock().unwrap() += 1;
    let r = original!()(f);
    let from_index: extern "C" fn(u64, i32) -> i32 = core::mem::transmute(main_base() + 0x85C200);
    let c: Vec<i32> = (0..4).map(|i| from_index(f, i)).collect();
    dbg(&format!("wl.menu {{\"t\":{},\"cmds\":{:?}}}", tick(), c));
    r
}

// Research steering (`@vk=K1,K2,..`, `@vkmenu`): the kind Hocus Pocus (Various, command 14) turns into is the game's lot (FighterSpecializer_Brave::
// special_lw_decide_command, main+0x859F20: cumulative weights of 30 kinds, one RNG draw, the kind stored to work int 0x100000CA at main+0x85A580). `@vk=` replaces
// the stored kind by the next of the list (-1 keeps the game's own) and logs `wl.vk {"t","drawn","kind"}` for every draw; `@vkmenu` makes the menu's entry 0 Various (14)
// so a script can cast it by opening and deciding at once (`@cmd=N1,N2,..` shows command int N there instead, one per open, needs `@menu`). The game's own code runs on from either.
static VK: Mutex<Vec<i32>> = Mutex::new(Vec::new());
static VK_N: Mutex<usize> = Mutex::new(0);
static VK_MENU: Mutex<Vec<i32>> = Mutex::new(Vec::new());   // the command each menu's entry 0 shows, by open (the last one repeats; -1: the game's)
static OPENS: Mutex<usize> = Mutex::new(0);

#[skyline::hook(offset = 0x85A580, inline)]
unsafe fn h_vk(c: &mut InlineCtx) {
    let drawn = c.registers[1].w() as i32;
    let mut n = VK_N.lock().unwrap();
    let want = VK.lock().unwrap().get(*n).copied();
    *n += 1;
    let kind = match want { Some(k) if k >= 0 => k, _ => drawn };
    if kind != drawn {
        c.registers[1].set_w(kind as u32);
    }
    dbg(&format!("wl.vk {{\"t\":{},\"drawn\":{},\"kind\":{}}}", tick(), drawn, kind));
}

// ref: FighterSpecializer_Brave::lot_critical (main+0x855C70), the Deathball's death chance: the param (the count N, converted to float) goes to s0 = 1 / N, the RNG's next
// word x 2^-32 to s1 and the compare at main+0x855D78 decides (u < 1 / N sets work flag 0x200000E6). `@crit` logs `wl.crit {"t","u","thr"}` at that compare; `@critforce`
// raises the threshold to 2 so the flag is always set (the effect of a death on a recording).
static CRIT_FORCE: Mutex<bool> = Mutex::new(false);
#[skyline::hook(offset = 0x855D78, inline)]
unsafe fn h_crit(c: &mut InlineCtx) {
    let u = c.registers_f[1].s();
    let thr = c.registers_f[0].s();
    dbg(&format!("wl.crit {{\"t\":{},\"u\":{:?},\"thr\":{:?}}}", tick(), u, thr));
    if *CRIT_FORCE.lock().unwrap() {
        c.registers_f[0].set_s(2.0);
    }
}

#[skyline::hook(offset = 0x855C70)]
unsafe fn h_lotc(f: u64) {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    dbg(&format!("wl.lotcrit {{\"t\":{},\"lr\":\"{}\"}}", tick(), where_is(lr)));
    original!()(f)
}

#[skyline::hook(offset = 0x85C200)]
unsafe fn h_fromidx(f: u64, i: i32) -> i32 {
    let m = {
        let v = VK_MENU.lock().unwrap();
        let n = (*OPENS.lock().unwrap()).max(1) - 1;
        v.get(n).or(v.last()).copied().unwrap_or(-1)
    };
    if i == 0 && m >= 0 {
        return m;
    }
    original!()(f, i)
}

// ref: the critical cut-in request (main+0x696720, claim ult.hit.critical-cutin): `@cutin` logs every call and its answer
// `wl.cutin {"t","kind","grp","a7","hk","hp","ret"}` (kind = the fighter kind the caller passes, grp = the param group's hash40, a7 = the 8th argument, hk / hp = the hit record's
// kind byte (+0x2f) and part byte (+0x32), ret = whether a request was made).
#[skyline::hook(offset = 0x696720)]
unsafe fn h_cutin(a0: u64, a1: u64, a2: i32, a3: u64, a4: u32, a5: u32, a6: u32, a7: u32) -> u64 {
    let r = original!()(a0, a1, a2, a3, a4, a5, a6, a7);
    let hk = *((a1 + 0x2f) as *const u8);
    let hp = *((a1 + 0x32) as *const u8);
    dbg(&format!("wl.cutin {{\"t\":{},\"kind\":{},\"grp\":\"{:#x}\",\"a7\":{},\"hk\":{},\"hp\":{},\"ret\":{}}}", tick(), a2, a3, a7 & 1, hk, hp, r & 1));
    r
}

// ref: FighterSpecializer_Brave::add_sp (main+0x853890) / set_sp (main+0x8529F0): `@sp` logs every call: `wl.sp {"t":tick,"fn":"add"|"set","v":amount,"lr":..}`
#[skyline::hook(offset = 0x853890)]
unsafe fn h_addsp(f: u64, v: f32) -> u64 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    dbg(&format!("wl.sp {{\"t\":{},\"fn\":\"add\",\"v\":{:?},\"lr\":\"{}\"}}", tick(), v, where_is(lr)));
    original!()(f, v)
}
#[skyline::hook(offset = 0x8529F0)]
unsafe fn h_setsp(f: u64, v: f32, b: bool) -> u64 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    dbg(&format!("wl.sp {{\"t\":{},\"fn\":\"set\",\"v\":{:?},\"lr\":\"{}\"}}", tick(), v, where_is(lr)));
    original!()(f, v, b)
}

// ref: FighterSpecializer_Jack::add_rebel_gauge(boma, entry, f32) (main+0xB30C50): `@rebel` logs every call `wl.rebel {"t","e","v","v2","lr"}`;
// `@rebelfill` also makes the first call with a positive amount add 100 (the gauge full: Arsene is summoned by the game's own code).
static REBEL_FILL: Mutex<bool> = Mutex::new(false);
static REBEL_DONE: Mutex<bool> = Mutex::new(false);
#[skyline::hook(offset = 0xB30C50)]
unsafe fn h_rebel(boma: u64, e: u32, v: f32) -> u64 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    let mut v2 = v;
    if *REBEL_FILL.lock().unwrap() && v > 0.0 && !*REBEL_DONE.lock().unwrap() {
        *REBEL_DONE.lock().unwrap() = true;
        v2 = 100.0;
    }
    dbg(&format!("wl.rebel {{\"t\":{},\"e\":{},\"v\":{:?},\"v2\":{:?},\"lr\":\"{}\"}}", tick(), e, v, v2, where_is(lr)));
    original!()(boma, e, v2)
}

// `--wlog @dbg=T0-T1` (wave 39l): the fighters' work flags, transition terms and pad reads between ticks T0 and T1, to find the order and the tick a jab combo's flags and a walk's
// dash term come on. `wl.fl` = WorkModule::on_flag / off_flag / is_flag (main+0x208DC70 / 0x208DC80 / 0x208DC60) for the ids 0x0D (ENABLE_COMBO), 0x12 (CONNECT_COMBO), 0x13, 0x1A
// (the Attack status flags; the id's low 16 bits), with the value an is_flag answered; `wl.tt` = is_enable_transition_term (main+0x208DD40) for the term ids 0x31 and 0x32 (the
// dash / turn dash terms of the walk loops); `wl.sx` / `wl.fx` = ControlModule::get_stick_x / get_flick_x (main+0x2001240 / 0x2001280) and `wl.cc` =
// get_command_flag_cat (main+0x2001610), `wl.bt` = check_button_trigger / check_button_on (main+0x20013F0 / 0x2001410) for the fighters' ports.
static DBG_T0: std::sync::atomic::AtomicI64 = std::sync::atomic::AtomicI64::new(0);
static DBG_T1: std::sync::atomic::AtomicI64 = std::sync::atomic::AtomicI64::new(-1);
fn dbg_on(b: u64) -> i32 {
    let t = tick();
    if t < DBG_T0.load(std::sync::atomic::Ordering::Relaxed) || t > DBG_T1.load(std::sync::atomic::Ordering::Relaxed) {
        return -1;
    }
    port_of(b)
}
fn flag_wanted(id: i32) -> bool {
    // (0xE7 / 0xE8 / 0xF5 / 0xF6: Min Min's ATTACK_BEHIND_L / _R, ATTACK_REVERSE_LR and ATTACK_CHECK_REVERSE_LR, wave 50a)
    matches!((id as u32) & 0xFFFF, 0x0D | 0x12 | 0x13 | 0x1A | 0xE7 | 0xE8 | 0xF5 | 0xF6)
}
#[skyline::hook(offset = 0x208DC70)]
unsafe fn h_onflag(b: u64, id: i32) {
    original!()(b, id);
    if flag_wanted(id) {
        let p = dbg_on(b);
        if p >= 0 {
            dbg(&format!("wl.fl {{\"t\":{},\"port\":{},\"op\":\"on\",\"id\":\"{:#x}\"}}", tick(), p, id));
        }
    }
}
#[skyline::hook(offset = 0x208DC80)]
unsafe fn h_offflag(b: u64, id: i32) {
    original!()(b, id);
    if flag_wanted(id) {
        let p = dbg_on(b);
        if p >= 0 {
            dbg(&format!("wl.fl {{\"t\":{},\"port\":{},\"op\":\"off\",\"id\":\"{:#x}\"}}", tick(), p, id));
        }
    }
}
#[skyline::hook(offset = 0x208DC60)]
unsafe fn h_isflag(b: u64, id: i32) -> bool {
    let r = original!()(b, id);
    if flag_wanted(id) {
        let p = dbg_on(b);
        if p >= 0 {
            dbg(&format!("wl.fl {{\"t\":{},\"port\":{},\"op\":\"is\",\"id\":\"{:#x}\",\"v\":{}}}", tick(), p, id, r));
        }
    }
    r
}
#[skyline::hook(offset = 0x208DD40)]
unsafe fn h_term(b: u64, id: i32) -> bool {
    let r = original!()(b, id);
    if matches!((id as u32) & 0xFFFF, 0x31 | 0x32) {
        let p = dbg_on(b);
        if p >= 0 {
            dbg(&format!("wl.tt {{\"t\":{},\"port\":{},\"id\":\"{:#x}\",\"v\":{}}}", tick(), p, id, r));
        }
    }
    r
}
#[skyline::hook(offset = 0x2001240)]
unsafe fn h_sx(b: u64) -> f32 {
    let r = original!()(b);
    let p = dbg_on(b);
    if p >= 0 {
        dbg(&format!("wl.sx {{\"t\":{},\"port\":{},\"v\":{:?}}}", tick(), p, r));
    }
    r
}
#[skyline::hook(offset = 0x2001280)]
unsafe fn h_fx(b: u64) -> i32 {
    let r = original!()(b);
    let p = dbg_on(b);
    if p >= 0 {
        dbg(&format!("wl.fx {{\"t\":{},\"port\":{},\"v\":{}}}", tick(), p, r));
    }
    r
}
#[skyline::hook(offset = 0x2001610)]
unsafe fn h_cc(b: u64, cat: i32) -> u32 {
    let r = original!()(b, cat);
    let p = dbg_on(b);
    if p >= 0 && r != 0 {
        dbg(&format!("wl.cc {{\"t\":{},\"port\":{},\"cat\":{},\"v\":\"{:#x}\"}}", tick(), p, cat, r));
    }
    r
}
#[skyline::hook(offset = 0x20013F0)]
unsafe fn h_bt(b: u64, btn: i32) -> bool {
    let r = original!()(b, btn);
    let p = dbg_on(b);
    if p >= 0 && r {
        dbg(&format!("wl.bt {{\"t\":{},\"port\":{},\"op\":\"trigger\",\"btn\":{}}}", tick(), p, btn));
    }
    r
}
#[skyline::hook(offset = 0x2001410)]
unsafe fn h_bo(b: u64, btn: i32) -> bool {
    let r = original!()(b, btn);
    let p = dbg_on(b);
    if p >= 0 && r {
        dbg(&format!("wl.bt {{\"t\":{},\"port\":{},\"op\":\"on\",\"btn\":{}}}", tick(), p, btn));
    }
    r
}

// `--wlog @dbg=T0-T1 @wf` (wave 43c): also every WorkModule::get_float / set_float (main+0x208DB30 / 0x208DB40) of the fighters in the window, `wl.gf` / `wl.sf` with the id (as the lua
// passes it) and the value, to read the run's and the run brake's work floats (FIGHTER_STATUS_RUN_WORK_FLOAT_SPEED, FIGHTER_STATUS_RUN_BRAKE_WORK_FLOAT_START_SPEED).
#[skyline::hook(offset = 0x208DB30)]
unsafe fn h_getf(b: u64, id: i32) -> f32 {
    let r = original!()(b, id);
    let p = dbg_on(b);
    if p >= 0 {
        dbg(&format!("wl.gf {{\"t\":{},\"port\":{},\"id\":\"{:#x}\",\"v\":{:?}}}", tick(), p, id, r));
    }
    r
}
#[skyline::hook(offset = 0x208DB40)]
unsafe fn h_setf(b: u64, v: f32, id: i32) {
    original!()(b, v, id);
    let p = dbg_on(b);
    if p >= 0 {
        dbg(&format!("wl.sf {{\"t\":{},\"port\":{},\"id\":\"{:#x}\",\"v\":{:?}}}", tick(), p, id, v));
    }
}

// `--wlog @rand=T0-T1` (wave 52e, research/ultimate/status_interpreter.md 68e): every call of app::sv_math::rand (main+0x2275300) and randf (+0x22756a0) between the plugin ticks T0 and T1, with the
// stream's hash (the caller's key: fighter, weapon, ...), the argument, the answer and the caller: `wl.rand {"t","fn","h","max","r","lr"}`. The order of the draws inside a tick, and who makes them,
// is what the sim's replay of a stream needs (claim ult.rng.streams).
static RAND_T0: std::sync::atomic::AtomicI64 = std::sync::atomic::AtomicI64::new(0);
static RAND_T1: std::sync::atomic::AtomicI64 = std::sync::atomic::AtomicI64::new(-1);
fn rand_on() -> bool {
    let t = tick();
    t >= RAND_T0.load(std::sync::atomic::Ordering::Relaxed) && t <= RAND_T1.load(std::sync::atomic::Ordering::Relaxed)
}
#[skyline::hook(offset = 0x2275300)]
unsafe fn h_rand(hash: u64, max: i32) -> i32 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    let r = original!()(hash, max);
    if rand_on() {
        dbg(&format!("wl.rand {{\"t\":{},\"fn\":\"rand\",\"h\":\"{:#x}\",\"max\":{},\"r\":{},\"lr\":\"{}\"}}", tick(), hash, max, r, where_is(lr)));
    }
    r
}
#[skyline::hook(offset = 0x22756a0)]
unsafe fn h_randf(hash: u64, max: f32) -> f32 {
    let lr: u64;
    core::arch::asm!("mov {}, x30", out(reg) lr, options(nomem, nostack));
    let r = original!()(hash, max);
    if rand_on() {
        dbg(&format!("wl.rand {{\"t\":{},\"fn\":\"randf\",\"h\":\"{:#x}\",\"max\":{:?},\"r\":{:?},\"lr\":\"{}\"}}", tick(), hash, max, r, where_is(lr)));
    }
    r
}

// `--wlog @car` (wave 50a): every call of FighterSpecializer_Tantan::check_attack_reverse (main+0x12281C0; the weapon link events call it), with the tick, the port, the
// work state it reads (the flags BEHIND_L / BEHIND_R / CHECK_REVERSE_LR / REVERSE_LR before and after, the int64s ATTACK_MOTION_KIND_L / _R, the status kind
// through the lua_bind's module).
#[skyline::hook(offset = 0x12281C0)]
unsafe fn h_car(b: u64) {
    let mb = main_base();
    let isf: extern "C" fn(u64, i32) -> bool = core::mem::transmute(mb + 0x208DC60);
    let i64f: extern "C" fn(u64, i32) -> u64 = core::mem::transmute(mb + 0x208DBC0);
    let fl = |x: u64| -> String { format!("{}{}{}{}", isf(x, 0x200000E7) as u8, isf(x, 0x200000E8) as u8, isf(x, 0x200000F6) as u8, isf(x, 0x200000F5) as u8) };
    let before = fl(b);
    let kl = i64f(b, 0x100000C0);
    let kr = i64f(b, 0x100000C1);
    original!()(b);
    dbg(&format!("wl.car {{\"t\":{},\"port\":{},\"flags_L_R_chk_rev\":\"{}\",\"after\":\"{}\",\"kind_l\":\"{:#x}\",\"kind_r\":\"{:#x}\"}}", tick(), port_of(b), before, fl(b), kl, kr));
}

// `--wlog @watch=SPEC` (PB-U-METERS): each traced tick, the fighters' work values named in SPEC (comma separated: `f4d` a work float, `i100000c9` a work int,
// `b200000e3` a work flag, all hex ids; `ink` the InkPaintModule ink the fighter carries from entries 0 and 1), read through the lua_bind getters (main+0x208DB30
// get_float, +0x208DBA0 get_int, +0x208DC60 is_flag) and logged when they change: `wl.w {"t","port","v":[...]}` in SPEC's order. It shows meters the trace does
// not carry (Joker's Rebellion Gauge, Hero's magic points, Kazuya's rage frame, Robin's tome timers, Banjo's feathers, Inkling's ink on a victim).
static WATCH: Mutex<Vec<(u8, u32)>> = Mutex::new(Vec::new());
static WATCH_LAST: Mutex<Vec<(usize, String)>> = Mutex::new(Vec::new());
pub unsafe fn tick_watch(tick: u32, fighters: &[(usize, *mut smash::app::BattleObjectModuleAccessor)]) {
    let spec = WATCH.lock().unwrap().clone();
    if spec.is_empty() {
        return;
    }
    let mb = main_base();
    let gf: extern "C" fn(u64, i32) -> f32 = core::mem::transmute(mb + 0x208DB30);
    let gi: extern "C" fn(u64, i32) -> i32 = core::mem::transmute(mb + 0x208DBA0);
    let isf: extern "C" fn(u64, i32) -> bool = core::mem::transmute(mb + 0x208DC60);
    let mut last = WATCH_LAST.lock().unwrap();
    for (p, b) in fighters {
        let bb = *b as u64;
        let mut vals: Vec<String> = Vec::new();
        for (k, id) in &spec {
            vals.push(match k {
                b'f' => format!("{:?}", gf(bb, *id as i32)),
                b'i' => format!("{}", gi(bb, *id as i32)),
                b'b' => format!("{}", isf(bb, *id as i32) as u8),
                _ => format!("[{:?},{:?}]", smash::app::lua_bind::InkPaintModule::ink(*b, 0), smash::app::lua_bind::InkPaintModule::ink(*b, 1)),
            });
        }
        let line = vals.join(",");
        if let Some(e) = last.iter_mut().find(|e| e.0 == *p) {
            if e.1 == line {
                continue;
            }
            e.1 = line.clone();
        } else {
            last.push((*p, line.clone()));
        }
        dbg(&format!("wl.w {{\"t\":{},\"port\":{},\"v\":[{}]}}", tick, p, line));
    }
}

pub fn install() {
    let Ok(t) = std::fs::read_to_string(format!("{}/wlog", RUN)) else { return };
    let mut v = NAMES.lock().unwrap();
    for w in t.split_whitespace() {
        v.push((crate::direct::hash40(w), w.to_string()));
    }
    dbg(&format!("wlog: power_mul_status writes and {} param names", v.len()));
    let v2_natives = v.iter().any(|(_, s)| s == "@natives");
    drop(v);
    skyline::install_hooks!(h_pms, h_gpf);
    if NAMES.lock().unwrap().iter().any(|(_, s)| s == "@kin") {
        skyline::install_hooks!(h_ku, h_ks, h_kc);
    }
    if NAMES.lock().unwrap().iter().any(|(_, s)| s == "@menu") {
        skyline::install_hooks!(h_menu);
    }
    {
        let names: Vec<String> = NAMES.lock().unwrap().iter().map(|(_, s)| s.clone()).collect();
        for s in &names {
            if let Some(list) = s.strip_prefix("@vk=") {
                *VK.lock().unwrap() = list.split(',').filter_map(|x| x.parse().ok()).collect();
                skyline::install_hooks!(h_vk);
            }
            if s == "@crit" || s == "@critforce" {
                *CRIT_FORCE.lock().unwrap() = s == "@critforce";
                skyline::install_hooks!(h_crit, h_lotc);
            }
            if let Some(r) = s.strip_prefix("@dbg=") {
                let mut it = r.split('-');
                let a: i64 = it.next().and_then(|x| x.parse().ok()).unwrap_or(0);
                let b: i64 = it.next().and_then(|x| x.parse().ok()).unwrap_or(a);
                DBG_T0.store(a, std::sync::atomic::Ordering::Relaxed);
                DBG_T1.store(b, std::sync::atomic::Ordering::Relaxed);
                skyline::install_hooks!(h_onflag, h_offflag, h_isflag, h_term, h_sx, h_fx, h_cc, h_bt, h_bo);
            }
            if let Some(r) = s.strip_prefix("@watch=") {
                *WATCH.lock().unwrap() = r.split(',').filter_map(|x| {
                    if x == "ink" { return Some((b'n', 0)); }
                    let k = x.as_bytes().first().copied()?;
                    u32::from_str_radix(&x[1..], 16).ok().map(|id| (k, id))
                }).collect();
            }
            if s == "@car" {
                skyline::install_hooks!(h_car);
            }
            if let Some(r) = s.strip_prefix("@rand=") {
                let mut it = r.split('-');
                let a: i64 = it.next().and_then(|x| x.parse().ok()).unwrap_or(0);
                let b: i64 = it.next().and_then(|x| x.parse().ok()).unwrap_or(a);
                RAND_T0.store(a, std::sync::atomic::Ordering::Relaxed);
                RAND_T1.store(b, std::sync::atomic::Ordering::Relaxed);
                skyline::install_hooks!(h_rand, h_randf);
            }
            if s == "@wf" {
                skyline::install_hooks!(h_getf, h_setf);
            }
            if s == "@vkmenu" || s.starts_with("@cmd=") {
                *VK_MENU.lock().unwrap() = if s == "@vkmenu" { vec![14] } else { s[5..].split(',').filter_map(|x| x.parse().ok()).collect() };
                skyline::install_hooks!(h_fromidx);
            }
        }
    }
    if NAMES.lock().unwrap().iter().any(|(_, s)| s == "@cutin") {
        skyline::install_hooks!(h_cutin);
    }
    if NAMES.lock().unwrap().iter().any(|(_, s)| s == "@sp") {
        skyline::install_hooks!(h_addsp, h_setsp);
    }
    {
        let names: Vec<String> = NAMES.lock().unwrap().iter().map(|(_, s)| s.clone()).collect();
        if names.iter().any(|s| s == "@rebel" || s == "@rebelfill") {
            *REBEL_FILL.lock().unwrap() = names.iter().any(|s| s == "@rebelfill");
            skyline::install_hooks!(h_rebel);
        }
    }
    if v2_natives {
        skyline::install_hooks!(h_asd, h_asx, h_asy, h_rh);
    }
}
