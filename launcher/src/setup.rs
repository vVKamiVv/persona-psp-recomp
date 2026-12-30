//! First-run setup: builds the game on this PC from the player's own ISO. Nothing from the game is
//! downloaded or shipped; every step works on the player's copy.
//!
//! 1. Read `PSP_GAME/PARAM.SFO` from the ISO and check the disc is ULUS-10432.
//! 2. Decrypt `PSP_GAME/SYSDIR/EBOOT.BIN` (`eboot.rs`) and check the ELF is the one the port knows.
//! 3. `allegrexrecomp emit` turns it into C; `allegrexrecomp relocate` writes the image the game loads.
//! 4. The bundled C compiler builds the C, one file per core at a time, and links it with the port's
//!    own code (prebuilt beside the launcher) into `persona.exe`.
//! 5. The ISO is copied in, since the game reads its data from it, or moved over from the old game when building
//!    again from the copy kept there.
//!
//! Mods that change the EBOOT's code or the whole disc are applied before step 3 (`apply_mods`): xdelta patches
//! (`xdelta.rs`) to the disc image, which becomes `Persona.modded.iso` beside the player's own, then to the
//! decrypted EBOOT. `game/mods.txt` records which, so turning such a mod on or off builds the game again. EBOOT
//! mods are each applied to the EBOOT they were made for and combined (`merge`): where two change the same part of
//! the code, the one higher in Mods keeps it, and `game/mod-conflicts.txt` says so.
//!
//! Compiled objects are kept in `<home>/.objcache/`, named by a hash of the code and the flags, so a setup
//! run again only compiles what changed; the compiler's own cache is `<home>/.zigcache/`. Everything else is
//! written to `<home>/.setup/` and moved into `<home>/game/` only when every step succeeded; the staging folder is
//! removed on failure too.
//!
//! The compiler's command lines come from `setup/build.json` beside the launcher, written by
//! scripts/setup-kit.ps1 (Windows) or setup-kit.sh with the flags the port's own build uses:
//! `{"compile": [...], "link": [...], "copy": [...]}`, where `copy` (Linux and macOS) lists files put
//! beside the program, `{setup}` is that folder, `{src}`/`{obj}` a file's source and object, `{gen}` the folder of generated C, `{objs}` every object (expanded to one
//! argument each) and `{out}` the program.

use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;

use crate::{eboot, home, iso, mods, xdelta};

/// The disc image a mod patched, in `game/` beside the player's own, which stays for building again.
pub const MODDED_ISO: &str = "Persona.modded.iso";
/// Where EBOOT mods built in changed the same part of the code: "winner<TAB>loser" a line (`Conflict`).
pub const CONFLICTS: &str = "mod-conflicts.txt";

pub const DISC_ID: &str = "ULUS10432";
/// SHA-256 of the decrypted ELF of ULUS-10432 v1.00, the only executable the port is tested with.
const ELF_SHA256: &str = "260691d0d0a0f797c71957f11cdbc62666c5f877ec139b2e742ff4c426c03926";
/// Where the recompiled code is loaded; must match the port's own build (docs/building.md, Build).
const BASE: &str = "0x08804000";
/// The size of the image `relocate` writes, which the game checks at start (src/main.c IMAGE_SIZE).
const IMAGE_SIZE: u64 = 0x0051_484C;
/// The disc image a mod's patch may write: far above Persona's (0.8 GB) with music added.
const MAX_ISO: u64 = 4 << 30;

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

/// The decrypted EBOOT, from the ISO or from a PPSSPP-decrypted EBOOT given instead, whole as PPSSPP dumps it
/// (a few bytes past the ELF, which mods' EBOOT patches are made against); its ELF is checked.
fn elf(iso_path: &Path, eboot: Option<&Path>) -> Result<Vec<u8>, Error> {
    let whole = match eboot {
        Some(p) => {
            read_iso(iso_path)?; // the game reads the ISO: it must be Persona's, whichever executable is used
            let b = std::fs::read(p).map_err(|e| err(Input::Eboot, format!("Cannot read {}: {e}", p.display())))?;
            if !b.starts_with(b"\x7fELF") {
                return Err(err(Input::Eboot, "This isn't a decrypted EBOOT: it should start with 7F 45 4C 46 (ELF)."));
            }
            b
        }
        None => {
            let container = read_iso(iso_path)?;
            eboot::decrypt_whole(&container).map_err(|e| err(Input::Iso, format!("The disc's EBOOT.BIN: {e}.")))?
        }
    };
    let end = elf_end(&whole).unwrap_or(whole.len()).min(whole.len());
    let hash = format!("{:x}", Sha256::digest(&whole[..end]));
    if hash != ELF_SHA256 {
        let input = if eboot.is_some() { Input::Eboot } else { Input::Iso };
        return Err(err(input, "This executable isn't the one the port is built for (Persona, US, v1.00)."));
    }
    Ok(whole)
}

