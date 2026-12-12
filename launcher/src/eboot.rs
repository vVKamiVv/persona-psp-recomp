//! Decrypts the game's `PSP_GAME/SYSDIR/EBOOT.BIN` into the ELF the recompiler reads.
//!
//! The disc's EBOOT is a `~PSP` container holding the ELF encrypted for the PSP's KIRK engine. Persona's
//! container is the type the firmware calls "2" (tag 0xD9160BF0, KIRK key slot 0x5D), and only that one is
//! handled: any other tag is another game or a different release.
//!
//! Steps: expand the tag's seed into a 0x90-byte XOR pad (AES-CBC with the slot key), decrypt the
//! scrambled header block and check its SHA-1, rebuild the KIRK command-1 header from it, then decrypt the
//! body with the AES key that header carries (itself encrypted with KIRK's command-1 key).

use aes::cipher::{block_padding::NoPadding, BlockDecryptMut, KeyIvInit};
use sha1::{Digest, Sha1};

type Cbc = cbc::Decryptor<aes::Aes128>;

const TAG: u32 = 0xD916_0BF0;
/// The seed the firmware keeps for this tag.
const TAG_SEED: [u8; 16] = [
    0x83, 0x83, 0xF1, 0x37, 0x53, 0xD0, 0xBE, 0xFC, 0x8D, 0xA7, 0x32, 0x52, 0x46, 0x0A, 0xC2, 0xC2,
];
/// KIRK key slot 0x5D (commands 4 and 7).
const KIRK_SLOT_5D: [u8; 16] = [
    0x11, 0x5A, 0x5D, 0x20, 0xD5, 0x3A, 0x8D, 0xD3, 0x9C, 0xC5, 0xAF, 0x41, 0x0F, 0x0F, 0x18, 0x6F,
];
/// KIRK command 1's key: decrypts the per-file AES key in the command header.
const KIRK_CMD1: [u8; 16] = [
    0x98, 0xC9, 0x40, 0x97, 0x5C, 0x1D, 0x10, 0xE8, 0x7F, 0xE6, 0x0E, 0xA3, 0xFD, 0x03, 0xA8, 0xBA,
];

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    NotPsp,
    /// The container's tag: another game, or a release this port doesn't know.
    OtherTag(u32),
    Compressed,
    /// The header's checksum failed: a damaged dump.
    Damaged,
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            Error::NotPsp => write!(f, "this is not a PSP game executable"),
            Error::OtherTag(t) => write!(f, "this executable is from another game (tag {t:08X})"),
            Error::Compressed => write!(f, "this executable is compressed, which Persona's is not"),
            Error::Damaged => write!(f, "this executable is damaged; dump the disc again"),
        }
    }
}

/// AES-128-CBC decrypt in place with a zero IV, as KIRK command 7 does. `buf` is a multiple of 16.
fn cbc_decrypt(key: &[u8; 16], buf: &mut [u8]) {
    Cbc::new(key.into(), &[0u8; 16].into())
        .decrypt_padded_mut::<NoPadding>(buf)
        .expect("a whole number of blocks");
}

fn u32le(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(b[at..at + 4].try_into().unwrap())
}

/// Returns the decrypted ELF.
pub fn decrypt(eboot: &[u8]) -> Result<Vec<u8>, Error> {
    let mut body = decrypt_body(eboot)?;
    body.truncate(u32le(eboot, 0xB0) as usize);
    Ok(body)
}

/// The EBOOT as PPSSPP's "Dump decrypted EBOOT.BIN" writes it, which mods' EBOOT patches are made against: the
/// size of the encrypted file, the ELF and then the encrypted file's own bytes past it (PPSSPP decrypts in place).
pub fn decrypt_whole(eboot: &[u8]) -> Result<Vec<u8>, Error> {
    let mut whole = decrypt_body(eboot)?;
    whole.truncate(u32le(eboot, 0xB0) as usize);
    let n = whole.len();
    whole.extend_from_slice(eboot.get(n..).unwrap_or_default());
    Ok(whole)
}

