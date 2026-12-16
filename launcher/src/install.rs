//! Installing the launcher for this Windows user. A release's `Persona-Setup.exe` is the launcher with the setup kit
//! (`setup/`: the compiler and the port's own code) inside as a zip. Run, it copies itself into a folder of the
//! user's as `Persona.exe`, unpacks the kit beside it, adds shortcuts and an entry in Installed apps (under HKCU: no
//! administrator rights), replaces itself on updates and removes itself on uninstall. The game it builds, the saves
//! and the settings live in the launcher's home (`home.rs`), apart from these files. Adapted from Open Catbox's
//! installer (MIT).

use std::ffi::OsString;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use std::time::{Duration, Instant};

use windows_registry::CURRENT_USER;

pub const EXE: &str = "Persona.exe";
const SHORTCUT: &str = "Persona.lnk";
const UNINSTALL_KEY: &str = r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Persona PSP Recomp";

/// The setup kit as a zip, built into release Setups by `scripts/release.ps1`.
#[cfg(feature = "installer")]
pub const KIT: Option<&[u8]> = Some(include_bytes!(env!("PERSONA_SETUP_KIT")));
#[cfg(not(feature = "installer"))]
pub const KIT: Option<&[u8]> = None;

/// What the command line asks for.
#[derive(Debug, PartialEq)]
pub enum Mode {
    Normal,
    /// `--uninstall`, from Installed apps: show the uninstall screen.
    Uninstall,
    /// `--update [folder]`: replace the installation there (default: the registered one), start it, exit.
    Update(Option<PathBuf>),
    /// `--update-failed <reason>`: started by an update that could not finish.
    UpdateFailed(String),
}

pub fn mode(args: &[OsString]) -> Mode {
    let arg = |i: usize| args.get(i).map(|a| a.to_string_lossy().into_owned());
    match arg(0).as_deref() {
        Some("--uninstall") => Mode::Uninstall,
        Some("--update") => Mode::Update(args.get(1).map(PathBuf::from)),
        Some("--update-failed") => Mode::UpdateFailed(arg(1).unwrap_or_default()),
        _ => Mode::Normal,
    }
}

/// `(step label, fraction 0..1)`
pub type Progress<'a> = &'a dyn Fn(&str, f64);

pub struct Choices {
    pub folder: PathBuf,
    pub menu: bool,
    pub desktop: bool,
}

/// This process is a Setup that has not been installed (a downloaded `Persona-Setup.exe`).
pub fn is_setup() -> bool {
    KIT.is_some()
        && !std::env::current_exe()
            .ok()
            .and_then(|p| p.file_name().map(|n| n.eq_ignore_ascii_case(EXE)))
            .unwrap_or(false)
}

/// This process is the copy registered in Installed apps, the one updates replace.
pub fn is_installed() -> bool {
    let same = |a: &Path, b: &Path| matches!((fs::canonicalize(a), fs::canonicalize(b)), (Ok(a), Ok(b)) if a == b);
    registered_folder().is_some_and(|f| same(&f, &crate::home::exe_dir()))
}

/// The registered installation, else `%LOCALAPPDATA%\Programs\Persona PSP Recomp`.
pub fn default_folder() -> PathBuf {
    registered_folder().unwrap_or_else(|| {
        PathBuf::from(std::env::var_os("LOCALAPPDATA").unwrap_or_default()).join("Programs").join("Persona PSP Recomp")
    })
}

fn registered_folder() -> Option<PathBuf> {
    location(UNINSTALL_KEY)
}

fn location(key: &str) -> Option<PathBuf> {
    let text = CURRENT_USER.open(key).ok()?.get_string("InstallLocation").ok()?;
    let text = text.trim();
    (!text.is_empty()).then(|| PathBuf::from(text))
}

/// Unpacks the kit and copies the launcher into `choices.folder`, adds the chosen shortcuts and the Installed apps
/// entry. Returns the installed launcher.
pub fn install(choices: &Choices, progress: Progress) -> Result<PathBuf, String> {
    let exe = put_files(&choices.folder, Duration::from_secs(3), progress)?;
    progress("Creating shortcuts", 0.9);
    for (wanted, place) in [(choices.menu, Place::Menu), (choices.desktop, Place::Desktop)] {
        if wanted {
            add_shortcut(&place, &exe, false)?;
        }
    }
    progress("Adding Persona to Installed apps", 0.95);
    register(UNINSTALL_KEY, &choices.folder)?;
    progress("Installed", 1.0);
    Ok(exe)
}