/// The C `allegrexrecomp emit` wrote holds two strings from the ELF, both inside comments: the module name
/// (" * Module: name" in every file's header) and the import library names ("/* lib :: NID 0x… */" in
/// persona_imports.c). A patched EBOOT could close the comment with either and add C of its own, so after a
/// build with mods every line that can hold them must have exactly the form emit gives it.
fn generated_plain(gen: &Path) -> std::io::Result<bool> {
    use std::io::BufRead;
    // runs of exactly eight upper-case hex digits (emit's %08X) become '#', other digit runs '9' ("0x" too)
    fn shape(line: &str) -> String {
        let (mut out, mut run) = (String::new(), String::new());
        for c in line.chars().chain(std::iter::once('\0')) {
            if c.is_ascii_digit() || ('A'..='F').contains(&c) {
                run.push(c);
                continue;
            }
            if run.len() == 8 {
                out.push('#');
            } else if !run.is_empty() && run.chars().all(|c| c.is_ascii_digit()) {
                out.push('9');
            } else {
                out.push_str(&run);
            }
            run.clear();
            if c != '\0' {
                out.push(c);
            }
        }
        out
    }
    let plain = |n: &str, max: usize| (1..=max).contains(&n.len()) && n.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_');
    let module = |n: &str| n == "(unknown)" || plain(&n.replace(['.', '-'], "_"), 28);
    for entry in std::fs::read_dir(gen)? {
        let path = entry?.path();
        let file = std::io::BufReader::new(std::fs::File::open(&path)?);
        if path.file_name().is_some_and(|n| n == "persona_imports.c") {
            let mut body = false;
            for line in file.lines() {
                let line = line?;
                if !body {
                    body = line == "#include <psprecomp/hle.h>";
                    continue;
                }
                let nid = line.strip_prefix("/* ").and_then(|l| l.strip_suffix(" */")).and_then(|l| l.split_once(" :: NID 0x"));
                let ok = match nid {
                    Some((lib, id)) => plain(lib, 31) && shape(id) == "#",
                    None => matches!(
                        shape(&line).as_str(),
                        "" | "/* not present in the import table */"
                            | "void psp_import_#(void) { PSP_ENTER(9x#u); psp_hle_call(9x#u); }"
                            | "void psp_import_#(void) { psp_unimplemented(9x#u, \"unlisted import\"); }"
                    ),
                };
                if !ok {
                    return Ok(false);
                }
            }
            if !body {
                return Ok(false);
            }
            continue;
        }
        // the header is at the top; a module name, at most 28 bytes, can't hold the 50-byte line that follows it
        let head: Vec<String> = file.lines().take(8).collect::<Result<_, _>>()?;
        for (i, line) in head.iter().enumerate() {
            let Some(rest) = line.strip_prefix(" * Module: ") else { continue };
            let ok = match rest.split_once("   --   unit ") {
                Some((name, unit)) => module(name) && shape(unit) == "9 of 9, functions 9..9 of 9.",
                None => {
                    module(rest)
                        && head.get(i + 1).is_some_and(|n| shape(n) == " * 9 recompiled functions, 9 imported firmware calls.")
                }
            };
            if !ok {
                return Ok(false);
            }
        }
    }
    Ok(true)
}

/// A patched disc image holds the whole volume its descriptor names: a patch cut short at a window's end
/// otherwise leaves a short image that still applied cleanly.
fn iso_whole(path: &Path) -> bool {
    use std::io::{Read, Seek, SeekFrom};
    let mut pvd = [0u8; 132];
    let read = std::fs::File::open(path).and_then(|mut f| {
        f.seek(SeekFrom::Start(16 * 2048))?;
        f.read_exact(&mut pvd)?;
        f.metadata()
    });
    let Ok(meta) = read else { return false };
    let blocks = u32::from_le_bytes([pvd[80], pvd[81], pvd[82], pvd[83]]) as u64;
    let block = u16::from_le_bytes([pvd[128], pvd[129]]) as u64;
    &pvd[1..6] == b"CD001" && meta.len() >= blocks * block
}

