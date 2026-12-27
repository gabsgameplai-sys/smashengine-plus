//! Hit data (probes/TRACE.md §2.1): hitboxes, grab boxes, hurtboxes, body and shield state, and the
//! tick's events, read from the fighter's modules. NOTES.md "Hits" says where each value lives and how
//! it was found; the module layouts below are the 13.0.2 main's (the lua_bind accessors' bodies).
use std::fmt::Write as _;
use std::sync::Mutex;

use smash::app::lua_bind::*;
use smash::app::BattleObjectModuleAccessor;
use smash::lib::lua_const::*;

use crate::util::jf;

type Boma = *mut BattleObjectModuleAccessor;

// --- raw reads ------------------------------------------------------------------------------------
fn ok(a: u64) -> bool {
    a >= 0x1000 && a < 0x0000_8000_0000_0000
}
unsafe fn r64(a: u64) -> u64 {
    if ok(a) { *(a as *const u64) } else { 0 }
}
unsafe fn r32(a: u64) -> u32 {
    if ok(a) { *(a as *const u32) } else { 0 }
}
unsafe fn rf(a: u64) -> f32 {
    f32::from_bits(r32(a))
}
unsafe fn rv3(a: u64) -> [f32; 3] {
    [rf(a), rf(a + 4), rf(a + 8)]
}
fn v3s(v: [f32; 3]) -> String {
    format!("[{}, {}, {}]", jf(v[0]), jf(v[1]), jf(v[2]))
}
fn add3(a: [f32; 3], b: [f32; 3]) -> [f32; 3] {
    [a[0] + b[0], a[1] + b[1], a[2] + b[2]]
}
fn sub3(a: [f32; 3], b: [f32; 3]) -> [f32; 3] {
    [a[0] - b[0], a[1] - b[1], a[2] - b[2]]
}

// Module pointers in the module accessor (the lua_bind *_impl thunks: `ldr x0, [x0, #off]`).
const M_STOP: u64 = 0x90;
const M_ATTACK: u64 = 0xA0;
const M_DAMAGE: u64 = 0xA8;
const M_HIT: u64 = 0xB0;
const M_SHIELD: u64 = 0x100;
const M_GRAB: u64 = 0x158;
unsafe fn module(b: Boma, off: u64) -> u64 {
    r64(b as u64 + off)
}

/// A collision part's shape object: `*(parts + part·0x2D0 + 0x30 + 8·id)`. Its +0x10 is the world
/// centre (a capsule: the first end), +0xA0 the radius, +0xB0 the vector to the capsule's other end
/// (a sphere hitbox: its last centre minus this one), +0x60 the last contact point.
unsafe fn shape(parts: u64, part: u32, id: u32) -> u64 {
    if !ok(parts) || part > 16 || id > 32 {
        return 0;
    }
    r64(parts + part as u64 * 0x2D0 + 0x30 + id as u64 * 8)
}

// --- AttackModule --------------------------------------------------------------------------------
// +0x68 the attack slots (0x130 each; AttackData at +0: offset, offset2, power, size, vector, r_eff,
// r_fix, r_add, slip, stop_frame, stop_delay, node, check_type/target_situation.., attr; +0x108
// active, +0x110 the part (ATTACK's `part`, the hit group)), +0x28 the collision parts,
// +0x1D4 this frame's contacts (COLLISION_KIND_MASK_*: 1 attack, 2 hit, 4 shield, 0x40 grab),
// +0x20C the power multiplier the last contact applied (staleness).
unsafe fn atk_slot(atk: u64, k: u32) -> u64 {
    r64(atk + 0x68) + k as u64 * 0x130
}
unsafe fn atk_obj(atk: u64, k: u32) -> u64 {
    shape(r64(atk + 0x28), r32(atk_slot(atk, k) + 0x110), k)
}
unsafe fn atk_is_capsule(slot: u64) -> bool {
    let o2 = rv3(slot + 0x10);
    o2[0] != 0.0 || o2[1] != 0.0 || o2[2] != 0.0
}

// --- HitModule -----------------------------------------------------------------------------------
// +0x60 hit groups (0x3C each: +0 part, +4 s16 first entry, +6 s16 count, +0x1C whole status,
// +0x20 timed status, +0x28 xlu frames, +0x2C invincible frames), +0x70 entries (0x50 each: +0
// status, +8 offset, +0x14 offset2, +0x20 size, +0x28 node, +0x40 shape), +0x28 the parts.
const HIT_STATE: [&str; 4] = ["normal", "invincible", "intangible", "off"];

unsafe fn hurt_count(hit: u64) -> u32 {
    let g = r64(hit + 0x60);
    if !ok(g) {
        return 0;
    }
    (*((g + 6) as *const i16)).clamp(0, 32) as u32
}
unsafe fn hurt_entry(hit: u64, i: u32) -> u64 {
    r64(hit + 0x70) + i as u64 * 0x50
}

