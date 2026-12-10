//! The Persona PSP recomp's launcher: sets the game up from the player's ISO (`setup.rs`), keeps their
//! settings (`home.rs`), lists their saves (`saves.rs`) and starts the game (`play.rs`). RecompLauncher drives
//! the same steps through `--prepare` and `--play` (`recomp.rs`). On Windows a release's Setup installs and updates
//! the launcher itself (`install.rs`). The window is a web page (`ui/`).

pub mod eboot;
pub mod home;
#[cfg(windows)]
pub mod install;
pub mod iso;
pub mod mods;
pub mod play;
pub mod ra;
pub mod recomp;
pub mod saves;
pub mod setup;

use serde::Serialize;
use std::path::PathBuf;
use tauri::{Emitter, Manager};

/// The game built at setup, in `<home>/game`.
pub const GAME_EXE: &str = if cfg!(windows) { "persona.exe" } else { "persona" };

#[derive(Serialize)]
struct State {
    set_up: bool,
    version: &'static str,
    home: PathBuf,
    settings: home::Settings,
    slots: Vec<saves::Slot>,
    /// started by RecompLauncher: setup and updates are its job there
    recomplauncher: bool,
    program: Program,
    /// the copy of the disc image an earlier setup kept, to build again from after an update
    saved_iso: Option<PathBuf>,
    mods: Vec<mods::Mod>,
    /// the RetroAchievements player signed in, or ""
    ra_user: String,
}

/// The launcher itself: a Setup to install, the installed copy (which updates itself), or a portable copy.
#[derive(Serialize, Default)]
struct Program {
    /// a downloaded Setup: the page shows the install screen
    setup: bool,
    /// the copy in Installed apps
    installed: bool,
    /// updates itself: the installed copy on Windows, the AppImage, the macOS app
    updates: bool,
    /// where it is installed, or would be
    folder: PathBuf,
    /// started from Installed apps' Uninstall
    uninstall: bool,
    /// why the last update could not finish
    update_error: Option<String>,
}

#[cfg(windows)]
fn program() -> Program {
    let mode = install::mode(&std::env::args_os().skip(1).collect::<Vec<_>>());
    let rl = recomp::active();
    let setup = !rl && install::is_setup();
    let installed = !rl && !setup && install::is_installed();
    Program {
        setup,
        installed,
        updates: installed,
        folder: if installed { home::exe_dir() } else { install::default_folder() },
        uninstall: installed && mode == install::Mode::Uninstall,
        update_error: match mode {
            install::Mode::UpdateFailed(e) => Some(e),
            _ => None,
        },
    }
}

#[cfg(not(windows))]
fn program() -> Program {
    Program { updates: self_updating(), ..Program::default() }
}

/// The copy the updater can replace: an AppImage, or the macOS app; not under RecompLauncher, which updates it.
#[cfg(not(windows))]
fn self_updating() -> bool {
    let bundle = if cfg!(target_os = "macos") {
        home::exe_dir().ends_with("Contents/MacOS")
    } else {
        std::env::var_os("APPIMAGE").is_some()
    };
    bundle && !recomp::active()
}

#[tauri::command]
fn state() -> State {
    let home = home::dir();
    let settings = home::load(&home);
    let mods = mods::list(&home, &settings.mods_off);
    State {
        set_up: home::is_set_up(&home),
        version: env!("CARGO_PKG_VERSION"),
        slots: saves::list(&home::saves_dir(&home)),
        settings,
        mods,
        home,
        recomplauncher: recomp::active(),
        program: program(),
        saved_iso: home::saved_iso(&home::dir()),
        ra_user: ra::user(&home::dir()),
    }
}

#[tauri::command]
fn save_settings(settings: home::Settings) -> Result<(), String> {
    home::save(&home::dir(), &settings).map_err(|e| e.to_string())
}

#[derive(Serialize, Clone)]
struct Progress {
    label: String,
    fraction: f64,
}

#[derive(Serialize, Clone)]
struct SetupDone {
    error: Option<String>,
    /// "iso", "eboot" or "" (not about a file of the player's)
    input: &'static str,
}

