//! Downloads a GameBanana entry lists from elsewhere: Google Drive and MEGA files (single files, not folders).
//!
//! - Google Drive: its direct download address, with `confirm=t` for files too large for its virus scan. An HTML
//!   page in place of the file means Drive wants the browser (a quota, a sign-in, a changed page).
//! - MEGA: files are encrypted with the key after the link's `#`. MEGA's public API gives the file's name (its
//!   attributes, AES-CBC) and a temporary address; the file is decrypted as it arrives (AES-128-CTR) and checked
//!   against the MAC the key carries (CBC-MACs of its chunks), as MEGA's own clients do.
//!
//! When the service refuses (quota, a changed page), the error says so and the page opens the link in the
//! player's browser instead: the file it saves to Downloads is then added like any other (`latest_download`).

use aes::cipher::{BlockEncrypt, KeyInit, KeyIvInit, StreamCipher};
use aes::Aes128;
use serde::Serialize;
use std::path::{Path, PathBuf};

use crate::gamebanana::{client, save, MAX_DOWNLOAD};

/// Why a download from Drive or MEGA failed; `browser` when the link may still work in the player's browser.
#[derive(Serialize, Debug)]
pub struct Failed {
    pub message: String,
    pub browser: bool,
}

fn failed(message: impl Into<String>, browser: bool) -> Failed {
    Failed { message: message.into(), browser }
}

/// Downloads `url` (one `gamebanana::host_of` accepts) into `<home>/.downloads`; returns the file.
pub async fn fetch(home: &Path, url: &str, progress: &(dyn Fn(f64) + Sync)) -> Result<PathBuf, Failed> {
    if let Some(id) = drive_id(url) {
        drive(home, id, progress).await
    } else if let Some((handle, key)) = mega_link(url) {
        mega(home, &handle, &key, progress).await
    } else {
        Err(failed("The launcher can't download from that site.", true))
    }
}

// --- Google Drive ---

fn drive_id(url: &str) -> Option<&str> {
    let id = url.strip_prefix("https://drive.google.com/file/d/")?.split(['/', '?', '#']).next()?;
    (id.len() >= 10 && id.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-' || c == b'_')).then_some(id)
}

/// The file name a Content-Disposition header gives (RFC 6266: `filename*=UTF-8''…` first, then `filename="…"`).
fn disposition_name(h: &str) -> Option<String> {
    for part in h.split(';').map(str::trim) {
        if let Some(v) = part.strip_prefix("filename*=") {
            let v = v.split_once("''").map_or(v, |(_, rest)| rest);
            return Some(percent_decode(v));
        }
    }
    h.split(';').map(str::trim).find_map(|p| p.strip_prefix("filename=")).map(|v| v.trim_matches('"').to_string())
}

fn percent_decode(s: &str) -> String {
    let b = s.as_bytes();
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        let hex = b.get(i + 1..i + 3).and_then(|h| std::str::from_utf8(h).ok()).and_then(|h| u8::from_str_radix(h, 16).ok());
        if let (b'%', Some(v)) = (b[i], hex) {
            out.push(v);
            i += 3;
            continue;
        }
        out.push(b[i]);
        i += 1;
    }
    String::from_utf8_lossy(&out).into_owned()
}

async fn drive(home: &Path, id: &str, progress: &(dyn Fn(f64) + Sync)) -> Result<PathBuf, Failed> {
    let url = format!("https://drive.usercontent.google.com/download?id={id}&export=download&confirm=t");
    let r = client().get(url).send().await.map_err(|e| failed(format!("Google Drive can't be reached: {e}"), true))?;
    let html = r.headers().get(reqwest::header::CONTENT_TYPE).and_then(|v| v.to_str().ok()).is_some_and(|t| t.starts_with("text/html"));
    if !r.status().is_success() || html {
        return Err(failed("Google Drive wants this file downloaded in a browser (it may be over its download quota).", true));
    }
    let name = r
        .headers()
        .get(reqwest::header::CONTENT_DISPOSITION)
        .and_then(|v| v.to_str().ok())
        .and_then(disposition_name)
        .unwrap_or_else(|| format!("{id}.bin"));
    save(home, r, &name, MAX_DOWNLOAD, progress, &mut |_| {}).await.map_err(|e| failed(e, true))
}

