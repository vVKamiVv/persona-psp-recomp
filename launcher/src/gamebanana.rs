//! GameBanana, browsed from the launcher: Persona's page (game 12961) through GameBanana's public API
//! (apiv11), one entry's files and other download links, and a file downloaded into the mods folder.
//!
//! Everything GameBanana returns is someone else's text: names and descriptions are shown as plain text
//! (the page never puts them in as HTML), links are only those GameBanana's own fields give, and a download
//! is checked against the MD5 GameBanana lists for the file before it is unpacked (`mods::add_named`).

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};
use std::sync::OnceLock;

/// Persona (PSP) on GameBanana.
const GAME: u64 = 12961;
const API: &str = "https://gamebanana.com/apiv11";
/// The kinds of entry with files to install; Requests, Questions and the like have none.
const MODELS: [&str; 3] = ["Mod", "Wip", "Sound"];
/// A single download larger than this is refused: no Persona mod comes near it.
pub const MAX_DOWNLOAD: u64 = 8 << 30;

pub fn client() -> &'static reqwest::Client {
    static C: OnceLock<reqwest::Client> = OnceLock::new();
    C.get_or_init(|| {
        // reqwest's rustls has no crypto provider of its own. The updater installs ring's (one per process), so
        // this does too, whichever of them runs first.
        #[allow(deprecated)]
        if rustls::crypto::CryptoProvider::get_default().is_none() {
            let _ = rustls::crypto::ring::default_provider().install_default();
        }
        reqwest::Client::builder()
            .user_agent(concat!("PersonaPSPRecomp/", env!("CARGO_PKG_VERSION"), " (+https://github.com/vVKamiVv/persona-psp-recomp)"))
            // GameBanana, Drive and MEGA all serve over TLS; a redirect to plain HTTP is refused
            .https_only(true)
            .connect_timeout(std::time::Duration::from_secs(20))
            .read_timeout(std::time::Duration::from_secs(60))
            .build()
            .expect("an HTTP client")
    })
}

async fn get_json<T: for<'de> Deserialize<'de>>(url: &str) -> Result<T, String> {
    // GameBanana now and then answers 200 with an empty body: asked again, it answers
    for _ in 0..2 {
        let r = client().get(url).send().await.map_err(|e| format!("GameBanana can't be reached: {e}"))?;
        if !r.status().is_success() {
            return Err(format!("GameBanana answered {}.", r.status()));
        }
        let body = r.bytes().await.map_err(|e| format!("GameBanana's answer can't be read: {e}"))?;
        if !body.is_empty() {
            return serde_json::from_slice(&body).map_err(|e| format!("GameBanana's answer can't be read: {e}"));
        }
    }
    Err("GameBanana sent an empty answer: try again.".into())
}

// --- what the API sends, as far as it is used ---

#[derive(Deserialize, Default)]
#[serde(default)]
struct ApiName {
    #[serde(rename = "_sName")]
    name: String,
}

#[derive(Deserialize, Default)]
#[serde(default)]
struct ApiImage {
    #[serde(rename = "_sBaseUrl")]
    base: String,
    #[serde(rename = "_sFile220")]
    file220: String,
    #[serde(rename = "_sFile530")]
    file530: String,
}

#[derive(Deserialize, Default)]
#[serde(default)]
struct ApiMedia {
    #[serde(rename = "_aImages")]
    images: Vec<ApiImage>,
}

#[derive(Deserialize)]
struct ApiRecord {
    #[serde(rename = "_idRow")]
    id: u64,
    #[serde(rename = "_sModelName")]
    model: String,
    #[serde(rename = "_sName", default)]
    name: String,
    #[serde(rename = "_aRootCategory", default)]
    category: ApiName,
    #[serde(rename = "_aSubmitter", default)]
    submitter: ApiName,
    #[serde(rename = "_sVersion", default)]
    version: String,
    #[serde(rename = "_bHasFiles", default)]
    has_files: bool,
    #[serde(rename = "_aPreviewMedia", default)]
    media: ApiMedia,
}

#[derive(Deserialize, Default)]
#[serde(default)]
struct ApiMeta {
    #[serde(rename = "_bIsComplete")]
    complete: bool,
}

