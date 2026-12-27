//! The playtest's warm pool (docs/PLAYTEST.md "Warm pool", tools/playtest): an Eden booted ahead of time waits at the match's
//! start until the session that takes it asks it to go.
//!
//! With the run flag `run/park` the first fighter frame of the match (the first `sys_line_system_control_fighter` call: tick 0,
//! the fighters exist, before Ready/GO) blocks the game's own thread: the plugin writes `sd:/smashprobe/parked`, then sleeps in
//! 20 ms steps until `run/park.go` exists, and returns into the game's frame, which goes on as if nothing had happened. While it
//! waits nothing of the match has run yet: the guest's other threads (audio, the GPU's command processing) idle and Eden stays
//! responsive (its window, the probe folder's requests). Without the flag nothing changes (one `exists` check per boot).
//!
//! The match must start exactly as a cold one: everything before tick 0 (the match setup, the seed, the entrances' draw) has
//! already happened when the wait begins, and the frame that waits is completed unchanged afterwards. Checked with a traced
//! run (`run_probe.py --park-secs S`): the trace equals a cold run's outside `x.ultimate.atk_raw` (probes/switch/NOTES.md
//! "Warm pool").
use std::sync::atomic::{AtomicBool, Ordering};

use crate::util::{dbg, DIR, RUN};

static CHECKED: AtomicBool = AtomicBool::new(false);

/// Called at the top of every fighter frame hook; waits once per boot when the run asked for it.
pub fn gate() {
    if CHECKED.swap(true, Ordering::Relaxed) {
        return;
    }
    if !std::path::Path::new(&format!("{}/park", RUN)).exists() {
        return;
    }
    let go = format!("{}/park.go", RUN);
    let _ = std::fs::write(format!("{}/parked", DIR), "1\n");
    dbg("park: waiting at the match's first fighter frame");
    let mut steps: u64 = 0;
    while !std::path::Path::new(&go).exists() {
        std::thread::sleep(std::time::Duration::from_millis(20));
        steps += 1;
    }
    let _ = std::fs::write(format!("{}/parked", DIR), "0\n");
    dbg(&format!("park: going after about {:.1} s", steps as f64 * 0.02));
}
