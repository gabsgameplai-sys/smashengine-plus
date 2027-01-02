//! ultx — Smash Ultimate archive access for the importer (engine/games/ultimate).
//!
//!   ultx extract <data.arc> <arc/path/file> <out>   copy one file out of data.arc
//!   ultx extract-many <data.arc> <outdir>           copy every path read from stdin (one per
//!                                                   line) to <outdir>/<path>; prints one status
//!                                                   line per request (see below)
//!   ultx prc2xml <file.prc> <ParamLabels.csv> <out.xml>
//!   ultx ls <data.arc> <dir>                        every file in <dir>: path hash, name hash, size
//!   ultx names <data.arc> <dir> <Hashes>           every file in <dir> by name (label list), size
//!   ultx find <data.arc> <name hash40>              every file with that name, wherever it is:
//!                                                   path hash, parent-directory hash, size
//!   ultx acmd <data.arc | nro-dir> <labels-dir> <outdir> [--only NAME]...
//!                                                   the move scripts of every lua2cpp_<name>.nro
//!                                                   (prebuilt:/nro/release in data.arc, or the
//!                                                   directory's files) to <outdir>/<name>.acmd,
//!                                                   as tools/ultimate_acmd_extract.py writes them
//!                                                   (acmd.rs); progress lines on stdout:
//!                                                   "acmd K N NAME SCRIPTS OPS WITH_UNKNOWN FAILED",
//!                                                   then "done N"
//!   ultx acmd-demangle <file.nro>...                every symbol name: mangled <TAB> demangled
//!   ultx consts <data.arc | nro-dir> <lua_const.rs> <out.csv>
//!                                                   the names of lua2cpp's const_value_table__ by
//!                                                   index ("0x<key>,NAME" a line, the order
//!                                                   `acmd` and the engine read): the keys from the
//!                                                   game's lua2cpp_common.nro, each named by the
//!                                                   lua_const.rs name that hashes to it (empty when
//!                                                   none does); prints "consts N NAMED"
//!
//! extract-many request lines are either an arc path ("fighter/fox/param/vl.prc") or a directory
//! plus the hash40 of a file name ("fighter/fox/motion/body/c00/#0x0fa699dbf2"): the second form
//! finds the file whose parent directory and file-name hashes match, for names the label lists
//! don't have, and writes it to <outdir>/<dir>/0x<hash>. Either may be followed by a tab and the
//! path under <outdir> to write it to instead ("prebuilt:/nro/release/x.nro\tprebuilt/nro/release/x.nro":
//! a scheme path is no file name on Windows). Status lines: "ok <request> <bytes>" or
//! "missing <request>", the request without its tab part. The archive is opened once, which is why the
//! importer batches, and the app keeps one running.
//!
//! Only the archive lives here: data.arc's hashed filesystem, file sharing, regional files and
//! zstd are the community crate smash-arc's job. Every game format inside (prc, motion_list,
//! nuanmb, nusktb, lvd, and the render side's numdlb, numshb, numatb, numshexb, nutexb, bntx) is
//! parsed by the C importer, so data mods (ARCropolis folders of raw
//! files) go through the same C code without this tool.
use std::{
    env, fs,
    io::{self, BufRead, Write},
    path::Path,
    process::exit,
};

use smash_arc::{ArcFile, ArcLookup, Hash40, Region};

mod acmd;

fn usage() -> ! {
    eprintln!(
        "usage: ultx extract <data.arc> <arc/path> <out>\n       ultx extract-many <data.arc> <outdir>  (paths on stdin)\n       ultx prc2xml <file.prc> <ParamLabels.csv> <out.xml>\n       ultx ls <data.arc> <dir>\n       ultx names <data.arc> <dir> <Hashes>\n       ultx find <data.arc> <name hash40>\n       ultx acmd <data.arc | nro-dir> <labels-dir> <outdir> [--only NAME]...\n       ultx acmd-demangle <file.nro>...\n       ultx consts <data.arc | nro-dir> <lua_const.rs> <out.csv>"
    );
    exit(2)
}

fn open(path: &str) -> ArcFile {
    ArcFile::open(path).unwrap_or_else(|e| {
        eprintln!("ultx: cannot open {path}: {e}");
        exit(1)
    })
}

fn parse_hash(s: &str) -> Option<u64> {
    u64::from_str_radix(s.trim_start_matches("0x"), 16).ok()
}

