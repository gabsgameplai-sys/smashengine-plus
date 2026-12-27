//! Debug log, guest-memory helpers, main-module addresses.
use std::fs::{File, OpenOptions};
use std::io::Write;
use std::sync::Mutex;

use skyline::hooks::{getRegionAddress, Region};

pub const DIR: &str = "sd:/smashprobe";
pub const RUN: &str = "sd:/smashprobe/run";

static DBG: Mutex<Option<File>> = Mutex::new(None);

/// Append a line to sd:/smashprobe/debug.log (flushed per line; research and failure reports only).
pub fn dbg(s: &str) {
    let mut g = DBG.lock().unwrap();
    if g.is_none() {
        let _ = std::fs::create_dir_all(DIR);
        *g = OpenOptions::new().create(true).append(true).open(format!("{}/debug.log", DIR)).ok();
    }
    if let Some(f) = g.as_mut() {
        let _ = writeln!(f, "{}", s);
        let _ = f.flush();
    }
}

/// Base of the main module's text (= module base). All main-module offsets in NOTES.md are relative to it.
pub fn main_base() -> u64 {
    unsafe { getRegionAddress(Region::Text) as u64 }
}

pub unsafe fn cstr(p: *const u8) -> String {
    if p.is_null() {
        return "<null>".into();
    }
    let mut v = Vec::new();
    let mut q = p;
    while *q != 0 && v.len() < 96 {
        v.push(*q);
        q = q.add(1);
    }
    String::from_utf8_lossy(&v).into_owned()
}

/// Write the low 5 bytes (a hash40) at `a`, leaving the 3 bytes above it alone.
#[allow(dead_code)]
pub unsafe fn put40(a: u64, v: u64) {
    for i in 0..5 {
        *((a + i) as *mut u8) = (v >> (8 * i)) as u8;
    }
}

/// "dump <addr> <len> <name>": copy guest memory to sd:/smashprobe/<name>.bin (research).
/// <addr> is hex, absolute or "m+<off>" (main module offset); a leading "*" dereferences it.
pub unsafe fn dump_cmd(addr: &str, len: &str, name: &str) {
    let (deref, a) = match addr.strip_prefix('*') {
        Some(r) => (true, r),
        None => (false, addr),
    };
    let mut v = if let Some(o) = a.strip_prefix("m+") {
        main_base() + u64::from_str_radix(o, 16).unwrap_or(0)
    } else {
        u64::from_str_radix(a.trim_start_matches("0x"), 16).unwrap_or(0)
    };
    if deref && v != 0 {
        v = *(v as *const u64);
    }
    let n = usize::from_str_radix(len.trim_start_matches("0x"), 16).unwrap_or(0);
    if v == 0 || n == 0 {
        dbg("dump: bad args");
        return;
    }
    let data = std::slice::from_raw_parts(v as *const u8, n);
    let _ = std::fs::write(format!("{}/{}.bin", DIR, name), data);
    dbg(&format!("dump {} {:#x} {:#x}", name, v, n));
}

/// JSON float: shortest text that round-trips the f32 (what %.9g guarantees too); NaN/inf as null.
pub fn jf(v: f32) -> String {
    if v.is_finite() {
        let s = format!("{:?}", v);
        s
    } else {
        "null".into()
    }
}
