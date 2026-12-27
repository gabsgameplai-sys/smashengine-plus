//! Shared probe state, run configuration, research control file, melee-settings writes.
use std::collections::VecDeque;
use std::sync::Mutex;

use crate::script::{self, Input, MenuStep, Script};
use crate::util::{dbg, dump_cmd, main_base, DIR, RUN};

#[derive(Copy, Clone, PartialEq, Debug)]
pub enum Phase {
    /// no run configured: research mode (ctl.txt drives the pad)
    Idle,
    Menu,
    /// menus done, waiting for the first fighter tick
    Loading,
    Match,
    Done,
    /// play mode (run flag `play`, tools/emu_match.sh): the demo route sets the script's match up,
    /// then the host's controllers and the game's CPUs play it; nothing is traced or overridden
    Play,
}

/// Play mode: sd:/smashprobe/run/play exists.
pub fn play_enabled() -> bool {
    std::path::Path::new(&format!("{}/play", RUN)).exists()
}

pub struct State {
    pub phase: Phase,
    pub polls: u64,
    /// every scene table registered so far, names joined with spaces
    pub scenes: Vec<String>,
    pub menu: Vec<MenuStep>,
    pub script: Script,
    pub ticks: u32,
    pub seed: Option<u64>,
    /// last tick whose record was started (None before the first)
    pub tick: Option<u32>,
    pub items_off_armed: bool,
    /// the script's stock rule is still to be written into the rule set (rules.rs)
    pub stocks_armed: bool,
    /// session: which script runs now, the ones after it, and the menu between them
    pub index: usize,
    pub queue: VecDeque<(Script, u32)>,
    pub rematch: Vec<MenuStep>,
    dev_queue: VecDeque<(u32, Input)>,
}

pub static ST: Mutex<State> = Mutex::new(State {
    phase: Phase::Idle,
    polls: 0,
    scenes: Vec::new(),
    menu: Vec::new(),
    script: Script {
        fighters: Vec::new(),
        stage: None,
        items_off: true,
        dummy: [false; 8],
        percent: Vec::new(),
        inputs: [Vec::new(), Vec::new(), Vec::new(), Vec::new(), Vec::new(), Vec::new(), Vec::new(), Vec::new()],
        time_min: None,
        stocks: None,
        human: [false; 8],
        place: Vec::new(),
    },
    ticks: 0,
    seed: None,
    tick: None,
    items_off_armed: false,
    stocks_armed: false,
    index: 0,
    queue: VecDeque::new(),
    rematch: Vec::new(),
    dev_queue: VecDeque::new(),
});

impl State {
    pub fn next_tick(&self) -> u32 {
        self.tick.map_or(0, |t| t + 1)
    }

    /// Research mode: the queued ctl.txt pad input for this poll, if any.
    pub fn dev_input(&mut self) -> Option<Input> {
        let front = self.dev_queue.front_mut()?;
        let i = front.1;
        front.0 -= 1;
        if front.0 == 0 {
            self.dev_queue.pop_front();
        }
        Some(i)
    }
}