#[derive(Deserialize)]
struct ApiFeed {
    #[serde(rename = "_aMetadata", default)]
    meta: ApiMeta,
    #[serde(rename = "_aRecords", default)]
    records: Vec<ApiRecord>,
}

#[derive(Deserialize)]
struct ApiFile {
    #[serde(rename = "_idRow")]
    id: u64,
    #[serde(rename = "_sFile", default)]
    name: String,
    #[serde(rename = "_nFilesize", default)]
    size: u64,
    #[serde(rename = "_sMd5Checksum", default)]
    md5: String,
    #[serde(rename = "_sDescription", default)]
    description: String,
    #[serde(rename = "_sVersion", default)]
    version: String,
    #[serde(rename = "_bIsArchived", default)]
    archived: bool,
    #[serde(rename = "_sAvResult", default)]
    scan: String,
}

#[derive(Deserialize)]
struct ApiSource {
    #[serde(default)]
    url: String,
    #[serde(default)]
    description: String,
}

#[derive(Deserialize)]
struct ApiPage {
    #[serde(rename = "_sName", default)]
    name: String,
    #[serde(rename = "_aSubmitter", default)]
    submitter: ApiName,
    #[serde(rename = "_sLicense", default)]
    license: String,
    #[serde(rename = "_sDescription", default)]
    description: String,
    #[serde(rename = "_sText", default)]
    text: String,
    #[serde(rename = "_aFiles", default)]
    files: Vec<ApiFile>,
    #[serde(rename = "_aAlternateFileSources", default)]
    sources: Vec<ApiSource>,
    #[serde(rename = "_sProfileUrl", default)]
    page: String,
    #[serde(rename = "_aPreviewMedia", default)]
    media: ApiMedia,
}

// --- what the page gets ---

#[derive(Serialize)]
pub struct Item {
    pub id: u64,
    pub model: String,
    pub name: String,
    pub category: String,
    pub author: String,
    pub version: String,
    /// a small preview on GameBanana's image server, or ""
    pub thumb: String,
}

#[derive(Serialize)]
pub struct Feed {
    pub items: Vec<Item>,
    pub more: bool,
}

#[derive(Serialize)]
pub struct File {
    pub id: u64,
    pub name: String,
    pub size: u64,
    pub note: String,
    pub version: String,
    /// marked old by its author
    pub archived: bool,
    /// GameBanana's virus scan said "clean"
    pub clean: bool,
}

/// A download kept elsewhere (Google Drive, MEGA), as the entry's author listed it.
#[derive(Serialize)]
pub struct Source {
    pub index: usize,
    /// `link_key` of its address, which the mods installed from it keep
    pub key: String,
    pub host: &'static str,
    pub label: String,
}

#[derive(Serialize)]
pub struct Details {
    pub name: String,
    pub author: String,
    pub license: String,
    pub text: String,
    pub files: Vec<File>,
    pub sources: Vec<Source>,
    pub page: String,
    pub images: Vec<String>,
}

/// An image on GameBanana's own image server, or "".
fn image(base: &str, file: &str) -> String {
    if base.starts_with("https://images.gamebanana.com/") && !file.is_empty() && !file.contains(['/', '"', '\'', '\\', ' ']) {
        format!("{base}/{file}")
    } else {
        String::new()
    }
}

/// One page of Persona's entries with files, newest first ("new") or as GameBanana orders them ("default").
pub async fn feed(page: u32, sort: &str) -> Result<Feed, String> {
    let sort = if sort == "default" { "default" } else { "new" };
    let f: ApiFeed = get_json(&format!("{API}/Game/{GAME}/Subfeed?_nPage={}&_sSort={sort}", page.clamp(1, 1000))).await?;
    let items = f
        .records
        .into_iter()
        .filter(|r| r.has_files && MODELS.contains(&r.model.as_str()))
        .map(|r| Item {
            thumb: r.media.images.first().map(|i| image(&i.base, &i.file220)).unwrap_or_default(),
            id: r.id,
            model: r.model,
            name: r.name,
            category: r.category.name,
            author: r.submitter.name,
            version: r.version,
        })
        .collect();
    Ok(Feed { items, more: !f.meta.complete })
}

