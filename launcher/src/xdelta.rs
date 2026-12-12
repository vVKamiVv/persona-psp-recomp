//! xdelta3 patches (VCDIFF, RFC 3284) applied before the game is built: to the decrypted EBOOT, or to the whole
//! disc image. The game applies patches to single disc files itself (src/vcdiff.c); this is the same decoder
//! with what those patches don't need: xdelta3's LZMA "secondary compression" of a window's sections (an xz
//! stream after the section's size, decoded as its LZMA2 data with a bounded dictionary), and a source read from
//! a file, so a disc-sized patch never sits in memory.
//!
//! xdelta3 adds an Adler-32 of each window's target (window indicator 0x04): a patch made for another region's
//! file, or for another mod's, fails it. Every number in a patch is untrusted and checked before it is used.

use std::io::{Read, Seek, SeekFrom, Write};

#[derive(Debug, PartialEq)]
pub enum Error {
    /// malformed, truncated, or a copy outside its source
    Bad,
    /// a code table or a compressor other than LZMA, or a window copying from its own output
    Unsupported,
    /// made for another file
    Checksum,
    Io(String),
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        f.write_str(match self {
            Error::Bad => "the patch is damaged",
            Error::Unsupported => "the patch uses an xdelta3 option the launcher can't read",
            Error::Checksum => "the patch was made for another file",
            Error::Io(e) => e,
        })
    }
}

impl From<std::io::Error> for Error {
    fn from(e: std::io::Error) -> Self {
        if e.kind() == std::io::ErrorKind::UnexpectedEof { Error::Bad } else { Error::Io(e.to_string()) }
    }
}

/// No window of a real patch comes near these (xdelta3: 16 MB targets, 64 MB source windows by default); they
/// keep a damaged patch from asking for gigabytes.
/// xdelta3 writes windows of at most 16 MB (its -W); past this a patch is refused as unsupported, not as one
/// made for another file.
const MAX_WINDOW: u64 = 64 << 20;
/// The stretch of the source one window copies from: xdelta3's -B, 64 MB by default and larger for disc images.
const MAX_SOURCE: u64 = 256 << 20;

const NOOP: u8 = 0;
const ADD: u8 = 1;
const RUN: u8 = 2;
const COPY: u8 = 3;
const S_NEAR: usize = 4;
const S_SAME: usize = 3;

#[derive(Clone, Copy, Default)]
struct Code {
    t: [u8; 2],
    size: [u8; 2],
    mode: [u8; 2],
}

/// RFC 3284 section 5.6, generated as the RFC lays it out.
fn default_table() -> [Code; 256] {
    let mut t = [Code::default(); 256];
    let mut i = 0;
    t[i].t[0] = RUN;
    i += 1;
    for s in 0..=17 {
        t[i].t[0] = ADD;
        t[i].size[0] = s;
        i += 1;
    }
    for m in 0..9 {
        t[i].t[0] = COPY;
        t[i].mode[0] = m;
        i += 1;
        for s in 4..=18 {
            t[i] = Code { t: [COPY, NOOP], size: [s, 0], mode: [m, 0] };
            i += 1;
        }
    }
    for m in 0..9u8 {
        for a in 1..=4 {
            for s in 4..=(if m < 6 { 6 } else { 4 }) {
                t[i] = Code { t: [ADD, COPY], size: [a, s], mode: [0, m] };
                i += 1;
            }
        }
    }
    for m in 0..9 {
        t[i] = Code { t: [COPY, ADD], size: [4, 1], mode: [m, 0] };
        i += 1;
    }
    debug_assert_eq!(i, 256);
    t
}

fn byte(r: &mut impl Read) -> Result<u8, Error> {
    let mut b = [0u8; 1];
    r.read_exact(&mut b)?;
    Ok(b[0])
}

/// Base-128, most significant group first.
fn int(r: &mut impl Read) -> Result<u64, Error> {
    let mut x = 0u64;
    loop {
        let b = byte(r)?;
        if x > u64::MAX >> 7 {
            return Err(Error::Bad);
        }
        x = (x << 7) | u64::from(b & 0x7F);
        if b & 0x80 == 0 {
            return Ok(x);
        }
    }
}

