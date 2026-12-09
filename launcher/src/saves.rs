//! The save slots, for the Saves screen: each `SAVEDATA/<folder>` with the port's `PARAM.BIN` beside the save
//! (title at 0x80, a three-line detail at 0x100: name and level, place, play time; see the game's
//! `src/savedata_persona.c`).

use serde::Serialize;
use std::path::Path;

#[derive(Serialize, Debug)]
pub struct Slot {
    /// the folder name, e.g. ULUS104320003
    pub folder: String,
    pub title: String,
    pub detail: Vec<String>,
    /// seconds since 1970, of the newest file in the folder
    pub modified: u64,
}

fn text(b: &[u8], at: usize, len: usize) -> String {
    let s = b.get(at..(at + len).min(b.len())).unwrap_or(&[]);
    let s = s.split(|&c| c == 0).next().unwrap_or(&[]);
    String::from_utf8_lossy(s).into_owned()
}

pub fn list(saves: &Path) -> Vec<Slot> {
    let Ok(dirs) = std::fs::read_dir(saves) else { return Vec::new() };
    let mut slots: Vec<Slot> = dirs
        .filter_map(|e| e.ok())
        .filter_map(|e| {
            let dir = e.path();
            let param = std::fs::read(dir.join("PARAM.BIN")).ok()?;
            let modified = std::fs::read_dir(&dir)
                .ok()?
                .filter_map(|f| f.ok()?.metadata().ok()?.modified().ok())
                .max()?
                .duration_since(std::time::UNIX_EPOCH)
                .ok()?
                .as_secs();
            Some(Slot {
                folder: e.file_name().to_string_lossy().into_owned(),
                title: text(&param, 0x80, 0x80),
                detail: text(&param, 0x100, 0x400).lines().map(str::to_string).collect(),
                modified,
            })
        })
        .collect();
    slots.sort_by(|a, b| a.folder.cmp(&b.folder));
    slots
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_param_bin() {
        let dir = std::env::temp_dir().join(format!("persona-saves-test-{}", std::process::id()));
        let slot = dir.join("ULUS104320000");
        std::fs::create_dir_all(&slot).unwrap();
        let mut p = vec![0u8; 0x504];
        p[0x80..0x89].copy_from_slice(b"Game data");
        p[0x100..0x110].copy_from_slice(b"A Lv5\nSchool 1F\n");
        std::fs::write(slot.join("PARAM.BIN"), &p).unwrap();
        let s = list(&dir);
        std::fs::remove_dir_all(&dir).unwrap();
        assert_eq!(s.len(), 1);
        assert_eq!(s[0].title, "Game data");
        assert_eq!(s[0].detail, ["A Lv5", "School 1F"]);
    }
}
