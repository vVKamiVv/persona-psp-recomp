//! Mods: a folder each in `<home>/mods` (under RecompLauncher its data folder's, which its "Open Mods Folder"
//! button opens). The game reads them (src/mods_persona.c) from
//! PERSONA_MODS, in the player's order (`Settings::mod_order`, then by name), the first winning a file over later
//! ones. A mod is on unless switched off (`Settings::mods_off`). Archives are unpacked as they come: the game looks
//! through the whole folder. A mod the launcher downloaded keeps where it came from in `persona-mod.json` (`Origin`),
//! a name the game passes over as it is no disc file's.

use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Serialize)]
pub struct Mod {
    pub name: String,
    pub on: bool,
    /// holds patches for the EBOOT or the disc, applied when the game is built (`build_patches`)
    pub build: bool,
    /// patches made for the same file, of which the player picks one (`Settings::mod_patch`): a mod's 20, 30
    /// and 60 fps versions, say. Empty when there is nothing to pick.
    pub patches: Vec<String>,
    /// what it changes, in a few words
    pub kind: &'static str,
    /// where the launcher downloaded it from, if it did
    pub origin: Option<Origin>,
}

/// A GameBanana entry's file (`file`) or other download (`key`) a mod came from.
#[derive(Serialize, Deserialize, Clone, Debug, Default, PartialEq)]
#[serde(default)]
pub struct Origin {
    /// the entry's name
    pub page: String,
    pub model: String,
    pub id: u64,
    pub file: Option<u64>,
    /// a link's own: the MD5 of its address, as its place in the entry's list changes when the author edits it
    pub key: String,
    pub version: String,
    /// what the entry says of this file
    pub note: String,
}

const ORIGIN: &str = "persona-mod.json";

pub fn origin(home: &Path, name: &str) -> Option<Origin> {
    let p = dir(home).join(name).join(ORIGIN);
    // the launcher writes a few hundred bytes; anything larger isn't its own
    if fs::metadata(&p).ok()?.len() > 64 << 10 {
        return None;
    }
    serde_json::from_slice(&fs::read(p).ok()?).ok()
}

/// Removes an origin a mod brought along: only the launcher's own downloads say where they came from.
pub fn forget_origin(home: &Path, name: &str) {
    let _ = fs::remove_file(dir(home).join(name).join(ORIGIN));
}

/// The mod folder a name takes, compared as Windows and macOS compare names (without case), if one is there.
pub fn taken(home: &Path, name: &str) -> Option<String> {
    names(&dir(home)).into_iter().find(|n| n.to_lowercase() == name.to_lowercase())
}

pub fn set_origin(home: &Path, name: &str, o: &Origin) -> Result<(), String> {
    fs::write(dir(home).join(name).join(ORIGIN), serde_json::to_vec_pretty(o).map_err(|e| e.to_string())?).map_err(|e| e.to_string())
}

/// The mod already holding what `o` names (installed before), which a new download of it replaces.
pub fn installed(home: &Path, o: &Origin) -> Option<String> {
    names(&dir(home)).into_iter().find(|n| {
        origin(home, n).is_some_and(|x| (x.model.as_str(), x.id, x.file, x.key.as_str()) == (o.model.as_str(), o.id, o.file, o.key.as_str()))
    })
}

pub fn dir(home: &Path) -> PathBuf {
    home.join("mods")
}

fn names(dir: &Path) -> Vec<String> {
    let mut v: Vec<String> = fs::read_dir(dir)
        .map(|r| {
            r.flatten()
                .filter(|e| e.path().is_dir())
                .map(|e| e.file_name().to_string_lossy().into_owned())
                .filter(|n| !n.starts_with('.'))
                .collect()
        })
        .unwrap_or_default();
    v.sort_by_key(|n| n.to_lowercase());
    v
}

/// The mods' names in the player's order: those `order` names first, as it has them, then the rest by name.
fn ordered(dir: &Path, order: &[String]) -> Vec<String> {
    let mut v = names(dir);
    v.sort_by_key(|n| (order.iter().position(|o| o == n).unwrap_or(usize::MAX), n.to_lowercase()));
    v
}

/// A texture pack: textures.ini in the mod or a few folders down.
fn has_textures(dir: &Path, depth: u32) -> bool {
    let Ok(rd) = fs::read_dir(dir) else { return false };
    rd.flatten().any(|e| {
        let p = e.path();
        if p.is_dir() { depth < 4 && has_textures(&p, depth + 1) } else { e.file_name().eq_ignore_ascii_case("textures.ini") }
    })
}