/// Runs the setup on a thread of its own; the page hears `setup-progress` and then `setup-done`.
#[tauri::command]
fn start_setup(app: tauri::AppHandle, iso: PathBuf, eboot: Option<PathBuf>) {
    std::thread::spawn(move || {
        let home = home::dir();
        let emit = |label: &str, fraction: f64| {
            let _ = app.emit("setup-progress", Progress { label: label.into(), fraction });
        };
        let done = match setup::run_setup(&home, &iso, eboot.as_deref(), &emit) {
            Ok(()) => SetupDone { error: None, input: "" },
            Err(e) => SetupDone {
                input: match e.input {
                    setup::Input::Iso => "iso",
                    setup::Input::Eboot => "eboot",
                    setup::Input::None => "",
                },
                error: Some(e.message),
            },
        };
        let _ = app.emit("setup-done", done);
    });
}

/// Starts the game; the page hears `game-exit` with its exit code when it ends.
#[tauri::command]
fn play_game(app: tauri::AppHandle) -> Result<(), String> {
    let mut child = play::start(&home::dir(), false)?;
    std::thread::spawn(move || {
        let code = child.wait().ok().and_then(|s| s.code());
        let _ = app.emit("game-exit", code);
    });
    Ok(())
}

/// Opens one of the home's folders in the file manager: "saves", "logs" or "home".
/// Puts a mod (its folder, .zip or .7z) in the mods folder.
#[tauri::command]
async fn add_mod(path: PathBuf) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || mods::add(&home::dir(), &path)).await.map_err(|e| e.to_string())?
}

/// Signs in to RetroAchievements through the built game (`ra.rs`); the name as RetroAchievements spells it.
#[tauri::command]
async fn ra_sign_in(user: String, password: String) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || ra::sign_in(&home::dir(), &user, &password)).await.map_err(|e| e.to_string())?
}

#[tauri::command]
fn ra_sign_out() -> Result<(), String> {
    ra::sign_out(&home::dir())
}

#[tauri::command]
fn open_folder(which: String) -> Result<(), String> {
    let home = home::dir();
    let dir = match which.as_str() {
        "saves" => home::saves_dir(&home),
        "logs" => home.join("logs"),
        "mods" => mods::dir(&home),
        _ => home,
    };
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    tauri_plugin_opener::open_path(dir, None::<&str>).map_err(|e| e.to_string())
}

/// Installs the launcher (this Setup) and starts the installed copy, which takes over from here.
#[cfg(windows)]
#[tauri::command]
async fn install_program(app: tauri::AppHandle, folder: PathBuf, menu: bool, desktop: bool) -> Result<(), String> {
    if !install::is_setup() {
        return Err("Only the downloaded Setup installs Persona.".into());
    }
    let handle = app.clone();
    let exe = tauri::async_runtime::spawn_blocking(move || {
        let emit = |label: &str, fraction: f64| {
            let _ = handle.emit("install-progress", Progress { label: label.into(), fraction });
        };
        install::install(&install::Choices { folder, menu, desktop }, &emit)
    })
    .await
    .map_err(|e| e.to_string())??;
    install::start(&exe, &[])?;
    app.exit(0);
    Ok(())
}

/// Removes the installed launcher, the game it built and its caches once it has exited. Saves and settings stay.
#[cfg(windows)]
#[tauri::command]
fn uninstall_program(app: tauri::AppHandle) -> Result<(), String> {
    if recomp::active() {
        return Err("Remove Persona in RecompLauncher.".into());
    }
    if !install::is_installed() {
        return Err("Only the installed Persona can uninstall itself.".into());
    }
    let webview: Vec<PathBuf> = app.path().app_local_data_dir().ok().into_iter().collect();
    install::uninstall(&home::exe_dir(), &home::dir(), &webview)?;
    app.exit(0);
    Ok(())
}

#[derive(Serialize)]
struct Update {
    version: String,
    notes: String,
}