// --- per-fighter memory between ticks --------------------------------------------------------------
#[derive(Clone, Copy, Default)]
struct Prev {
    seen: bool,
    in_play: bool,
    status: i32,
    percent: f32,
    /// the percent the script set (DamageModule::add_damage lands a frame later): a rise to exactly this is not a hit
    set_to: f32,
    hitlag: u32,
    hitlag2: u32,
    pos: [f32; 2],
    log: [u32; 24],
    /// each attack slot's last contact point (shape +0x60)
    contact: [[f32; 3]; 8],
}
static PREV: Mutex<[Prev; 8]> = Mutex::new([Prev {
    seen: false, in_play: false, status: -1, percent: 0.0, set_to: -1.0, hitlag: 0, hitlag2: 0, pos: [0.0; 2], log: [0; 24], contact: [[0.0; 3]; 8],
}; 8]);

/// Each weapon's owner port last tick (the reflect event names the owner before the reflect).
static WPREV: Mutex<Vec<(u32, usize)>> = Mutex::new(Vec::new());

/// The script set this fighter's percent (the `percent` directive): not a hit, so the no-reaction event must not see it.
pub fn note_percent(port: usize, v: f32) {
    PREV.lock().unwrap()[port & 7].set_to = v;
}

pub fn reset() {
    WPREV.lock().unwrap().clear();
    *PREV.lock().unwrap() = [Prev::default(); 8];
}

/// Victim hitstop (StopModule +0x10, `get_hit_stop_real_frame`) and the attacker's (+0x48): the
/// probe's `hitlag` is whichever runs.
pub unsafe fn hitlag(b: Boma) -> u32 {
    let s = module(b, M_STOP);
    r32(s + 0x10).max(r32(s + 0x48))
}

/// A weapon's hitstop: its StopModule's +0x10 counter while `StopModule::is_stop` (a weapon's +0x48
/// isn't the fighter's second counter: it read as a pointer-like word in proj_laser_reflect).
pub unsafe fn weapon_hitlag(b: Boma) -> u32 {
    if !StopModule::is_stop(b) {
        return 0;
    }
    r32(module(b, M_STOP) + 0x10)
}

/// The damage log (DamageModule +0x80, `DamageModule::damage_log`; field meanings from
/// `sv_information::damage_log_value`): +0 reaction (knockback), +4 level, +8 height, +0x10/+0x14
/// speed_vec, +0x20 the hitbox centre, +0x40 angle (rad), +0x44 lr, +0x48 reaction_frame, +0x4C
/// hitstop_frame, +0x50 attr, +0x58 damage.
unsafe fn dlog(b: Boma) -> u64 {
    module(b, M_DAMAGE) + 0x80
}

const DEMO: i32 = 0x107;
const ENTRY: i32 = 0x1D9;

/// The hit fields of one fighter (appended to its record). Boxes are logged from the first tick the
/// fighter is in play (after its entrance), when it can be hit.
pub unsafe fn fighter_fields(port: usize, b: Boma, fs: &[(usize, Boma)]) -> String {
    let mut s = String::with_capacity(4096);
    let status = StatusModule::status_kind(b);
    let in_play = {
        let mut p = PREV.lock().unwrap();
        let e = &mut p[port & 7];
        if status != DEMO && status != ENTRY {
            e.in_play = true;
        }
        e.in_play
    };
    let atk = module(b, M_ATTACK);
    let hit = module(b, M_HIT);
    let grp = r64(hit + 0x60);
    let whole = HitModule::get_total_status(b, 0) as usize;
    let _ = write!(
        s,
        ", \"body\": {{\"state\": \"{}\", \"intangible\": {}, \"invincible\": {}, \"x\": {{\"ultimate\": {{\"whole\": {}, \"timed\": {}}}}}}}",
        HIT_STATE[whole.min(3)],
        r32(grp + 0x28) as i32,
        r32(grp + 0x2C) as i32,
        r32(grp + 0x1C) as i32,
        r32(grp + 0x20) as i32
    );
    // shield: health (WorkModule GUARD_SHIELD), the shape of group 0 while the guard is up
    let sh = module(b, M_SHIELD);
    let health = WorkModule::get_float(b, *FIGHTER_INSTANCE_WORK_ID_FLOAT_GUARD_SHIELD);
    let sg = r64(sh + 0x18);
    let sent = r64(sh + 0x28);
    let active = ok(sg) && ok(sent) && r32(sent + (*((sg + 4) as *const i16)).max(0) as u64 * 0x50 + 0x40) != 0;
    let _ = write!(s, ", \"shield\": {{\"active\": {}, \"health\": {}", active, jf(health));
    if active {
        let o = shape(r64(sh + 0x50), r32(sg), 0);
        if ok(o) {
            let _ = write!(s, ", \"size\": {}, \"x\": {{\"ultimate\": {{\"pos\": {}}}}}", jf((rf(o + 0x50) - rf(o + 0x40)) * 0.5), v3s(rv3(o + 0x10)));   // a unit sphere under a scaling transform: the world radius is its box's half width
        }
    }
    s.push('}');
    if !in_play {
        return s;
    }
    // hitboxes
    s.push_str(", \"hitboxes\": [");
    s.push_str(&hitbox_list(b, fs));
    s.push(']');
    // grab boxes (GrabModule: +0x18 entries of 0x50, +0x40 active, +0x20 size; +0x70 the part)
    let gm = module(b, M_GRAB);
    let gent = r64(gm + 0x18);
    let gpart = r64(gm + 0x70);
    s.push_str(", \"grabboxes\": [");
    let mut n = 0;
    for k in 0..8u64 {
        if !ok(gent) || r32(gent + k * 0x50 + 0x40) == 0 {
            continue;
        }
        let o = if ok(gpart) { r64(gpart + 0x30 + k * 8) } else { 0 };
        if !ok(o) {
            continue;
        }
        if n > 0 {
            s.push_str(", ");
        }
        n += 1;
        let _ = write!(
            s,
            "{{\"id\": {}, \"pos\": {}, \"size\": {}, \"x\": {{\"ultimate\": {{\"vec\": {}}}}}}}",
            k,
            v3s(rv3(o + 0x10)),
            jf(rf(gent + k * 0x50 + 0x20)),
            v3s(rv3(o + 0xB0))
        );
    }
    s.push(']');
    // hurtboxes
    s.push_str(", \"hurtboxes\": [");
    s.push_str(&hurtbox_list(b));
    s.push(']');
    s
}

