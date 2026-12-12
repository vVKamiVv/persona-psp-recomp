//! Starts the game built at setup, with the player's settings as its environment, its output in a log.

use std::fs::{self, File};
use std::path::Path;
use std::process::{Child, Command, Stdio};

use crate::home;

/// Keeps the last 5 runs' logs: `persona.log` is the newest, then `persona.1.log` to `persona.4.log`.
fn rotate_logs(logs: &Path) {
    for i in (1..4).rev() {
        let _ = fs::rename(logs.join(format!("persona.{i}.log")), logs.join(format!("persona.{}.log", i + 1)));
    }
    let _ = fs::rename(logs.join("persona.log"), logs.join("persona.1.log"));
}

/// Puts the game in a job Windows ends when the launcher ends, so stopping the launcher (RecompLauncher's
/// Stop) stops the game too. One job for the launcher's life, shared by every run.
#[cfg(windows)]
fn end_with_launcher(child: &Child) {
    use std::os::windows::io::AsRawHandle;
    use std::sync::OnceLock;
    use windows_sys::Win32::Foundation::CloseHandle;
    use windows_sys::Win32::System::JobObjects::{
        AssignProcessToJobObject, CreateJobObjectW, JobObjectExtendedLimitInformation, SetInformationJobObject,
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION, JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE,
    };
    static JOB: OnceLock<usize> = OnceLock::new();
    // SAFETY: plain Win32 calls on a job made here and the child's live process handle; the job handle stays
    // open on purpose until this process ends, which is what ends the game with it.
    unsafe {
        let job = *JOB.get_or_init(|| {
            let job = CreateJobObjectW(std::ptr::null(), std::ptr::null());
            if job.is_null() {
                return 0;
            }
            let mut info: JOBOBJECT_EXTENDED_LIMIT_INFORMATION = std::mem::zeroed();
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            let size = std::mem::size_of::<JOBOBJECT_EXTENDED_LIMIT_INFORMATION>() as u32;
            if SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info as *const _ as *const _, size) == 0 {
                CloseHandle(job);
                return 0;
            }
            job as usize
        });
        if job != 0 {
            AssignProcessToJobObject(job as _, child.as_raw_handle() as _);
        }
    }
}

/// Starts the game. `fullscreen` overrides the setting for this run (RecompLauncher's Big Picture mode).
pub fn start(home: &Path, fullscreen: bool) -> Result<Child, String> {
    if !home::is_set_up(home) {
        return Err("The game isn't set up yet.".into());
    }
    let game = home::game_dir(home);
    let logs = home.join("logs");
    fs::create_dir_all(&logs).map_err(|e| e.to_string())?;
    rotate_logs(&logs);
    let log = File::create(logs.join("persona.log")).map_err(|e| e.to_string())?;

    let mut settings = home::load(home);
    settings.fullscreen |= fullscreen;
    let mut cmd = Command::new(game.join(crate::GAME_EXE));
    // image, root (saves land in <home>/ms), 0 = run in a window until closed, the disc image. Relative to the
    // home: the game is a C program and gets its arguments in the ANSI code page, which may not hold every
    // character of the home's path.
    // the disc image a mod patched, when there is one (`setup.rs` apply_mods)
    let disc = if game.join(crate::setup::MODDED_ISO).is_file() { "game/Persona.modded.iso" } else { "game/Persona.iso" };
    cmd.args(["game/EBOOT.reloc.prx", ".", "0", disc])
        .current_dir(home)
        .envs(settings.env())
        .envs(crate::mods::env(home, &settings).map(|m| ("PERSONA_MODS", m)))
        // built with EBOOT or disc mods: RetroAchievements pause, as for mods the game applies (src/ra_persona.c)
        .envs(std::fs::read(game.join("mods.txt")).is_ok_and(|t| !t.is_empty()).then_some(("PERSONA_BUILT_MODS", "1")))
        .stdin(Stdio::null())
        .stdout(log.try_clone().map_err(|e| e.to_string())?)
        .stderr(log);
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let child = cmd.spawn().map_err(|e| format!("The game could not start: {e}"))?;
    #[cfg(windows)]
    end_with_launcher(&child);

    // PPSSPP saves are imported once, at the start that follows choosing the folder.
    if !settings.ppsspp_saves.is_empty() {
        let mut s = home::load(home);
        s.ppsspp_saves.clear();
        let _ = home::save(home, &s);
    }
    Ok(child)
}
