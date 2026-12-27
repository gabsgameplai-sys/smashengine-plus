//! The playtest's "place" (docs/PLAYTEST.md "place", research/ultimate/claims.toml `ult.playtest.place-*`): every fighter of
//! the match goes to its mark, standing, speeds zero, facing set.
//!
//! Two triggers, both off unless the run asks for them (traces without them never change):
//! - play mode (`tools/emu_match.py --padrouter` with the stage's marks): `run/place.txt` holds the marks
//!   ("x,y,facing;x,y,facing;..." per port, data/playtest/marks.toml in Ultimate's units) and the host's router subscription
//!   (emu_match.py `PlaceBridge`: a PL_ROLE_EMU_CPU client of tools/padrouter) writes the number of place commands it has
//!   heard since it subscribed to `sd:/smashprobe/place.seq`; the plugin reads it once a game frame and places when it grew;
//! - a trace script's `place <tick> <port> <x> <y> <facing>` lines: that fighter at the start of that tick (tick-exact, for
//!   tests and for comparing with our app's `sim_place_fighter`, which engine/games/ultimate/ultimatesim.c applies for the
//!   same line).
//!
//! What the place does, in the fighter's own once-per-frame line (so the rest of its frame, the kinetic and ground steps,
//! already runs from the mark): a ledge hang is let go (`GroundModule::leave_cliff`), a grab is cut (`CatchModule::catch_cut`
//! on the grabber, which lets the held fighter go), the position, the ground shape's safe position (the point its collision
//! sweep starts from) and the facing are written, every energy's speed cleared (the damage and gravity energies' too, which
//! clear_speed_all leaves), the hitstun frame zeroed, and the game's own status request
//! (`StatusModule::change_status_request`, the call the fighters' status code makes) asks for Wait with the situation set to
//! the ground: the status change itself, its exit code (which takes a tether, a status's articles and a catch's links away)
//! and the new status's setup are the game's. The next record shows it standing at the mark. A mark above the floor makes
//! Wait's own air check fall the fighter (Fall, then its landing). A fighter in hitlag is placed the frame after the one its
//! hitlag ends on (the game gives a flinch its launch speed after the line that frame); one dead, on its revival platform or
//! still in its entrance is left alone. Held items stay held, as our app's place keeps them. A Skyline plugin calls the
//! game's functions itself, so nothing here writes a game structure by hand (the Dolphin probes' way).
use std::sync::Mutex;

use smash::app::lua_bind::*;
use smash::app::{self, BattleObjectModuleAccessor, FighterEntryID};
use smash::lib::lua_const::*;
use smash::phx::{Vector2f, Vector3f};

use crate::util::{dbg, DIR, RUN};

type Boma = *mut BattleObjectModuleAccessor;

#[allow(improper_ctypes)]
extern "C" {
    #[link_name = "\u{1}_ZN3lib9SingletonIN3app14FighterManagerEE9instance_E"]
    static FIGHTER_MANAGER: *mut app::FighterManager;
}

const PORTS: usize = 8;
/// a fighter still in hitlag this many frames after the place is placed anyway (Brawl's probe does the same)
const HITLAG_WAIT: u32 = 120;
/// frames of `placelog` lines after a place (play mode with `run/placelog`: the tests)
const LOG_FRAMES: u32 = 40;

struct Place {
    loaded: bool,
    /// play mode: the marks from run/place.txt (None: no place in this run)
    marks: [Option<(f32, f32, f32)>; PORTS],
    play: bool,
    log: bool,
    /// play mode: place commands taken so far (place.seq's value)
    seen: u32,
    /// frames counted in play mode (the first fighter of each frame), and that frame's fighters so far
    frame: u32,
    frame_seen: Vec<u32>,
    /// per port: the mark it waits to be placed at, and the frame the place was asked for
    want: [Option<(f32, f32, f32)>; PORTS],
    /// per port: it was in hitlag at a frame since the place was asked for
    stopped: [bool; PORTS],
    since: u32,
    /// a traced match: one past the tick whose script lines were last taken
    taken: u32,
    log_until: u32,
}

static PL: Mutex<Place> = Mutex::new(Place {
    loaded: false,
    marks: [None; PORTS],
    play: false,
    log: false,
    seen: 0,
    frame: 0,
    frame_seen: Vec::new(),
    want: [None; PORTS],
    stopped: [false; PORTS],
    since: 0,
    taken: 0,
    log_until: 0,
});

