//! The launcher's home: one folder holding the settings, the game built at setup, the saves and the logs.
//!
//! - RecompLauncher gives a folder of its own (`RECOMPLAUNCHER_DATA`, see `recomp.rs`).
//! - A `portable.txt` beside the launcher keeps everything in `data/` there.
//! - Otherwise `%APPDATA%\Persona PSP Recomp` (Windows), `~/Library/Application Support/Persona PSP Recomp` (macOS)
//!   or `$XDG_DATA_HOME/persona-psp-recomp`, by default in `~/.local/share` (Linux).
//!
//! Layout: `settings.json`, `retroachievements.json` (the sign-in token), `game/` (persona.exe, EBOOT.reloc.prx,
//! Persona.iso, version.txt, mods.txt; with some mods also Persona.modded.iso and mod-conflicts.txt), `mods/`,
//! `ms/PSP/SAVEDATA/` (the game's saves: the game's root is the home, so `ms0:` lands here), `logs/`. The setup's and
//! the downloads' working folders start with a dot: `.setup/`, `.objcache/`, `.zigcache/`, `.downloads/`.

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

pub fn exe_dir() -> PathBuf {
    std::env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(Path::to_path_buf))
        .unwrap_or_else(|| PathBuf::from("."))
}

pub fn dir() -> PathBuf {
    if let Some(d) = crate::recomp::data_dir() {
        return d;
    }
    let exe = exe_dir();
    if exe.join("portable.txt").is_file() {
        return exe.join("data");
    }
    #[cfg(windows)]
    let base = std::env::var_os("APPDATA").map(|a| PathBuf::from(a).join("Persona PSP Recomp"));
    #[cfg(target_os = "macos")]
    let base = std::env::var_os("HOME").map(|h| PathBuf::from(h).join("Library/Application Support/Persona PSP Recomp"));
    #[cfg(all(not(windows), not(target_os = "macos")))]
    let base = std::env::var_os("XDG_DATA_HOME")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .or_else(|| std::env::var_os("HOME").map(|h| PathBuf::from(h).join(".local/share")))
        .map(|d| d.join("persona-psp-recomp"));
    base.unwrap_or_else(|| exe.join("data"))
}

pub fn game_dir(home: &Path) -> PathBuf {
    home.join("game")
}

pub fn saves_dir(home: &Path) -> PathBuf {
    home.join("ms").join("PSP").join("SAVEDATA")
}

/// This version's game is built, with the EBOOT and disc mods that are on now. After an update, or once those mods
/// change, it is built again (from the copy of the disc image it keeps, see `saved_iso`), so what runs is current.
pub fn is_set_up(home: &Path) -> bool {
    is_built(home) && !mods_changed(home)
}

/// This version's game is in place, whatever mods it was built with.
pub fn is_built(home: &Path) -> bool {
    let g = game_dir(home);
    let version = std::fs::read_to_string(g.join("version.txt")).unwrap_or_default();
    version.trim() == env!("CARGO_PKG_VERSION") && [crate::GAME_EXE, "EBOOT.reloc.prx", "Persona.iso"].iter().all(|f| g.join(f).is_file())
}

/// The EBOOT and disc mods that are on aren't those the game was built with (`game/mods.txt`).
pub fn mods_changed(home: &Path) -> bool {
    let built = std::fs::read_to_string(game_dir(home).join("mods.txt")).unwrap_or_default();
    built != crate::mods::fingerprint(home, &built_mods(home))
}

/// The EBOOT and disc patches the game is built with: of mods that are on and that the player agreed to.
pub fn built_mods(home: &Path) -> Vec<crate::mods::BuildPatch> {
    let s = load(home);
    let all = crate::mods::build_patches(home, &s.mod_order, &|n| !s.mods_off.iter().any(|o| o == n) && s.code_mods.iter().any(|c| c == n));
    crate::mods::chosen(home, all, &s.mod_patch)
}

