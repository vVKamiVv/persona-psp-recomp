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

pub fn list(home: &Path, off: &[String]) -> Vec<Mod> {
    names(&dir(home)).into_iter().map(|name| Mod { on: !off.contains(&name), name }).collect()
}

/// The game's PERSONA_MODS: the folders of the mods that are on, one per line.
pub fn env(home: &Path, off: &[String]) -> Option<String> {
    let d = dir(home);
    let on: Vec<String> =
        list(home, off).into_iter().filter(|m| m.on).map(|m| d.join(&m.name).to_string_lossy().into_owned()).collect();
    (!on.is_empty()).then(|| on.join("\n"))
}

/// A folder name from a mod's file name: no characters a file system refuses, " (2)" when taken.
fn free_name(mods: &Path, wanted: &str) -> String {
    let clean: String = wanted.chars().map(|c| if c.is_control() || "<>:\"/\\|?*".contains(c) { ' ' } else { c }).collect();
    let clean = clean.split_whitespace().collect::<Vec<_>>().join(" ");
    let base = clean.trim_matches(|c| c == '.' || c == ' ').to_string();
    let base = if base.is_empty() { "Mod".to_string() } else { base };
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
            x => p.push(x),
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
    let mods = dir(home);
    fs::create_dir_all(&mods).map_err(|e| format!("Cannot create the mods folder: {e}"))?;
    // a folder holding the mods folder would be copied into itself
    if let (Ok(m), Ok(s)) = (mods.canonicalize(), source.canonicalize()) {
        if m.starts_with(&s) {
            return Err("That folder holds the mods folder itself: choose the mod's own folder.".into());
        }
    }
    let stem = if source.is_dir() { source.file_name() } else { source.file_stem() };
    let name = free_name(&mods, &stem.unwrap_or_default().to_string_lossy());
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
        let env = env(&home, &["Mr Mew".to_string()]).unwrap();
        assert!(env.ends_with("Mr Mew (2)") && !env.contains('\n'), "only the mods that are on: {env}");
        let _ = fs::remove_dir_all(&home);
    }

    #[test]
    fn archive_paths_stay_inside() {
        let to = Path::new("m");
        assert_eq!(inside(to, "a/b.bin"), Some(Path::new("m").join("a").join("b.bin")));
        assert_eq!(inside(to, "../x"), None);
        assert_eq!(inside(to, "C:/x"), None);
        assert_eq!(inside(to, "a\\..\\..\\x"), None);
    }
}