fn parse_marks(s: &str) -> [Option<(f32, f32, f32)>; PORTS] {
    let mut m = [None; PORTS];
    for (i, part) in s.trim().split(';').enumerate().take(PORTS) {
        let v: Vec<f32> = part.split(',').filter_map(|x| x.trim().parse().ok()).collect();
        if v.len() == 3 {
            m[i] = Some((v[0], v[1], if v[2] < 0.0 { -1.0 } else { 1.0 }));
        }
    }
    m
}

fn load(p: &mut Place) {
    p.loaded = true;
    p.play = crate::state::play_enabled();
    if let Ok(s) = std::fs::read_to_string(format!("{}/place.txt", RUN)) {
        p.marks = parse_marks(&s);
        p.log = std::path::Path::new(&format!("{}/placelog", RUN)).exists();
        dbg(&format!("place: marks {:?} (play mode {}, log {})", p.marks.iter().flatten().collect::<Vec<_>>(), p.play, p.log));
    }
}

/// The router's count, written by the host (emu_match.py PlaceBridge) as decimal text; 0 while there is none.
fn read_seq() -> u32 {
    std::fs::read_to_string(format!("{}/place.seq", DIR)).ok().and_then(|s| s.trim().parse().ok()).unwrap_or(0)
}

/// The entry (port) whose current fighter this object is; None for anything else (Nana, a transformed form's stand-by body).
unsafe fn port_of(b: Boma) -> Option<usize> {
    let e = WorkModule::get_int(b, *FIGHTER_INSTANCE_WORK_ID_INT_ENTRY_ID);
    if e < 0 || e as usize >= PORTS || FIGHTER_MANAGER.is_null() {
        return None;
    }
    let entry = FighterManager::get_fighter_entry(FIGHTER_MANAGER, FighterEntryID(e)) as *mut app::FighterEntry;
    if entry.is_null() || FighterEntry::current_fighter_id(entry) as u32 != (*b).battle_object_id {
        return None;
    }
    Some(e as usize)
}

unsafe fn left_alone(status: i32) -> bool {
    status == *FIGHTER_STATUS_KIND_DEAD || status == *FIGHTER_STATUS_KIND_STANDBY || status == *FIGHTER_STATUS_KIND_REBIRTH
        || status == *FIGHTER_STATUS_KIND_ENTRY || status == *FIGHTER_STATUS_KIND_DEMO || status == *FIGHTER_STATUS_KIND_WIN
        || status == *FIGHTER_STATUS_KIND_LOSE
}

/// Put one fighter at its mark (the module comment). Called from its own once-per-frame line.
unsafe fn place_fighter(b: Boma, port: usize, m: (f32, f32, f32), when: &str) {
    let status = StatusModule::status_kind(b);
    let sit = StatusModule::situation_kind(b);
    let was = *PostureModule::pos(b);
    let (cliff, catch) = (sit == *SITUATION_KIND_CLIFF, CatchModule::is_catch(b));
    if cliff {
        GroundModule::leave_cliff(b);
    }
    if catch {
        CatchModule::catch_cut(b, false, false);
    }
    PostureModule::set_pos(b, &Vector3f { x: m.0, y: m.1, z: 0.0 });
    GroundModule::set_shape_safe_pos(b, &Vector2f { x: m.0, y: m.1 });
    PostureModule::set_lr(b, m.2);
    PostureModule::update_rot_y_lr(b);
    KineticModule::clear_speed_all(b);
    // (clear_speed_all leaves the damage energy's launch speed: placed out of a flinch, the fighter slid on in Wait; and the gravity energy's fall speed,
    // which the ground situation turns into a slide along the floor: placed out of a fall at 1.5 a frame, Mario slid 10 units in Wait, fx sweep captain 451)
    for id in [*FIGHTER_KINETIC_ENERGY_ID_DAMAGE, *FIGHTER_KINETIC_ENERGY_ID_DAMAGE_NO_STOP, *FIGHTER_KINETIC_ENERGY_ID_GRAVITY] {
        KineticModule::clear_speed_energy_id(b, id);
        let en = KineticModule::get_energy(b, id) as *mut app::KineticEnergy;
        if !en.is_null() {
            KineticEnergy::clear_speed(en);
        }
    }
    WorkModule::set_float(b, 0.0, *FIGHTER_INSTANCE_WORK_ID_FLOAT_DAMAGE_REACTION_FRAME);
    StatusModule::set_situation_kind(b, app::SituationKind(*SITUATION_KIND_GROUND), true);
    GroundModule::set_correct(b, app::GroundCorrectKind(*GROUND_CORRECT_KIND_GROUND));
    StatusModule::change_status_request(b, *FIGHTER_STATUS_KIND_WAIT, false);
    dbg(&format!(
        "place: {}: P{} placed at ({}, {}) facing {}; was status {} situation {} at ({:.3}, {:.3}){}{}",
        when, port + 1, m.0, m.1, m.2, status, sit, was.x, was.y, if cliff { ", let go of the ledge" } else { "" },
        if catch { ", grab cut" } else { "" }
    ));
}