struct Slice<'a> {
    p: &'a [u8],
    i: usize,
}

impl Slice<'_> {
    fn byte(&mut self) -> Result<u8, Error> {
        let b = *self.p.get(self.i).ok_or(Error::Bad)?;
        self.i += 1;
        Ok(b)
    }
    fn int(&mut self) -> Result<u64, Error> {
        let mut rest = self.p.get(self.i..).ok_or(Error::Bad)?;
        let v = int(&mut rest)?;
        self.i = self.p.len() - rest.len();
        Ok(v)
    }
    fn take(&mut self, n: u64) -> Result<&[u8], Error> {
        let n = usize::try_from(n).map_err(|_| Error::Bad)?;
        let s = self.p.get(self.i..self.i.checked_add(n).ok_or(Error::Bad)?).ok_or(Error::Bad)?;
        self.i += n;
        Ok(s)
    }
    fn done(&self) -> bool {
        self.i >= self.p.len()
    }
}

fn adler32(p: &[u8]) -> u32 {
    let (mut a, mut b) = (1u32, 0u32);
    for chunk in p.chunks(5552) {
        for &x in chunk {
            a += u32::from(x);
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    (b << 16) | a
}

/// The header: 0 when there is no secondary compressor, else its id; and the application header.
fn header(r: &mut impl Read) -> Result<(u8, Vec<u8>), Error> {
    let mut m = [0u8; 4];
    r.read_exact(&mut m)?;
    if m != [0xD6, 0xC3, 0xC4, 0] {
        return Err(Error::Bad);
    }
    let ind = byte(r)?;
    if ind & !7 != 0 {
        return Err(Error::Bad);
    }
    if ind & 2 != 0 {
        return Err(Error::Unsupported); // a code table of its own
    }
    let comp = if ind & 1 != 0 { byte(r)? } else { 0 };
    let mut app = Vec::new();
    if ind & 4 != 0 {
        let n = int(r)?;
        if n > 1 << 16 {
            return Err(Error::Bad);
        }
        app.resize(n as usize, 0);
        r.read_exact(&mut app)?;
    }
    Ok((comp, app))
}

/// The base name of the source file xdelta3 kept in the application header ("target//source/" or
/// "target/comp/source/comp", with Windows or Unix paths), or "" when it kept none. As src/vcdiff.c reads it.
pub fn source_name(patch: &mut impl Read) -> String {
    let Ok((_, app)) = header(patch) else { return String::new() };
    if app.iter().filter(|&&c| c == b'/').count() < 3 {
        return String::new();
    }
    let mut end = app.len();
    while end > 0 && app[end - 1] != b'/' {
        end -= 1;
    }
    if end == 0 {
        return String::new();
    }
    end -= 1;
    let mut start = end;
    while start > 0 && app[start - 1] != b'/' && app[start - 1] != b'\\' {
        start -= 1;
    }
    String::from_utf8_lossy(&app[start..end]).into_owned()
}

/// A section as stored: plain, or (its bit set in the delta indicator) LZMA-compressed, which xdelta3 writes as
/// the plain size and then an xz stream.
/// No section of a valid window is longer than `limit` (twice the window's output, and some).
fn section(raw: &[u8], compressed: bool, limit: u64) -> Result<Vec<u8>, Error> {
    if !compressed {
        return Ok(raw.to_vec());
    }
    let mut s = Slice { p: raw, i: 0 };
    let size = s.int()?;
    if size > limit {
        return Err(Error::Bad);
    }
    let (lzma2, dict) = xz_lzma2(&raw[s.i..]).ok_or(Error::Unsupported)?;
    // A dictionary larger than the output is never used: capping it keeps a header asking for 4 GB from
    // allocating it. Exactly the stated size is read, as xdelta3 reads it.
    let dict = dict.min(size.max(4096) as u32);
    let mut out = vec![0u8; size as usize];
    lzma_rust2::Lzma2Reader::new(lzma2, dict, None).read_exact(&mut out).map_err(|_| Error::Bad)?;
    Ok(out)
}

/// The LZMA2 data in the xz stream xdelta3 writes (stream header, then one block with one LZMA2 filter) and the
/// dictionary size its header asks for. xz's numbers are base-128, least significant group first.
fn xz_lzma2(x: &[u8]) -> Option<(&[u8], u32)> {
    if x.get(..6)? != [0xFD, b'7', b'z', b'X', b'Z', 0] {
        return None;
    }
    let b = x.get(12..)?;
    let hlen = (*b.first()? as usize + 1) * 4; // a first byte of 0 is the index: no block
    if b[0] == 0 {
        return None;
    }
    let h = b.get(..hlen)?;
    let flags = h[1];
    if flags & 3 != 0 {
        return None; // more than one filter
    }
    let mut i = 2;
    let mut num = || -> Option<u64> {
        let mut v = 0u64;
        for k in 0..9 {
            let c = *h.get(i)?;
            i += 1;
            v |= u64::from(c & 0x7F) << (7 * k);
            if c & 0x80 == 0 {
                return Some(v);
            }
        }
        None
    };
    if flags & 0x40 != 0 {
        num()?;
    }
    if flags & 0x80 != 0 {
        num()?;
    }
    if num()? != 0x21 || num()? != 1 {
        return None; // not LZMA2, or not its one property byte
    }
    let p = *h.get(i)?;
    let dict = match p {
        0..=39 => (2 | u32::from(p & 1)) << (p / 2 + 11),
        40 => u32::MAX,
        _ => return None,
    };
    Some((&b[hlen..], dict))
}

/// Applies `patch` to `source`, writing the result to `out`; returns its size. Refuses an output past `max_out`.
pub fn apply<S: Read + Seek, P: Read, W: Write>(source: &mut S, patch: &mut P, out: &mut W, max_out: u64) -> Result<u64, Error> {
    let src_len = source.seek(SeekFrom::End(0))?;
    let (comp, _) = header(patch)?;
    if comp != 0 && comp != 2 {
        return Err(Error::Unsupported); // 1 = DJW, 16 = FGK: xdelta3's own coders, which its builds rarely use
    }
    let table = default_table();
    let mut written = 0u64;
    let mut seg = Vec::new();
    let mut t = Vec::new();
    loop {
        let ind = match byte(patch) {
            Ok(b) => b,
            Err(Error::Bad) => return Ok(written), // the end of the patch
            Err(e) => return Err(e),
        };
        if ind & !7 != 0 {
            return Err(Error::Bad);
        }
        if ind & 2 != 0 {
            // shortcut: VCD_TARGET (a window copying from the output so far) is refused; xdelta3 never writes it
            return Err(Error::Unsupported);
        }
        seg.clear();
        if ind & 1 != 0 {
            let (len, pos) = (int(patch)?, int(patch)?);
            if len > MAX_SOURCE {
                return Err(Error::Unsupported);
            }
            if pos > src_len || len > src_len - pos {
                return Err(Error::Bad);
            }
            seg.resize(len as usize, 0);
            source.seek(SeekFrom::Start(pos))?;
            source.read_exact(&mut seg)?;
        }
        let delta_len = int(patch)?;
        if delta_len > MAX_WINDOW * 2 {
            return Err(Error::Unsupported);
        }
        // read, not allocated up front: a damaged length then costs only what the patch holds
        let mut delta = Vec::new();
        patch.by_ref().take(delta_len).read_to_end(&mut delta)?;
        if delta.len() as u64 != delta_len {
            return Err(Error::Bad);
        }
        let mut d = Slice { p: &delta, i: 0 };
        let t_len = d.int()?;
        if t_len > MAX_WINDOW || t_len > max_out.saturating_sub(written) {
            return Err(Error::Unsupported);
        }
        let del = d.byte()?;
        if del & !7 != 0 || (del != 0 && comp == 0) {
            return Err(Error::Bad);
        }
        let (data_len, inst_len, addr_len) = (d.int()?, d.int()?, d.int()?);
        let sum = if ind & 4 != 0 { Some(u32::from_be_bytes([d.byte()?, d.byte()?, d.byte()?, d.byte()?])) } else { None };
        // each instruction makes at least one byte of output with at most two bytes of code, address or data
        let limit = t_len * 2 + 64;
        let data = section(d.take(data_len)?, del & 1 != 0, limit)?;
        let inst = section(d.take(inst_len)?, del & 2 != 0, limit)?;
        let addr = section(d.take(addr_len)?, del & 4 != 0, limit)?;
        if !d.done() {
            return Err(Error::Bad);
        }
        t.clear();
        t.resize(t_len as usize, 0);
        let mut w = Window {
            seg: &seg,
            t: &mut t,
            pos: 0,
            data: Slice { p: &data, i: 0 },
            inst: Slice { p: &inst, i: 0 },
            addr: Slice { p: &addr, i: 0 },
            near: [0; S_NEAR],
            same: vec![0; S_SAME * 256],
            next_near: 0,
        };
        while !w.inst.done() {
            let c = table[w.inst.byte()? as usize];
            w.run(c.t[0], c.size[0], c.mode[0])?;
            w.run(c.t[1], c.size[1], c.mode[1])?;
        }
        if w.pos != w.t.len() || !w.data.done() || !w.addr.done() {
            return Err(Error::Bad);
        }
        if sum.is_some_and(|s| s != adler32(&t)) {
            return Err(Error::Checksum);
        }
        out.write_all(&t)?;
        written += t_len;
    }
}

struct Window<'a> {
    seg: &'a [u8],
    t: &'a mut [u8],
    pos: usize,
    data: Slice<'a>,
    inst: Slice<'a>,
    addr: Slice<'a>,
    near: [u64; S_NEAR],
    same: Vec<u64>,
    next_near: usize,
}

impl Window<'_> {
    /// RFC 3284 section 5.3: addresses run over the segment, then the target so far ("here").
    fn copy_addr(&mut self, mode: u8) -> Result<u64, Error> {
        let here = (self.seg.len() + self.pos) as u64;
        let m = mode as usize;
        let a = match m {
            0 => self.addr.int()?,
            1 => here.checked_sub(self.addr.int()?).ok_or(Error::Bad)?,
            _ if m < 2 + S_NEAR => self.near[m - 2].checked_add(self.addr.int()?).ok_or(Error::Bad)?,
            _ => self.same[(m - 2 - S_NEAR) * 256 + self.addr.byte()? as usize],
        };
        if a >= here {
            return Err(Error::Bad);
        }
        self.near[self.next_near] = a;
        self.next_near = (self.next_near + 1) % S_NEAR;
        self.same[(a % (S_SAME as u64 * 256)) as usize] = a;
        Ok(a)
    }

    fn run(&mut self, kind: u8, size: u8, mode: u8) -> Result<(), Error> {
        if kind == NOOP {
            return Ok(());
        }
        let size = if size == 0 { self.inst.int()? } else { u64::from(size) };
        let size = usize::try_from(size).map_err(|_| Error::Bad)?;
        if size > self.t.len() - self.pos {
            return Err(Error::Bad);
        }
        let at = self.pos;
        match kind {
            ADD => {
                let src = self.data.take(size as u64)?;
                self.t[at..at + size].copy_from_slice(src);
            }
            RUN => {
                let b = self.data.byte()?;
                self.t[at..at + size].fill(b);
            }
            _ => {
                let mut a = self.copy_addr(mode)? as usize;
                // byte by byte: a copy may overlap what it writes, and run from the segment into the target
                let n = self.seg.len();
                for k in 0..size {
                    self.t[at + k] = if a < n { self.seg[a] } else { self.t[a - n] };
                    a += 1;
                }
            }
        }
        self.pos += size;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    fn int_bytes(mut v: u64) -> Vec<u8> {
        let mut b = vec![(v & 0x7F) as u8];
        v >>= 7;
        while v > 0 {
            b.insert(0, 0x80 | (v & 0x7F) as u8);
            v >>= 7;
        }
        b
    }

    /// One window, plain sections: COPY 6 bytes from source offset 4, ADD "!!", RUN 3 of 'z'.
    fn patch(sum: Option<u32>) -> Vec<u8> {
        let data = b"!!z".to_vec();
        // codes: ADD size 0 (explicit) = 1, RUN = 0, COPY mode 0 size 6 = 19+2 (COPY m0 s0 at 19, s4 at 20 → s6 at 22)
        let inst = vec![22u8, 1, 2, 0, 3];
        let addr = int_bytes(4);
        let mut delta = int_bytes(11);
        delta.push(0);
        delta.extend(int_bytes(data.len() as u64));
        delta.extend(int_bytes(inst.len() as u64));
        delta.extend(int_bytes(addr.len() as u64));
        if let Some(s) = sum {
            delta.extend(s.to_be_bytes());
        }
        delta.extend(&data);
        delta.extend(&inst);
        delta.extend(&addr);
        let mut p = vec![0xD6, 0xC3, 0xC4, 0, 4];
        let app = b"out.bin//EBOOT(original).BIN/";
        p.extend(int_bytes(app.len() as u64));
        p.extend(app);
        p.push(1 | if sum.is_some() { 4 } else { 0 });
        p.extend(int_bytes(10));
        p.extend(int_bytes(0));
        p.extend(int_bytes(delta.len() as u64));
        p.extend(delta);
        p
    }

    #[test]
    fn copies_adds_runs_and_checks_the_sum() {
        let src = b"0123456789";
        let mut out = Vec::new();
        let n = apply(&mut Cursor::new(src), &mut Cursor::new(patch(None)), &mut out, 1 << 20).unwrap();
        assert_eq!((n, &out[..]), (11, &b"456789!!zzz"[..]));
        let good = adler32(b"456789!!zzz");
        assert!(apply(&mut Cursor::new(src), &mut Cursor::new(patch(Some(good))), &mut Vec::new(), 1 << 20).is_ok());
        let err = apply(&mut Cursor::new(src), &mut Cursor::new(patch(Some(good ^ 1))), &mut Vec::new(), 1 << 20);
        assert_eq!(err, Err(Error::Checksum));
        assert_eq!(apply(&mut Cursor::new(&src[..8]), &mut Cursor::new(patch(None)), &mut Vec::new(), 1 << 20), Err(Error::Bad));
        assert_eq!(apply(&mut Cursor::new(src), &mut Cursor::new(patch(None)), &mut Vec::new(), 5), Err(Error::Unsupported));
        assert_eq!(source_name(&mut Cursor::new(patch(None))), "EBOOT(original).BIN");
    }

    #[test]
    fn damaged_patches_are_refused_not_panicked_on() {
        let p = patch(None);
        for cut in 0..p.len() {
            let _ = apply(&mut Cursor::new(b"0123456789"), &mut Cursor::new(&p[..cut]), &mut Vec::new(), 1 << 20);
        }
        for i in 5..p.len() {
            let mut q = p.clone();
            q[i] ^= 0xFF;
            let _ = apply(&mut Cursor::new(b"0123456789"), &mut Cursor::new(q), &mut Vec::new(), 1 << 20);
        }
    }

    /// Needs a mod's patch and the file it was made for: PERSONA_XDELTA, PERSONA_XDELTA_SOURCE, and
    /// PERSONA_XDELTA_SHA256 for the result. Skipped without them.
    #[test]
    fn applies_a_real_patch() {
        let (Ok(p), Ok(s)) = (std::env::var("PERSONA_XDELTA"), std::env::var("PERSONA_XDELTA_SOURCE")) else {
            eprintln!("PERSONA_XDELTA / PERSONA_XDELTA_SOURCE not set: skipped");
            return;
        };
        let mut out = Vec::new();
        let r = apply(&mut std::fs::File::open(s).unwrap(), &mut std::io::BufReader::new(std::fs::File::open(p).unwrap()), &mut out, 1 << 30);
        eprintln!("{:?} {} bytes", r, out.len());
        if let Ok(h) = std::env::var("PERSONA_XDELTA_SHA256") {
            use sha2::Digest;
            assert_eq!(format!("{:x}", sha2::Sha256::digest(&out)), h);
        }
        r.unwrap();
    }
}