/// The mods, each on unless switched off; one with EBOOT or disc patches only once the player agreed to it
/// (`Settings::code_mods`), so that none of its files is used before.
pub fn list(home: &Path, s: &crate::home::Settings) -> Vec<Mod> {
    let built = build_patches(home, &[], &|_| true);
    ordered(&dir(home), &s.mod_order)
        .into_iter()
        .map(|name| {
            let own: Vec<&BuildPatch> = built.iter().filter(|p| p.mod_name == name).collect();
            let on = !s.mods_off.contains(&name) && (own.is_empty() || s.code_mods.contains(&name));
            let patches = own
                .iter()
                .filter(|p| own.iter().filter(|q| q.kind == p.kind).count() > 1)
                .map(|p| rel(home, p))
                .collect();
            let has = |k| own.iter().any(|p| p.kind == k);
            let kind = match (has(Kind::Eboot), has(Kind::Iso)) {
                (true, true) => "Patches the EBOOT and the disc",
                (true, false) => "Patches the EBOOT",
                (false, true) => "Patches the disc",
                _ if has_textures(&dir(home).join(&name), 0) => "Texture pack",
                _ => "Replaces game files",
            };
            Mod { on, build: !own.is_empty(), patches, kind, origin: origin(home, &name), name }
        })
        .collect()
}

/// Deletes a mod's folder outright. Only a name from the mods folder's own list is taken, so nothing outside it.
pub fn delete(home: &Path, name: &str) -> Result<(), String> {
    if !names(&dir(home)).iter().any(|n| n == name) {
        return Err("That mod is no longer in the mods folder.".into());
    }
    let p = dir(home).join(name);
    // a link (or junction) to a folder elsewhere: the link goes, not what it points at
    if fs::symlink_metadata(&p).map(|m| m.file_type().is_symlink()).unwrap_or(false) {
        return fs::remove_dir(&p).or_else(|_| fs::remove_file(&p)).map_err(|e| format!("Cannot delete the mod: {e}"));
    }
    // out of the list first, whole, so a file in use leaves the mod as it was rather than half deleted
    let gone = dir(home).join(format!(".{name}.{}.deleted", std::process::id()));
    fs::rename(&p, &gone).map_err(|e| format!("Cannot delete the mod (is the game running?): {e}"))?;
    fs::remove_dir_all(&gone).map_err(|e| format!("The mod is gone from the list, but some of its files are still in the mods folder: {e}"))
}

/// A patch's path in its mod's folder, with '/'.
fn rel(home: &Path, p: &BuildPatch) -> String {
    let base = dir(home).join(&p.mod_name);
    let r = p.path.strip_prefix(&base).unwrap_or(&p.path);
    r.components().map(|c| c.as_os_str().to_string_lossy()).collect::<Vec<_>>().join("/")
}

/// The patches left once the player's picks are made: of a mod's patches for the same file, only the one picked.
/// A mod with no pick, or a pick no longer there, keeps them all, tried in order (`setup::apply_mods`).
pub fn chosen(home: &Path, all: Vec<BuildPatch>, picks: &std::collections::BTreeMap<String, String>) -> Vec<BuildPatch> {
    let picked = |p: &BuildPatch| picks.get(&p.mod_name) == Some(&rel(home, p));
    // the (mod, kind) pairs a pick that is still there decides
    let decided: Vec<(String, Kind)> = all.iter().filter(|p| picked(p)).map(|p| (p.mod_name.clone(), p.kind)).collect();
    all.into_iter().filter(|p| picked(p) || !decided.contains(&(p.mod_name.clone(), p.kind))).collect()
}

/// The game's PERSONA_MODS: the folders of the mods that are on, one per line.
pub fn env(home: &Path, s: &crate::home::Settings) -> Option<String> {
    let d = dir(home);
    let on: Vec<String> =
        list(home, s).into_iter().filter(|m| m.on).map(|m| d.join(&m.name).to_string_lossy().into_owned()).collect();
    (!on.is_empty()).then(|| on.join("\n"))
}

/// What a build-time patch changes.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Kind {
    /// the decrypted EBOOT, before it is recompiled
    Eboot,
    /// the whole disc image
    Iso,
}

/// An xdelta patch applied when the game is built (`setup.rs`), not by the game: one made for the EBOOT, whose
/// code is recompiled, or for the whole disc image. The game passes these over (src/mods_persona.c).
#[derive(Clone, Debug)]
pub struct BuildPatch {
    pub mod_name: String,
    pub path: PathBuf,
    pub kind: Kind,
}

/// A patch's kind from the source file name xdelta3 kept, or the patch's own name when it kept none.
fn patch_kind(path: &Path) -> Option<Kind> {
    let mut f = fs::File::open(path).ok()?;
    let mut name = crate::xdelta::source_name(&mut std::io::Read::take(&mut f, 1 << 16)).to_lowercase();
    if name.is_empty() {
        name = path.file_stem()?.to_string_lossy().to_lowercase();
    }
    if name.ends_with(".iso") {
        Some(Kind::Iso)
    } else if name.contains("eboot") {
        Some(Kind::Eboot)
    } else {
        None
    }
}

/// Folders for another region, passed over as the game passes them over (src/mods_persona.c other_region).
const REGIONS: [&str; 7] = ["jp", "jpn", "japan", "pal", "eu", "eur", "europe"];