/// Where the EBOOT mods the game was built with changed the same code: (the one that kept it, the one left out).
pub fn mod_conflicts(home: &Path) -> Vec<(String, String)> {
    std::fs::read_to_string(game_dir(home).join(crate::setup::CONFLICTS))
        .unwrap_or_default()
        .lines()
        .filter_map(|l| l.split_once('\t').map(|(w, l)| (w.to_string(), l.to_string())))
        .collect()
}

/// The copy of the disc image an earlier setup kept, which a new setup can build from again.
pub fn saved_iso(home: &Path) -> Option<std::path::PathBuf> {
    Some(game_dir(home).join("Persona.iso")).filter(|p| p.is_file())
}

/// The player's choices. Unknown or missing keys take their defaults, so a file from an older launcher,
/// or one RecompLauncher wrote part of, still loads.
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
#[serde(default)]
pub struct Settings {
    /// 0 = fit the display, else 1 to 8 times 480×272
    pub scale: u32,
    /// 1 = off, else 2, 4 or 8
    pub msaa: u32,
    /// anisotropic filtering: 1 = off, else 2 to 16 samples
    pub anisotropy: u32,
    /// leave out the PSP's dithering
    pub smooth_gradients: bool,
    /// frames in between the game's, for displays faster than 60 Hz
    pub inbetween_frames: bool,
    /// each frame takes as long as on the PSP, slowdown included
    pub psp_timing: bool,
    /// steps before a dungeon's random battles can start, in percent of the game's own (100 = as it was)
    pub encounter_steps: u32,
    /// frames a second in dungeons: 0 = the game's own (uneven, about 40), else 20, 30 or 60
    pub dungeon_fps: u32,
    /// volumes in percent, 0 to 100: everything, then each kind of sound within it
    pub master_volume: u32,
    pub music_volume: u32,
    pub effects_volume: u32,
    pub movie_volume: u32,
    /// the echo the game puts on its sound effects
    pub effects_echo: bool,
    /// more sound kept ready, for a busy PC; it is heard a little later
    pub large_sound_buffer: bool,
    /// a PPSSPP texture pack folder; empty = none
    pub texture_pack: String,
    pub fullscreen: bool,
    /// PPSSPP's memory stick or SAVEDATA folder, to import saves from at the next start; empty = none
    pub ppsspp_saves: String,
    /// mods switched off, by folder name (src/mods.rs)
    pub mods_off: Vec<String>,
    /// mods with EBOOT or disc patches the player agreed to build into the game: such a mod changes the game's
    /// code, so it is built in only when on and named here (`built_mods`)
    pub code_mods: Vec<String>,
    /// the patch the player picked, by mod, where a mod ships several for the same file (`mods::Mod::patches`):
    /// its path in the mod's folder, with '/'. shortcut: one pick per mod, so a mod with alternatives for both the
    /// EBOOT and the disc decides only the picked one's kind; key it by kind if such a mod turns up.
    pub mod_patch: std::collections::BTreeMap<String, String>,
    /// mods by folder name, the first winning a file over later ones; mods not named follow by name
    pub mod_order: Vec<String>,
}

impl Default for Settings {
    fn default() -> Self {
        Settings {
            scale: 0,
            msaa: 1,
            anisotropy: 1,
            smooth_gradients: false,
            inbetween_frames: false,
            psp_timing: false,
            encounter_steps: 100,
            dungeon_fps: 0,
            master_volume: 100,
            music_volume: 100,
            effects_volume: 100,
            movie_volume: 100,
            effects_echo: true,
            large_sound_buffer: false,
            texture_pack: String::new(),
            fullscreen: false,
            ppsspp_saves: String::new(),
            mods_off: Vec::new(),
            code_mods: Vec::new(),
            mod_patch: Default::default(),
            mod_order: Vec::new(),
        }
    }
}

/// The settings, or the defaults. A file that can't be read as settings is kept as `settings.json.bad-<seconds>` rather
/// than written over by the next save.
pub fn load(home: &Path) -> Settings {
    let path = home.join("settings.json");
    let Ok(b) = std::fs::read(&path) else { return Settings::default() };
    match serde_json::from_slice::<serde_json::Value>(&b).ok().and_then(|v| serde_json::from_value(unquote(v)).ok()) {
        Some(s) => s,
        None => {
            // named by the time, so an earlier bad copy isn't written over
            let secs = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).map_or(0, |d| d.as_secs());
            let bad = home.join(format!("settings.json.bad-{secs}"));
            eprintln!("persona: settings.json can't be read; kept as {}, defaults used", bad.display());
            let _ = std::fs::rename(&path, bad);
            Settings::default()
        }
    }
}