/// `--update`: replaces the program files in the installation (its home, with the game and saves, stays), starts
/// it (told the reason if the update failed), and has this downloaded copy deleted once it has exited.
pub fn run_update(folder: Option<PathBuf>) {
    let folder = folder.unwrap_or_else(default_folder);
    // the old launcher exits right after starting this, so its files free up within moments
    let result = put_files(&folder, Duration::from_secs(60), &|_, _| {}).and_then(|exe| {
        for place in [Place::Menu, Place::Desktop] {
            add_shortcut(&place, &exe, true)?;
        }
        register(UNINSTALL_KEY, &folder)
    });
    let args: Vec<OsString> = match &result {
        Ok(()) => vec![],
        Err(e) => vec!["--update-failed".into(), e.into()],
    };
    let _ = start(&folder.join(EXE), &args);
    // compared in full form: %TEMP% is often a short (8.3) path
    let full = |p: PathBuf| fs::canonicalize(&p).unwrap_or(p);
    if let Ok(me) = std::env::current_exe().map(full) {
        if me.starts_with(full(std::env::temp_dir())) && !me.starts_with(full(folder.clone())) {
            let _ = after_exit(std::slice::from_ref(&me), me.parent());
        }
    }
}

/// Unpacks the kit into `folder\setup` (swapped in whole), then writes this program as `Persona.exe`.
fn put_files(folder: &Path, wait: Duration, progress: Progress) -> Result<PathBuf, String> {
    let kit = KIT.ok_or("This launcher was built without the setup kit inside, so it cannot install itself (see launcher/scripts/release.ps1).")?;
    let me = std::env::current_exe().map_err(|e| e.to_string())?;
    let me = fs::read(&me).map_err(|e| format!("Cannot read {}: {e}", me.display()))?;
    fs::create_dir_all(folder).map_err(|e| format!("Cannot create {}: {e}", folder.display()))?;
    progress("Unpacking the compiler and the port's code", 0.1);
    unpack(kit, folder, wait)?;
    progress("Copying the launcher", 0.8);
    let exe = folder.join(EXE);
    place(&exe, &me, wait)?;
    Ok(exe)
}

/// The kit into `folder\setup`: unpacked beside it with Windows' own tar, then swapped in for the old one.
fn unpack(kit: &[u8], folder: &Path, wait: Duration) -> Result<(), String> {
    let zip = folder.join("setup.zip.part");
    let new = folder.join("setup.new");
    let old = folder.join("setup.old");
    let _ = fs::remove_dir_all(&new);
    let _ = fs::remove_dir_all(&old);
    fs::create_dir_all(&new).map_err(|e| format!("Cannot create {}: {e}", new.display()))?;
    fs::write(&zip, kit).map_err(|e| format!("Cannot write {}: {e}", zip.display()))?;
    let mut tar = system("tar.exe");
    tar.arg("-xf").arg(&zip).arg("-C").arg(&new);
    let unpacked = run(tar).map_err(|e| format!("Cannot unpack the setup kit: {e}"));
    let _ = fs::remove_file(&zip);
    if let Err(e) = unpacked {
        let _ = fs::remove_dir_all(&new);
        return Err(e);
    }
    let setup = folder.join("setup");
    if setup.exists() {
        // a setup in progress has the compiler open: wait for it, as for the launcher itself
        if let Err(e) = retry(wait, || fs::rename(&setup, &old)) {
            let _ = fs::remove_dir_all(&new);
            return Err(format!("Cannot replace {}: {e}. Close Persona, then try again.", setup.display()));
        }
    }
    if let Err(e) = retry(wait.max(Duration::from_secs(3)), || fs::rename(&new, &setup)) {
        let _ = fs::rename(&old, &setup); // the old kit back, so the old launcher still works
        let _ = fs::remove_dir_all(&new);
        return Err(format!("Cannot put {} in place: {e}", setup.display()));
    }
    let _ = fs::remove_dir_all(&old);
    Ok(())
}

/// Writes `bytes` beside `to` and swaps it in whole, retrying for `wait` while the old file is still in use.
fn place(to: &Path, bytes: &[u8], wait: Duration) -> Result<(), String> {
    let part = to.with_extension("part");
    fs::write(&part, bytes).map_err(|e| format!("Cannot write {}: {e}", part.display()))?;
    retry(wait, || fs::rename(&part, to)).map_err(|e| {
        let _ = fs::remove_file(&part);
        format!("Cannot replace {}: {e}. Close Persona and the game, then try again.", to.display())
    })
}