fn other_region(name: &str) -> bool {
    REGIONS.contains(&name.to_lowercase().as_str())
}

fn find_patches(dir: &Path, depth: u32, out: &mut Vec<PathBuf>) {
    let Ok(rd) = fs::read_dir(dir) else { return };
    // the entry's own type, read with the listing: no stat per file, and links (to folders or files) are passed over
    // as the game passes them over (src/mods_persona.c walk)
    let mut entries: Vec<(PathBuf, bool, bool)> =
        rd.flatten().map(|e| e.file_type().map_or((e.path(), false, true), |t| (e.path(), t.is_dir(), t.is_symlink()))).collect();
    entries.sort();
    for (p, is_dir, is_link) in entries {
        let name = p.file_name().unwrap_or_default().to_string_lossy().into_owned();
        if is_link {
            continue;
        } else if is_dir {
            if depth < 16 && !other_region(&name) {
                find_patches(&p, depth + 1, out);
            }
        } else if [".xdelta", ".vcdiff"].iter().any(|x| name.to_lowercase().ends_with(x)) {
            out.push(p);
        }
    }
}

/// The build-time patches of the mods `take` accepts, in the mods' order (`order`, then by name) and by path within
/// each.
pub fn build_patches(home: &Path, order: &[String], take: &dyn Fn(&str) -> bool) -> Vec<BuildPatch> {
    let d = dir(home);
    let mut v = Vec::new();
    for name in ordered(&d, order).into_iter().filter(|n| take(n)) {
        let mut found = Vec::new();
        find_patches(&d.join(&name), 0, &mut found);
        v.extend(found.into_iter().filter_map(|path| Some(BuildPatch { kind: patch_kind(&path)?, mod_name: name.clone(), path })));
    }
    v
}

/// What the game was built with, as `game/mods.txt` keeps it: each build-time patch's place, size and time.
pub fn fingerprint(home: &Path, patches: &[BuildPatch]) -> String {
    let d = dir(home);
    patches
        .iter()
        .map(|p| {
            let m = fs::metadata(&p.path).ok();
            let secs = m.as_ref().and_then(|m| m.modified().ok()).and_then(|t| t.duration_since(std::time::UNIX_EPOCH).ok()).map_or(0, |t| t.as_secs());
            let rel = p.path.strip_prefix(&d).unwrap_or(&p.path).to_string_lossy().replace('\\', "/");
            format!("{rel}\t{}\t{secs}\n", m.map_or(0, |m| m.len()))
        })
        .collect()
}

/// Windows opens these names as devices, whatever the folder or the extension: CON, PRN, AUX, NUL, COM0-9 and
/// LPT0-9. Such a name gets a "_" before it.
pub fn not_device(part: &str) -> String {
    let stem = part.split('.').next().unwrap_or("").trim_end().to_uppercase();
    let numbered = (stem.starts_with("COM") || stem.starts_with("LPT"))
        && matches!(stem.get(3..), Some("0" | "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" | "¹" | "²" | "³"));
    if matches!(stem.as_str(), "CON" | "PRN" | "AUX" | "NUL" | "CONIN$" | "CONOUT$") || numbered { format!("_{part}") } else { part.to_string() }
}

/// A folder name from a mod's file name, in any language: no characters a file system refuses, nor invisible ones,
/// which could make a name read as another. Typographic dashes and apostrophes become the plain ones.
pub fn clean_name(wanted: &str) -> String {
    let clean: String = wanted
        .chars()
        .filter_map(|c| match c {
            '–' | '—' | '‐' | '‑' | '−' => Some('-'),
            '‘' | '’' | '´' | '`' => Some('\''),
            '…' => Some('.'),
            // zero-width characters and those that turn the writing direction
            '\u{AD}' | '\u{61C}' | '\u{200B}'..='\u{200F}' | '\u{202A}'..='\u{202E}' | '\u{2060}'..='\u{206F}' | '\u{FEFF}' => None,
            c if c.is_control() || "<>:\"/\\|?*".contains(c) => Some(' '),
            c => Some(c),
        })
        .collect();
    let clean = clean.split_whitespace().collect::<Vec<_>>().join(" ");
    // short enough that the game's paths stay under Windows' 260 characters with the mod's own folders inside...
    let mut short: String = clean.chars().take(80).collect();
    // ...and that ".name (2).<tag>.deleted" fits Linux's 255 bytes, where a Japanese character takes 3
    while short.len() > 200 {
        short.pop();
    }
    let base = short.trim_matches(|c| c == '.' || c == ' ').to_string();
    if base.is_empty() { "Mod".to_string() } else { not_device(&base) }
}

/// `clean_name`, with " (2)" when taken.
fn free_name(mods: &Path, wanted: &str) -> String {
    let base = clean_name(wanted);
    let mut name = base.clone();
    let mut k = 2;
    while mods.join(&name).exists() {
        name = format!("{base} ({k})");
        k += 1;
    }
    name
}