/// The decrypted body: the ELF, and anything up to the cipher's last block.
fn decrypt_body(eboot: &[u8]) -> Result<Vec<u8>, Error> {
    if eboot.len() < 0x150 || &eboot[..4] != b"~PSP" {
        return Err(Error::NotPsp);
    }
    let tag = u32le(eboot, 0xD0);
    if tag != TAG {
        return Err(Error::OtherTag(tag));
    }
    if u16::from_le_bytes([eboot[6], eboot[7]]) & 1 != 0 {
        return Err(Error::Compressed);
    }
    let elf_size = u32le(eboot, 0xB0) as usize;

    // The XOR pad: nine copies of the seed, each with its index in byte 0, decrypted with the slot key.
    let mut pad = [0u8; 0x90];
    for (i, block) in pad.chunks_mut(16).enumerate() {
        block.copy_from_slice(&TAG_SEED);
        block[0] = i as u8;
    }
    cbc_decrypt(&KIRK_SLOT_5D, &mut pad);

    // The header block, rearranged: tag, 0x58 zeros, id, SHA-1, KIRK header (0x80..0xB0 and 0xC0..0xD0),
    // KIRK metadata (0xB0..0xC0), the first 0x80 bytes of the container. 0x60 bytes from the id on are
    // encrypted with the slot key.
    let mut t = [0u8; 0x150];
    t[0..4].copy_from_slice(&eboot[0xD0..0xD4]);
    t[0x5C..0x6C].copy_from_slice(&eboot[0x140..0x150]);
    t[0x6C..0x80].copy_from_slice(&eboot[0x12C..0x140]);
    t[0x80..0xB0].copy_from_slice(&eboot[0x80..0xB0]);
    t[0xB0..0xC0].copy_from_slice(&eboot[0xC0..0xD0]);
    t[0xC0..0xD0].copy_from_slice(&eboot[0xB0..0xC0]);
    t[0xD0..0x150].copy_from_slice(&eboot[0..0x80]);
    cbc_decrypt(&KIRK_SLOT_5D, &mut t[0x5C..0xBC]);

    let mut sha = Sha1::new();
    sha.update(&t[0..4]);
    sha.update(&pad[0..0x10]);
    sha.update(&t[4..0x6C]);
    sha.update(&t[0x80..0x150]);
    if sha.finalize()[..] != t[0x6C..0x80] {
        return Err(Error::Damaged);
    }

    // KIRK command 1's header: 0x40 bytes of keys and hashes, unscrambled with the pad, then the
    // metadata (data size, data offset) at 0x70.
    let mut h = [0u8; 0x80];
    for i in 0..0x40 {
        h[i] = t[0x80 + i] ^ pad[0x10 + i];
    }
    cbc_decrypt(&KIRK_SLOT_5D, &mut h[..0x40]);
    for i in 0..0x40 {
        h[i] ^= pad[0x50 + i];
    }
    h[0x70..0x80].copy_from_slice(&t[0xC0..0xD0]);
    let mut keys = [0u8; 16];
    keys.copy_from_slice(&h[..16]);
    cbc_decrypt(&KIRK_CMD1, &mut keys);
    let size = u32le(&h, 0x70) as usize;
    let offset = u32le(&h, 0x74) as usize;
    // KIRK reads the body `offset` bytes after its 0x90-byte header, which sits at 0x40 in the container:
    // the first 0x80 of those bytes are the container's own header, so the body proper starts at 0x150.
    let start = 0xD0 + offset;
    if offset != 0x80 || size % 16 != 0 || elf_size > size || eboot.len() < start + size {
        return Err(Error::Damaged);
    }
    let mut body = eboot[start..start + size].to_vec();
    cbc_decrypt(&keys, &mut body);
    if !body.starts_with(b"\x7fELF") {
        return Err(Error::Damaged);
    }
    Ok(body)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn refuses_what_is_not_persona() {
        assert_eq!(decrypt(b"\x7fELF"), Err(Error::NotPsp));
        let mut other = vec![0u8; 0x200];
        other[..4].copy_from_slice(b"~PSP");
        other[0xD0..0xD4].copy_from_slice(&0x1234_5678u32.to_le_bytes());
        assert_eq!(decrypt(&other), Err(Error::OtherTag(0x1234_5678)));
    }

    /// Needs the player's own files: PERSONA_EBOOT = the disc's EBOOT.BIN, PERSONA_ELF = a decrypted
    /// copy from PPSSPP's "Dump decrypted EBOOT.BIN". Skipped without them.
    #[test]
    fn matches_a_ppsspp_dump() {
        let (Ok(e), Ok(d)) = (std::env::var("PERSONA_EBOOT"), std::env::var("PERSONA_ELF")) else {
            eprintln!("PERSONA_EBOOT / PERSONA_ELF not set: skipped");
            return;
        };
        let eboot = std::fs::read(e).unwrap();
        let dump = std::fs::read(d).unwrap();
        let whole = decrypt_whole(&eboot).unwrap();
        let first = whole.iter().zip(&dump).position(|(a, b)| a != b);
        assert!(whole.len() == dump.len() && first.is_none(), "{} bytes vs the dump's {}, first difference at {first:x?}", whole.len(), dump.len());
        let elf = decrypt(&eboot).unwrap();
        assert_eq!(elf[..], dump[..elf.len()]);
    }
}