/// The host of a download link the launcher knows how to fetch, or None.
pub fn host_of(url: &str) -> Option<&'static str> {
    if url.starts_with("https://drive.google.com/file/d/") {
        Some("Google Drive")
    } else if url.starts_with("https://mega.nz/file/") {
        Some("MEGA")
    } else {
        None
    }
}

async fn page(model: &str, id: u64) -> Result<ApiPage, String> {
    if !MODELS.contains(&model) {
        return Err("That kind of GameBanana entry has no files to install.".into());
    }
    get_json(&format!("{API}/{model}/{id}/ProfilePage")).await
}

/// One entry's page: its text as plain text, its files and its other download links.
pub async fn details(model: &str, id: u64) -> Result<Details, String> {
    let p = page(model, id).await?;
    let mut text = plain(&p.text);
    if text.is_empty() {
        text = p.description.trim().to_string();
    }
    Ok(Details {
        name: p.name,
        author: p.submitter.name,
        license: plain(&p.license),
        text,
        files: p
            .files
            .into_iter()
            .map(|f| File {
                id: f.id,
                name: f.name,
                size: f.size,
                note: plain(&f.description),
                version: f.version,
                archived: f.archived,
                clean: f.scan == "clean",
            })
            .collect(),
        sources: p
            .sources
            .iter()
            .enumerate()
            .filter_map(|(index, s)| Some(Source { index, host: host_of(&s.url)?, label: plain(&s.description), key: link_key(&s.url) }))
            .collect(),
        page: if p.page.starts_with("https://gamebanana.com/") { p.page } else { format!("https://gamebanana.com/{}s/{id}", model.to_lowercase()) },
        images: p
            .media
            .images
            .iter()
            .map(|i| image(&i.base, if i.file530.is_empty() { &i.file220 } else { &i.file530 }))
            .filter(|u| !u.is_empty())
            .take(4)
            .collect(),
    })
}

/// What tells a link apart: the MD5 of its address (not the address, which for MEGA holds the file's key).
fn link_key(url: &str) -> String {
    use md5::{Digest, Md5};
    format!("{:x}", Md5::digest(url.as_bytes()))
}

/// How many downloads an entry offers: its files and the links the launcher can fetch.
fn downloads(p: &ApiPage) -> usize {
    p.files.len() + p.sources.iter().filter(|s| host_of(&s.url).is_some()).count()
}

/// A file's name as a mod's: without the extension, '_' as spaces, the first letter a capital.
fn pretty(file: &str) -> String {
    let stem = Path::new(file).file_stem().map(|s| s.to_string_lossy().into_owned()).unwrap_or_default();
    let words = stem.replace('_', " ").split_whitespace().collect::<Vec<_>>().join(" ");
    let mut c = words.chars();
    c.next().map(|f| f.to_uppercase().chain(c).collect()).unwrap_or_default()
}

/// The address of an entry's other download (`Source::index`), looked up again on its page, where it came from, and
/// the mod's name: the entry's, with the link's label when the entry offers several downloads.
pub async fn source_url(model: &str, id: u64, index: usize) -> Result<(String, crate::mods::Origin, String), String> {
    let p = page(model, id).await?;
    let several = downloads(&p) > 1;
    let s = p.sources.get(index).ok_or("That link is no longer on the mod's page.")?;
    host_of(&s.url).ok_or("The launcher can't download from that site.")?;
    let label = plain(&s.description);
    let wanted = if several && !label.is_empty() { format!("{} - {label}", p.name) } else { p.name.clone() };
    let o = crate::mods::Origin { page: p.name.clone(), model: model.into(), id, key: link_key(&s.url), note: label, ..Default::default() };
    Ok((s.url.clone(), o, wanted))
}

