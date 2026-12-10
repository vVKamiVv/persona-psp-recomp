//! First-run setup: builds the game on this PC from the player's own ISO. Nothing from the game is
//! downloaded or shipped; every step works on the player's copy.
//!
//! 1. Read `PSP_GAME/PARAM.SFO` from the ISO and check the disc is ULUS-10432.
//! 2. Decrypt `PSP_GAME/SYSDIR/EBOOT.BIN` (`eboot.rs`) and check the ELF is the one the port knows.
//! 3. `allegrexrecomp emit` turns it into C; `allegrexrecomp relocate` writes the image the game loads.
//! 4. The bundled C compiler builds the C, one file per core at a time, and links it with the port's
//!    own code (prebuilt beside the launcher) into `persona.exe`.
//! 5. The ISO is copied in, since the game reads its data from it.
//!
//! Compiled objects are kept in `<home>/.objcache/`, named by a hash of the code and the flags, so a setup
//! run again only compiles what changed. Everything else is written to `<home>/.setup/` and moved into
//! `<home>/game/` only when every step
//! succeeded; the staging folder is removed on failure too.
//!
//! The compiler's command lines come from `setup/build.json` beside the launcher, written by the
//! release script with the flags the port's own build uses:
//! `{"compile": [...], "link": [...]}`, where `{setup}` is that folder, `{src}`/`{obj}` a file's
//! source and object, `{gen}` the folder of generated C, `{objs}` every object (expanded to one
//! argument each) and `{out}` the program.

use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;

use crate::{eboot, home, iso};

pub const DISC_ID: &str = "ULUS10432";
/// SHA-256 of the decrypted ELF of ULUS-10432 v1.00, the only executable the port is tested with.
const ELF_SHA256: &str = "260691d0d0a0f797c71957f11cdbc62666c5f877ec139b2e742ff4c426c03926";
/// Where the recompiled code is loaded; must match the port's own build (docs/building.md, Build).
const BASE: &str = "0x08804000";

/// Which input a failure is about, for RecompLauncher's `wrong-input` line.
#[derive(Debug, PartialEq)]
pub enum Input {
    Iso,
    Eboot,
    None,
}

#[derive(Debug)]
pub struct Error {
    pub input: Input,
    pub message: String,
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        f.write_str(&self.message)
    }
}

fn err(input: Input, message: impl Into<String>) -> Error {
    Error { input, message: message.into() }
}

fn io(context: &str) -> impl Fn(std::io::Error) -> Error + '_ {
    move |e| err(Input::None, format!("{context}: {e}"))
}

#[derive(Deserialize)]
struct Build {
    compile: Vec<String>,
    link: Vec<String>,
    /// files the game needs beside it (Linux and macOS: the kit's prebuilt runtime library)
    #[serde(default)]
    copy: Vec<String>,
}

/// The setup kit: beside the launcher, or with the resources of the AppImage (usr/lib/Persona) or the
/// macOS app (Contents/Resources).
pub fn setup_dir() -> PathBuf {
    let exe = home::exe_dir();
    [exe.join("setup"), exe.join("../lib/Persona/setup"), exe.join("../Resources/setup")]
        .into_iter()
        .find(|d| d.join("build.json").is_file())
        .unwrap_or_else(|| exe.join("setup"))
}

/// The ISO's executable, read and checked: the disc ID first, so another game gets a plain answer.
fn read_iso(path: &Path) -> Result<Vec<u8>, Error> {
    let mut disc = iso::Iso::open(path)
        .map_err(|e| err(Input::Iso, format!("Cannot read {}: {e}", path.display())))?
        .ok_or_else(|| err(Input::Iso, "This file isn't a disc image (.iso). Compressed images (.cso, .chd) need decompressing first."))?;
    let sfo = disc
        .read("PSP_GAME/PARAM.SFO")
        .map_err(io("Reading the disc"))?
        .ok_or_else(|| err(Input::Iso, "This disc image isn't a PSP game."))?;
    match iso::disc_id(&sfo) {
        Some(id) if id == DISC_ID => {}
        Some(id) => return Err(err(Input::Iso, format!("This is another game ({id}). Persona's US disc is ULUS-10432."))),
        None => return Err(err(Input::Iso, "This disc image isn't a PSP game.")),
    }
    disc.read("PSP_GAME/SYSDIR/EBOOT.BIN")
        .map_err(io("Reading the disc"))?
        .ok_or_else(|| err(Input::Iso, "The disc image has no EBOOT.BIN: the dump is incomplete."))
}