/// The hurtboxes of any battle object (a fighter, or a weapon with a HitModule such as a clinging Pikmin) as TRACE.md
/// §2.1 list entries, without the brackets.
pub unsafe fn hurtbox_list(b: Boma) -> String {
    let mut s = String::new();
    let hit = module(b, M_HIT);
    if !ok(hit) {
        return s;
    }
    let grp = r64(hit + 0x60);
    let hparts = r64(hit + 0x28);
    let hpart = if ok(grp) { r32(grp) } else { 0 };
    for i in 0..hurt_count(hit) {
        let e = hurt_entry(hit, i);
        let o = shape(hparts, hpart, i);
        if !ok(o) {
            continue;
        }
        if !s.is_empty() {
            s.push_str(", ");
        }
        let a = rv3(o + 0x10);
        let st = HitModule::get_status(b, i as i32, 0).clamp(0, 3) as usize;
        let _ = write!(
            s,
            "{{\"id\": {}, \"bone\": {}, \"shape\": \"capsule\", \"a\": {}, \"b\": {}, \"size\": {}, \"state\": \"{}\"}}",
            i,
            r64(e + 0x28) & 0xFF_FFFF_FFFF,
            v3s(a),
            v3s(add3(a, rv3(o + 0xB0))),
            jf(rf(o + 0xA0)),
            HIT_STATE[st]
        );
    }
    s
}