/// Load sd:/smashprobe/run/{args.txt,script.txt,menu.txt} written by run_probe.py. Without them the
/// plugin stays in research mode.
pub fn load_run() {
    let Ok(args) = std::fs::read_to_string(format!("{}/args.txt", RUN)) else {
        dbg("no run configured: research mode");
        return;
    };
    let args = script::parse_args(&args);
    let mut st = ST.lock().unwrap();
    let count: usize = args.get("scripts").and_then(|v| v.parse().ok()).unwrap_or(1);
    let default_ticks: u32 = args.get("ticks").and_then(|v| v.parse().ok()).unwrap_or(960);
    for k in 0..count {
        let text = std::fs::read_to_string(format!("{}/script_{}.txt", RUN, k)).unwrap_or_default();
        let ticks = args.get(&format!("ticks_{}", k)).and_then(|v| v.parse().ok()).unwrap_or(default_ticks);
        match Script::parse(&text) {
            Ok(s) => st.queue.push_back((s, ticks)),
            Err(e) => {
                fail(&format!("bad script {}: {}", k, e));
                return;
            }
        }
    }
    let Some((first, ticks)) = st.queue.pop_front() else {
        fail("no scripts");
        return;
    };
    st.script = first;
    st.ticks = ticks;
    let rematch = std::fs::read_to_string(format!("{}/rematch.txt", RUN)).unwrap_or_default();
    match script::parse_menu(&rematch) {
        Ok(m) => st.rematch = m,
        Err(e) => {
            fail(&format!("bad rematch menu: {}", e));
            return;
        }
    }
    st.seed = match args.get("seed").map(|s| s.as_str()) {
        None | Some("keep") => None,
        Some(v) => u64::from_str_radix(v.trim_start_matches("0x"), 16).ok(),
    };
    let menu = std::fs::read_to_string(format!("{}/menu.txt", RUN)).unwrap_or_default();
    match script::parse_menu(&menu) {
        Ok(m) => st.menu = m,
        Err(e) => {
            fail(&format!("bad menu script: {}", e));
            return;
        }
    }
    if !st.script.items_off {
        st.menu.retain(|s| !matches!(s, MenuStep::ItemsOff));
    }
    st.phase = if play_enabled() {
        Phase::Play
    } else if st.menu.is_empty() {
        Phase::Loading
    } else {
        Phase::Menu
    };
    dbg(&format!("run: {} scripts, ticks {} seed {:?} menu steps {}", count, st.ticks, st.seed, st.menu.len()));
}

/// The current script's trace is complete: start the next one (rematch) or finish the session.
/// Returns true when another script follows.
pub fn next_script(st: &mut State) -> bool {
    let _ = std::fs::write(format!("{}/done_{}", RUN, st.index), format!("{}\n", st.ticks));
    match st.queue.pop_front() {
        Some((s, ticks)) => {
            st.index += 1;
            st.script = s;
            st.ticks = ticks;
            st.menu = st.rematch.clone();
            if !st.script.items_off {
                st.menu.retain(|s| !matches!(s, MenuStep::ItemsOff));
            }
            st.tick = None;
            unsafe { crate::rules::SETUP = None };
            st.phase = Phase::Menu;
            crate::pad::reset_menu();

            dbg(&format!("session: script {} next", st.index));
            true
        }
        None => {
            st.phase = Phase::Done;
            let _ = std::fs::write(format!("{}/done", RUN), format!("{}\n", st.index + 1));
            false
        }
    }
}

/// Stop with a message the runner prints (sd:/smashprobe/run/failed).
pub fn fail(msg: &str) {
    dbg(&format!("FAILED: {}", msg));
    let _ = std::fs::write(format!("{}/failed", RUN), msg);
}

/// Research control file sd:/smashprobe/ctl.txt: "<polls> <buttons> [<x> <y>]" pad lines (letters as in
/// the input script, sticks -1..1) and "dump <addr> <len> <name>" lines. Consumed when read.
pub fn poll_ctl(st: &mut State) {
    let path = format!("{}/ctl.txt", DIR);
    let Ok(s) = std::fs::read_to_string(&path) else { return };
    let _ = std::fs::remove_file(&path);
    for line in s.lines() {
        let f: Vec<&str> = line.split_whitespace().collect();
        if f.len() >= 4 && f[0] == "dump" {
            unsafe { dump_cmd(f[1], f[2], f[3]) };
            continue;
        }
        if f.len() < 2 {
            continue;
        }
        let n: u32 = f[0].parse().unwrap_or(0);
        let num = |i: usize| f.get(i).and_then(|v| v.parse::<f32>().ok()).unwrap_or(0.0);
        if n > 0 {
            let (buttons, hid) = match f[1].strip_prefix("raw:") {
                Some(h) => (0, u64::from_str_radix(h, 16).unwrap_or(0)),
                None => (script::parse_buttons(f[1]), 0),
            };
            let i = Input { buttons, hid, stick: [num(2), num(3)], ..Default::default() };
            st.dev_queue.push_back((n, i));
        }
    }
    dbg(&format!("ctl: {} queued at poll {}", st.dev_queue.len(), st.polls));
}

/// Melee settings (the global the battle is built from; NOTES.md "Melee settings").
pub const MELEE: u64 = 0x52C5180;