// --- MEGA ---

/// base64url without padding, as MEGA writes keys and attributes.
fn b64(s: &str) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(s.len() * 3 / 4);
    let (mut acc, mut bits) = (0u32, 0);
    for c in s.bytes() {
        let v = match c {
            b'A'..=b'Z' => c - b'A',
            b'a'..=b'z' => c - b'a' + 26,
            b'0'..=b'9' => c - b'0' + 52,
            b'-' | b'+' => 62,
            b'_' | b'/' => 63,
            b'=' => break,
            _ => return None,
        };
        acc = (acc << 6) | u32::from(v);
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            out.push((acc >> bits) as u8);
        }
    }
    Some(out)
}

/// `https://mega.nz/file/<handle>#<key>`: the handle and the 256-bit key.
fn mega_link(url: &str) -> Option<(String, [u8; 32])> {
    let (handle, key) = url.strip_prefix("https://mega.nz/file/")?.split_once('#')?;
    if handle.is_empty() || !handle.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-' || c == b'_') {
        return None;
    }
    let key: [u8; 32] = b64(key)?.try_into().ok()?;
    Some((handle.to_string(), key))
}

/// The file's AES key (the link key's halves XORed), the CTR nonce, and the MAC the file must end with.
fn mega_keys(k: &[u8; 32]) -> ([u8; 16], [u8; 8], [u8; 8]) {
    let mut aes = [0u8; 16];
    for i in 0..16 {
        aes[i] = k[i] ^ k[i + 16];
    }
    (aes, k[16..24].try_into().unwrap(), k[24..32].try_into().unwrap())
}

/// MEGA's file MAC: a CBC-MAC per chunk (128 KB, 256 KB, … up to 1 MB, then 1 MB each), each started from the
/// nonce twice, folded into one CBC-MAC of the chunk MACs; condensed to 8 bytes.
struct Mac {
    aes: Aes128,
    start: [u8; 16],
    chunk: [u8; 16],
    file: [u8; 16],
    block: [u8; 16],
    fill: usize,
    at: u64,
    len: u64,
    n: u64,
}

impl Mac {
    fn new(key: &[u8; 16], nonce: &[u8; 8]) -> Self {
        let mut start = [0u8; 16];
        start[..8].copy_from_slice(nonce);
        start[8..].copy_from_slice(nonce);
        Mac { aes: Aes128::new(key.into()), start, chunk: start, file: [0; 16], block: [0; 16], fill: 0, at: 0, len: 128 << 10, n: 1 }
    }

    fn enc(aes: &Aes128, x: &mut [u8; 16]) {
        aes.encrypt_block(x.into());
    }

    fn block_done(&mut self) {
        for i in 0..16 {
            self.chunk[i] ^= self.block[i];
        }
        Self::enc(&self.aes, &mut self.chunk);
        self.block = [0; 16];
        self.fill = 0;
    }

    fn chunk_done(&mut self) {
        if self.fill > 0 {
            self.block_done(); // the last block, zero-padded
        }
        for i in 0..16 {
            self.file[i] ^= self.chunk[i];
        }
        Self::enc(&self.aes, &mut self.file);
        self.chunk = self.start;
        self.at = 0;
        self.n += 1;
        self.len = self.n.min(8) * (128 << 10);
    }

    fn update(&mut self, mut data: &[u8]) {
        while !data.is_empty() {
            let room = ((16 - self.fill) as u64).min(self.len - self.at) as usize;
            let k = room.min(data.len());
            self.block[self.fill..self.fill + k].copy_from_slice(&data[..k]);
            self.fill += k;
            self.at += k as u64;
            data = &data[k..];
            if self.fill == 16 {
                self.block_done();
            }
            if self.at == self.len {
                self.chunk_done();
            }
        }
    }

    fn finish(mut self) -> [u8; 8] {
        if self.at > 0 || self.fill > 0 {
            self.chunk_done();
        }
        let f = self.file;
        let mut out = [0u8; 8];
        for i in 0..4 {
            out[i] = f[i] ^ f[i + 4];
            out[i + 4] = f[i + 8] ^ f[i + 12];
        }
        out
    }
}

