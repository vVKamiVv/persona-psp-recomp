//! Reads files out of the player's ISO (ISO 9660, 2048-byte sectors) on demand, and the disc ID from
//! its PARAM.SFO.

use std::fs::File;
use std::io::{Read, Seek, SeekFrom};
use std::path::Path;

const SECTOR: u64 = 2048;

pub struct Iso {
    file: File,
    /// The root directory's extent: (first sector, size in bytes).
    root: (u32, u32),
}

fn u32le(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(b[at..at + 4].try_into().unwrap())
}

impl Iso {
    /// Opens `path`, or returns `None` if it is not an ISO 9660 image.
    pub fn open(path: &Path) -> std::io::Result<Option<Iso>> {
        let mut file = File::open(path)?;
        let mut pvd = [0u8; 2048];
        file.seek(SeekFrom::Start(16 * SECTOR))?;
        if file.read_exact(&mut pvd).is_err() || pvd[0] != 1 || &pvd[1..6] != b"CD001" {
            return Ok(None);
        }
        // The root directory record sits at 156 in the primary volume descriptor.
        let root = (u32le(&pvd, 156 + 2), u32le(&pvd, 156 + 10));
        Ok(Some(Iso { file, root }))
    }

    fn read_at(&mut self, sector: u32, len: usize) -> std::io::Result<Vec<u8>> {
        // a damaged image's lengths are checked before anything that size is allocated
        let end = sector as u64 * SECTOR + len as u64;
        // nothing read here (PARAM.SFO, EBOOT.BIN, a directory) is near 64 MB: a modded image's claim isn't trusted
        if len > 64 << 20 || end > self.file.metadata()?.len() {
            return Err(std::io::Error::new(std::io::ErrorKind::InvalidData, "the disc image is cut short or damaged"));
        }
        let mut buf = vec![0u8; len];
        self.file.seek(SeekFrom::Start(sector as u64 * SECTOR))?;
        self.file.read_exact(&mut buf)?;
        Ok(buf)
    }

    /// The extent of `path` (e.g. "PSP_GAME/SYSDIR/EBOOT.BIN"), names compared without case.
    fn find(&mut self, path: &str) -> std::io::Result<Option<(u32, u32)>> {
        let mut dir = self.root;
        for name in path.split('/') {
            let data = self.read_at(dir.0, dir.1 as usize)?;
            let mut found = None;
            let mut at = 0;
            while at < data.len() {
                let len = data[at] as usize;
                if len == 0 {
                    // Records never cross a sector: skip to the next one.
                    at = (at / SECTOR as usize + 1) * SECTOR as usize;
                    continue;
                }
                let rec = &data[at..(at + len).min(data.len())];
                if rec.len() < 33 {
                    break;
                }
                let n = rec[32] as usize;
                let id = &rec[33..(33 + n).min(rec.len())];
                let id = id.split(|&c| c == b';').next().unwrap_or(id);
                if id.eq_ignore_ascii_case(name.as_bytes()) {
                    found = Some((u32le(rec, 2), u32le(rec, 10)));
                    break;
                }
                at += len;
            }
            match found {
                Some(e) => dir = e,
                None => return Ok(None),
            }
        }
        Ok(Some(dir))
    }

    /// The whole of the file at `path`, or `None` if the disc has no such file.
    pub fn read(&mut self, path: &str) -> std::io::Result<Option<Vec<u8>>> {
        match self.find(path)? {
            Some((sector, size)) => self.read_at(sector, size as usize).map(Some),
            None => Ok(None),
        }
    }
}

/// The DISC_ID entry of a PARAM.SFO (e.g. "ULUS10432").
pub fn disc_id(sfo: &[u8]) -> Option<String> {
    if sfo.len() < 20 || &sfo[..4] != b"\0PSF" {
        return None;
    }
    let keys = u32le(sfo, 8) as usize;
    let values = u32le(sfo, 12) as usize;
    let count = u32le(sfo, 16) as usize;
    for i in 0..count {
        let e = 20 + i * 16;
        let entry = sfo.get(e..e + 16)?;
        let key_at = keys + u16::from_le_bytes([entry[0], entry[1]]) as usize;
        let key = sfo.get(key_at..)?.split(|&c| c == 0).next()?;
        if key == b"DISC_ID" {
            let len = u32le(entry, 4) as usize;
            let at = values + u32le(entry, 12) as usize;
            let v = sfo.get(at..at + len)?.split(|&c| c == 0).next()?;
            return String::from_utf8(v.to_vec()).ok();
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_disc_id() {
        // A PARAM.SFO with one string entry, DISC_ID = "ULUS10432".
        let mut s = Vec::new();
        s.extend_from_slice(b"\0PSF");
        s.extend_from_slice(&0x101u32.to_le_bytes());
        s.extend_from_slice(&36u32.to_le_bytes()); // keys
        s.extend_from_slice(&44u32.to_le_bytes()); // values
        s.extend_from_slice(&1u32.to_le_bytes());
        s.extend_from_slice(&[0, 0, 4, 2]);
        s.extend_from_slice(&10u32.to_le_bytes());
        s.extend_from_slice(&16u32.to_le_bytes());
        s.extend_from_slice(&0u32.to_le_bytes());
        s.extend_from_slice(b"DISC_ID\0");
        s.extend_from_slice(b"ULUS10432\0\0\0\0\0\0\0");
        assert_eq!(disc_id(&s).as_deref(), Some("ULUS10432"));
        assert_eq!(disc_id(b"nope"), None);
    }

    /// Needs the player's ISO in PERSONA_ISO. Skipped without it.
    #[test]
    fn reads_the_eboot() {
        let Ok(p) = std::env::var("PERSONA_ISO") else { return };
        let mut iso = Iso::open(Path::new(&p)).unwrap().unwrap();
        let sfo = iso.read("PSP_GAME/PARAM.SFO").unwrap().unwrap();
        assert_eq!(disc_id(&sfo).as_deref(), Some("ULUS10432"));
        let eboot = iso.read("PSP_GAME/SYSDIR/EBOOT.BIN").unwrap().unwrap();
        assert!(crate::eboot::decrypt_whole(&eboot).is_ok());
    }
}