/// The ELF, from the ISO or from a PPSSPP-decrypted EBOOT given instead.
fn elf(iso_path: &Path, eboot: Option<&Path>) -> Result<Vec<u8>, Error> {
    let elf = match eboot {
        Some(p) => {
            read_iso(iso_path)?; // the game reads the ISO: it must be Persona's, whichever executable is used
            let mut b = std::fs::read(p).map_err(|e| err(Input::Eboot, format!("Cannot read {}: {e}", p.display())))?;
            if !b.starts_with(b"\x7fELF") {
                return Err(err(Input::Eboot, "This isn't a decrypted EBOOT: it should start with 7F 45 4C 46 (ELF)."));
            }
            // PPSSPP's dump has a few bytes past the ELF: keep the size the ELF itself ends at.
            let end = elf_end(&b).unwrap_or(b.len());
            b.truncate(end);
            b
        }
        None => {
            let container = read_iso(iso_path)?;
            eboot::decrypt(&container).map_err(|e| err(Input::Iso, format!("The disc's EBOOT.BIN: {e}.")))?
        }
    };
    let hash = format!("{:x}", Sha256::digest(&elf));
    if hash != ELF_SHA256 {
        let input = if eboot.is_some() { Input::Eboot } else { Input::Iso };
        return Err(err(input, "This executable isn't the one the port is built for (Persona, US, v1.00)."));
    }
    Ok(elf)
}

/// Where an ELF32 ends: the end of its section header table, or of its last segment.
fn elf_end(b: &[u8]) -> Option<usize> {
    let u16le = |at: usize| -> Option<usize> { Some(u16::from_le_bytes(b.get(at..at + 2)?.try_into().ok()?) as usize) };
    let u32le = |at: usize| -> Option<usize> { Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?) as usize) };
    let shoff = u32le(0x20)?;
    let end = shoff + u16le(0x2E)? * u16le(0x30)?;
    (shoff != 0 && end <= b.len()).then_some(end)
}

fn run(cmd: &mut Command, what: &str) -> Result<(), Error> {
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW: no console flashing up
    }
    let out = cmd.output().map_err(|e| err(Input::None, format!("{what}: cannot start: {e}")))?;
    if !out.status.success() {
        let text = String::from_utf8_lossy(&out.stderr);
        let tail: Vec<&str> = text.lines().rev().take(8).collect();
        let tail: Vec<&str> = tail.into_iter().rev().collect();
        return Err(err(Input::None, format!("{what} failed ({}):\n{}", out.status, tail.join("\n"))));
    }
    Ok(())
}

fn expand(args: &[String], vars: &[(&str, &Path)]) -> Vec<String> {
    args.iter()
        .map(|a| vars.iter().fold(a.clone(), |s, (k, v)| s.replace(k, &v.to_string_lossy())))
        .collect()
}

/// What every compile reads besides its own source: the command line, the headers (the kit's and the
/// generated ones) and the compiler itself (its size and first 64 KB). Folder paths are left out, as the setup
/// folder moves with the launcher.
fn cache_base(compile: &[String], setup: &Path, gen: &Path) -> Sha256 {
    let mut h = Sha256::new();
    for a in compile {
        h.update(a.as_bytes());
        h.update([0]);
    }
    let compiler = compile.first().map(|c| setup.join(c));
    if let Some(c) = compiler {
        use std::io::Read;
        h.update(std::fs::metadata(&c).map_or(0, |m| m.len()).to_le_bytes());
        let mut head = Vec::new();
        let _ = std::fs::File::open(&c).and_then(|f| f.take(64 << 10).read_to_end(&mut head));
        h.update(head);
    }
    let mut files = Vec::new();
    list_files(&setup.join("include"), &mut files);
    list_files(gen, &mut files);
    files.retain(|f| f.extension().is_some_and(|x| x == "h"));
    files.sort();
    for f in files {
        h.update(f.strip_prefix(setup).or_else(|_| f.strip_prefix(gen)).unwrap_or(&f).as_os_str().as_encoded_bytes());
        h.update([0]);
        h.update(std::fs::read(&f).unwrap_or_default());
    }
    h
}

fn list_files(dir: &Path, out: &mut Vec<PathBuf>) {
    for e in std::fs::read_dir(dir).into_iter().flatten().flatten() {
        match e.file_type() {
            Ok(t) if t.is_dir() => list_files(&e.path(), out),
            _ => out.push(e.path()),
        }
    }
}