/// The file name in MEGA's attributes: AES-CBC with a zero IV, "MEGA" then JSON, zero-padded.
fn mega_name(at: &str, key: &[u8; 16]) -> Option<String> {
    let mut b = b64(at)?;
    if b.is_empty() || b.len() % 16 != 0 {
        return None;
    }
    let aes = Aes128::new(key.into());
    let mut prev = [0u8; 16];
    for c in b.chunks_mut(16) {
        let ct: [u8; 16] = c.try_into().ok()?;
        aes::cipher::BlockDecrypt::decrypt_block(&aes, c.into());
        for i in 0..16 {
            c[i] ^= prev[i];
        }
        prev = ct;
    }
    let json = b.strip_prefix(b"MEGA")?;
    let end = json.iter().rposition(|&c| c == b'}')? + 1;
    let v: serde_json::Value = serde_json::from_slice(&json[..end]).ok()?;
    v.get("n")?.as_str().map(str::to_string)
}

async fn mega(home: &Path, handle: &str, key: &[u8; 32], progress: &(dyn Fn(f64) + Sync)) -> Result<PathBuf, Failed> {
    let (aes, nonce, want) = mega_keys(key);
    let body = serde_json::json!([{ "a": "g", "g": 1, "ssl": 1, "p": handle }]);
    let r = client()
        .post("https://g.api.mega.co.nz/cs?id=0")
        .json(&body)
        .send()
        .await
        .map_err(|e| failed(format!("MEGA can't be reached: {e}"), true))?;
    let v: serde_json::Value = r.json().await.map_err(|_| failed("MEGA's answer can't be read.", true))?;
    // an error is a negative number, alone or in the array
    let first = if v.is_array() { v.get(0).cloned().unwrap_or_default() } else { v };
    if let Some(code) = first.as_i64() {
        return Err(match code {
            -9 | -16 => failed("This file is no longer on MEGA.", false),
            -17 | -18 => failed("MEGA is refusing downloads for now (its transfer quota).", true),
            _ => failed(format!("MEGA refused the download ({code})."), true),
        });
    }
    let size = first.get("s").and_then(|s| s.as_u64()).ok_or_else(|| failed("MEGA's answer can't be read.", true))?;
    let url = first.get("g").and_then(|g| g.as_str()).filter(|u| u.starts_with("https://"));
    let url = url.ok_or_else(|| failed("MEGA gave no download address.", true))?;
    if size > MAX_DOWNLOAD {
        return Err(failed("This file is larger than a mod should be.", false));
    }
    let name = first.get("at").and_then(|a| a.as_str()).and_then(|a| mega_name(a, &aes)).unwrap_or_else(|| format!("{handle}.bin"));
    // asked for with "ssl": 1, the address is HTTPS: the MAC alone proves nothing, as the key is public on the page
    let r = client().get(url).send().await.map_err(|e| failed(format!("MEGA can't be reached: {e}"), true))?;
    if !r.status().is_success() {
        let quota = r.status().as_u16() == 509;
        return Err(failed(if quota { "MEGA's transfer quota is used up for now." } else { "MEGA refused the download." }, true));
    }
    let mut iv = [0u8; 16];
    iv[..8].copy_from_slice(&nonce);
    let mut ctr = ctr::Ctr128BE::<Aes128>::new((&aes).into(), (&iv).into());
    let mut mac = Mac::new(&aes, &nonce);
    let mut each = |c: &mut [u8]| {
        ctr.apply_keystream(c);
        mac.update(c);
    };
    let path = save(home, r, &name, size, progress, &mut each).await.map_err(|e| failed(e, true))?;
    let got = std::fs::metadata(&path).map(|m| m.len()).unwrap_or(0);
    if got != size || mac.finish() != want {
        let _ = std::fs::remove_file(&path);
        return Err(failed("The file from MEGA arrived damaged: try again.", true));
    }
    Ok(path)
}