/// HTML as plain text: line breaks where blocks end, tags dropped, entities read.
pub fn plain(html: &str) -> String {
    let mut out = String::with_capacity(html.len());
    let mut rest = html;
    while let Some(lt) = rest.find('<') {
        out.push_str(&rest[..lt]);
        let Some(gt) = rest[lt..].find('>') else {
            rest = "";
            break;
        };
        let inner = &rest[lt + 1..lt + gt];
        let closing = inner.starts_with('/');
        let tag = inner.trim_start_matches('/').to_ascii_lowercase();
        let tag = tag.split(|c: char| c.is_whitespace() || c == '/').next().unwrap_or("").to_string();
        if tag == "li" {
            if !closing {
                out.push_str("\n• ");
            }
        } else if matches!(tag.as_str(), "br" | "p" | "div" | "h1" | "h2" | "h3" | "h4" | "tr" | "ul" | "ol" | "blockquote") {
            out.push('\n');
        }
        rest = &rest[lt + gt + 1..];
    }
    out.push_str(rest);
    let decoded = entities(&out);
    let mut lines: Vec<&str> = Vec::new();
    for l in decoded.lines().map(str::trim) {
        if !(l.is_empty() && lines.last().is_none_or(|p| p.is_empty())) {
            lines.push(l);
        }
    }
    while lines.last().is_some_and(|l| l.is_empty()) {
        lines.pop();
    }
    lines.join("\n")
}

fn entities(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    let mut rest = s;
    while let Some(amp) = rest.find('&') {
        out.push_str(&rest[..amp]);
        let after = &rest[amp + 1..];
        let end = after.find(';').filter(|&e| e <= 10);
        let ch = end.and_then(|e| match &after[..e] {
            "amp" => Some('&'),
            "lt" => Some('<'),
            "gt" => Some('>'),
            "quot" => Some('"'),
            "apos" | "#39" => Some('\''),
            "nbsp" => Some(' '),
            n if n.starts_with("#x") || n.starts_with("#X") => u32::from_str_radix(&n[2..], 16).ok().and_then(char::from_u32),
            n if n.starts_with('#') => n[1..].parse().ok().and_then(char::from_u32),
            _ => None,
        });
        match (ch, end) {
            (Some(c), Some(e)) => {
                out.push(c);
                rest = &after[e + 1..];
            }
            _ => {
                out.push('&');
                rest = after;
            }
        }
    }
    out.push_str(rest);
    out
}

/// A file name for a download, from an untrusted one: its last part, without characters file systems refuse.
pub fn safe_name(name: &str) -> String {
    let last = name.rsplit(['/', '\\']).next().unwrap_or("");
    let clean: String = last.chars().map(|c| if c.is_control() || "<>:\"|?*".contains(c) { '_' } else { c }).collect();
    let clean = clean.trim_matches(|c| c == '.' || c == ' ');
    if clean.is_empty() { "download".into() } else { crate::mods::not_device(&clean.chars().take(120).collect::<String>()) }
}

pub fn downloads_dir(home: &Path) -> PathBuf {
    home.join(".downloads")
}

/// Writes a response's body into `<home>/.downloads/<name>`, each chunk passed through `each` first (MEGA's
/// decryption), calling `progress(fraction)`, and returns the file. Refuses past `limit` bytes; a stopped download
/// leaves nothing behind.
pub async fn save(
    home: &Path,
    mut r: reqwest::Response,
    name: &str,
    limit: u64,
    progress: &(dyn Fn(f64) + Sync),
    each: &mut (dyn FnMut(&mut [u8]) + Send),
) -> Result<PathBuf, String> {
    use std::io::Write;
    let dir = downloads_dir(home);
    std::fs::create_dir_all(&dir).map_err(|e| format!("Cannot create the downloads folder: {e}"))?;
    let path = dir.join(safe_name(name));
    let part = dir.join(format!("{}.part", safe_name(name)));
    let total = r.content_length().filter(|&n| n > 0);
    if total.is_some_and(|n| n > limit) {
        return Err("This file is larger than a mod should be.".into());
    }
    let mut f = std::fs::File::create(&part).map_err(|e| format!("Cannot save the download: {e}"))?;
    let mut done = 0u64;
    let mut shown = u64::MAX;
    let result = async {
        while let Some(chunk) = r.chunk().await.map_err(|e| format!("The download stopped: {e}"))? {
            done += chunk.len() as u64;
            if done > limit {
                return Err("This file is larger than a mod should be.".to_string());
            }
            let mut chunk = chunk.to_vec();
            each(&mut chunk);
            f.write_all(&chunk).map_err(|e| format!("Cannot save the download: {e}"))?;
            if let Some(t) = total {
                let pc = done * 100 / t.max(1);
                if pc != shown {
                    shown = pc;
                    progress(pc as f64 / 100.0);
                }
            }
        }
        f.sync_all().map_err(|e| format!("Cannot save the download: {e}"))
    }
    .await;
    drop(f);
    if let Err(e) = result {
        let _ = std::fs::remove_file(&part);
        return Err(e);
    }
    std::fs::rename(&part, &path).map_err(|e| format!("Cannot save the download: {e}"))?;
    Ok(path)
}