/// The full-path hash of the file named by `name` (a hash40) in directory `dir`.
fn find_in_dir(arc: &ArcFile, dir: &str, name: u64) -> Option<Hash40> {
    let parent = smash_arc::hash40(&format!("{}/", dir.trim_end_matches('/')));
    arc.get_file_paths()
        .iter()
        .find(|p| p.parent.hash40() == parent && p.file_name.hash40().as_u64() == name)
        .map(|p| p.path.hash40())
}

fn extract_many(arc: &ArcFile, outdir: &str) {
    let stdin = io::stdin();
    let stdout = io::stdout();
    let mut out = stdout.lock();
    for line in stdin.lock().lines() {
        let line = line.expect("read stdin");
        let line = line.trim();
        if line.is_empty() {
            continue;
        }
        let (req, out_rel) = match line.split_once('\t') {
            Some((r, o)) => (r, Some(o)),
            None => (line, None),
        };
        let (hash, rel) = match req.split_once("/#") {
            Some((dir, h)) => match parse_hash(h).and_then(|h| find_in_dir(arc, dir, h).map(|p| (p, h))) {
                Some((p, h)) => (Some(p), format!("{dir}/0x{h:010x}")),
                None => (None, String::new()),
            },
            None => (Some(smash_arc::hash40(req)), req.to_string()),
        };
        let data = hash.and_then(|h| arc.get_file_contents(h, Region::UsEnglish).ok());
        match data {
            Some(data) => {
                let dst = Path::new(outdir).join(out_rel.unwrap_or(&rel));
                if let Some(parent) = dst.parent() {
                    fs::create_dir_all(parent).expect("create output directory");
                }
                fs::write(&dst, &data).expect("write output");
                writeln!(out, "ok {req} {}", data.len()).unwrap();
            }
            None => writeln!(out, "missing {req}").unwrap(),
        }
        out.flush().unwrap();
    }
}

fn main() {
    let args: Vec<String> = env::args().collect();
    match args.get(1).map(String::as_str) {
        Some("extract") if args.len() == 5 => {
            let arc = open(&args[2]);
            let data = arc.get_file_contents(args[3].as_str(), Region::UsEnglish).unwrap_or_else(|e| {
                eprintln!("ultx: {} not found: {e:?}", args[3]);
                exit(1)
            });
            fs::write(&args[4], &data).expect("write output");
            println!("{} bytes -> {}", data.len(), args[4]);
        }
        Some("extract-many") if args.len() == 4 => extract_many(&open(&args[2]), &args[3]),
        Some("ls") if args.len() == 4 => {
            // Every file whose parent is <dir>: full-path hash, file-name hash, size.
            let arc = open(&args[2]);
            let parent = smash_arc::hash40(&format!("{}/", args[3].trim_end_matches('/')));
            for p in arc.get_file_paths().iter().filter(|p| p.parent.hash40() == parent) {
                let size = arc.get_file_contents(p.path.hash40(), Region::UsEnglish).map(|d| d.len()).unwrap_or(0);
                println!("0x{:010x} 0x{:010x} {size}", p.path.hash40().as_u64(), p.file_name.hash40().as_u64());
            }
        }
        Some("names") if args.len() == 5 => {
            // Every file whose parent is <dir>, named from a label list (archive-hashes' Hashes: one
            // name per line; a line is hashed as it stands): name (or 0x<hash> when no line names it)
            // and size. The render importer uses it to find a stage's model sets and textures.
            let arc = open(&args[2]);
            let labels = fs::read_to_string(&args[4]).unwrap_or_else(|e| {
                eprintln!("ultx: cannot read {}: {e}", args[4]);
                exit(1)
            });
            let names: std::collections::HashMap<u64, &str> =
                labels.lines().map(|l| (smash_arc::hash40(l).as_u64(), l)).collect();
            let parent = smash_arc::hash40(&format!("{}/", args[3].trim_end_matches('/')));
            for p in arc.get_file_paths().iter().filter(|p| p.parent.hash40() == parent) {
                let size = arc.get_file_contents(p.path.hash40(), Region::UsEnglish).map(|d| d.len()).unwrap_or(0);
                let h = p.file_name.hash40().as_u64();
                match names.get(&h) {
                    Some(n) => println!("{n} {size}"),
                    None => println!("0x{h:010x} {size}"),
                }
            }
        }
        Some("find") if args.len() == 4 => {
            // Every file named by the hash40 <name>: full-path hash, parent-directory hash, size.
            let arc = open(&args[2]);
            let name = parse_hash(&args[3]).unwrap_or_else(|| usage());
            for p in arc.get_file_paths().iter().filter(|p| p.file_name.hash40().as_u64() == name) {
                let size = arc.get_file_contents(p.path.hash40(), Region::UsEnglish).map(|d| d.len()).unwrap_or(0);
                println!("0x{:010x} 0x{:010x} {size}", p.path.hash40().as_u64(), p.parent.hash40().as_u64());
            }
        }
        Some("prc2xml") if args.len() == 5 => {
            hash40::Hash40::label_map()
                .lock()
                .unwrap()
                .add_custom_labels_from_path(&args[3])
                .expect("read labels");
            let param = prc::open(&args[2]).expect("parse prc");
            let mut out = fs::File::create(&args[4]).expect("create output");
            prc::xml::write_xml(&param, &mut out).expect("write xml");
            println!("wrote {}", args[4]);
        }
        Some("acmd") if args.len() >= 5 => {
            let mut only = vec![];
            let mut k = 5;
            while k < args.len() {
                if args[k] == "--only" && k + 1 < args.len() {
                    only.push(args[k + 1].clone());
                    k += 2;
                } else {
                    usage();
                }
            }
            acmd_cmd(&args[2], Path::new(&args[3]), Path::new(&args[4]), &only);
        }
        Some("consts") if args.len() == 5 => consts_cmd(&args[2], Path::new(&args[3]), Path::new(&args[4])),
        Some("acmd-demangle") if args.len() >= 3 => {
            let stdout = io::stdout();
            let mut out = stdout.lock();
            for p in &args[2..] {
                let b = fs::read(p).unwrap_or_else(|e| {
                    eprintln!("ultx: cannot read {p}: {e}");
                    exit(1)
                });
                for (m, d) in acmd::demangle_list(b).unwrap_or_else(|e| {
                    eprintln!("ultx: {p}: {e}");
                    exit(1)
                }) {
                    writeln!(out, "{m}\t{d}").unwrap();
                }
            }
        }
        _ => usage(),
    }
}