/// A path inside an archive, kept inside the folder it is unpacked to.
fn inside(to: &Path, name: &str) -> Option<PathBuf> {
    let mut p = to.to_path_buf();
    for part in name.split(['/', '\\']) {
        match part {
            "" | "." => {}
            ".." => return None,
            x if x.contains(':') => return None,
            x => p.push(not_device(x)),
        }
    }
    (p != to).then_some(p)
}

/// How much one mod's archive may unpack to: a small archive that unpacks to hundreds of gigabytes
/// would fill the drive. Far above any Persona mod (texture packs included).
#[derive(Clone, Copy)]
struct Budget {
    bytes: u64,
    entries: u32,
}

const BUDGET: Budget = Budget { bytes: 8 << 30, entries: 100_000 };

impl Budget {
    fn entry(&mut self) -> std::io::Result<()> {
        self.entries = self.entries.checked_sub(1).ok_or_else(|| std::io::Error::other("This mod has too many files to add."))?;
        Ok(())
    }

    /// Writes one file, refusing it once the mod as a whole passes the limit.
    fn write<R: std::io::Read + ?Sized>(&mut self, from: &mut R, path: &Path) -> std::io::Result<()> {
        self.copy(from, &mut fs::File::create(path)?)
    }

    fn copy<R: std::io::Read + ?Sized>(&mut self, from: &mut R, to: &mut impl std::io::Write) -> std::io::Result<()> {
        let n = std::io::copy(&mut std::io::Read::take(from, self.bytes + 1), to)?;
        self.bytes = self.bytes.checked_sub(n).ok_or_else(|| std::io::Error::other("This mod unpacks to more than 8 GB."))?;
        Ok(())
    }
}

fn unzip(archive: &Path, to: &Path, mut budget: Budget) -> Result<(), String> {
    let file = fs::File::open(archive).map_err(|e| e.to_string())?;
    let mut zip = zip::ZipArchive::new(file).map_err(|e| e.to_string())?;
    for i in 0..zip.len() {
        budget.entry().map_err(|e| e.to_string())?;
        let mut f = zip.by_index(i).map_err(|e| e.to_string())?;
        let name = f.name().map_err(|e| e.to_string())?.into_owned();
        let Some(path) = inside(to, &name) else { continue };
        if f.is_dir() {
            fs::create_dir_all(&path).map_err(|e| e.to_string())?;
        } else {
            if let Some(p) = path.parent() {
                fs::create_dir_all(p).map_err(|e| e.to_string())?;
            }
            budget.write(&mut f, &path).map_err(|e| e.to_string())?;
        }
    }
    Ok(())
}

fn un7z(archive: &Path, to: &Path, mut budget: Budget) -> Result<(), String> {
    let mut archive = sevenz_rust2::ArchiveReader::open(archive, sevenz_rust2::Password::empty()).map_err(|e| e.to_string())?;
    // Not through the package's own `decompress` functions: they refuse the whole archive for one bad name, where
    // `inside` leaves that file out or renames it.
    let unpacked = archive.for_each_entries(|entry, reader| {
        budget.entry()?;
        let Some(path) = inside(to, entry.name()) else {
            // The package unpacks what is left unread, so a file left out counts too: a huge one would take minutes.
            budget.copy(reader, &mut std::io::sink())?;
            return Ok(true);
        };
        if entry.is_directory() {
            fs::create_dir_all(&path)?;
        } else {
            if let Some(p) = path.parent() {
                fs::create_dir_all(p)?;
            }
            budget.write(reader, &path)?;
        }
        Ok(true)
    });
    unpacked.map_err(|e| e.to_string())
}

fn copy_dir(from: &Path, to: &Path) -> std::io::Result<()> {
    fs::create_dir_all(to)?;
    for e in fs::read_dir(from)? {
        let e = e?;
        let target = to.join(e.file_name());
        if e.file_type()?.is_dir() {
            copy_dir(&e.path(), &target)?;
        } else {
            fs::copy(e.path(), target)?;
        }
    }
    Ok(())
}

/// The name a mod gets when the player adds it: its folder's, or its archive's without the extension.
pub fn name_for(source: &Path) -> String {
    let stem = if source.is_dir() { source.file_name() } else { source.file_stem() };
    clean_name(&stem.unwrap_or_default().to_string_lossy())
}