/// RecompLauncher's settings write values as text ("4", "true"): those of number and on/off settings
/// become numbers and true/false again.
fn unquote(v: serde_json::Value) -> serde_json::Value {
    use serde_json::Value;
    let defaults = serde_json::to_value(Settings::default()).unwrap_or_default();
    let Value::Object(m) = v else { return v };
    Value::Object(
        m.into_iter()
            .map(|(k, v)| {
                let t = v.as_str().unwrap_or_default();
                let fixed = match defaults.get(&k) {
                    Some(Value::Number(_)) => t.parse::<u64>().ok().map(Value::from),
                    Some(Value::Bool(_)) => t.parse::<bool>().ok().map(Value::from),
                    _ => None,
                };
                (k, fixed.unwrap_or(v))
            })
            .collect(),
    )
}

/// Changes the settings as one step: reading, changing and writing them is never interleaved with another change
/// from this process (the page's saves, a mod being added, a game starting).
pub fn update(home: &Path, change: impl FnOnce(&mut Settings)) -> std::io::Result<()> {
    let _held = LOCK.lock().unwrap_or_else(|e| e.into_inner());
    let mut s = load(home);
    change(&mut s);
    write(home, &s)
}

static LOCK: std::sync::Mutex<()> = std::sync::Mutex::new(());

/// Writes the settings whole (`update` for a change to them).
pub fn save(home: &Path, s: &Settings) -> std::io::Result<()> {
    let _held = LOCK.lock().unwrap_or_else(|e| e.into_inner());
    write(home, s)
}

/// Written through a temporary file of this write's own, renamed over the old one, so a crash never leaves half a
/// file.
fn write(home: &Path, s: &Settings) -> std::io::Result<()> {
    std::fs::create_dir_all(home)?;
    static N: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
    let tmp = home.join(format!("settings.json.{}-{}.part", std::process::id(), N.fetch_add(1, std::sync::atomic::Ordering::Relaxed)));
    let mut f = std::fs::File::create(&tmp)?;
    std::io::Write::write_all(&mut f, &serde_json::to_vec_pretty(s).unwrap())?;
    // on the disk before it replaces the old file: a power cut then leaves one or the other, never an empty file
    f.sync_all()?;
    drop(f);
    std::fs::rename(tmp, home.join("settings.json"))
}