/// The EBOOT of a disc image a mod patched: decrypted already, as such mods often leave it, or encrypted.
fn modded_eboot(iso: &Path) -> Result<Vec<u8>, Error> {
    let b = read_iso(iso).map_err(|e| err(Input::None, format!("The modded disc image: {e}")))?;
    if b.starts_with(b"\x7fELF") {
        return Ok(b);
    }
    eboot::decrypt_whole(&b).map_err(|e| err(Input::None, format!("The modded disc's EBOOT.BIN: {e}.")))
}

/// Applies the mods' build-time patches (`mods::build_patches`): the disc's first, since EBOOT patches may be made
/// for a modded disc's EBOOT, then the EBOOT's. An EBOOT patch may be made for the decrypted EBOOT (PPSSPP's dump) or
/// for the disc's EBOOT.BIN as it is, encrypted (as GameBanana's are: extracted from the disc, patched, put back);
/// the second is tried while the EBOOT is still the disc's. A patch made for another file (another region, another
/// mod) is passed over; a mod none of whose patches fit stops the setup, since the player
/// would otherwise play without it. Returns the EBOOT, whole, the modded disc image, if any, and where two EBOOT mods
/// changed the same part of the code.
fn apply_mods(
    stage: &Path,
    iso_path: &Path,
    whole: Vec<u8>,
    patches: &[mods::BuildPatch],
    progress: &(dyn Fn(&str, f64) + Sync),
) -> Result<(Vec<u8>, Option<PathBuf>, Vec<Conflict>), Error> {
    use std::io::{BufReader, BufWriter, Cursor, Write};
    // A mod counts as applied when any of its patches fits: mods ship alternatives, of either kind (a region's
    // patch each, or Music Restoration's full disc patch beside an EBOOT patch that updates an older install).
    let mut fitted: Vec<&str> = Vec::new();
    let refused = |p: &mods::BuildPatch, e: xdelta::Error| {
        let file = p.path.file_name().unwrap_or_default().to_string_lossy();
        err(Input::None, format!("The mod “{}” can't be applied ({file}: {e}).", p.mod_name))
    };
    let open = |p: &Path| std::fs::File::open(p).map(BufReader::new).map_err(io("Reading a mod"));
    let mut modded: Option<PathBuf> = None;
    // disc patches that didn't fit the image an earlier disc mod left: (this mod, that one)
    let mut after: Vec<(&str, &str)> = Vec::new();
    for (k, p) in patches.iter().filter(|p| p.kind == mods::Kind::Iso).enumerate() {
        progress(&format!("Applying “{}” to your disc image", p.mod_name), 0.01);
        let from = modded.clone().unwrap_or_else(|| iso_path.to_path_buf());
        let to = stage.join(format!("modded{k}.iso"));
        let mut out = BufWriter::new(std::fs::File::create(&to).map_err(io("Writing the modded disc image"))?);
        let mut src = std::fs::File::open(&from).map_err(io("Reading the disc image"))?;
        let r = xdelta::apply(&mut src, &mut open(&p.path)?, &mut out, MAX_ISO).and_then(|_| out.flush().map_err(Into::into));
        drop(out);
        match r {
            Ok(()) => {
                if !iso_whole(&to) {
                    let _ = std::fs::remove_file(&to);
                    return Err(refused(p, xdelta::Error::Bad));
                }
                if let Some(old) = modded.replace(to) {
                    let _ = std::fs::remove_file(old);
                }
                fitted.push(&p.mod_name);
            }
            Err(xdelta::Error::Checksum | xdelta::Error::Bad) => {
                let _ = std::fs::remove_file(&to);
                if let Some(first) = fitted.first() {
                    after.push((&p.mod_name, *first));
                }
            }
            Err(e) => return Err(refused(p, e)),
        }
    }
    // EBOOT patches: each mod's applied on its own to the EBOOT it was made for, so that two mods made for the same
    // EBOOT both fit; their changes are combined after (`merge`). With a disc mod on, the EBOOT it brings is tried
    // first (decrypted, then as it is), as an EBOOT mod's variant for it is the one to use; then the disc's own.
    let container = read_iso(iso_path).ok().filter(|b| b.starts_with(b"~PSP"));
    let disc = match &modded {
        Some(iso) => Some((modded_eboot(iso)?, read_iso(iso).ok().filter(|b| b.starts_with(b"~PSP")))),
        None => None,
    };
    let mut sources: Vec<&[u8]> = Vec::new();
    if let Some((elf, c)) = &disc {
        sources.push(elf);
        sources.extend(c.as_deref());
    }
    sources.push(&whole);
    sources.extend(container.as_deref());
    // a mod's place in the player's order: the first wins a part two change
    let rank = |name: &str| patches.iter().position(|p| p.mod_name == name).unwrap_or(usize::MAX);
    // each mod's EBOOT, decrypted, with its rank
    let mut entries: Vec<Entry> = Vec::new();
    if let Some((elf, _)) = &disc {
        if *elf != whole {
            let names: Vec<&str> = patches.iter().filter(|p| p.kind == mods::Kind::Iso && fitted.contains(&p.mod_name.as_str())).map(|p| p.mod_name.as_str()).collect();
            let rank = names.iter().map(|n| rank(n)).min().unwrap_or(usize::MAX);
            entries.push(Entry { names: names.iter().map(|n| n.to_string()).collect(), rank, elf: elf.clone() });
        }
    }
    let apply = |p: &mods::BuildPatch, src: &[u8]| -> Result<Option<Vec<u8>>, Error> {
        let mut o = Vec::new();
        match xdelta::apply(&mut Cursor::new(src), &mut open(&p.path)?, &mut o, 64 << 20) {
            Ok(_) => {}
            Err(xdelta::Error::Checksum | xdelta::Error::Bad) => return Ok(None),
            Err(e) => return Err(refused(p, e)),
        }
        let elf = if o.starts_with(b"~PSP") { eboot::decrypt_whole(&o).map_err(|_| refused(p, xdelta::Error::Bad))? } else { o };
        if elf.starts_with(b"\x7fELF") { Ok(Some(elf)) } else { Err(refused(p, xdelta::Error::Bad)) }
    };
    let mut done: Vec<&str> = Vec::new();
    for name in patches.iter().filter(|p| p.kind == mods::Kind::Eboot).map(|p| p.mod_name.as_str()) {
        if done.contains(&name) {
            continue;
        }
        done.push(name);
        progress(&format!("Applying “{name}” to the game's code"), 0.02);
        let own: Vec<&mods::BuildPatch> = patches.iter().filter(|p| p.kind == mods::Kind::Eboot && p.mod_name == name).collect();
        // the first of its patches to fit, the sources in the order above; the rest are its alternatives, or a
        // follow-up made for its own first one, which goes on top of it
        let mut first = None;
        'find: for src in &sources {
            for (i, p) in own.iter().enumerate() {
                if let Some(elf) = apply(p, src)? {
                    first = Some((i, elf));
                    break 'find;
                }
            }
        }
        let Some((i, mut elf)) = first else { continue };
        for (k, p) in own.iter().enumerate() {
            if k != i {
                if let Some(next) = apply(p, &elf)? {
                    elf = next;
                }
            }
        }
        entries.push(Entry { names: vec![name.to_string()], rank: rank(name), elf });
        fitted.push(name);
    }
    entries.sort_by_key(|e| e.rank);
    // compared up to the ELF's end: what follows it differs with how the EBOOT was decrypted, and the build cuts it off
    let program = |b: &[u8]| b[..elf_end(b).unwrap_or(b.len()).min(b.len())].to_vec();
    let whole = program(&whole);
    let entries: Vec<(String, Vec<u8>)> = entries.into_iter().map(|e| (e.names.join(" + "), program(&e.elf))).collect();
    let (whole, conflicts) = merge(&whole, &entries).map_err(|name| {
        err(Input::None, format!("“{name}” changes the size of the game's EBOOT, so it can't be combined with another EBOOT mod: switch one of them off in Mods."))
    })?;
    if let Some(p) = patches.iter().find(|p| !fitted.contains(&p.mod_name.as_str())) {
        let what = if p.kind == mods::Kind::Iso { "disc image" } else { "EBOOT" };
        if let Some((_, first)) = after.iter().find(|(m, _)| *m == p.mod_name) {
            return Err(err(
                Input::None,
                format!(
                    "The mod “{}” doesn't fit your disc image once “{first}” has changed it: both may change the whole disc image, which can't be combined. Switch one of them off in Mods.",
                    p.mod_name
                ),
            ));
        }
        return Err(err(
            Input::None,
            format!(
                "The mod “{}” was made for another copy of the {what} than yours: in Mods, pick another of its patches if it offers several, or switch it off.",
                p.mod_name
            ),
        ));
    }
    Ok((whole, modded, conflicts))
}