/// The newer release, if there is one; only the installed copy updates itself.
#[tauri::command]
async fn check_update(app: tauri::AppHandle) -> Result<Option<Update>, String> {
    use tauri_plugin_updater::UpdaterExt;
    if !program().updates {
        return Ok(None);
    }
    let update = app.updater().map_err(|e| e.to_string())?.check().await.map_err(|e| e.to_string())?;
    Ok(update.map(|u| Update { version: u.version.clone(), notes: u.body.clone().unwrap_or_default() }))
}

/// Downloads the new Setup through the updater, which checks its signature, and starts it with `--update`: it
/// waits for this launcher to exit, replaces it, and starts the new one.
#[cfg(windows)]
#[tauri::command]
async fn install_update(app: tauri::AppHandle) -> Result<(), String> {
    use tauri_plugin_updater::UpdaterExt;
    if recomp::active() {
        return Err("RecompLauncher keeps Persona up to date.".into());
    }
    if !install::is_installed() {
        return Err("Only the installed Persona updates itself.".into());
    }
    let update = app
        .updater()
        .map_err(|e| e.to_string())?
        .check()
        .await
        .map_err(|e| e.to_string())?
        .ok_or("You have the latest version.")?;
    let mut done = 0usize;
    let mut shown = u64::MAX;
    let bytes = update
        .download(
            |chunk, total| {
                done += chunk;
                if let Some(total) = total {
                    // once per percent, not per chunk
                    let percent = done as u64 * 100 / total.max(1);
                    if percent != shown {
                        shown = percent;
                        let fraction = percent as f64 / 100.0;
                        let _ = app.emit("update-progress", Progress { label: "Downloading".into(), fraction });
                    }
                }
            },
            || {},
        )
        .await
        .map_err(|e| e.to_string())?;
    let dir = std::env::temp_dir().join(format!("Persona-update-{}", update.version));
    std::fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    let setup = dir.join("Persona-Setup.exe");
    std::fs::write(&setup, bytes).map_err(|e| format!("Cannot save the update: {e}"))?;
    install::start(&setup, &["--update".into(), home::exe_dir().into()])?;
    app.exit(0);
    Ok(())
}

/// Replaces the AppImage or the macOS app with the new one, checked against its signature, and restarts.
#[cfg(not(windows))]
#[tauri::command]
async fn install_update(app: tauri::AppHandle) -> Result<(), String> {
    use tauri_plugin_updater::UpdaterExt;
    if !self_updating() {
        return Err("This copy of Persona doesn't update itself.".into());
    }
    let update = app
        .updater()
        .map_err(|e| e.to_string())?
        .check()
        .await
        .map_err(|e| e.to_string())?
        .ok_or("You have the latest version.")?;
    let mut done = 0usize;
    let mut shown = u64::MAX;
    update
        .download_and_install(
            |chunk, total| {
                done += chunk;
                if let Some(total) = total {
                    // once per percent, not per chunk
                    let percent = done as u64 * 100 / total.max(1);
                    if percent != shown {
                        shown = percent;
                        let fraction = percent as f64 / 100.0;
                        let _ = app.emit("update-progress", Progress { label: "Downloading".into(), fraction });
                    }
                }
            },
            || {},
        )
        .await
        .map_err(|e| e.to_string())?;
    app.restart()
}

pub fn run() {
    let args: Vec<std::ffi::OsString> = std::env::args_os().skip(1).collect();
    if let Some(code) = recomp::run(&args) {
        std::process::exit(code);
    }
    #[cfg(windows)]
    if let install::Mode::Update(folder) = install::mode(&args) {
        install::run_update(folder);
        return;
    }
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .plugin(tauri_plugin_updater::Builder::new().build())
        .invoke_handler(tauri::generate_handler![
            state,
            save_settings,
            start_setup,
            add_mod,
            play_game,
            open_folder,
            ra_sign_in,
            ra_sign_out,
            #[cfg(windows)]
            install_program,
            #[cfg(windows)]
            uninstall_program,
            check_update,
            install_update
        ])
        .run(tauri::generate_context!())
        .expect("the launcher window could not open");
}