fn retry(wait: Duration, mut f: impl FnMut() -> std::io::Result<()>) -> std::io::Result<()> {
    let start = Instant::now();
    loop {
        match f() {
            Ok(()) => return Ok(()),
            Err(e) if start.elapsed() >= wait => return Err(e),
            Err(_) => std::thread::sleep(Duration::from_millis(250)),
        }
    }
}

fn register(key: &str, folder: &Path) -> Result<(), String> {
    let exe = folder.join(EXE);
    fn err(e: impl std::fmt::Display) -> String {
        format!("Cannot add Persona to Installed apps: {e}")
    }
    let k = CURRENT_USER.create(key).map_err(err)?;
    for (name, value) in [
        ("DisplayName", "Persona (PSP recomp)".to_string()),
        ("DisplayVersion", env!("CARGO_PKG_VERSION").to_string()),
        ("Publisher", "Persona PSP Recomp".to_string()),
        ("DisplayIcon", exe.display().to_string()),
        ("InstallLocation", folder.display().to_string()),
        ("UninstallString", format!("\"{}\" --uninstall", exe.display())),
        ("URLInfoAbout", env!("CARGO_PKG_REPOSITORY").to_string()),
    ] {
        k.set_string(name, value).map_err(err)?;
    }
    k.set_u32("EstimatedSize", (folder_size(folder) / 1024) as u32).map_err(err)?;
    k.set_u32("NoModify", 1).map_err(err)?;
    k.set_u32("NoRepair", 1).map_err(err)?;
    Ok(())
}

fn folder_size(dir: &Path) -> u64 {
    fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .map(|e| match e.file_type() {
            Ok(t) if t.is_dir() => folder_size(&e.path()),
            _ => e.metadata().map(|m| m.len()).unwrap_or(0),
        })
        .sum()
}

/// What uninstalling deletes from the home: only what setup builds. Saves (`ms`), mods and settings stay.
const BUILT: [&str; 5] = ["game", "game.old", ".setup", ".objcache", ".zigcache"];

/// Removes the shortcuts and the entry; once this process has exited, the program files in `folder`, the web view's
/// data in `webview`, and the built game and caches in `home` (the copy of the disc image among them). The saves
/// and settings stay, and `folder` goes only if that leaves it empty.
pub fn uninstall(folder: &Path, home: &Path, webview: &[PathBuf]) -> Result<(), String> {
    for place in [Place::Menu, Place::Desktop] {
        remove_shortcut(&place)?;
    }
    let _ = CURRENT_USER.remove_tree(UNINSTALL_KEY);
    let files: Vec<PathBuf> = [folder.join(EXE), folder.join("setup")]
        .into_iter()
        .chain(BUILT.map(|n| home.join(n)))
        .chain(webview.iter().cloned())
        .collect();
    after_exit(&files, Some(folder))
}

/// Starts `program` on its own, in its folder.
pub fn start(program: &Path, args: &[OsString]) -> Result<(), String> {
    Command::new(program)
        .args(args)
        .current_dir(program.parent().unwrap_or(Path::new("")))
        .spawn()
        .map(|_| ())
        .map_err(|e| format!("Cannot start {}: {e}", program.display()))
}

/// A hidden PowerShell that waits for this process to exit, deletes `paths` (retrying while files are still in use,
/// e.g. by the web view) and then `empty_dir` if nothing else is in it.
fn after_exit(paths: &[PathBuf], empty_dir: Option<&Path>) -> Result<(), String> {
    let list = paths.iter().map(|p| quoted(p)).collect::<Vec<_>>().join(",");
    let mut script = format!(
        "Wait-Process -Id {} -EA 0;$f=@({list});foreach($i in 1..30){{Remove-Item -LiteralPath $f -Recurse -Force -EA 0;if(-not($f|?{{Test-Path -LiteralPath $_}})){{break}};Start-Sleep 1}}",
        std::process::id()
    );
    if let Some(dir) = empty_dir {
        script += &format!(";try{{[IO.Directory]::Delete({})}}catch{{}}", quoted(dir));
    }
    let mut c = powershell(&script);
    c.current_dir(std::env::temp_dir()); // a process's own folder cannot be deleted
    c.spawn().map(|_| ()).map_err(|e| e.to_string())
}

/// A Windows tool by its full path, never one that happens to sit in the folder Setup runs from.
fn system(name: &str) -> Command {
    use std::os::windows::process::CommandExt;
    let root = std::env::var_os("SystemRoot").unwrap_or_else(|| "C:\\Windows".into());
    let mut c = Command::new(PathBuf::from(root).join("System32").join(name));
    c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    c
}