/// The active hitboxes of any battle object (a fighter or a weapon) as TRACE.md §2.1 list entries
/// (without the brackets); `hit` names the fighters' ports each hitbox's group has touched.
pub unsafe fn hitbox_list(b: Boma, fs: &[(usize, Boma)]) -> String {
    let mut s = String::with_capacity(1024);
    let atk = module(b, M_ATTACK);
    let mut n = 0;
    for k in 0..8u32 {
        if !AttackModule::is_attack(b, k as i32, false) {
            continue;
        }
        let d = atk_slot(atk, k);
        let o = atk_obj(atk, k);
        if !ok(o) {
            continue;
        }
        let cap = atk_is_capsule(d);
        let pos = rv3(o + 0x10);
        let vec = rv3(o + 0xB0);
        if n > 0 {
            s.push_str(", ");
        }
        n += 1;
        let sit = r32(d + 0x50) >> 16 & 0xFFFF;
        let mut flags = Vec::new();
        if sit & 1 != 0 {
            flags.push("\"ground\"");
        }
        if sit & 2 != 0 {
            flags.push("\"air\"");
        }
        // the group's contact history (part +0x278: a list of nodes, +0x24 the other object's id)
        let mut hit_ports: Vec<usize> = Vec::new();
        let head = r64(atk + 0x28) + r32(d + 0x110) as u64 * 0x2D0 + 0x278;
        let mut node = r64(head);
        for _ in 0..16 {
            if !ok(node) || node == head {
                break;
            }
            let id = r32(node + 0x24);
            if let Some(&(vp, _)) = fs.iter().find(|f| (*f.1).battle_object_id == id) {
                if !hit_ports.contains(&vp) {
                    hit_ports.push(vp);
                }
            }
            node = r64(node);
        }
        let hit_list: Vec<String> = hit_ports.iter().map(|p| p.to_string()).collect();
        let _ = write!(
            s,
            "{{\"id\": {}, \"group\": {}, \"bone\": {}, \"pos\": {}, \"pos_prev\": {}, \"size\": {}, \"damage\": {}, \"angle\": {}, \
             \"kbg\": {}, \"bkb\": {}, \"wkb\": {}, \"element\": {}, \"flags\": [{}], \"hit\": [{}], \"x\": {{\"ultimate\": {{\"shape\": \"{}\", \
             \"pos2\": {}, \"offset\": {}, \"offset2\": {}, \"hitlag_mul\": {}, \"sdi_mul\": {}, \"trip\": {}, \"check\": {}, \
             \"situation\": {}, \"w60\": {}, \"w64\": {}, \"w68\": {}, \"w70\": {}, \"w74\": {}}}}}}}",
            k,
            r32(d + 0x110),
            r64(d + 0x48) & 0xFF_FFFF_FFFF,
            v3s(pos),
            v3s(if cap { pos } else { add3(pos, vec) }),   // a sphere's +0xB0 is last centre - this one
            jf(rf(d + 0x24)),
            jf(rf(d + 0x20)),
            r32(d + 0x28) as i32,
            r32(d + 0x2C) as i32,
            r32(d + 0x34) as i32,
            r32(d + 0x30) as i32,
            r64(d + 0x58) & 0xFF_FFFF_FFFF,
            flags.join(", "),
            hit_list.join(", "),
            if cap { "capsule" } else { "sphere" },
            v3s(if cap { add3(pos, vec) } else { pos }),
            v3s(rv3(d)),
            v3s(rv3(d + 0x10)),
            jf(rf(d + 0x3C)),
            jf(rf(d + 0x40)),
            jf(rf(d + 0x38)),
            r32(d + 0x50) & 0xFFFF,
            sit,
            r32(d + 0x60),
            r32(d + 0x64),
            r32(d + 0x68),
            r32(d + 0x70),
            r32(d + 0x74)
        );
    }
    s
}

/// The attack power multiplier the last contact applied (AttackModule +0x20C).
pub unsafe fn power_mul(b: Boma) -> f32 {
    rf(module(b, M_ATTACK) + 0x20C)
}

/// Research: the AttackModule's words from +0x1E0 to +0x280 (the power multipliers' neighbourhood), as hex, for the weapons' x.ultimate.atk_raw.
pub unsafe fn atk_raw(b: Boma) -> String {
    let m = module(b, M_ATTACK);
    if !ok(m) {
        return String::from("[]");
    }
    let mut s = String::from("[");
    let mut o = 0x1E0u64;
    while o < 0x280 {
        if o > 0x1E0 {
            s.push_str(", ");
        }
        let _ = write!(s, "\"{:#x}\"", r32(m + o));
        o += 4;
    }
    s.push(']');
    s
}

/// This frame's contact bits of any battle object's attacks (AttackModule +0x1D4: COLLISION_KIND_MASK_*,
/// 1 attack, 2 hit, 4 shield, 8 reflector, 0x10 absorber).
pub unsafe fn contact_bits(b: Boma) -> u32 {
    r32(module(b, M_ATTACK) + 0x1D4)
}

/// The world radius of a ReflectorModule group's shape (module accessor +0x108, laid out as the
/// ShieldModule): the part whose first shape's centre is the group's centre, its box's half width
/// (a unit sphere under a scale, as the shield). 0 when not found.
pub unsafe fn reflector_radius(b: Boma, center: [f32; 3]) -> f32 {
    let rm = module(b, 0x108);
    let parts = r64(rm + 0x50);
    for part in 0..8u32 {
        let o = shape(parts, part, 0);
        if !ok(o) {
            continue;
        }
        let c = rv3(o + 0x10);
        if (c[0] - center[0]).abs() + (c[1] - center[1]).abs() + (c[2] - center[2]).abs() < 1e-3 {
            return (rf(o + 0x50) - rf(o + 0x40)) * 0.5;
        }
    }
    0.0
}

// --- events ----------------------------------------------------------------------------------------
const GUARD_ON: i32 = 0x1B; // GUARD_ON, GUARD, GUARD_OFF, GUARD_DAMAGE: 0x1B..0x1E
const GUARD_DAMAGE: i32 = 0x1E;
const CATCH_PULL: i32 = 0x38;
const THROW: i32 = 0x40;
const CAPTURE_PULLED: i32 = 0x41;
const THROWN: i32 = 0x46;

