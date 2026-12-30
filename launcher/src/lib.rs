//! The Persona PSP recomp's launcher: sets the game up from the player's ISO (`setup.rs`), keeps their
//! settings (`home.rs`), lists their saves (`saves.rs`) and starts the game (`play.rs`). RecompLauncher drives
//! the same steps through `--prepare` and `--play` (`recomp.rs`). On Windows a release's Setup installs and updates
//! the launcher itself (`install.rs`). The window is a web page (`ui/`).

pub mod eboot;
pub mod gamebanana;
pub mod home;
pub mod hosts;
#[cfg(windows)]
pub mod install;
pub mod iso;
pub mod mods;
pub mod play;
pub mod ra;
pub mod recomp;
pub mod saves;
pub mod setup;
pub mod xdelta;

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
    /// EBOOT or disc mods were switched since the game was built: it needs building again
    mods_changed: bool,
    /// EBOOT mods built in that change the same code: (the one that kept it, the one left out)
    mod_conflicts: Vec<(String, String)>,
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

/// Off the window's thread: it walks every mod's folders.
#[tauri::command]
async fn state() -> Result<State, String> {
    tauri::async_runtime::spawn_blocking(read_state).await.map_err(|e| e.to_string())
}

fn read_state() -> State {
    let home = home::dir();
    let settings = home::load(&home);
    let mods = mods::list(&home, &settings);
    let changed = home::mods_changed(&home);
    State {
        mods_changed: home::game_dir(&home).join("version.txt").is_file() && changed,
        mod_conflicts: home::mod_conflicts(&home),
        set_up: home::is_built(&home) && !changed,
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

/// The page's settings, all but the agreements to code mods: those change only through `set_mod_on`, so a page whose
/// copy is older than a mod replaced meanwhile can't give a new mod's code an old yes.
#[tauri::command]
fn save_settings(settings: home::Settings) -> Result<(), String> {
    home::update(&home::dir(), |s| {
        let agreed = std::mem::take(&mut s.code_mods);
        *s = settings;
        s.code_mods = agreed;
    })
    .map_err(|e| e.to_string())
}

/// Switches a mod on or off. Switching on a mod that changes the game's code is the player's agreement to it
/// (`Settings::code_mods`), asked for on the page first; switching it off takes that back.
#[tauri::command]
fn set_mod_on(name: String, on: bool) -> Result<(), String> {
    let home = home::dir();
    let code = !mods::build_patches(&home, &[], &|n| n == name).is_empty();
    home::update(&home, |s| {
        s.mods_off.retain(|n| n != &name);
        s.code_mods.retain(|n| n != &name);
        if !on {
            s.mods_off.push(name.clone());
        } else if code {
            s.code_mods.push(name.clone());
        }
    })
    .map_err(|e| e.to_string())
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

/// A mod just added that changes the EBOOT or the disc starts switched off: the player turns it on, and agrees
/// to it, on the Mods screen (`Settings::code_mods`). A replaced mod's agreement was already taken back before its new
/// files went in (`mods::add_named`); a settings file that can't be written is an error, not passed over.
fn added(name: String) -> Result<String, String> {
    let home = home::dir();
    if !mods::build_patches(&home, &[], &|n| n == name).is_empty() {
        home::update(&home, |s| {
            s.mods_off.retain(|n| n != &name);
            s.mods_off.push(name.clone());
            s.code_mods.retain(|n| n != &name);
        })
        .map_err(|e| format!("“{name}” was added, but it couldn't be switched off: {e}. Switch it off on the Mods screen."))?;
    }
    Ok(name)
}

#[derive(Serialize)]
struct AddFailed {
    message: String,
    /// a mod of that name is there already (`message` is its name): the page asks before replacing it
    exists: bool,
}

/// Puts a mod (its folder, .zip or .7z) in the mods folder, in place of the mod of the same name when `replace`.
#[tauri::command]
async fn add_mod(path: PathBuf, replace: bool) -> Result<String, AddFailed> {
    let taken = mods::taken(&home::dir(), &mods::name_for(&path));
    if let (false, Some(name)) = (replace, &taken) {
        return Err(AddFailed { message: name.clone(), exists: true });
    }
    // without `replace`, one of that name added meanwhile gets " (2)": nothing is replaced unasked. Replacing keeps the
    // old folder's name as it was spelled (or moves its settings to the clean one, `mods::add_named`).
    tauri::async_runtime::spawn_blocking(move || {
        let wanted = taken.filter(|_| replace).unwrap_or_else(|| mods::name_for(&path));
        let name = mods::add_named(&home::dir(), &path, &wanted, replace)?;
        mods::forget_origin(&home::dir(), &name);
        Ok(name)
    })
    .await
    .map_err(|e| e.to_string())
    .and_then(|r| r)
    .and_then(added)
    .map_err(|message| AddFailed { message, exists: false })
}

/// Deletes a mod outright, and what the settings kept about it.
#[tauri::command]
async fn delete_mod(name: String) -> Result<(), String> {
    let home = home::dir();
    let (h, n) = (home.clone(), name.clone());
    tauri::async_runtime::spawn_blocking(move || mods::delete(&h, &n)).await.map_err(|e| e.to_string())??;
    home::update(&home, |s| {
        s.mods_off.retain(|n| n != &name);
        s.code_mods.retain(|n| n != &name);
        s.mod_order.retain(|n| n != &name);
        s.mod_patch.remove(&name);
    })
    .map_err(|e| e.to_string())
}

/// One page of Persona's mods on GameBanana.
#[tauri::command]
async fn gb_feed(page: u32, sort: String) -> Result<gamebanana::Feed, String> {
    gamebanana::feed(page, &sort).await
}

#[tauri::command]
async fn gb_details(model: String, id: u64) -> Result<gamebanana::Details, String> {
    gamebanana::details(&model, id).await
}

fn mod_progress(app: &tauri::AppHandle) -> impl Fn(f64) + Sync + '_ {
    move |fraction| {
        let _ = app.emit("mod-progress", Progress { label: "Downloading".into(), fraction });
    }
}

/// Downloads one of an entry's files from GameBanana and adds it, in place of `replace` (an older version from the
/// same entry) when the player chose that; the page hears `mod-progress`.
#[tauri::command]
async fn gb_install(app: tauri::AppHandle, model: String, id: u64, file: u64, replace: Option<String>) -> Result<String, String> {
    gamebanana::install(&home::dir(), &model, id, file, replace, &mod_progress(&app)).await.and_then(added)
}

/// Downloads an entry's Google Drive or MEGA file and adds it. `browser` in the error: the page offers the
/// player's browser instead.
#[tauri::command]
async fn gb_install_link(app: tauri::AppHandle, model: String, id: u64, index: usize, replace: Option<String>) -> Result<String, hosts::Failed> {
    let home = home::dir();
    let failed = |message: String| hosts::Failed { message, browser: false };
    let (url, origin, wanted) = gamebanana::source_url(&model, id, index).await.map_err(failed)?;
    let path = hosts::fetch(&home, &url, &mod_progress(&app)).await?;
    // a link's file type is only known once it is here: a RAR goes to Downloads for the player to unpack
    if path.extension().is_some_and(|e| e.eq_ignore_ascii_case("rar")) {
        let kept = app.path().download_dir().ok().and_then(|d| hosts::keep_download(&path, &d));
        let _ = std::fs::remove_file(&path);
        return Err(failed(match kept {
            Some(to) => format!("This file is a RAR archive, which the launcher can't unpack yet. It is in {}: unpack it, and add its folder on the Mods screen.", to.display()),
            None => gamebanana::RAR.into(),
        }));
    }
    gamebanana::add_download(&home, path, wanted, origin, replace).await.and_then(added).map_err(failed)
}

/// Opens an entry's Google Drive or MEGA link in the player's browser.
#[tauri::command]
async fn gb_open_link(model: String, id: u64, index: usize) -> Result<(), String> {
    let (url, ..) = gamebanana::source_url(&model, id, index).await?;
    tauri_plugin_opener::open_url(url, None::<&str>).map_err(|e| e.to_string())
}

/// Adds the file the player's browser saved for an entry's link (`gb_open_link`) as that link's mod. The file stays
/// in Downloads.
#[tauri::command]
async fn gb_add_download(path: PathBuf, model: String, id: u64, index: usize, replace: Option<String>) -> Result<String, String> {
    let (_, origin, wanted) = gamebanana::source_url(&model, id, index).await?;
    tauri::async_runtime::spawn_blocking(move || gamebanana::add_from(&home::dir(), &path, &wanted, &origin, replace.as_deref()))
        .await
        .map_err(|e| e.to_string())?
        .and_then(added)
}

/// The newest file the player's browser finished saving in Downloads since `since` (ms after 1970).
#[tauri::command]
async fn latest_download(app: tauri::AppHandle, since: u64) -> Option<PathBuf> {
    let dir = app.path().download_dir().ok()?;
    tauri::async_runtime::spawn_blocking(move || hosts::latest_download(&dir, since)).await.ok().flatten()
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

/// Opens one of the home's folders in the file manager: "saves", "logs", "mods" or the home itself.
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

/// The newer release, if there is one; only a copy that updates itself looks (`Program::updates`).
#[tauri::command]
async fn check_update(app: tauri::AppHandle) -> Result<Option<Update>, String> {
    use tauri_plugin_updater::UpdaterExt;
    if !program().updates {
        return Ok(None);
    }
    let update = app.updater().map_err(|e| e.to_string())?.check().await.map_err(|e| e.to_string())?;
    Ok(update.map(|u| Update { version: u.version.clone(), notes: u.body.clone().unwrap_or_default() }))
}

/// The updater's download progress for the page (`update-progress`), once per percent rather than per chunk.
fn update_progress(app: &tauri::AppHandle) -> impl FnMut(usize, Option<u64>) + '_ {
    let (mut done, mut shown) = (0usize, u64::MAX);
    move |chunk, total| {
        done += chunk;
        if let Some(total) = total {
            let percent = done as u64 * 100 / total.max(1);
            if percent != shown {
                shown = percent;
                let _ = app.emit("update-progress", Progress { label: "Downloading".into(), fraction: percent as f64 / 100.0 });
            }
        }
    }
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
    let bytes = update
        .download(
            update_progress(&app),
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
    update
        .download_and_install(
            update_progress(&app),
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
            set_mod_on,
            start_setup,
            add_mod,
            delete_mod,
            gb_feed,
            gb_details,
            gb_install,
            gb_install_link,
            gb_open_link,
            gb_add_download,
            latest_download,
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