/// The lua2cpp modules to extract: (fighter, bytes), from a data.arc or a directory of .nro files.
fn acmd_modules(input: &str, labels: &Path, only: &[String]) -> Vec<(String, Vec<u8>)> {
    let want = |f: &str| only.is_empty() || only.iter().any(|o| o == f);
    let mut mods = vec![];
    if Path::new(input).is_dir() {
        let mut names: Vec<String> = fs::read_dir(input)
            .unwrap_or_else(|e| {
                eprintln!("ultx: cannot read {input}: {e}");
                exit(1)
            })
            .filter_map(|e| e.ok().map(|e| e.file_name().to_string_lossy().into_owned()))
            .filter(|n| n.starts_with("lua2cpp_") && n.ends_with(".nro"))
            .collect();
        names.sort();
        for n in names {
            let f = n["lua2cpp_".len()..n.len() - 4].to_string();
            if want(&f) {
                let b = fs::read(Path::new(input).join(&n)).unwrap_or_else(|e| {
                    eprintln!("ultx: cannot read {n}: {e}");
                    exit(1)
                });
                mods.push((f, b));
            }
        }
        return mods;
    }
    // data.arc: the modules' file names are hashes; name them from the label lists (archive-hashes'
    // Hashes, and each fighter_kind_<name> of ParamLabels.csv).
    let arc = open(input);
    let mut cand: std::collections::HashMap<u64, String> = std::collections::HashMap::new();
    let mut add = |n: &str| {
        cand.insert(smash_arc::hash40(n).as_u64(), n.to_string());
    };
    add("lua2cpp_common.nro");
    if let Ok(t) = fs::read(labels.join("Hashes")) {
        for l in String::from_utf8_lossy(&t).lines() {
            let b = l.trim().rsplit('/').next().unwrap_or("");
            if b.starts_with("lua2cpp_") && b.ends_with(".nro") {
                add(b);
            }
        }
    }
    if let Ok(t) = fs::read(labels.join("ParamLabels.csv")) {
        for l in String::from_utf8_lossy(&t).lines() {
            if let Some((_, s)) = l.trim().split_once(',') {
                if let Some(k) = s.strip_prefix("fighter_kind_") {
                    add(&format!("lua2cpp_{k}.nro"));
                }
            }
        }
    }
    let parent = smash_arc::hash40("prebuilt:/nro/release/");
    let mut unnamed = 0;
    let mut found = vec![];
    for p in arc.get_file_paths().iter().filter(|p| p.parent.hash40() == parent) {
        match cand.get(&p.file_name.hash40().as_u64()) {
            Some(n) if n.starts_with("lua2cpp_") => found.push((n.clone(), p.path.hash40())),
            Some(_) => {}
            None => unnamed += 1,
        }
    }
    found.sort();
    for (n, h) in found {
        let f = n["lua2cpp_".len()..n.len() - 4].to_string();
        if !want(&f) {
            continue;
        }
        let b = arc.get_file_contents(h, Region::UsEnglish).unwrap_or_else(|e| {
            eprintln!("ultx: cannot read {n} from the archive: {e:?}");
            exit(1)
        });
        mods.push((f, b));
    }
    if unnamed > 0 {
        eprintln!("ultx: {unnamed} files in prebuilt:/nro/release have no name in the label lists (not lua2cpp modules, or the lists are old)");
    }
    mods
}

