//! Mods: a folder each in `<home>/mods` (under RecompLauncher its data folder's, which its "Open Mods Folder"
//! button opens). The game reads them (src/mods_persona.c) from
//! PERSONA_MODS, in name order, the first winning a file over later ones. A mod is on unless switched off
//! (`Settings::mods_off`). Archives are unpacked as they come: the game looks through the whole folder.

use serde::Serialize;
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

/// The mods, each on unless switched off; one with EBOOT or disc patches only once the player agreed to it
/// (`Settings::code_mods`), so that none of its files is used before.
pub fn list(home: &Path, s: &crate::home::Settings) -> Vec<Mod> {
    let built = build_patches(home, &|_| true);
    names(&dir(home))
        .into_iter()
        .map(|name| {
            let own: Vec<&BuildPatch> = built.iter().filter(|p| p.mod_name == name).collect();
            let on = !s.mods_off.contains(&name) && (own.is_empty() || s.code_mods.contains(&name));
            let patches = own
                .iter()
                .filter(|p| own.iter().filter(|q| q.kind == p.kind).count() > 1)
                .map(|p| rel(home, p))
                .collect();
            Mod { on, build: !own.is_empty(), patches, name }
        })
        .collect()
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
fn other_region(name: &str) -> bool {
    ["jp", "jpn", "japan", "pal", "eu", "eur", "europe"].contains(&name.to_lowercase().as_str())
}

fn find_patches(dir: &Path, depth: u32, out: &mut Vec<PathBuf>) {
    let Ok(rd) = fs::read_dir(dir) else { return };
    let mut entries: Vec<PathBuf> = rd.flatten().map(|e| e.path()).collect();
    entries.sort();
    for p in entries {
        let name = p.file_name().unwrap_or_default().to_string_lossy().into_owned();
        if p.is_dir() {
            if depth < 16 && !other_region(&name) {
                find_patches(&p, depth + 1, out);
            }
        } else if [".xdelta", ".vcdiff"].iter().any(|x| name.to_lowercase().ends_with(x)) {
            out.push(p);
        }
    }
}

/// The build-time patches of the mods `take` accepts, in the mods' order and by path within each.
pub fn build_patches(home: &Path, take: &dyn Fn(&str) -> bool) -> Vec<BuildPatch> {
    let d = dir(home);
    let mut v = Vec::new();
    for name in names(&d).into_iter().filter(|n| take(n)) {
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

/// A folder name from a mod's file name: no characters a file system refuses, " (2)" when taken.
fn free_name(mods: &Path, wanted: &str) -> String {
    let clean: String = wanted.chars().map(|c| if c.is_control() || "<>:\"/\\|?*".contains(c) { ' ' } else { c }).collect();
    let clean = clean.split_whitespace().collect::<Vec<_>>().join(" ");
    let base = clean.trim_matches(|c| c == '.' || c == ' ').to_string();
    let base = if base.is_empty() { "Mod".to_string() } else { not_device(&base) };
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
        let n = std::io::copy(&mut std::io::Read::take(from, self.bytes + 1), &mut fs::File::create(path)?)?;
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
    sevenz_rust2::decompress_file_with_extract_fn(archive, to, |entry, reader, _| {
        budget.entry()?;
        let Some(path) = inside(to, entry.name()) else { return Ok(true) };
        if entry.is_directory() {
            fs::create_dir_all(&path)?;
        } else {
            if let Some(p) = path.parent() {
                fs::create_dir_all(p)?;
            }
            budget.write(reader, &path)?;
        }
        Ok(true)
    })
    .map_err(|e| e.to_string())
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

/// Puts a mod (a folder, .zip or .7z) in the mods folder; returns its name there. An archive holding one
/// folder becomes that folder, so the mod isn't nested a level deeper.
pub fn add(home: &Path, source: &Path) -> Result<String, String> {
    let stem = if source.is_dir() { source.file_name() } else { source.file_stem() };
    add_named(home, source, &stem.unwrap_or_default().to_string_lossy())
}

/// `add` under a name of the caller's (a GameBanana entry's), which also takes a lone file that isn't an archive
/// (an .xdelta patch, a replacement file) as a mod of that one file.
pub fn add_named(home: &Path, source: &Path, wanted: &str) -> Result<String, String> {
    let mods = dir(home);
    fs::create_dir_all(&mods).map_err(|e| format!("Cannot create the mods folder: {e}"))?;
    // a folder holding the mods folder would be copied into itself
    if let (Ok(m), Ok(s)) = (mods.canonicalize(), source.canonicalize()) {
        if m.starts_with(&s) {
            return Err("That folder holds the mods folder itself: choose the mod's own folder.".into());
        }
    }
    let name = free_name(&mods, wanted);
    let part = mods.join(format!(".{name}.part"));
    let _ = fs::remove_dir_all(&part);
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
            ["jp", "jpn", "japan", "pal", "eu", "eur", "europe", "psp_game", "usrdir", "sysdir", "sdata", "pack", "movie"]
                .contains(&n.as_str())
        };
        let from = if real.len() == 1 && real[0].is_dir() && !telling(real[0]) { real[0].clone() } else { part.clone() };
        fs::rename(&from, mods.join(&name)).map_err(|e| e.to_string())
    });
    let _ = fs::remove_dir_all(&part);
    placed.map_err(|e| format!("Cannot add the mod: {e}")).map(|()| name)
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
    fn a_lone_disc_folder_stays_and_the_mods_folder_cannot_be_added() {
        let home = temp("keep");
        let src = home.join("Echo");
        fs::create_dir_all(src.join("sdata")).unwrap();
        fs::write(src.join("sdata").join("SE_SYS.BIN"), "x").unwrap();
        assert_eq!(add(&home, &src).unwrap(), "Echo");
        assert!(dir(&home).join("Echo").join("sdata").join("SE_SYS.BIN").is_file());
        assert!(add(&home, &home).is_err());
        assert!(add(&home, &dir(&home)).is_err());
        assert_eq!(inside(&home, "./"), None);
    }

    #[test]
    fn a_folder_with_one_folder_inside_is_lifted_and_names_stay_unique() {
        let home = temp("lift");
        let src = home.join("Mr Mew");
        fs::create_dir_all(src.join("inner").join("Characters")).unwrap();
        fs::write(src.join("inner").join("textures.ini"), "[options]").unwrap();
        assert_eq!(add(&home, &src).unwrap(), "Mr Mew");
        assert!(home.join("mods").join("Mr Mew").join("textures.ini").is_file(), "the single folder is lifted");
        assert_eq!(add(&home, &src).unwrap(), "Mr Mew (2)");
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
        assert_eq!(add_named(&home, &f, "Some: Mod?").unwrap(), "Some Mod");
        assert!(dir(&home).join("Some Mod").join("patch.xdelta").is_file());
        let r = home.join("x.rar");
        fs::write(&r, b"Rar!").unwrap();
        assert!(add_named(&home, &r, "R").unwrap_err().contains("RAR"));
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
        let found = build_patches(&home, &|_| true);
        let kinds: Vec<(String, Kind)> =
            found.iter().map(|p| (p.path.file_name().unwrap().to_string_lossy().into_owned(), p.kind)).collect();
        assert_eq!(kinds, [("All.xdelta".into(), Kind::Eboot), ("Disc.xdelta".into(), Kind::Iso)], "the JP copy and the disc file's patch stay out");
        assert_eq!(fingerprint(&home, &found).lines().count(), 2);
        assert!(build_patches(&home, &|n| n != "Weak").is_empty(), "a mod left out");

        // two patches for the EBOOT: the player picks one; the disc patch stays either way
        fs::create_dir_all(m.join("US")).unwrap();
        fs::write(m.join("US").join("Sixty.xdelta"), patch("o//EBOOT.BIN/")).unwrap();
        let s = crate::home::Settings::default();
        assert_eq!(list(&home, &s)[0].patches, ["All.xdelta", "US/Sixty.xdelta"]);
        let names = |picks: &[(&str, &str)]| -> Vec<String> {
            let picks = picks.iter().map(|(a, b)| (a.to_string(), b.to_string())).collect();
            chosen(&home, build_patches(&home, &|_| true), &picks).iter().map(|p| rel(&home, p)).collect()
        };
        assert_eq!(names(&[]), ["All.xdelta", "Disc.xdelta", "US/Sixty.xdelta"], "no pick: all, tried in order");
        assert_eq!(names(&[("Weak", "US/Sixty.xdelta")]), ["Disc.xdelta", "US/Sixty.xdelta"]);
        assert_eq!(names(&[("Weak", "Gone.xdelta")]).len(), 3, "a pick no longer there");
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