/// Two EBOOT mods (or a disc mod's EBOOT) that change the same part of the game's code: `winner`, higher in Mods,
/// keeps it, and that part of `loser`'s change is left out.
#[derive(Clone, Debug, PartialEq)]
pub struct Conflict {
    pub winner: String,
    pub loser: String,
}

/// One mod's EBOOT, decrypted (or the disc mods' EBOOT, `names` holding them all), and its place in the Mods order.
struct Entry {
    names: Vec<String>,
    rank: usize,
    elf: Vec<u8>,
}

/// Changed bytes this close together count as one change: an instruction rewritten keeps some of its bytes, and a
/// patch's half kept beside another's half would be neither.
const GAP: usize = 16;

/// Combines mods' EBOOTs, each made from `original`, in their order: a change is taken unless an earlier mod changed
/// any of the same bytes otherwise, in which case the earlier one's stays and the pair is a `Conflict`. A lone EBOOT is
/// taken as it is; one of another size than the original can't be combined (Err: its mod).
fn merge(original: &[u8], entries: &[(String, Vec<u8>)]) -> Result<(Vec<u8>, Vec<Conflict>), String> {
    match entries {
        [] => return Ok((original.to_vec(), Vec::new())),
        [(_, one)] => return Ok((one.clone(), Vec::new())),
        _ => {}
    }
    if let Some((name, _)) = entries.iter().find(|(_, e)| e.len() != original.len()) {
        return Err(name.clone());
    }
    const FREE: usize = usize::MAX;
    let mut out = original.to_vec();
    // which mod a byte belongs to: every byte of one of its changes, the unchanged ones between included
    let mut owner = vec![FREE; original.len()];
    let mut conflicts: Vec<Conflict> = Vec::new();
    for (i, (name, e)) in entries.iter().enumerate() {
        let mut k = 0;
        while k < e.len() {
            if e[k] == original[k] {
                k += 1;
                continue;
            }
            // one change: from here to the last changed byte with no gap of GAP unchanged ones after it
            let start = k;
            let mut end = k + 1;
            let mut j = end;
            while j < e.len() && j - end < GAP {
                if e[j] != original[j] {
                    end = j + 1;
                }
                j += 1;
            }
            k = end;
            // an earlier mod's bytes it would differ from, in the change or less than GAP from it (two mods' halves of
            // one instruction): that mod keeps them, and this change is left out
            let near = start.saturating_sub(GAP - 1)..(end + GAP - 1).min(e.len());
            if let Some(x) = near.clone().find(|&x| owner[x] != FREE && owner[x] != i && out[x] != e[x]) {
                let c = Conflict { winner: entries[owner[x]].0.clone(), loser: name.clone() };
                if !conflicts.contains(&c) {
                    conflicts.push(c);
                }
                continue;
            }
            for x in start..end {
                // a byte an earlier mod already set the same stays that mod's, so a clash later names it
                if owner[x] == FREE {
                    out[x] = e[x];
                    owner[x] = i;
                }
            }
        }
    }
    Ok((out, conflicts))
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
    // shortcut: one setup per launcher process (a reloaded page can ask again while one runs); two processes on one
    // home (`--prepare` beside an open launcher) aren't kept apart, which would need a lock file
    static RUNNING: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
    if RUNNING.swap(true, std::sync::atomic::Ordering::SeqCst) {
        return Err(err(Input::None, "The game is being built already: wait for that build to finish."));
    }
    struct Done;
    impl Drop for Done {
        fn drop(&mut self) {
            RUNNING.store(false, std::sync::atomic::Ordering::SeqCst);
        }
    }
    let _done = Done;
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
    let whole = elf(iso_path, eboot)?;
    let gen = stage.join("generated");
    let out = stage.join("game");
    std::fs::create_dir_all(&gen).map_err(io("Creating the setup folder"))?;
    std::fs::create_dir_all(&out).map_err(io("Creating the setup folder"))?;
    let patches = home::built_mods(home);
    // taken now: a patch changed while the game builds is then found changed afterwards
    let fingerprint = mods::fingerprint(home, &patches);
    let (mut elf_bytes, modded, conflicts) =
        if patches.is_empty() { (whole, None, Vec::new()) } else { apply_mods(stage, iso_path, whole, &patches, progress)? };
    let end = elf_end(&elf_bytes).unwrap_or(elf_bytes.len()).min(elf_bytes.len());
    elf_bytes.truncate(end);
    std::fs::write(stage.join("EBOOT.elf"), &elf_bytes).map_err(io("Writing the decrypted executable"))?;

    progress("Recompiling the game's code into C", 0.03);
    let recomp = setup.join(if cfg!(windows) { "allegrexrecomp.exe" } else { "allegrexrecomp" });
    // allegrexrecomp is a C program and gets its arguments in the ANSI code page: relative paths, from the
    // staging folder, keep a home with other characters in it working.
    run(Command::new(&recomp).current_dir(stage).args(["emit", "EBOOT.elf", "generated", "persona", "--base", BASE]), "Recompiling")?;
    if !patches.is_empty() && !generated_plain(&gen).map_err(io("Reading the generated code"))? {
        return Err(err(Input::None, "An EBOOT mod changes the game's module or import names in a way the port can't build safely: switch it off in Mods."));
    }
    run(Command::new(&recomp).current_dir(stage).args(["relocate", "EBOOT.elf", BASE, "game/EBOOT.reloc.prx"]), "Relocating")?;
    if std::fs::metadata(out.join("EBOOT.reloc.prx")).map(|m| m.len()).ok() != Some(IMAGE_SIZE) {
        return Err(err(Input::None, "An EBOOT mod changes the size of the game's code, which the port can't run: switch it off in Mods."));
    }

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
    if let Some(m) = &modded {
        std::fs::rename(m, out.join(MODDED_ISO)).map_err(io("Keeping the modded disc image"))?;
    }
    std::fs::write(out.join("mods.txt"), fingerprint).map_err(io("Finishing setup"))?;
    if !conflicts.is_empty() {
        let lines: String = conflicts.iter().map(|c| format!("{}\t{}\n", c.winner, c.loser)).collect();
        std::fs::write(out.join(CONFLICTS), lines).map_err(io("Finishing setup"))?;
    }
    std::fs::write(out.join("version.txt"), env!("CARGO_PKG_VERSION")).map_err(io("Finishing setup"))?;

    swap(home, &out, kept)?;
    progress("Ready to play", 1.0);
    Ok(())
}