fn is_damage_status(s: i32) -> bool {
    // DAMAGE, DAMAGE_AIR, DAMAGE_FLY, DAMAGE_FLY_ROLL, DAMAGE_FLY_METEOR (0x47..0x4B)
    (0x47..=0x4B).contains(&s)
}

/// The attack slots that made a contact this frame: their shape's contact point (+0x60) changed.
unsafe fn touched(atk: u64, prev: &[[f32; 3]; 8], now: &mut [[f32; 3]; 8]) -> Vec<u32> {
    let mut v = Vec::new();
    for k in 0..8u32 {
        let o = atk_obj(atk, k);
        let active = ok(o) && r32(atk_slot(atk, k) + 0x108) != 0;
        now[k as usize] = if active { rv3(o + 0x60) } else { [0.0; 3] };
        if active && now[k as usize] != prev[k as usize] && now[k as usize] != [0.0; 3] {
            v.push(k);
        }
    }
    v
}

/// The slot whose shape holds point p (a capsule: on its segment), within 1e-3.
unsafe fn slot_by_pos(atk: u64, p: [f32; 3]) -> Option<u32> {
    // the lowest id wins a tie (hitboxes at one place: the game applies the lowest id's)
    // (collinear capsules of one move overlap: of the slots that hold p, the one the hit loop touched this tick (a contact point in +0x60) wins over a slot it never tested, whose +0x60 is zero
    // or stale; sp_shulk_smash 362: boxes 0 and 1 lie on one line, the loop paired box 0 with hurtbox 0 and the old pick named box 1 / hurtbox 1 by matching two zero contact points)
    let mut best = None;
    let mut bd = 1.0001e-3f32;
    let mut best_untouched = true;
    for k in 0..8u32 {
        // any slot with a shape: a hit that changed the attacker's status has already cleared its
        // attacks by the record, but the shapes keep their last place
        let o = atk_obj(atk, k);
        if !ok(o) {
            continue;
        }
        let c = rv3(o + 0x10);
        let mut q = c;
        if atk_is_capsule(atk_slot(atk, k)) {
            let v = rv3(o + 0xB0);
            let w = sub3(p, c);
            let vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            let t = if vv > 0.0 { ((w[0] * v[0] + w[1] * v[1] + w[2] * v[2]) / vv).clamp(0.0, 1.0) } else { 0.0 };
            q = add3(c, [v[0] * t, v[1] * t, v[2] * t]);
        }
        let d = (q[0] - p[0]).abs() + (q[1] - p[1]).abs() + (q[2] - p[2]).abs();
        let c60 = rv3(o + 0x60);
        let untouched = c60[0] == 0.0 && c60[1] == 0.0 && c60[2] == 0.0;
        if d < 1.0001e-3f32 && ((best_untouched && !untouched) || (best_untouched == untouched && d < bd)) {
            bd = d;
            best = Some(k);
            best_untouched = untouched;
        }
    }
    best
}

/// A fighter's shield sphere while it is up: centre and world radius (as the `shield` field reads it).
unsafe fn shield_sphere(b: Boma) -> Option<([f32; 3], f32)> {
    let sh = module(b, M_SHIELD);
    let sg = r64(sh + 0x18);
    let sent = r64(sh + 0x28);
    if !(ok(sg) && ok(sent)) || r32(sent + (*((sg + 4) as *const i16)).max(0) as u64 * 0x50 + 0x40) == 0 {
        return None;
    }
    let o = shape(r64(sh + 0x50), r32(sg), 0);
    if !ok(o) {
        return None;
    }
    Some((rv3(o + 0x10), (rf(o + 0x50) - rf(o + 0x40)) * 0.5))
}

/// Whether an attack slot's shape (its segment: a capsule's two ends, a sphere's sweep) reaches a
/// sphere.
unsafe fn slot_meets_sphere(atk: u64, k: u32, c: [f32; 3], r: f32) -> bool {
    let o = atk_obj(atk, k);
    if !ok(o) {
        return false;
    }
    let a = rv3(o + 0x10);
    let v = rv3(o + 0xB0);
    let w = sub3(c, a);
    let vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    let t = if vv > 0.0 { ((w[0] * v[0] + w[1] * v[1] + w[2] * v[2]) / vv).clamp(0.0, 1.0) } else { 0.0 };
    let q = add3(a, [v[0] * t, v[1] * t, v[2] * t]);
    let d = sub3(c, q);
    let rr = rf(o + 0xA0) + r;
    d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= rr * rr * 1.0001
}