/// Puts a mod (a folder, .zip or .7z, or a lone file such as an .xdelta patch) in the mods folder under `wanted`
/// (`name_for` for one the player picked), in place of the mod of that name when `replace`; returns its name there.
/// Without `replace`, a name taken, also by an add that finished meanwhile, gets " (2)". An archive holding one
/// folder becomes that folder, so the mod isn't nested a level deeper.
pub fn add_named(home: &Path, source: &Path, wanted: &str, replace: bool) -> Result<String, String> {
    let mods = dir(home);
    fs::create_dir_all(&mods).map_err(|e| format!("Cannot create the mods folder: {e}"))?;
    // a folder holding the mods folder would be copied into itself
    if let (Ok(m), Ok(s)) = (mods.canonicalize(), source.canonicalize()) {
        if m.starts_with(&s) {
            return Err("That folder holds the mods folder itself: choose the mod's own folder.".into());
        }
    }
    let mut name = if replace { clean_name(wanted) } else { free_name(&mods, wanted) };
    // a mod replaced in a folder whose name isn't a clean one (made by hand, say): the new copy takes the clean
    // name (" (2)" if another mod has it), the old folder goes once it is in place, and its settings move with it
    let stale = (replace && name != wanted && names(&mods).iter().any(|n| n == wanted)).then(|| wanted.to_string());
    if stale.is_some() && mods.join(&name).exists() {
        name = free_name(&mods, &name);
    }
    // new contents need a new agreement: withdrawn before they are in place, so no build can take them unagreed (and
    // given back if they don't go in)
    let withdrawn = if replace { withdraw(home, &[name.as_str(), wanted])? } else { Vec::new() };
    // names of this add's own, so two adds at once never clear each other's
    static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
    let tag = format!("{}-{}", std::process::id(), N.fetch_add(1, std::sync::atomic::Ordering::Relaxed));
    let part = mods.join(format!(".{name}.{tag}.part"));
    let ext = source.extension().map(|e| e.to_string_lossy().to_lowercase()).unwrap_or_default();
    let unpacked = if source.is_dir() {
        copy_dir(source, &part).map_err(|e| e.to_string())
    } else {
        fs::create_dir_all(&part).map_err(|e| e.to_string())?;
        match ext.as_str() {
            "zip" => unzip(source, &part, BUDGET),
            "7z" => un7z(source, &part, BUDGET),
            "rar" => Err("RAR archives can't be unpacked here yet: unpack it, then add its folder.".into()),
            _ if source.is_file() && source.file_name().is_some() => {
                fs::copy(source, part.join(source.file_name().unwrap())).map(|_| ()).map_err(|e| e.to_string())
            }
            _ => Err("Choose a mod's folder, or its .zip or .7z. Unpack other archives first.".into()),
        }
    };
    let placed = unpacked.and_then(|()| {
        let entries: Vec<PathBuf> = fs::read_dir(&part).map_err(|e| e.to_string())?.flatten().map(|e| e.path()).collect();
        let real: Vec<&PathBuf> = entries.iter().filter(|p| p.file_name().is_some_and(|n| n != "__MACOSX")).collect();
        if real.is_empty() {
            return Err("The mod is empty.".into());
        }
        // a lone region or disc folder means something to the game, so it stays
        let telling = |p: &Path| {
            let n = p.file_name().unwrap_or_default().to_string_lossy().to_lowercase();
            other_region(&n) || ["psp_game", "usrdir", "sysdir", "sdata", "pack", "movie"].contains(&n.as_str())
        };
        let from = if real.len() == 1 && real[0].is_dir() && !telling(real[0]) { real[0].clone() } else { part.clone() };
        // another add of the same name may have finished while this one unpacked: it is not replaced unasked
        if !replace && mods.join(&name).exists() {
            name = free_name(&mods, wanted);
        }
        let target = mods.join(&name);
        if !target.exists() {
            return fs::rename(&from, &target).map_err(|e| e.to_string());
        }
        if !replace {
            return Err(format!("another mod named “{name}” was added at the same moment: add this one again"));
        }
        // the mod it replaces steps aside first and comes back if the new one can't take its place
        let old = mods.join(format!(".{name}.{tag}.old"));
        fs::rename(&target, &old).map_err(|e| format!("the mod it replaces is in use: {e}"))?;
        match fs::rename(&from, &target) {
            Ok(()) => {
                let _ = fs::remove_dir_all(&old);
                Ok(())
            }
            Err(e) => match fs::rename(&old, &target) {
                Ok(()) => Err(e.to_string()),
                // kept, not deleted: the old mod is still there under its hidden name
                Err(_) => Err(format!("{e}; the old copy is in the mods folder as {}", old.file_name().unwrap_or_default().to_string_lossy())),
            },
        }
    });
    let _ = fs::remove_dir_all(&part);
    if let Err(e) = placed {
        // the old mod is still there as it was, so its agreement is given back
        if !withdrawn.is_empty() {
            let _ = crate::home::update(home, |s| {
                s.mods_off.retain(|n| !withdrawn.contains(n));
                s.code_mods.extend(withdrawn.iter().cloned());
            });
        }
        return Err(format!("Cannot add the mod: {e}"));
    }
    if let Some(old) = stale {
        // its settings go to the new name; while the old folder can't go (in use), it keeps its own as well
        let gone = delete(home, &old).is_ok();
        let _ = crate::home::update(home, |s| {
            for v in [&mut s.mods_off, &mut s.mod_order] {
                if let Some(i) = v.iter().position(|n| *n == old) {
                    if gone {
                        v[i] = name.clone();
                    } else if !v.contains(&name) {
                        v.insert(i + 1, name.clone());
                    }
                }
            }
            if let Some(p) = if gone { s.mod_patch.remove(&old) } else { s.mod_patch.get(&old).cloned() } {
                s.mod_patch.insert(name.clone(), p);
            }
        });
    }
    Ok(name)
}