unsafe fn log_line(b: Boma, port: usize, frame: u32) {
    let p = *PostureModule::pos(b);
    dbg(&format!(
        "placelog tick {}: P{} status {} pos {:.4} {:.4} facing {} situation {} vel {:.4} {:.4} hitlag {}",
        frame, port + 1, StatusModule::status_kind(b), p.x, p.y, PostureModule::lr(b), StatusModule::situation_kind(b),
        KineticModule::get_sum_speed_x(b, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN),
        KineticModule::get_sum_speed_y(b, *KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN), crate::hits::hitlag(b)
    ));
}

/// Once per fighter per game frame, from its sys_line_system_control_fighter (trace.rs). `tick`: the trace's tick in a
/// traced match (the script's `place` lines), None in play mode (the router's count).
pub unsafe fn frame(b: Boma, tick: Option<u32>) {
    let mut p = PL.lock().unwrap();
    if !p.loaded {
        load(&mut p);
    }
    let id = (*b).battle_object_id;
    let now = match tick {
        Some(t) => t,
        None => {
            if !p.play || p.marks.iter().all(|m| m.is_none()) {
                return;
            }
            // a new game frame when this fighter comes round again (as the tracer counts its ticks)
            if p.frame_seen.is_empty() || p.frame_seen.contains(&id) {
                p.frame_seen.clear();
                p.frame += 1;
                let seq = read_seq();
                if seq != p.seen {
                    let n = seq.wrapping_sub(p.seen);
                    p.seen = seq;
                    p.want = p.marks;
                    p.stopped = [false; PORTS];
                    p.since = p.frame;
                    if p.log {
                        p.log_until = p.frame + LOG_FRAMES;
                    }
                    dbg(&format!("place: tick {}: place command (router count {}, {} new)", p.frame, seq, n));
                }
            }
            p.frame_seen.push(id);
            p.frame
        }
    };
    if tick.is_some() && p.taken != now + 1 {
        // the script's lines for this tick (the first fighter of the tick to come round takes them for all)
        p.taken = now + 1;
        let st = crate::state::ST.lock().unwrap();
        let lines: Vec<_> = st.script.place.iter().filter(|l| l.0 == now).cloned().collect();
        drop(st);
        if !lines.is_empty() {
            for l in &lines {
                p.want[l.1] = Some((l.2, l.3, l.4));
            }
            p.since = now;
            p.stopped = [false; PORTS];
            dbg(&format!("place: tick {}: place (script) {} fighter(s)", now, lines.len()));
        }
    }
    if p.want.iter().all(|w| w.is_none()) && (tick.is_some() || p.log_until < now) {
        return; // (nothing to do: no fighter's module is touched)
    }
    let Some(port) = port_of(b) else { return };
    if let Some(m) = p.want[port] {
        let status = StatusModule::status_kind(b);
        if left_alone(status) {
            p.want[port] = None;
            dbg(&format!("place: tick {}: P{} left alone (status {})", now, port + 1, status));
        } else if now.wrapping_sub(p.since) < HITLAG_WAIT && crate::hits::hitlag(b) > 0 {
            p.stopped[port] = true; // placed when the hitlag ends
        } else if now.wrapping_sub(p.since) < HITLAG_WAIT && p.stopped[port] {
            // the frame the stop ends: the game gives a damage status its knockback speed after this line (it slid the
            // fighter from the mark in Wait when placed here), so the place is the next frame's
            p.stopped[port] = false;
        } else {
            p.want[port] = None;
            p.stopped[port] = false;
            place_fighter(b, port, m, &format!("tick {}", now));
        }
    }
    if tick.is_none() && p.log_until >= now {
        log_line(b, port, now);
    }
}