pub fn md5_of(path: &Path) -> std::io::Result<String> {
    use md5::{Digest, Md5};
    let mut h = Md5::new();
    std::io::copy(&mut std::fs::File::open(path)?, &mut h)?;
    Ok(format!("{:x}", h.finalize()))
}

/// Adds a downloaded file to the mods folder: in place of the mod it was installed as before, else of `replace` (an
/// older version from the same entry, which the player chose to replace), else under `wanted` (" (2)" when taken).
/// The mod keeps where it came from.
pub fn add_from(home: &Path, path: &Path, wanted: &str, o: &crate::mods::Origin, replace: Option<&str>) -> Result<String, String> {
    // a mod of the mods folder by its exact name, installed from this very entry
    let same_entry = |n: &&str| {
        crate::mods::taken(home, n).as_deref() == Some(*n) && crate::mods::origin(home, n).is_some_and(|x| (x.model.as_str(), x.id) == (o.model.as_str(), o.id))
    };
    let name = match crate::mods::installed(home, o).or_else(|| replace.filter(same_entry).map(String::from)) {
        Some(n) => crate::mods::add_named(home, path, &n, true)?,
        None => crate::mods::add_named(home, path, wanted, false)?,
    };
    // the mod is in place either way: what follows (the code-mod consent, lib.rs added) must still run
    if let Err(e) = crate::mods::set_origin(home, &name, o) {
        eprintln!("persona: {name}: where it came from can't be kept: {e}");
    }
    Ok(name)
}

/// `add_from`, then removes the download.
pub async fn add_download(home: &Path, path: PathBuf, wanted: String, o: crate::mods::Origin, replace: Option<String>) -> Result<String, String> {
    let home = home.to_path_buf();
    tauri::async_runtime::spawn_blocking(move || {
        let r = add_from(&home, &path, &wanted, &o, replace.as_deref());
        let _ = std::fs::remove_file(&path);
        r
    })
    .await
    .map_err(|e| e.to_string())?
}

/// Downloads one of an entry's files from GameBanana, checks it against the MD5 GameBanana lists, and adds it to
/// the mods folder: under the entry's name, or the file's when the entry offers several downloads. The file is looked up again on the entry's page, so only a file that
/// page lists is fetched, and only from GameBanana's own download address.
pub async fn install(home: &Path, model: &str, id: u64, file: u64, replace: Option<String>, progress: &(dyn Fn(f64) + Sync)) -> Result<String, String> {
    let p = page(model, id).await?;
    let f = p.files.iter().find(|f| f.id == file).ok_or("That file is no longer on the mod's page.")?;
    // refused before the download, not after it
    if f.name.to_lowercase().ends_with(".rar") {
        return Err(RAR.into());
    }
    let limit = if f.size > 0 { f.size.min(MAX_DOWNLOAD) } else { MAX_DOWNLOAD };
    let r = client().get(format!("https://gamebanana.com/dl/{file}")).send().await.map_err(|e| format!("The download didn't start: {e}"))?;
    if !r.status().is_success() {
        return Err(format!("GameBanana refused the download ({}).", r.status()));
    }
    let path = save(home, r, &f.name, limit, progress, &mut |_| {}).await?;
    let sum = md5_of(&path).map_err(|e| e.to_string())?;
    if !f.md5.is_empty() && !sum.eq_ignore_ascii_case(&f.md5) {
        let _ = std::fs::remove_file(&path);
        return Err("The download doesn't match GameBanana's checksum: try again.".into());
    }
    let wanted = if downloads(&p) > 1 || p.name.trim().is_empty() { pretty(&f.name) } else { p.name.clone() };
    let o = crate::mods::Origin {
        page: p.name.clone(),
        model: model.into(),
        id,
        file: Some(file),
        version: f.version.clone(),
        note: plain(&f.description),
        ..Default::default()
    };
    add_download(home, path, wanted, o, replace).await
}

