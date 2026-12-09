//! RecompLauncher (recomplauncher.com) installs ports from their GitHub releases and sets them up from the
//! player's own copy, as `recomplauncher.json` describes. It starts this program with `RECOMPLAUNCHER=1` and a
//! data folder of the game's own, `RECOMPLAUNCHER_DATA`, which is then the launcher's home (`home.rs`). Two
//! command lines have no window:
//!
//! - `--prepare --iso=<file> [--eboot=<file>]`: the setup (`setup.rs`). Prints `progress <0 to 1> <text>`
//!   lines, `wrong-input <input> <reason>` for a file of the player's that is wrong, and the reason last when
//!   it fails (exit 1). No ISO given (RecompLauncher's `keeps_copy` run after an update): the game is built
//!   from the copy of the disc image it keeps, or, already built by this version, nothing is done. An ISO
//!   given that is already built from, by this version: `progress 1 Already built`.
//! - `--play [--fullscreen]`: starts the game, waits for it and exits with its code; 2 when not set up, 1 when
//!   it can't start. RecompLauncher's Stop ends only this process, so the game is tied to it (`play.rs`).

use std::ffi::OsString;
use std::path::PathBuf;
use std::sync::Mutex;

use crate::{home, play, setup};

pub fn active() -> bool {
    std::env::var_os("RECOMPLAUNCHER").is_some_and(|v| v == "1")
}

pub fn data_dir() -> Option<PathBuf> {
    std::env::var_os("RECOMPLAUNCHER_DATA")
        .filter(|v| active() && !v.is_empty())
        .map(PathBuf::from)
}

/// Runs `--prepare` or `--play` and returns the exit code; `None` for any other command line (the window).
pub fn run(args: &[OsString]) -> Option<i32> {
    match args.first().and_then(|a| a.to_str()) {
        Some("--prepare") => Some(prepare(&args[1..])),
        Some("--play") => Some(play(&args[1..])),
        _ => None,
    }
}

/// `--name=<value>`, empty values left out
fn value(args: &[OsString], name: &str) -> Option<PathBuf> {
    args.iter().find_map(|a| {
        let s = a.to_str()?;
        let v = s.strip_prefix(name)?.strip_prefix('=')?;
        (!v.is_empty()).then(|| PathBuf::from(v))
    })
}

fn fail(reason: impl std::fmt::Display) -> i32 {
    println!("{reason}");
    1
}

fn prepare(args: &[OsString]) -> i32 {
    let home = home::dir();
    if let Err(e) = std::fs::create_dir_all(&home) {
        return fail(format!("Cannot create the data folder {}: {e}", home.display()));
    }
    if home::is_set_up(&home) {
        let kept = home::saved_iso(&home).and_then(|p| std::fs::metadata(p).ok()).map(|m| m.len());
        let given = value(args, "--iso").and_then(|p| std::fs::metadata(p).ok()).map(|m| m.len());
        if given.is_none() || given == kept {
            println!("progress 1 Already built");
            return 0;
        }
    }
    let Some(iso) = value(args, "--iso").or_else(|| home::saved_iso(&home)) else {
        println!("wrong-input iso Choose your disc image (.iso) of Persona.");
        return fail("The game isn't set up yet: choose your disc image.");
    };
    // One line per change of text or percentage, not one per block copied.
    let last = Mutex::new((String::new(), -1i64));
    let progress = |label: &str, fraction: f64| {
        let percent = (fraction.clamp(0.0, 1.0) * 100.0) as i64;
        let mut last = last.lock().unwrap();
        if last.0 != label || last.1 != percent {
            println!("progress {:.2} {label}", percent as f64 / 100.0);
            *last = (label.to_string(), percent);
        }
    };
    match setup::run_setup(&home, &iso, value(args, "--eboot").as_deref(), &progress) {
        Ok(()) => 0,
        Err(e) => {
            match e.input {
                setup::Input::Iso => println!("wrong-input iso {e}"),
                setup::Input::Eboot => println!("wrong-input eboot {e}"),
                setup::Input::None => {}
            }
            fail(e)
        }
    }
}

fn play(args: &[OsString]) -> i32 {
    let home = home::dir();
    if !home::is_set_up(&home) {
        return 2;
    }
    let fullscreen = args.iter().any(|a| a == "--fullscreen")
        || std::env::var("RECOMPLAUNCHER_MODE").is_ok_and(|m| m == "bigpicture");
    match play::start(&home, fullscreen) {
        Ok(mut child) => child.wait().ok().and_then(|s| s.code()).unwrap_or(1),
        Err(e) => fail(e),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_values() {
        let args: Vec<OsString> = ["--iso=C:/a b.iso", "--eboot="].iter().map(OsString::from).collect();
        assert_eq!(value(&args, "--iso"), Some(PathBuf::from("C:/a b.iso")));
        assert_eq!(value(&args, "--eboot"), None);
        assert_eq!(value(&args, "--is"), None);
    }
}