impl Settings {
    /// The game's environment for these settings (the game reads its options from the environment). The GPU
    /// renderer always: the game draws in software only when no GPU backend starts.
    pub fn env(&self) -> Vec<(&'static str, String)> {
        let mut env = Vec::new();
        let on = |b: bool| if b { "1" } else { "0" }.to_string();
        env.push(("PERSONA_RENDERER", "baiser".into()));
        env.push(("PERSONA_SCALE", self.scale.min(8).to_string()));
        if self.msaa > 1 {
            env.push(("PERSONA_MSAA", self.msaa.min(8).to_string()));
        }
        if self.anisotropy > 1 {
            env.push(("PERSONA_ANISOTROPY", self.anisotropy.min(16).to_string()));
        }
        env.push(("PERSONA_FULL_COLOUR", on(self.smooth_gradients)));
        env.push(("PERSONA_SMOOTH", on(self.inbetween_frames)));
        if !self.texture_pack.is_empty() {
            env.push(("PERSONA_TEXTURES", self.texture_pack.clone()));
        }
        env.push(("PERSONA_PSP_SPEED", on(self.psp_timing)));
        if matches!(self.dungeon_fps, 20 | 30 | 60) {
            env.push(("PERSONA_DUNGEON_FPS", self.dungeon_fps.to_string()));
        }
        if self.encounter_steps != 100 {
            env.push(("PERSONA_ENCOUNTER_STEPS", self.encounter_steps.clamp(10, 2000).to_string()));
        }
        for (name, volume) in [
            ("PERSONA_MASTER_VOLUME", self.master_volume),
            ("PERSONA_MUSIC_VOLUME", self.music_volume),
            ("PERSONA_EFFECTS_VOLUME", self.effects_volume),
            ("PERSONA_MOVIE_VOLUME", self.movie_volume),
        ] {
            env.push((name, volume.min(100).to_string()));
        }
        env.push(("PERSONA_ECHO", on(self.effects_echo)));
        env.push(("PERSONA_AUDIO_LARGE_BUFFER", on(self.large_sound_buffer)));
        if self.fullscreen {
            env.push(("BPR_FULLSCREEN", "1".into()));
        }
        if !self.ppsspp_saves.is_empty() {
            env.push(("PERSONA_IMPORT_PPSSPP", self.ppsspp_saves.clone()));
        }
        env
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn partial_settings_keep_defaults() {
        // "renderer" is a key from before the GPU renderer was the only choice: ignored
        let s: Settings = serde_json::from_str(r#"{"renderer":"software","scale":4,"unknown":1}"#).unwrap();
        assert_eq!(s.scale, 4);
        assert_eq!(s.msaa, 1);
        let env = s.env();
        assert!(env.contains(&("PERSONA_RENDERER", "baiser".into())));
        assert!(env.contains(&("PERSONA_SCALE", "4".into())));
        assert!(!env.iter().any(|(k, _)| *k == "PERSONA_MSAA" || *k == "PERSONA_ANISOTROPY" || *k == "PERSONA_ENCOUNTER_STEPS"));
        let s = Settings { encounter_steps: 200, dungeon_fps: 60, ..s };
        assert!(s.env().contains(&("PERSONA_ENCOUNTER_STEPS", "200".into())));
        assert!(s.env().contains(&("PERSONA_DUNGEON_FPS", "60".into())));
    }

    #[test]
    fn values_written_as_text_load() {
        let home = std::env::temp_dir().join(format!("persona-unquote-{}", std::process::id()));
        std::fs::create_dir_all(&home).unwrap();
        std::fs::write(home.join("settings.json"), r#"{"msaa":"4","anisotropy":"16","fullscreen":"true","texture_pack":"7"}"#).unwrap();
        let s = load(&home);
        assert_eq!((s.msaa, s.anisotropy, s.fullscreen), (4, 16, true));
        assert!(s.env().contains(&("PERSONA_ANISOTROPY", "16".into())));
        let _ = std::fs::remove_dir_all(&home);
    }

    #[test]
    fn sound_settings_reach_the_game() {
        // a file from before these settings: everything at full volume, with the echo
        let old: Settings = serde_json::from_str(r#"{"scale":4}"#).unwrap();
        for name in ["PERSONA_MASTER_VOLUME", "PERSONA_MUSIC_VOLUME", "PERSONA_EFFECTS_VOLUME", "PERSONA_MOVIE_VOLUME"] {
            assert!(old.env().contains(&(name, "100".into())), "{name}");
        }
        assert!(old.env().contains(&("PERSONA_ECHO", "1".into())));
        assert!(old.env().contains(&("PERSONA_AUDIO_LARGE_BUFFER", "0".into())));
        let s = Settings { music_volume: 40, movie_volume: 900, effects_echo: false, large_sound_buffer: true, ..old };
        assert!(s.env().contains(&("PERSONA_MUSIC_VOLUME", "40".into())));
        assert!(s.env().contains(&("PERSONA_MOVIE_VOLUME", "100".into())));
        assert!(s.env().contains(&("PERSONA_ECHO", "0".into())));
        assert!(s.env().contains(&("PERSONA_AUDIO_LARGE_BUFFER", "1".into())));
    }

    #[test]
    fn the_defaults_draw_with_the_gpu() {
        let env = Settings::default().env();
        assert!(env.contains(&("PERSONA_RENDERER", "baiser".into())));
        assert!(env.contains(&("PERSONA_SCALE", "0".into())));
    }
}