/// The tick's events (TRACE.md §2.1), from what changed since the last record: each attack's contact
/// bits (AttackModule +0x1D4: 1 attack, 2 hit, 4 shield) and contact points, the victim's damage log,
/// stop counters and status. Detection events come first, then the outcomes, as the game orders them.
pub unsafe fn events(fs: &[(usize, Boma)], ws: &[crate::items::Weapon]) -> String {
    let mut det: Vec<String> = Vec::new();
    let mut out: Vec<String> = Vec::new();
    let mut prev = PREV.lock().unwrap();
    // this frame's contacts per fighter
    let mut touch: Vec<(usize, u32, Vec<u32>)> = Vec::new();
    let mut contact_now = [[[0.0f32; 3]; 8]; 8];
    for &(p, b) in fs {
        let atk = module(b, M_ATTACK);
        let t = touched(atk, &prev[p & 7].contact, &mut contact_now[p & 7]);
        touch.push((p, r32(atk + 0x1D4), t));
    }
    let bits = |port: usize| touch.iter().find(|t| t.0 == port).map_or(0, |t| t.1);
    let slots = |port: usize| touch.iter().find(|t| t.0 == port).map_or(Vec::new(), |t| t.2.clone());

    // clanks: two attacks with the attack-attack bit
    let clank: Vec<&(usize, Boma)> = fs.iter().filter(|(p, _)| bits(*p) & 1 != 0).collect();
    if clank.len() == 2 && prev[clank[0].0 & 7].seen {
        let (ap, ab) = *clank[0];
        let (vp, vb) = *clank[1];
        let mut e = format!("{{\"type\": \"clank\", \"attacker\": {}, \"victim\": {}", ap, vp);
        if let (Some(i), Some(j)) = (slots(ap).first(), slots(vp).first()) {
            let _ = write!(e, ", \"hitbox\": {}, \"victim_hitbox\": {}", i, j);
        }
        let _ = write!(e, ", \"x\": {{\"ultimate\": {{\"hitlag\": {}, \"hitlag_victim\": {}}}}}}}", hitlag(ab), hitlag(vb));
        det.push(e);
    }

    // weapons (items.rs): shield, reflector and clank contacts (AttackModule +0x1D4 bits 4, 8, 1)
    // weapons gone since last tick (a hit ends a bullet: its contact can't be read any more)
    let vanished: Vec<(u32, usize)>;
    {
        let mut wp = WPREV.lock().unwrap();
        for w in ws {
            let wb = contact_bits(w.boma);
            let prev_owner = wp.iter().find(|x| x.0 == w.id).map_or(w.owner, |x| x.1);
            if wb & 8 != 0 {
                // the reflector: the fighter whose reflector is up and nearest the weapon
                let wpos = PostureModule::pos(w.boma);
                let mut best: Option<(usize, f32)> = None;
                for &(fp, fb) in fs {
                    if !ReflectorModule::is_shield(fb, 0, 3) {
                        continue;
                    }
                    let fpos = PostureModule::pos(fb);
                    let d = ((*fpos).x - (*wpos).x).abs() + ((*fpos).y - (*wpos).y).abs();
                    if best.map_or(true, |b| d < b.1) {
                        best = Some((fp, d));
                    }
                }
                let mut e = format!("{{\"type\": \"reflect\", \"attacker\": {}, \"attacker_item\": {}", prev_owner, w.id);
                if let Some((fp, _)) = best {
                    let _ = write!(e, ", \"victim\": {}", fp);
                }
                let _ = write!(e, ", \"x\": {{\"ultimate\": {{\"bits\": {}, \"owner_after\": {}}}}}}}", wb, w.owner);
                det.push(e);
            }
            if wb & 4 != 0 {
                for &(vp, vb) in fs {
                    let st = StatusModule::status_kind(vb);
                    if (GUARD_ON..=GUARD_DAMAGE).contains(&st) {
                        det.push(format!(
                            "{{\"type\": \"shield\", \"attacker\": {}, \"attacker_item\": {}, \"victim\": {}, \"x\": {{\"ultimate\": {{\"bits\": {}}}}}}}",
                            w.owner, w.id, vp, wb
                        ));
                    }
                }
            }
            if wb & 1 != 0 {
                det.push(format!(
                    "{{\"type\": \"clank\", \"attacker\": {}, \"attacker_item\": {}, \"x\": {{\"ultimate\": {{\"bits\": {}, \"hitlag\": {}}}}}}}",
                    w.owner, w.id, wb, weapon_hitlag(w.boma)
                ));
            }
        }
        vanished = wp.iter().filter(|x| !ws.iter().any(|w| w.id == x.0)).copied().collect();
        wp.clear();
        for w in ws {
            wp.push((w.id, w.owner));
        }
    }

    for &(vp, vb) in fs {
        let p = prev[vp & 7];
        let status = StatusModule::status_kind(vb);
        let percent = DamageModule::damage(vb, 0);
        let lag = r32(module(vb, M_STOP) + 0x10);
        let lg = dlog(vb);
        let mut log = [0u32; 24];
        for (i, w) in log.iter_mut().enumerate() {
            *w = r32(lg + 4 * i as u64);
        }
        let pos = PostureModule::pos(vb);
        let pos = [(*pos).x, (*pos).y];
        if p.seen {
            // shield contacts: an attacker's shield bit while this fighter guards
            let guarding = (GUARD_ON..=GUARD_DAMAGE).contains(&status) || (GUARD_ON..=GUARD_DAMAGE).contains(&p.status);
            for &(ap, ab) in fs {
                if ap == vp || bits(ap) & 4 == 0 || !guarding {
                    continue;
                }
                let atk = module(ab, M_ATTACK);
                let mut e = format!("{{\"type\": \"shield\", \"attacker\": {}, \"victim\": {}", ap, vp);
                // the contact points of a slot's first frame move without a contact: the lowest touched
                // slot that reaches the shield
                let touched_slots = slots(ap);
                let pick = match shield_sphere(vb) {
                    Some((c, r)) => touched_slots.iter().copied().find(|&k| slot_meets_sphere(atk, k, c, r)).or(touched_slots.first().copied()),
                    None => touched_slots.first().copied(),
                };
                if let Some(k) = pick {
                    let _ = write!(e, ", \"hitbox\": {}, \"damage\": {}", k, jf(rf(atk_slot(atk, k) + 0x20)));
                }
                let _ = write!(
                    e,
                    ", \"x\": {{\"ultimate\": {{\"hitlag\": {}, \"hitlag_attacker\": {}, \"power_mul\": {}, \"shield\": {}}}}}}}",
                    lag,
                    hitlag(ab),
                    jf(rf(atk + 0x20C)),
                    jf(WorkModule::get_float(vb, *FIGHTER_INSTANCE_WORK_ID_FLOAT_GUARD_SHIELD))
                );
                det.push(e);
            }
            // a hit with no reaction (Ultimate: a hitbox of no knockback, Fox's laser): the percent rises and
            // the damage log stays; the attacker is a weapon with the hit bit, or one that vanished this tick
            if log == p.log && percent > p.percent && (percent - p.set_to).abs() > 1e-3 {
                let w = ws.iter().find(|w| contact_bits(w.boma) & 2 != 0).map(|w| (w.id, w.owner)).or(vanished.first().copied());
                let mut e = String::from("{\"type\": \"hit\"");
                if let Some((id, owner)) = w {
                    let _ = write!(e, ", \"attacker\": {}, \"attacker_item\": {}", owner, id);
                }
                let _ = write!(e, ", \"victim\": {}, \"damage\": {}, \"x\": {{\"ultimate\": {{\"no_reaction\": true}}}}}}", vp, jf(percent - p.percent));
                det.push(e);
            }
            // damage: the log changed and the fighter took damage or hitstop
            if log != p.log && (percent != p.percent || lag > 0) {
                // a weapon's hit (items.rs): the attacker is its owner's port, the item its id
                let mut item: Option<u32> = None;
                let attacker = fs.iter().find(|&&(ap, _)| ap != vp && bits(ap) & 2 != 0).copied().or_else(|| {
                    ws.iter().find(|w| contact_bits(w.boma) & 2 != 0).map(|w| {
                        item = Some(w.id);
                        (w.owner, w.boma)
                    })
                });
                let thrower = fs.iter().find(|&&(ap, ab)| ap != vp && StatusModule::status_kind(ab) == THROW).copied();
                let throw = attacker.is_none() && (p.status == THROWN || status == THROWN || thrower.is_some());
                let who = if throw { thrower } else { attacker };
                let dmg = rf(lg + 0x58);
                let mut hbox = None;
                if let (Some((ap, ab)), false) = (attacker, throw) {
                    let atk = module(ab, M_ATTACK);
                    hbox = slot_by_pos(atk, rv3(lg + 0x20));
                    let mut e = format!("{{\"type\": \"hit\", \"attacker\": {}, \"victim\": {}", ap, vp);
                    if let Some(id) = item {
                        let _ = write!(e, ", \"attacker_item\": {}", id);
                    }
                    if let Some(k) = hbox {
                        let _ = write!(e, ", \"hitbox\": {}", k);
                        // the hurtbox that holds the same contact point as the hitbox
                        let c = rv3(atk_obj(module(ab, M_ATTACK), k) + 0x60);
                        let hit = module(vb, M_HIT);
                        let grp = r64(hit + 0x60);
                        let hpart = if ok(grp) { r32(grp) } else { 0 };
                        for i in 0..hurt_count(hit) {
                            if c != [0.0; 3] && rv3(shape(r64(hit + 0x28), hpart, i) + 0x60) == c {
                                let _ = write!(e, ", \"hurtbox\": {}", i);
                                break;
                            }
                        }
                    }
                    let _ = write!(e, ", \"damage\": {}}}", jf(dmg));
                    det.push(e);
                }
                let mut e = String::from("{\"type\": \"damage\"");
                if let Some((ap, _)) = who {
                    let _ = write!(e, ", \"attacker\": {}", ap);
                    if let Some(id) = item {
                        let _ = write!(e, ", \"attacker_item\": {}", id);
                    }
                }
                let _ = write!(e, ", \"victim\": {}", vp);
                if let (Some(k), Some((_, ab))) = (hbox, who) {
                    let _ = write!(e, ", \"hitbox\": {}, \"angle\": {}", k, r32(atk_slot(module(ab, M_ATTACK), k) + 0x28) as i32);
                }
                let _ = write!(
                    e,
                    ", \"damage\": {}, \"knockback\": {}, \"launch_angle\": {}, \"launch\": [{}, {}], \"hitlag\": {}",
                    jf(percent - p.percent),
                    jf(rf(lg)),
                    jf(rf(lg + 0x40)),
                    jf(rf(lg + 0x10)),
                    jf(rf(lg + 0x14)),
                    lag
                );
                if let Some((_, ab)) = who {
                    let _ = write!(e, ", \"hitlag_attacker\": {}", hitlag(ab));
                }
                let _ = write!(e, ", \"hitstun\": {}", jf(WorkModule::get_float(vb, *FIGHTER_INSTANCE_WORK_ID_FLOAT_DAMAGE_REACTION_FRAME)));
                if throw {
                    e.push_str(", \"source\": \"throw\"");
                }
                let _ = write!(
                    e,
                    ", \"x\": {{\"ultimate\": {{\"log_damage\": {}, \"level\": {}, \"height\": {}, \"lr\": {}, \"reaction_frame\": {}, \
                     \"hitstop_frame\": {}, \"attr\": {}, \"power_mul\": {}, \"status\": {}}}}}}}",
                    jf(dmg),
                    r32(lg + 4) as i32,
                    r32(lg + 8) as i32,
                    jf(rf(lg + 0x44)),
                    jf(rf(lg + 0x48)),
                    r32(lg + 0x4C) as i32,
                    r64(lg + 0x50) & 0xFF_FFFF_FFFF,
                    jf(who.map_or(0.0, |(_, ab)| rf(module(ab, M_ATTACK) + 0x20C))),
                    status
                );
                out.push(e);
            }
            // the first frame after hitlag in a damage status: the launch as the game applied it
            // (the status's main corrects the vector for DI on that frame; `launch` is the damage
            // energy's speed then, with the damage fly speed-up applied)
            if p.hitlag2 > 0 && p.hitlag == 0 && lag == 0 && is_damage_status(status) {
                let en = KineticModule::get_energy(vb, *FIGHTER_KINETIC_ENERGY_ID_DAMAGE) as *mut smash::app::KineticEnergy;
                let (lx, ly) = if en.is_null() { (0.0, 0.0) } else { (KineticEnergy::get_speed_x(en), KineticEnergy::get_speed_y(en)) };
                out.push(format!(
                    "{{\"type\": \"di\", \"victim\": {}, \"di\": [{}, {}], \"launch\": [{}, {}], \"x\": {{\"ultimate\": {{\"angle\": {}, \
                     \"speed_up_mag\": {}}}}}}}",
                    vp,
                    jf(ControlModule::get_stick_x(vb)),
                    jf(ControlModule::get_stick_y(vb)),
                    jf(lx),
                    jf(ly),
                    jf(WorkModule::get_float(vb, 0x100000E)), // DAMAGE_WORK_FLOAT_CORRECT_DAMAGE_VECTOR_ANGLE
                    jf(WorkModule::get_float(vb, 0x17))       // INSTANCE_WORK_ID_FLOAT_DAMAGE_SPEED_UP_MAG
                ));
            }
            // grabs: the grabber enters CatchPull as the grabbed one enters CapturePulled
            if status == CAPTURE_PULLED && p.status != CAPTURE_PULLED {
                for &(ap, ab) in fs {
                    if ap != vp && StatusModule::status_kind(ab) == CATCH_PULL {
                        det.push(format!("{{\"type\": \"grab\", \"attacker\": {}, \"victim\": {}}}", ap, vp));
                    }
                }
            }
        }
        let e = &mut prev[vp & 7];
        e.seen = true;
        e.status = status;
        e.percent = percent;
        e.hitlag2 = e.hitlag;
        e.hitlag = lag;
        e.log = log;
        e.pos = pos;
    }
    for &(p, _) in fs {
        prev[p & 7].contact = contact_now[p & 7];
    }
    det.extend(out);
    if det.is_empty() {
        String::new()
    } else {
        format!(", \"events\": [{}]", det.join(", "))
    }
}