fn consts_cmd(input: &str, lua_const: &Path, out: &Path) {
    let text = fs::read(lua_const).unwrap_or_else(|e| {
        eprintln!("ultx: cannot read {}: {e}", lua_const.display());
        exit(1)
    });
    let names: std::collections::HashMap<u64, String> = acmd::lua_const_names(&String::from_utf8_lossy(&text))
        .into_iter()
        .map(|n| (acmd::lua_bind_hash(n.as_bytes()), n))
        .collect();
    let dir = lua_const.parent().unwrap_or(Path::new("."));
    let Some((_, b)) = acmd_modules(input, dir, &["common".to_string()]).into_iter().next() else {
        eprintln!("ultx: no lua2cpp_common.nro in {input}");
        exit(1)
    };
    let keys = acmd::const_keys(b).unwrap_or_else(|e| {
        eprintln!("ultx: {e}");
        exit(1)
    });
    let mut csv = String::with_capacity(keys.len() * 48);
    let mut named = 0;
    for k in &keys {
        let n = names.get(k).map(String::as_str).unwrap_or("");
        named += !n.is_empty() as usize;
        csv.push_str(&format!("0x{k:016x},{n}\n"));
    }
    let tmp = out.with_extension(format!("csv.tmp{}", std::process::id()));
    if let Err(e) = fs::write(&tmp, csv.as_bytes()).and_then(|_| fs::rename(&tmp, out)) {
        let _ = fs::remove_file(&tmp);
        eprintln!("ultx: cannot write {}: {e}", out.display());
        exit(1)
    }
    println!("consts {} {named}", keys.len());
}

fn acmd_cmd(input: &str, labels: &Path, outdir: &Path, only: &[String]) {
    let mods = acmd_modules(input, labels, only);
    if mods.is_empty() {
        eprintln!("ultx: no lua2cpp modules in {input}");
        exit(1);
    }
    let consts = acmd::load_consts(&labels.join("const_value_table.csv"));
    let lab = acmd::load_labels(labels);
    fs::create_dir_all(outdir).unwrap_or_else(|e| {
        eprintln!("ultx: cannot create {}: {e}", outdir.display());
        exit(1)
    });
    let n = mods.len();
    let next = std::sync::atomic::AtomicUsize::new(0);
    let done = std::sync::Mutex::new(0usize);
    let failed = std::sync::atomic::AtomicBool::new(false);
    let threads = std::thread::available_parallelism().map(|x| x.get()).unwrap_or(4).min(n);
    std::thread::scope(|s| {
        for _ in 0..threads {
            s.spawn(|| loop {
                let k = next.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
                if k >= n {
                    break;
                }
                let (f, b) = &mods[k];
                match acmd::extract_module(b.clone(), f, &consts, &lab) {
                    Ok((text, st)) => {
                        let tmp = outdir.join(format!(".{f}.acmd.tmp{}", std::process::id()));
                        let dst = outdir.join(format!("{f}.acmd"));
                        if let Err(e) = fs::write(&tmp, text.as_bytes()).and_then(|_| fs::rename(&tmp, &dst)) {
                            eprintln!("ultx: cannot write {}: {e}", dst.display());
                            let _ = fs::remove_file(&tmp);
                            failed.store(true, std::sync::atomic::Ordering::SeqCst);
                            continue;
                        }
                        let mut d = done.lock().unwrap();
                        *d += 1;
                        let stdout = io::stdout();
                        let mut o = stdout.lock();
                        let _ = writeln!(o, "acmd {} {n} {f} {} {} {} {}", *d, st.scripts, st.ops, st.with_unknown, st.failed);
                        let _ = o.flush();
                    }
                    Err(e) => {
                        eprintln!("ultx: lua2cpp_{f}.nro: {e}");
                        failed.store(true, std::sync::atomic::Ordering::SeqCst);
                    }
                }
            });
        }
    });
    if failed.load(std::sync::atomic::Ordering::SeqCst) {
        exit(1);
    }
    println!("done {n}");
}