/// RAR archives can't be unpacked here (`mods::add_named`).
pub const RAR: &str = "This file is a RAR archive, which the launcher can't unpack yet: download it from the mod's page, unpack it, and add its folder on the Mods screen.";

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn html_becomes_plain_text() {
        let t = plain("<p>Hello &amp; <b>welcome</b></p><ul><li>one</li><li>two&#39;s</li></ul><br><br><br>end &copy; &#x41;");
        assert_eq!(t, "Hello & welcome\n\n• one\n• two's\n\nend &copy; A");
        assert_eq!(plain("<script>alert(1)</script>x"), "alert(1)x", "tags go, their text stays as text");
        assert_eq!(plain("a < b"), "a", "an unclosed tag ends the text");
    }

    #[test]
    fn only_known_hosts_and_image_servers() {
        assert_eq!(host_of("https://drive.google.com/file/d/abc/view"), Some("Google Drive"));
        assert_eq!(host_of("https://mega.nz/file/abc#key"), Some("MEGA"));
        assert_eq!(host_of("https://example.com/x.zip"), None);
        assert_eq!(host_of("https://mega.nz.example.com/file/x"), None);
        assert_eq!(image("https://images.gamebanana.com/img/ss/mods", "220-90_a.jpg"), "https://images.gamebanana.com/img/ss/mods/220-90_a.jpg");
        assert_eq!(image("https://evil.example/img", "a.jpg"), "");
        assert_eq!(image("https://images.gamebanana.com/img", "a\".jpg"), "");
    }

    /// Reads GameBanana's live API (no downloads): PERSONA_NET=1. Skipped without it.
    #[test]
    fn reads_the_live_api() {
        if std::env::var_os("PERSONA_NET").is_none() {
            eprintln!("PERSONA_NET not set: skipped");
            return;
        }
        let rt = tauri::async_runtime::block_on(async {
            let f = feed(1, "new").await.unwrap();
            let d = details("Wip", 68611).await.unwrap();
            (f, d)
        });
        let (f, d) = rt;
        assert!(!f.items.is_empty() && f.items.iter().all(|i| MODELS.contains(&i.model.as_str())));
        eprintln!("{} entries on page 1; first: {} ({})", f.items.len(), f.items[0].name, f.items[0].model);
        eprintln!("{}: {} files, sources {:?}", d.name, d.files.len(), d.sources.iter().map(|s| (s.host, s.label.as_str())).collect::<Vec<_>>());
        assert!(d.sources.iter().any(|s| s.host == "Google Drive") && d.sources.iter().any(|s| s.host == "MEGA"));
        assert!(d.text.len() > 100 && !d.text.contains('<'), "plain text");
    }

    #[test]
    fn a_file_name_becomes_a_mod_name() {
        assert_eq!(pretty("personaencountermod_psx_music_v1.7z"), "Personaencountermod psx music v1");
        assert_eq!(pretty("persona_music_restoration_v15.zip"), "Persona music restoration v15");
        assert_eq!(pretty(""), "");
    }

    #[test]
    fn download_names_stay_in_the_folder() {
        assert_eq!(safe_name("../../evil.7z"), "evil.7z");
        assert_eq!(safe_name("C:\\x\\mod.zip"), "mod.zip");
        assert_eq!(safe_name("a:b?.zip"), "a_b_.zip");
        assert_eq!(safe_name(".."), "download");
        assert_eq!(safe_name("NUL.7z"), "_NUL.7z");
    }
}