/// Swaps the new game (`out`) in whole for `game/`; saves and settings live outside `game/` and are never touched.
/// With `kept`, the old game's disc image (the player's only copy, maybe) moves to the new one, and back on failure.
fn swap(home: &Path, out: &Path, kept: bool) -> Result<(), Error> {
    let game = home::game_dir(home);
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
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_failed_swap_keeps_the_disc_image_and_the_old_game() {
        let home = std::env::temp_dir().join(format!("persona-swap-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&home);
        let game = home::game_dir(&home);
        std::fs::create_dir_all(&game).unwrap();
        std::fs::write(game.join("Persona.iso"), b"the player's disc").unwrap();
        std::fs::write(game.join("persona.exe"), b"old").unwrap();
        // the new game's folder is gone, so moving the disc image into it fails: the old game comes back whole
        let out = home.join("missing");
        std::fs::create_dir_all(&out).unwrap();
        std::fs::remove_dir(&out).unwrap();
        assert!(swap(&home, &out, true).is_err());
        assert_eq!(std::fs::read(game.join("Persona.iso")).unwrap(), b"the player's disc");
        assert_eq!(std::fs::read(game.join("persona.exe")).unwrap(), b"old");

        let out = home.join("new");
        std::fs::create_dir_all(&out).unwrap();
        std::fs::write(out.join("persona.exe"), b"new").unwrap();
        swap(&home, &out, true).unwrap();
        assert_eq!(std::fs::read(game.join("Persona.iso")).unwrap(), b"the player's disc");
        assert_eq!(std::fs::read(game.join("persona.exe")).unwrap(), b"new");
        assert!(!home.join("game.old").exists());
        let _ = std::fs::remove_dir_all(&home);
    }

    #[test]
    fn eboot_mods_are_combined_and_the_higher_keeps_a_clash() {
        let original = vec![0u8; 200];
        let with = |changes: &[(usize, u8)]| {
            let mut v = original.clone();
            for &(at, b) in changes {
                v[at] = b;
            }
            v
        };
        let a = ("A".to_string(), with(&[(10, 1), (12, 1), (100, 7)]));
        let b = ("B".to_string(), with(&[(150, 2), (100, 7)]));
        let (out, c) = merge(&original, &[a.clone(), b.clone()]).unwrap();
        assert_eq!((out[10], out[12], out[100], out[150]), (1, 1, 7, 2), "both, and the same change twice is no clash");
        assert!(c.is_empty());

        // C rewrites bytes 11 and 13: inside A's change at 10..13, so all of that change of C's is left out
        let cc = ("C".to_string(), with(&[(11, 9), (13, 9), (180, 3)]));
        let (out, c) = merge(&original, &[a.clone(), cc.clone()]).unwrap();
        assert_eq!((out[10], out[11], out[12], out[13], out[180]), (1, 0, 1, 0, 3), "A keeps its part; C's other change stays");
        assert_eq!(c, [Conflict { winner: "A".into(), loser: "C".into() }]);
        // the player puts C first: C keeps it
        let (out, c) = merge(&original, &[cc, a.clone()]).unwrap();
        assert_eq!((out[10], out[11], out[12], out[13], out[100]), (0, 9, 0, 9, 7));
        assert_eq!(c, [Conflict { winner: "C".into(), loser: "A".into() }]);

        // inside another's change (A's 10..13), and half of the same instruction (12 and 14): both clash
        let inside = ("B".to_string(), with(&[(11, 9)]));
        let (out, c) = merge(&original, &[a.clone(), inside]).unwrap();
        assert_eq!((out[11], c.len()), (0, 1));
        let half = ("D".to_string(), with(&[(14, 9)]));
        let (out, c) = merge(&original, &[("E".to_string(), with(&[(12, 1)])), half]).unwrap();
        assert_eq!((out[12], out[14], c.len()), (1, 0, 1));
        // the same change by A and B, a third that clashes: A, the higher, is named
        let same = |n: &str, v: u8| (n.to_string(), with(&[(20, v)]));
        let (_, c) = merge(&original, &[same("A", 5), same("B", 5), same("C", 6)]).unwrap();
        assert_eq!(c, [Conflict { winner: "A".into(), loser: "C".into() }]);

        let longer = ("L".to_string(), vec![0u8; 201]);
        assert_eq!(merge(&original, &[b.clone(), longer.clone()]).unwrap_err(), "L");
        assert_eq!(merge(&original, &[longer]).unwrap().0.len(), 201, "a lone EBOOT is taken as it is");
    }

    #[test]
    fn generated_names_must_have_emits_form() {
        let dir = std::env::temp_dir().join(format!("persona-gen-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        let imports = "/* header */\n#include <psprecomp/hle.h>\n\n/* sceGe_user :: NID 0xB7660A23 */\nvoid psp_import_0898138C(void) { PSP_ENTER(0x0898138Cu); psp_hle_call(0xB7660A23u); }\n\n";
        let h = "/* Generated\n *\n * Module: pspsys\n * 15467 recompiled functions, 174 imported firmware calls.\n */\n";
        let unit = "/* Generated\n *\n * Module: pspsys   --   unit 1 of 242, functions 0..63 of 15467.\n */\n";
        let write = |i: &str, h: &str, u: &str| {
            std::fs::write(dir.join("persona_imports.c"), i).unwrap();
            std::fs::write(dir.join("persona_funcs.h"), h).unwrap();
            std::fs::write(dir.join("persona_funcs_000.c"), u).unwrap();
            generated_plain(&dir).unwrap()
        };
        assert!(write(imports, h, unit), "the game's own output");
        let evil_lib = imports.replace("/* sceGe_user", "/* x */ int a;\n\n/* q");
        assert!(!write(&evil_lib, h, unit), "a library name with a newline and code");
        assert!(!write(&imports.replace("sceGe_user", "a*/b"), h, unit), "a library name closing the comment");
        assert!(!write(imports, &h.replace("pspsys", "x\n */ int a; /*"), unit), "a module name with code");
        assert!(!write(imports, h, &unit.replace("pspsys", "x */ y")), "a module name closing the comment");
        std::fs::remove_dir_all(&dir).unwrap();
    }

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
