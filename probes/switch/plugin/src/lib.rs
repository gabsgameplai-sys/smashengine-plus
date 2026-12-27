//! smashprobe: Super Smash Bros. Ultimate 13.0.2 trace probe (probes/TRACE.md), a Skyline plugin.
//! See probes/switch/NOTES.md for where every value comes from.
#![allow(non_snake_case, static_mut_refs)]
#![feature(simd_ffi)]

mod direct;
mod fxlog;
mod hits;
mod ik;
mod items;
mod names;
mod pairlog;
mod park;
mod place;
mod pad;
mod research;
mod rules;
mod scene;
mod soundlog;
mod script;
mod state;
mod trace;
mod util;
mod wlog;

use skyline::nro::{self, NroInfo};

fn nro_main(nro: &NroInfo<'_>) {
    unsafe {
        let mo = nro.module.ModuleObject;
        if !mo.is_null() {
            wlog::nro_loaded(nro.name, (*mo).module_base);
        }
    }
    if nro.name == "common" {
        util::dbg("common loaded: hooking sys_line_system_control_fighter");
        trace::install_common();
    }
}

#[skyline::main(name = "smashprobe")]
pub fn main() {
    let _ = std::fs::create_dir_all(util::RUN);
    util::dbg(&format!("smashprobe: main at {:#x}", util::main_base()));
    state::load_run();
    research::load();
    scene::install();
    pad::install();
    trace::install();
    direct::install();
    rules::install();
    ik::install();
    pairlog::install();
    fxlog::install();
    wlog::install();
    soundlog::install();
    if nro::add_hook(nro_main).is_err() {
        state::fail("nro_hook plugin missing (libnro_hook.nro)");
    }
}