/// Takes back the player's agreement to the code mods `names` (`Settings::code_mods`), which then stay switched off
/// until agreed to again on the Mods screen. Returns those that were agreed to.
fn withdraw(home: &Path, names: &[&str]) -> Result<Vec<String>, String> {
    let mut taken = Vec::new();
    crate::home::update(home, |s| {
        taken = s.code_mods.iter().filter(|n| names.contains(&n.as_str())).cloned().collect();
        for n in &taken {
            if !s.mods_off.contains(n) {
                s.mods_off.push(n.clone());
            }
        }
        s.code_mods.retain(|n| !taken.contains(n));
    })
    .map_err(|e| format!("The mod's agreement can't be taken back, so it isn't replaced: {e}"))?;
    Ok(taken)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("persona-mods-test-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn an_archive_past_its_budget_is_refused() {
        let home = temp("budget");
        let zip_path = home.join("big.zip");
        let mut w = zip::ZipWriter::new(fs::File::create(&zip_path).unwrap());
        let opts = zip::write::SimpleFileOptions::default();
        for name in ["a.bin", "b.bin"] {
            w.start_file(name, opts).unwrap();
            std::io::Write::write_all(&mut w, &[7u8; 600]).unwrap();
        }
        w.finish().unwrap();
        let out = home.join("out");
        let err = unzip(&zip_path, &out, Budget { bytes: 1000, entries: 10 }).unwrap_err();
        assert!(err.contains("more than 8 GB"), "1200 bytes past a 1000-byte budget: {err}");
        let err = unzip(&zip_path, &home.join("out2"), Budget { bytes: 10_000, entries: 1 }).unwrap_err();
        assert!(err.contains("too many files"), "two entries past one: {err}");
        assert!(unzip(&zip_path, &home.join("out3"), Budget { bytes: 1200, entries: 2 }).is_ok(), "exactly the budget fits");
    }

    #[test]
    fn a_7z_leaves_out_bad_names_and_keeps_the_rest() {
        let home = temp("7z");
        let archive = home.join("mod.7z");
        let mut writer = sevenz_rust2::ArchiveWriter::create(&archive).unwrap();
        // One solid block: every file after a skipped one depends on it being read past.
        let files = [("../evil.bin", 1u8), ("sdata/com1.bin", 2), ("sdata/good.bin", 3)];
        let entries = files.iter().map(|(name, _)| sevenz_rust2::ArchiveEntry::new_file(name)).collect();
        let contents = files.iter().map(|(_, byte)| std::io::Cursor::new(vec![*byte; 600]).into()).collect();
        writer.push_archive_entries(entries, contents).unwrap();
        writer.finish().unwrap();

        let out = home.join("out");
        un7z(&archive, &out, Budget { bytes: 1800, entries: 3 }).unwrap();
        assert!(!home.join("evil.bin").exists(), "a name that leaves the folder is not written");
        assert_eq!(fs::read(out.join("sdata").join("_com1.bin")).unwrap(), [2; 600]);
        assert_eq!(fs::read(out.join("sdata").join("good.bin")).unwrap(), [3; 600]);

        let err = un7z(&archive, &home.join("out2"), Budget { bytes: 1700, entries: 3 }).unwrap_err();
        assert!(err.contains("more than 8 GB"), "1800 bytes, the file left out included, past 1700: {err}");
        let err = un7z(&archive, &home.join("out3"), Budget { bytes: 1800, entries: 2 }).unwrap_err();
        assert!(err.contains("too many files"), "three entries past two: {err}");
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn a_lone_disc_folder_stays_and_the_mods_folder_cannot_be_added() {
        let home = temp("keep");
        let src = home.join("Echo");
        fs::create_dir_all(src.join("sdata")).unwrap();
        fs::write(src.join("sdata").join("SE_SYS.BIN"), "x").unwrap();
        assert_eq!(add_named(&home, &src, &name_for(&src), false).unwrap(), "Echo");
        assert!(dir(&home).join("Echo").join("sdata").join("SE_SYS.BIN").is_file());
        assert!(add_named(&home, &home, &name_for(&home), false).is_err());
        assert!(add_named(&home, &dir(&home), &name_for(&dir(&home)), false).is_err());
        assert_eq!(inside(&home, "./"), None);
    }

    #[test]
    fn a_folder_with_one_folder_inside_is_lifted_and_names_stay_unique() {
        let home = temp("lift");
        let src = home.join("Mr Mew");
        fs::create_dir_all(src.join("inner").join("Characters")).unwrap();
        fs::write(src.join("inner").join("textures.ini"), "[options]").unwrap();
        assert_eq!(add_named(&home, &src, &name_for(&src), false).unwrap(), "Mr Mew");
        assert!(home.join("mods").join("Mr Mew").join("textures.ini").is_file(), "the single folder is lifted");
        assert_eq!(add_named(&home, &src, &name_for(&src), false).unwrap(), "Mr Mew (2)");
        let s = crate::home::Settings { mods_off: vec!["Mr Mew".into()], ..Default::default() };
        let env = env(&home, &s).unwrap();
        assert!(env.ends_with("Mr Mew (2)") && !env.contains('\n'), "only the mods that are on: {env}");
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn a_lone_file_becomes_a_mod_of_its_own() {
        let home = temp("lone");
        let f = home.join("patch.xdelta");
        fs::write(&f, b"\xd6\xc3\xc4\x00").unwrap();
        assert_eq!(add_named(&home, &f, "Some: Mod?", false).unwrap(), "Some Mod");
        assert!(dir(&home).join("Some Mod").join("patch.xdelta").is_file());
        let r = home.join("x.rar");
        fs::write(&r, b"Rar!").unwrap();
        assert!(add_named(&home, &r, "R", false).unwrap_err().contains("RAR"));
        assert_eq!(clean_name(&"x".repeat(200)).chars().count(), 80, "a long name is cut");
        assert_eq!(clean_name("HD UI – Version 3.33 (Mai’s) “é”"), "HD UI - Version 3.33 (Mai's) “é”");
        assert_eq!(clean_name("evil\u{202E}txt.\u{200B}"), "eviltxt", "nothing invisible");
        assert_eq!(clean_name("\u{200B}"), "Mod");
        // the longest name in Japanese: still added, a second time beside it, and deleted (Linux: 255 bytes a name)
        let long = "ペルソナ".repeat(30);
        let first = add_named(&home, &f, &long, false).unwrap();
        assert!(long.starts_with(&first) && first.len() > 190, "{first}");
        let second = add_named(&home, &f, &long, false).unwrap();
        assert_eq!(second, format!("{first} (2)"));
        delete(&home, &second).unwrap();
        assert_eq!(taken(&home, &long[..first.len()]).as_deref(), Some(first.as_str()));
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn eboot_and_disc_patches_are_found_by_the_name_they_were_made_for() {
        let home = temp("build");
        let m = dir(&home).join("Weak");
        fs::create_dir_all(m.join("JP")).unwrap();
        let patch = |app: &str| {
            let mut p = vec![0xD6, 0xC3, 0xC4, 0, 4, app.len() as u8];
            p.extend(app.as_bytes());
            p
        };
        fs::write(m.join("All.xdelta"), patch("out.bin//C:\\x\\EBOOT(original).BIN/")).unwrap();
        fs::write(m.join("JP").join("All.xdelta"), patch("out.bin//EBOOT.BIN/")).unwrap();
        fs::write(m.join("Disc.xdelta"), patch("new.iso//Persona.iso/")).unwrap();
        fs::write(m.join("SE_SYS.BIN.xdelta"), patch("a//SE_SYS.BIN/")).unwrap();
        let found = build_patches(&home, &[], &|_| true);
        let kinds: Vec<(String, Kind)> =
            found.iter().map(|p| (p.path.file_name().unwrap().to_string_lossy().into_owned(), p.kind)).collect();
        assert_eq!(kinds, [("All.xdelta".into(), Kind::Eboot), ("Disc.xdelta".into(), Kind::Iso)], "the JP copy and the disc file's patch stay out");
        assert_eq!(fingerprint(&home, &found).lines().count(), 2);
        assert!(build_patches(&home, &[], &|n| n != "Weak").is_empty(), "a mod left out");

        // two patches for the EBOOT: the player picks one; the disc patch stays either way
        fs::create_dir_all(m.join("US")).unwrap();
        fs::write(m.join("US").join("Sixty.xdelta"), patch("o//EBOOT.BIN/")).unwrap();
        let s = crate::home::Settings::default();
        assert_eq!(list(&home, &s)[0].patches, ["All.xdelta", "US/Sixty.xdelta"]);
        let names = |picks: &[(&str, &str)]| -> Vec<String> {
            let picks = picks.iter().map(|(a, b)| (a.to_string(), b.to_string())).collect();
            chosen(&home, build_patches(&home, &[], &|_| true), &picks).iter().map(|p| rel(&home, p)).collect()
        };
        assert_eq!(names(&[]), ["All.xdelta", "Disc.xdelta", "US/Sixty.xdelta"], "no pick: all, tried in order");
        assert_eq!(names(&[("Weak", "US/Sixty.xdelta")]), ["Disc.xdelta", "US/Sixty.xdelta"]);
        assert_eq!(names(&[("Weak", "Gone.xdelta")]).len(), 3, "a pick no longer there");
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn a_mod_is_replaced_found_by_origin_ordered_and_deleted() {
        let home = temp("replace");
        let src = home.join("Pack");
        fs::create_dir_all(&src).unwrap();
        fs::write(src.join("textures.ini"), "1").unwrap();
        assert_eq!(add_named(&home, &src, &name_for(&src), false).unwrap(), "Pack");
        fs::write(src.join("textures.ini"), "2").unwrap();
        assert_eq!(add_named(&home, &src, &name_for(&src), true).unwrap(), "Pack", "replaced, not \"Pack (2)\"");
        assert_eq!(fs::read_to_string(dir(&home).join("Pack").join("textures.ini")).unwrap(), "2");
        assert_eq!(fs::read_dir(dir(&home)).unwrap().count(), 1, "no .part or .old left behind");
        assert_eq!(taken(&home, "pack").as_deref(), Some("Pack"));

        let o = Origin { page: "P".into(), model: "Mod".into(), id: 7, file: Some(9), ..Default::default() };
        set_origin(&home, "Pack", &o).unwrap();
        assert_eq!(installed(&home, &o).as_deref(), Some("Pack"));
        assert_eq!(installed(&home, &Origin { file: Some(8), ..o.clone() }), None, "another file of the entry");

        fs::create_dir_all(dir(&home).join("Another")).unwrap();
        let s = crate::home::Settings { mod_order: vec!["Pack".into()], ..Default::default() };
        let l = list(&home, &s);
        assert_eq!(l.iter().map(|m| m.name.as_str()).collect::<Vec<_>>(), ["Pack", "Another"], "the player's order first");
        assert_eq!((l[0].kind, l[0].origin.as_ref()), ("Texture pack", Some(&o)));

        assert!(delete(&home, "../Pack").is_err() && delete(&home, "Gone").is_err());
        delete(&home, "Pack").unwrap();
        assert!(!dir(&home).join("Pack").exists() && src.join("textures.ini").is_file());

        // replacing a folder whose name isn't a clean one: one clean-named folder is left, and its settings move
        fs::create_dir_all(dir(&home).join("HD – UI")).unwrap();
        let s = crate::home::Settings { mods_off: vec!["HD – UI".into()], mod_order: vec!["HD – UI".into()], ..Default::default() };
        crate::home::save(&home, &s).unwrap();
        assert_eq!(add_named(&home, &src, "HD – UI", true).unwrap(), "HD - UI");
        assert!(!dir(&home).join("HD – UI").exists() && dir(&home).join("HD - UI").join("textures.ini").is_file());
        let s = crate::home::load(&home);
        assert_eq!((s.mods_off, s.mod_order), (vec!["HD - UI".to_string()], vec!["HD - UI".to_string()]), "still off, still in place");
        // ...but another mod with the plain name is not replaced by it
        fs::create_dir_all(dir(&home).join("Mr – Mew")).unwrap();
        fs::create_dir_all(dir(&home).join("Mr - Mew")).unwrap();
        fs::write(dir(&home).join("Mr - Mew").join("keep"), "").unwrap();
        assert_eq!(add_named(&home, &src, "Mr – Mew", true).unwrap(), "Mr - Mew (2)");
        assert!(dir(&home).join("Mr - Mew").join("keep").is_file());
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn replacing_a_code_mod_takes_back_the_agreement_first() {
        let home = temp("consent");
        let src = home.join("Weak");
        fs::create_dir_all(&src).unwrap();
        // a patch of the EBOOT, by its own name (no xdelta header needed for the kind)
        fs::write(src.join("EBOOT.xdelta"), b"not read").unwrap();
        assert_eq!(add_named(&home, &src, "Weak", false).unwrap(), "Weak");
        crate::home::save(&home, &crate::home::Settings { code_mods: vec!["Weak".into()], ..Default::default() }).unwrap();
        assert_eq!(crate::home::built_mods(&home).len(), 1, "agreed to: built in");
        assert_eq!(add_named(&home, &src, "Weak", true).unwrap(), "Weak");
        let s = crate::home::load(&home);
        assert!(s.code_mods.is_empty() && s.mods_off == ["Weak"], "{:?} {:?}", s.code_mods, s.mods_off);
        assert!(crate::home::built_mods(&home).is_empty() && !list(&home, &s)[0].on);
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn archive_paths_stay_inside() {
        let to = Path::new("m");
        assert_eq!(inside(to, "a/b.bin"), Some(Path::new("m").join("a").join("b.bin")));
        assert_eq!(inside(to, "../x"), None);
        assert_eq!(inside(to, "C:/x"), None);
        assert_eq!(inside(to, "a\\..\\..\\x"), None);
        assert_eq!(inside(to, "sdata/com1.bin"), Some(Path::new("m").join("sdata").join("_com1.bin")));
        assert_eq!(not_device("CONSOLE.txt"), "CONSOLE.txt");
        assert_eq!(not_device("lpt¹.bin"), "_lpt¹.bin");
        assert_eq!(not_device("conout$"), "_conout$");
    }
}