/// The object cache's name for `src`: the base (`cache_base`) and the source, so new flags, headers, compiler
/// or code never reuse an old object.
fn cache_key(base: &Sha256, src: &Path) -> Option<String> {
    let mut h = base.clone();
    h.update(src.file_name()?.as_encoded_bytes());
    h.update([0]);
    h.update(std::fs::read(src).ok()?);
    Some(format!("{:x}", h.finalize()))
}

fn retry(mut f: impl FnMut() -> std::io::Result<()>) -> std::io::Result<()> {
    let start = std::time::Instant::now();
    loop {
        match f() {
            Err(_) if start.elapsed() < std::time::Duration::from_secs(10) => std::thread::sleep(std::time::Duration::from_millis(250)),
            r => return r,
        }
    }
}

fn copy_with_progress(from: &Path, to: &Path, progress: &dyn Fn(f64)) -> std::io::Result<()> {
    use std::io::{Read, Write};
    let total = std::fs::metadata(from)?.len().max(1);
    let mut r = std::fs::File::open(from)?;
    let mut w = std::fs::File::create(to)?;
    let mut buf = vec![0u8; 4 << 20];
    let mut done = 0u64;
    loop {
        let n = r.read(&mut buf)?;
        if n == 0 {
            break;
        }
        w.write_all(&buf[..n])?;
        done += n as u64;
        progress(done as f64 / total as f64);
    }
    w.sync_all()
}

/// Builds the game into `<home>/game`. `progress(label, fraction of the whole)`.
pub fn run_setup(home: &Path, iso_path: &Path, eboot: Option<&Path>, progress: &(dyn Fn(&str, f64) + Sync)) -> Result<(), Error> {
    let stage = home.join(".setup");
    let _ = std::fs::remove_dir_all(&stage);
    let result = build(home, &stage, iso_path, eboot, progress);
    let _ = std::fs::remove_dir_all(&stage);
    result
}

/// Whether `iso` is the disc image kept in the current `game/` folder (`home::saved_iso`).
fn is_kept_iso(game: &Path, iso: &Path) -> bool {
    match (std::fs::canonicalize(game.join("Persona.iso")), std::fs::canonicalize(iso)) {
        (Ok(a), Ok(b)) => a == b,
        _ => false,
    }
}