/// The newest file in `downloads` saved since `since` (ms after 1970) that a browser has finished: for a file the
/// player downloaded in their browser after the launcher couldn't.
pub fn latest_download(downloads: &Path, since: u64) -> Option<PathBuf> {
    let since = std::time::UNIX_EPOCH + std::time::Duration::from_millis(since);
    std::fs::read_dir(downloads)
        .ok()?
        .flatten()
        .filter_map(|e| {
            let m = e.metadata().ok()?;
            let name = e.file_name().to_string_lossy().to_lowercase();
            let partial = [".crdownload", ".part", ".tmp", ".download", ".partial"].iter().any(|x| name.ends_with(x));
            // Firefox keeps an empty file of the final name beside its .part until it finishes
            let mut part = e.path().into_os_string();
            part.push(".part");
            let t = m.modified().ok()?;
            let done = m.is_file() && m.len() > 0 && !partial && !Path::new(&part).exists();
            (done && !name.starts_with('.') && t >= since).then(|| (t, e.path()))
        })
        .max_by_key(|(t, _)| *t)
        .map(|(_, p)| p)
}

/// Puts a downloaded file in the player's Downloads folder under a name no file there has (" (2)" before the
/// extension), marked as downloaded from the internet as a browser marks it, so Windows warns about what it holds.
pub fn keep_download(file: &Path, downloads: &Path) -> Option<PathBuf> {
    let stem = file.file_stem()?.to_string_lossy().into_owned();
    let ext = file.extension().map(|e| format!(".{}", e.to_string_lossy())).unwrap_or_default();
    for n in 1..1000 {
        let to = downloads.join(if n == 1 { format!("{stem}{ext}") } else { format!("{stem} ({n}){ext}") });
        // create_new: a file of that name appearing meanwhile isn't written over either
        let Ok(mut out) = std::fs::OpenOptions::new().write(true).create_new(true).open(&to) else { continue };
        let copied = std::fs::File::open(file).and_then(|mut i| std::io::copy(&mut i, &mut out));
        drop(out);
        if copied.is_err() {
            let _ = std::fs::remove_file(&to);
            return None;
        }
        #[cfg(windows)]
        {
            let mut zone = to.clone().into_os_string();
            zone.push(":Zone.Identifier");
            let _ = std::fs::write(zone, "[ZoneTransfer]\r\nZoneId=3\r\n");
        }
        return Some(to);
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_kept_download_never_replaces_a_file() {
        let d = std::env::temp_dir().join(format!("persona-keep-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("dl")).unwrap();
        let f = d.join("Mod.rar");
        std::fs::write(&f, b"new").unwrap();
        std::fs::write(d.join("dl").join("Mod.rar"), b"the player's").unwrap();
        let to = keep_download(&f, &d.join("dl")).unwrap();
        assert_eq!(to.file_name().unwrap(), "Mod (2).rar");
        assert_eq!(std::fs::read(d.join("dl").join("Mod.rar")).unwrap(), b"the player's");
        assert_eq!(std::fs::read(&to).unwrap(), b"new");
        let _ = std::fs::remove_dir_all(&d);
    }

    /// Real downloads into PERSONA_DL_HOME, through the Install buttons' code: GameBanana files by
    /// "Model:entry:file" in PERSONA_DL_GB (comma-separated), and "Model:entry:index" links in PERSONA_DL_LINKS.
    /// Files already downloaded are added from "file|name" in PERSONA_DL_ADD. Skipped without PERSONA_DL_HOME.
    #[test]
    fn downloads_for_real() {
        let Ok(home) = std::env::var("PERSONA_DL_HOME") else {
            eprintln!("PERSONA_DL_HOME not set: skipped");
            return;
        };
        let home = PathBuf::from(home);
        let split = |v: &str| -> (String, u64, u64) {
            let p: Vec<&str> = v.split(':').collect();
            (p[0].to_string(), p[1].parse().unwrap(), p[2].parse().unwrap())
        };
        let progress = |_: f64| {};
        // "file|name": a file already downloaded, added as a mod the way the page's Add button does
        for v in std::env::var("PERSONA_DL_ADD").unwrap_or_default().split(',').filter(|v| !v.is_empty()) {
            let (file, name) = v.split_once('|').unwrap();
            let t = std::time::Instant::now();
            let r = crate::mods::add_named(&home, Path::new(file), name, false);
            eprintln!("add {name}: {r:?} in {:.1}s", t.elapsed().as_secs_f64());
        }
        tauri::async_runtime::block_on(async {
            for v in std::env::var("PERSONA_DL_GB").unwrap_or_default().split(',').filter(|v| !v.is_empty()) {
                let (m, id, file) = split(v);
                let t = std::time::Instant::now();
                let r = crate::gamebanana::install(&home, &m, id, file, None, &progress).await;
                eprintln!("GameBanana {v}: {r:?} in {:.1}s", t.elapsed().as_secs_f64());
            }
            for v in std::env::var("PERSONA_DL_LINKS").unwrap_or_default().split(',').filter(|v| !v.is_empty()) {
                let (m, id, index) = split(v);
                let (url, ..) = crate::gamebanana::source_url(&m, id, index as usize).await.unwrap();
                let t = std::time::Instant::now();
                let r = fetch(&home, &url, &progress).await;
                let size = r.as_ref().ok().and_then(|p| std::fs::metadata(p).ok()).map(|m| m.len());
                eprintln!("link {v}: {r:?} ({size:?} bytes) in {:.1}s", t.elapsed().as_secs_f64());
            }
        });
    }

    #[test]
    fn links_are_read_strictly() {
        assert_eq!(drive_id("https://drive.google.com/file/d/1H796PAk6AwlIEal/view?usp=sharing"), Some("1H796PAk6AwlIEal"));
        assert_eq!(drive_id("https://drive.google.com/file/d/../x"), None);
        let key = "A".repeat(43);
        let (h, k) = mega_link(&format!("https://mega.nz/file/79kHCbwK#{key}")).unwrap();
        assert_eq!((h.as_str(), k), ("79kHCbwK", [0u8; 32]));
        assert!(mega_link("https://mega.nz/file/x#short").is_none());
        assert!(mega_link("https://mega.nz/file/a/b#AAAA").is_none());
        assert_eq!(disposition_name("attachment; filename=\"Persona 2.3++.xdelta\""), Some("Persona 2.3++.xdelta".into()));
        assert_eq!(disposition_name("attachment; filename=\"x\"; filename*=UTF-8''P%C3%A9rsona.7z"), Some("Pérsona.7z".into()));
    }

    /// A file encrypted as MEGA's clients upload it, made with the same primitives: CTR from the nonce, the MAC
    /// over chunks of 128 KB, 256 KB, … The decryption and MAC here must give the plain file and the key's MAC.
    #[test]
    fn mega_decrypts_and_checks_across_chunks() {
        let plain: Vec<u8> = (0..700_001u32).map(|i| (i * 7 + i / 300) as u8).collect();
        let aes = [7u8; 16];
        let nonce = [9u8; 8];
        let mut m = Mac::new(&aes, &nonce);
        m.update(&plain);
        let want = m.finish();
        let mut iv = [0u8; 16];
        iv[..8].copy_from_slice(&nonce);
        let mut data = plain.clone();
        ctr::Ctr128BE::<Aes128>::new((&aes).into(), (&iv).into()).apply_keystream(&mut data);
        // decrypting in uneven pieces, as a download arrives
        let mut c = ctr::Ctr128BE::<Aes128>::new((&aes).into(), (&iv).into());
        let mut mac = Mac::new(&aes, &nonce);
        for piece in data.chunks_mut(12_345) {
            c.apply_keystream(piece);
            mac.update(piece);
        }
        assert_eq!(data, plain);
        assert_eq!(mac.finish(), want);
        let mut one = Mac::new(&aes, &nonce);
        one.update(&plain[..plain.len() - 1]);
        assert_ne!(one.finish(), want, "a byte short is caught");
    }

    #[test]
    fn the_newest_finished_download_is_found() {
        let d = std::env::temp_dir().join(format!("persona-dl-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(&d).unwrap();
        let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH).unwrap().as_millis() as u64 - 2000;
        std::fs::write(d.join("music.xdelta"), "x").unwrap();
        std::fs::write(d.join("other.7z.crdownload"), "x").unwrap();
        assert_eq!(latest_download(&d, now).unwrap().file_name().unwrap(), "music.xdelta");
        assert!(latest_download(&d, now + 60_000).is_none());
        let _ = std::fs::remove_dir_all(&d);
    }
}