fn powershell(script: &str) -> Command {
    let mut c = system(r"WindowsPowerShell\v1.0\powershell.exe");
    c.args(["-NoProfile", "-NonInteractive", "-Command", script]);
    c
}

fn run(mut c: Command) -> Result<(), String> {
    let out = c.output().map_err(|e| e.to_string())?;
    let said = |b: &[u8]| String::from_utf8_lossy(b).trim().to_string();
    if out.status.success() {
        Ok(())
    } else {
        Err(format!("{} {}", said(&out.stderr), said(&out.stdout)).trim().to_string())
    }
}

/// A PowerShell single-quoted string. PowerShell also ends one at the typographic single quotes, so each of
/// those is doubled too.
fn quoted(p: &Path) -> String {
    let mut s = String::from("'");
    for c in p.display().to_string().chars() {
        if matches!(c, '\'' | '\u{2018}' | '\u{2019}' | '\u{201A}' | '\u{201B}') {
            s.push(c);
        }
        s.push(c);
    }
    s.push('\'');
    s
}

/// Where a shortcut goes, as Windows says: the desktop can live in OneDrive.
enum Place<'a> {
    Menu,
    Desktop,
    #[cfg_attr(not(test), allow(dead_code))]
    Folder(&'a Path),
}

impl Place<'_> {
    fn path(&self) -> Result<PathBuf, String> {
        use windows::Win32::UI::Shell::{FOLDERID_Desktop, FOLDERID_Programs};
        let dir = match self {
            Place::Menu => known_folder(&FOLDERID_Programs)?,
            Place::Desktop => known_folder(&FOLDERID_Desktop)?,
            Place::Folder(p) => p.to_path_buf(),
        };
        Ok(dir.join(SHORTCUT))
    }
}

fn known_folder(id: &windows::core::GUID) -> Result<PathBuf, String> {
    use windows::Win32::System::Com::CoTaskMemFree;
    use windows::Win32::UI::Shell::{SHGetKnownFolderPath, KF_FLAG_DEFAULT};
    // SAFETY: the returned string is read once and freed with CoTaskMemFree, as the API asks.
    unsafe {
        let p = SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, None).map_err(|e| format!("Cannot find a system folder: {e}"))?;
        let path = p.to_string().map(PathBuf::from).map_err(|e| e.to_string());
        CoTaskMemFree(Some(p.0 as *const _));
        path
    }
}

/// Creates the shortcut, or with `only_existing` re-points one that is already there.
fn add_shortcut(place: &Place, program: &Path, only_existing: bool) -> Result<(), String> {
    let link = place.path()?;
    if only_existing && !link.exists() {
        return Ok(());
    }
    write_link(&link, program).map_err(|e| format!("Cannot create the shortcut: {e}"))
}

/// A .lnk through IShellLinkW, so any characters in the paths survive.
fn write_link(link: &Path, program: &Path) -> windows::core::Result<()> {
    use windows::core::{Interface, HSTRING};
    use windows::Win32::System::Com::{
        CoCreateInstance, CoInitializeEx, CoUninitialize, IPersistFile, CLSCTX_INPROC_SERVER, COINIT_APARTMENTTHREADED,
    };
    use windows::Win32::UI::Shell::{IShellLinkW, ShellLink};
    // SAFETY: COM calls on this thread; it is set up here when it wasn't, and only then taken down.
    unsafe {
        let ours = CoInitializeEx(None, COINIT_APARTMENTTHREADED).is_ok();
        let result = (|| {
            let l: IShellLinkW = CoCreateInstance(&ShellLink, None, CLSCTX_INPROC_SERVER)?;
            l.SetPath(&HSTRING::from(program.as_os_str()))?;
            if let Some(dir) = program.parent() {
                l.SetWorkingDirectory(&HSTRING::from(dir.as_os_str()))?;
            }
            l.cast::<IPersistFile>()?.Save(&HSTRING::from(link.as_os_str()), true)
        })();
        if ours {
            CoUninitialize();
        }
        result
    }
}

fn remove_shortcut(place: &Place) -> Result<(), String> {
    let link = place.path()?;
    match fs::remove_file(&link) {
        Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(format!("Cannot remove the shortcut: {e}")),
        _ => Ok(()),
    }
}

#[cfg(test)]
mod tests {

    #[test]
    fn uninstalling_keeps_saves_mods_and_settings() {
        for kept in ["ms", "mods", "settings.json", "saves", ""] {
            assert!(!BUILT.contains(&kept), "{kept:?} would be deleted");
        }
    }

