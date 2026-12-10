//! RetroAchievements: signing in and out. The game does the signing in itself (`persona --ra-login <folder>`,
//! src/ra_persona.c in the port), with the same library and User-Agent it plays with; the launcher only hands it
//! the user name and password on stdin. What stays is the token RetroAchievements answers with, in
//! `<home>/retroachievements.json`; the game turns RetroAchievements on when that file is there.

use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use crate::home;

const TOKEN_FILE: &str = "retroachievements.json";

fn token_file(home: &Path) -> PathBuf {
    home.join(TOKEN_FILE)
}

/// The signed-in player's name, or "" when nobody is signed in.
pub fn user(home: &Path) -> String {
    std::fs::read(token_file(home))
        .ok()
        .and_then(|b| serde_json::from_slice::<serde_json::Value>(&b).ok())
        .and_then(|v| v.get("user")?.as_str().map(str::to_owned))
        .unwrap_or_default()
}

/// What the game's sign-in prints: "ok" and the name, or "error" and why, one per line.
fn answer(out: &str) -> Result<String, String> {
    let mut lines = out.lines();
    match (lines.next(), lines.next()) {
        (Some("ok"), Some(name)) if !name.trim().is_empty() => Ok(name.trim().to_owned()),
        (Some("error"), Some(why)) if !why.trim().is_empty() => Err(why.trim().to_owned()),
        _ => Err("The sign-in didn't finish. Try again.".into()),
    }
}

/// Checks what the player typed: the game reads one line each, into buffers of 128 and 256 bytes.
fn check(user: &str, password: &str) -> Result<(), String> {
    if user.trim().is_empty() || password.is_empty() {
        return Err("Enter your RetroAchievements user name and password.".into());
    }
    if user.contains(['\r', '\n']) || password.contains(['\r', '\n']) || user.len() > 100 || password.len() > 200 {
        return Err("That user name or password can't be right.".into());
    }
    Ok(())
}

/// Signs in through the built game. Returns the player's name as RetroAchievements spells it.
pub fn sign_in(home: &Path, user: &str, password: &str) -> Result<String, String> {
    check(user, password)?;
    if !home::is_set_up(home) {
        return Err("Set the game up first, on the Setup screen.".into());
    }
    let mut cmd = Command::new(home::game_dir(home).join(crate::GAME_EXE));
    cmd.args(["--ra-login", "."])
        .current_dir(home)
        // not a game start: RecompLauncher's achievements channel must not hear of it
        .env_remove("RL_SESSION")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    let mut child = cmd.spawn().map_err(|e| format!("The game could not start: {e}"))?;
    {
        let mut stdin = child.stdin.take().ok_or("The game could not start.")?;
        // dropped at the end of this block, so the game sees the end of its input
        let _ = write!(stdin, "{}\n{}\n", user.trim(), password);
    }
    let mut out = String::new();
    if let Some(mut stdout) = child.stdout.take() {
        let _ = stdout.read_to_string(&mut out); // the game gives up after 30 s
    }
    let _ = child.wait();
    answer(&out)
}

/// Signs out: forgets the token. RetroAchievements keeps nothing else here.
pub fn sign_out(home: &Path) -> Result<(), String> {
    match std::fs::remove_file(token_file(home)) {
        Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(e.to_string()),
        _ => Ok(()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_games_answer_is_read() {
        assert_eq!(answer("ok\nPlayer\n"), Ok("Player".into()));
        assert_eq!(answer("error\nWrong password\n"), Err("Wrong password".into()));
        assert!(answer("").is_err());
        assert!(answer("ok\n\n").is_err());
    }

    #[test]
    fn what_cant_be_sent_is_refused() {
        assert!(check("Player", "secret").is_ok());
        assert!(check(" ", "secret").is_err());
        assert!(check("Player", "").is_err());
        assert!(check("Play\ner", "secret").is_err());
        assert!(check("Player", &"x".repeat(201)).is_err());
    }

    #[test]
    fn the_user_comes_from_the_token_file() {
        let dir = std::env::temp_dir().join(format!("persona-ra-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        assert_eq!(user(&dir), "");
        std::fs::write(token_file(&dir), r#"{"user": "Player", "token": "t"}"#).unwrap();
        assert_eq!(user(&dir), "Player");
        sign_out(&dir).unwrap();
        assert_eq!(user(&dir), "");
        sign_out(&dir).unwrap(); // nothing to forget is fine
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