fn build(home: &Path, stage: &Path, iso_path: &Path, eboot: Option<&Path>, progress: &(dyn Fn(&str, f64) + Sync)) -> Result<(), Error> {
    let setup = setup_dir();
    let build: Build = std::fs::read(setup.join("build.json"))
        .ok()
        .and_then(|b| serde_json::from_slice(&b).ok())
        .ok_or_else(|| err(Input::None, "The launcher's setup folder is missing or damaged: download the launcher again."))?;

    progress("Checking your copy of the game", 0.0);
    let elf_bytes = elf(iso_path, eboot)?;
    let gen = stage.join("generated");
    let out = stage.join("game");
    std::fs::create_dir_all(&gen).map_err(io("Creating the setup folder"))?;
    std::fs::create_dir_all(&out).map_err(io("Creating the setup folder"))?;
    std::fs::write(stage.join("EBOOT.elf"), &elf_bytes).map_err(io("Writing the decrypted executable"))?;

    progress("Recompiling the game's code into C", 0.03);
    let recomp = setup.join(if cfg!(windows) { "allegrexrecomp.exe" } else { "allegrexrecomp" });
    // allegrexrecomp is a C program and gets its arguments in the ANSI code page: relative paths, from the
    // staging folder, keep a home with other characters in it working.
    run(Command::new(&recomp).current_dir(stage).args(["emit", "EBOOT.elf", "generated", "persona", "--base", BASE]), "Recompiling")?;
    run(Command::new(&recomp).current_dir(stage).args(["relocate", "EBOOT.elf", BASE, "game/EBOOT.reloc.prx"]), "Relocating")?;

    let mut sources: Vec<PathBuf> = std::fs::read_dir(&gen)
        .map_err(io("Reading the generated code"))?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().is_some_and(|x| x == "c"))
        .collect();
    sources.sort();
    if sources.is_empty() {
        return Err(err(Input::None, "Recompiling wrote no code."));
    }

    // Compile: one file per core; the biggest first, so no core is left with a long file at the end.
    sources.sort_by_key(|p| std::cmp::Reverse(std::fs::metadata(p).map(|m| m.len()).unwrap_or(0)));
    let total = sources.len();
    let next = AtomicUsize::new(0);
    let done = AtomicUsize::new(0);
    let failure: Mutex<Option<Error>> = Mutex::new(None);
    let cache = home.join(".objcache");
    // The bundled compiler's own cache (its C runtime, built once), kept with the launcher's data.
    let zig_cache = home.join(".zigcache");
    let _ = std::fs::create_dir_all(&cache);
    let used: Mutex<Vec<PathBuf>> = Mutex::new(Vec::new());
    let base = cache_base(&build.compile, &setup, &gen);
    let cores = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(4);
    std::thread::scope(|s| {
        for _ in 0..cores.min(total) {
            s.spawn(|| loop {
                if failure.lock().unwrap().is_some() {
                    return;
                }
                let i = next.fetch_add(1, Ordering::SeqCst);
                let Some(src) = sources.get(i) else { return };
                let obj = src.with_extension("o");
                let args = expand(&build.compile, &[("{setup}", &setup), ("{gen}", &gen), ("{src}", src), ("{obj}", &obj)]);
                // A setup run again (a new launcher, a stopped run) reuses objects of unchanged code.
                let cached = cache_key(&base, src).map(|k| cache.join(k + ".o"));
                if let Some(c) = cached.as_ref().filter(|c| std::fs::copy(c, &obj).is_ok()) {
                    used.lock().unwrap().push(c.clone());
                } else {
                    let mut cmd = Command::new(setup.join(&args[0]));
                    cmd.args(&args[1..]).env("ZIG_GLOBAL_CACHE_DIR", &zig_cache).env("ZIG_LOCAL_CACHE_DIR", &zig_cache);
                    if let Err(e) = run(&mut cmd, "Compiling") {
                        failure.lock().unwrap().get_or_insert(e);
                        return;
                    }
                    if let Some(c) = cached {
                        // whole or not at all: a stopped copy must not become a cached object
                        let part = c.with_extension(format!("{i}.part"));
                        if std::fs::copy(&obj, &part).is_ok() && std::fs::rename(&part, &c).is_ok() {
                            used.lock().unwrap().push(c);
                        } else {
                            let _ = std::fs::remove_file(&part);
                        }
                    }
                }
                let n = done.fetch_add(1, Ordering::SeqCst) + 1;
                progress(&format!("Building the game on this PC ({n} of {total})"), 0.05 + 0.80 * n as f64 / total as f64);
            });
        }
    });
    if let Some(e) = failure.into_inner().unwrap() {
        return Err(e);
    }
    // Only this build's objects stay cached.
    let used = used.into_inner().unwrap();
    if let Ok(entries) = std::fs::read_dir(&cache) {
        for e in entries.flatten() {
            if !used.contains(&e.path()) {
                let _ = std::fs::remove_file(e.path());
            }
        }
    }

    progress("Linking the game", 0.86);
    let exe = out.join(crate::GAME_EXE);
    let mut args = Vec::new();
    for a in &build.link {
        if a == "{objs}" {
            // A response file: every object on the command line would pass Windows' 32K limit.
            let list: String = sources
                .iter()
                .map(|s| format!("\"{}\"\n", s.with_extension("o").to_string_lossy().replace('\\', "/")))
                .collect();
            let rsp = stage.join("objects.rsp");
            std::fs::write(&rsp, list).map_err(io("Writing the object list"))?;
            args.push(format!("@{}", rsp.to_string_lossy()));
        } else {
            args.extend(expand(std::slice::from_ref(a), &[("{setup}", &setup), ("{out}", &exe)]));
        }
    }
    let mut cmd = Command::new(setup.join(&args[0]));
    cmd.args(&args[1..]).env("ZIG_GLOBAL_CACHE_DIR", &zig_cache).env("ZIG_LOCAL_CACHE_DIR", &zig_cache);
    run(&mut cmd, "Linking")?;
    for f in expand(&build.copy, &[("{setup}", &setup)]) {
        let f = PathBuf::from(f);
        let name = f.file_name().ok_or_else(|| err(Input::None, "The launcher's setup folder is damaged."))?;
        std::fs::copy(&f, out.join(name)).map_err(io("Copying the game's libraries"))?;
    }

    // Building again from the copy an earlier setup kept (after an update): it moves into the new game below
    // instead of being copied, which would write 0.8 GB again and need room for both.
    let game = home::game_dir(home);
    let kept = is_kept_iso(&game, iso_path);
    if !kept {
        progress("Copying your disc image", 0.88);
        copy_with_progress(iso_path, &out.join("Persona.iso"), &|f| progress("Copying your disc image", 0.88 + 0.11 * f))
            .map_err(io("Copying the disc image"))?;
    }
    std::fs::write(out.join("version.txt"), env!("CARGO_PKG_VERSION")).map_err(io("Finishing setup"))?;

    // Swap the new game in whole; saves and settings live outside `game/` and are never touched.
    let old = home.join("game.old");
    let _ = std::fs::remove_dir_all(&old);
    // a virus scanner may hold the new or the old program for a moment
    if game.exists() {
        retry(|| std::fs::rename(&game, &old)).map_err(io("Replacing the old game (is it running?)"))?;
    }
    let (old_iso, new_iso) = (old.join("Persona.iso"), out.join("Persona.iso"));
    if kept {
        if let Err(e) = retry(|| std::fs::rename(&old_iso, &new_iso)) {
            let _ = std::fs::rename(&old, &game);
            return Err(io("Moving your disc image to the new game")(e));
        }
    }
    if let Err(e) = retry(|| std::fs::rename(&out, &game)) {
        if kept {
            let _ = std::fs::rename(&new_iso, &old_iso);
        }
        let _ = std::fs::rename(&old, &game);
        return Err(io("Putting the game in place")(e));
    }
    let _ = std::fs::remove_dir_all(&old);
    progress("Ready to play", 1.0);
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_the_kept_disc_image_counts_as_kept() {
        let dir = std::env::temp_dir().join(format!("persona-kept-{}", std::process::id()));
        let game = dir.join("game");
        std::fs::create_dir_all(&game).unwrap();
        std::fs::write(game.join("Persona.iso"), b"iso").unwrap();
        std::fs::write(dir.join("other.iso"), b"iso").unwrap();
        assert!(is_kept_iso(&game, &game.join("Persona.iso")));
        assert!(is_kept_iso(&game, &dir.join("game/../game/Persona.iso")));
        assert!(!is_kept_iso(&game, &dir.join("other.iso")));
        assert!(!is_kept_iso(&dir.join("nowhere"), &dir.join("other.iso")));
        std::fs::remove_dir_all(&dir).unwrap();
    }

    #[test]
    fn expands_placeholders() {
        let a = expand(&["-I{setup}/include".into(), "{src}".into()], &[("{setup}", Path::new("S")), ("{src}", Path::new("a.c"))]);
        assert_eq!(a, ["-IS/include", "a.c"]);
    }

    #[test]
    fn a_changed_header_or_flag_is_a_new_cache_key() {
        let dir = std::env::temp_dir().join(format!("persona cache key_{}", std::process::id()));
        let (setup, gen) = (dir.join("setup"), dir.join("gen"));
        std::fs::create_dir_all(setup.join("include").join("psprecomp")).unwrap();
        std::fs::create_dir_all(&gen).unwrap();
        std::fs::write(setup.join("include").join("psprecomp").join("cpu.h"), "int a;").unwrap();
        std::fs::write(gen.join("f.c"), "int f;").unwrap();
        let flags = vec!["zig/zig.exe".to_string(), "-O3".to_string()];
        let key = |flags: &[String]| cache_key(&cache_base(flags, &setup, &gen), &gen.join("f.c")).unwrap();
        let first = key(&flags);
        assert_eq!(key(&flags), first, "the same inputs, the same key");
        std::fs::write(setup.join("include").join("psprecomp").join("cpu.h"), "long a;").unwrap();
        let header = key(&flags);
        assert_ne!(header, first);
        assert_ne!(key(&["zig/zig.exe".to_string(), "-O2".to_string()]), header);
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn elf_end_reads_the_section_table() {
        let mut b = vec![0u8; 0x200];
        b[..4].copy_from_slice(b"\x7fELF");
        b[0x20..0x24].copy_from_slice(&0x100u32.to_le_bytes());
        b[0x2E..0x30].copy_from_slice(&0x28u16.to_le_bytes());
        b[0x30..0x32].copy_from_slice(&2u16.to_le_bytes());
        assert_eq!(elf_end(&b), Some(0x150));
    }
}