    use super::*;

    fn temp(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("persona install's {name}_{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    fn args(list: &[&str]) -> Vec<OsString> {
        list.iter().map(OsString::from).collect()
    }

    #[test]
    fn modes_from_the_command_line() {
        assert_eq!(mode(&args(&[])), Mode::Normal);
        assert_eq!(mode(&args(&["--uninstall"])), Mode::Uninstall);
        assert_eq!(mode(&args(&["--update", r"D:\Games\Persona"])), Mode::Update(Some(r"D:\Games\Persona".into())));
        assert_eq!(mode(&args(&["--update-failed", "busy"])), Mode::UpdateFailed("busy".into()));
        assert_eq!(mode(&args(&["--update"])), Mode::Update(None));
    }

    #[test]
    fn a_file_is_swapped_in_whole_and_replaced_by_the_next_version() {
        let dir = temp("place");
        let to = dir.join(EXE);
        place(&to, b"first", Duration::ZERO).unwrap();
        place(&to, b"second", Duration::ZERO).unwrap();
        assert_eq!(fs::read(&to).unwrap(), b"second");
        assert_eq!(fs::read_dir(&dir).unwrap().count(), 1, "no .part left over");
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn the_kit_is_unpacked_and_replaces_the_old_one_whole() {
        let dir = temp("kit");
        let src = dir.join("src");
        fs::create_dir_all(src.join("zig")).unwrap();
        fs::write(src.join("zig").join("zig.exe"), "new").unwrap();
        fs::write(src.join("build.json"), "{}").unwrap();
        let zip = dir.join("kit.zip");
        let mut tar = system("tar.exe");
        tar.arg("-a").arg("-cf").arg(&zip).arg("-C").arg(&src).arg("zig").arg("build.json");
        run(tar).unwrap();
        let kit = fs::read(&zip).unwrap();
        let folder = dir.join("installed");
        fs::create_dir_all(folder.join("setup")).unwrap();
        fs::write(folder.join("setup").join("stale.txt"), "old").unwrap();
        unpack(&kit, &folder, Duration::ZERO).unwrap();
        assert_eq!(fs::read_to_string(folder.join("setup").join("zig").join("zig.exe")).unwrap(), "new");
        assert!(!folder.join("setup").join("stale.txt").exists(), "the old kit is gone");
        let names: Vec<_> = fs::read_dir(&folder).unwrap().map(|e| e.unwrap().file_name().into_string().unwrap()).collect();
        assert_eq!(names, ["setup"], "nothing left beside it");
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn quotes_that_end_a_powershell_string_are_doubled() {
        assert_eq!(quoted(Path::new("C:\\it's\u{2019}")), "'C:\\it''s\u{2019}\u{2019}'");
    }

    #[test]
    fn a_shortcut_survives_a_folder_with_a_quote_and_other_scripts_in_its_name() {
        // Korean and ŝ are outside both the Japanese and the English ANSI code pages
        let dir = temp("ショート'カット 한글 ŝ");
        let program = dir.join(EXE);
        fs::write(&program, "x").unwrap();
        add_shortcut(&Place::Folder(&dir), &program, true).unwrap();
        assert!(!dir.join(SHORTCUT).exists(), "only_existing creates nothing");
        add_shortcut(&Place::Folder(&dir), &program, false).unwrap();
        assert!(dir.join(SHORTCUT).is_file());
        remove_shortcut(&Place::Folder(&dir)).unwrap();
        assert!(!dir.join(SHORTCUT).exists());
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn the_entry_says_how_to_uninstall() {
        let dir = temp("エントリ");
        fs::write(dir.join(EXE), vec![0; 4096]).unwrap();
        fs::create_dir_all(dir.join("setup")).unwrap();
        fs::write(dir.join("setup").join("build.json"), vec![0; 4096]).unwrap();
        let key = format!(r"Software\Persona PSP Recomp test {}", std::process::id());
        register(&key, &dir).unwrap();
        let k = CURRENT_USER.open(&key).unwrap();
        let uninstall = k.get_string("UninstallString").unwrap();
        let size = k.get_u32("EstimatedSize").unwrap();
        let found = location(&key);
        CURRENT_USER.remove_tree(&key).unwrap();
        assert_eq!(found.as_deref(), Some(dir.as_path()));
        assert_eq!(uninstall, format!("\"{}\" --uninstall", dir.join(EXE).display()));
        assert_eq!(size, 8);
        fs::remove_dir_all(dir).unwrap();
    }
}
