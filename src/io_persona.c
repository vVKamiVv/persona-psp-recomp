/* File I/O on file descriptors, owned by the host instead of psprecomp.
 *
 * Persona reads its data as raw disc sectors: it opens paths like
 * "disc0:/sce_lbn0xe020_size0x126b0" (logical block 0xE020, 0x126B0 bytes).
 * Those are served straight from the ISO, and so is a disc file asked for by name (an EBOOT mod's
 * "disc0:/PSP_GAME/USRDIR/datapack.bin", found in the ISO 9660 directory); any other path maps to a host
 * file under the root, the way psprecomp maps it (disc0:/umd0: -> disc, ms0: -> ms).
 * A window in a file a mod changes is served from the mod's version (src/mods_persona.c).
 * sceIoGetstat is the host's too, and the path calls the game never imports (rename, the directory calls)
 * are refused: an EBOOT mod (launcher/src/setup.rs apply_mods) can import any of them. No guest path
 * reaches outside the root: a ".." part or a ':' past the device is refused (inside_root). */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/render.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "mods_persona.h"

#ifdef _WIN32                      /* POSIX fseeko/ftello: 64-bit file offsets */
#define fseeko _fseeki64
#define ftello _ftelli64
#endif

#define SECTOR        2048u
#define FD_BASE       3        /* 0-2 are the std streams */
#define MAX_OPEN      64
#define PSP_O_WRONLY  0x0002u
#define PSP_O_RDWR    0x0003u
#define PSP_O_APPEND  0x0100u
#define PSP_O_CREAT   0x0200u
#define PSP_O_TRUNC   0x0400u
#define ERR_NOENT     0x80010002u
#define ERR_BADF      0x80010009u
#define ERR_MFILE     0x80010018u
#define ERR_INVAL     0x80010016u

typedef struct {
    FILE    *f;
    uint64_t base;   /* byte offset of the file inside f (an LBN window), else 0 */
    uint64_t size;   /* window size for LBN opens; UINT64_MAX for host files */
    uint64_t pos;
    const uint8_t *mem;   /* a mod's patched file, instead of f */
    uint64_t mem_size;
    int      pad;         /* a mod's file: what it lacks of the window reads as zeros */
} open_file;

static open_file g_open[MAX_OPEN];
static char      g_root[512] = "extracted";
static char      g_iso[512]  = "Shin Megami Tensei - Persona.iso";
static uint64_t  g_bytes_read;

uint64_t persona_io_bytes_read(void) { return g_bytes_read; }

static open_file *get(uint32_t fd) {
    if (fd < FD_BASE || fd >= FD_BASE + MAX_OPEN || (!g_open[fd - FD_BASE].f && !g_open[fd - FD_BASE].mem)) return NULL;
    return &g_open[fd - FD_BASE];
}

static const char *strip_device(const char *p, const char **sub) {
    static const struct { const char *dev, *sub; } map[] = {
        { "disc0:", "disc" }, { "umd0:", "disc" }, { "ms0:", "ms" }, { "flash0:", "flash" }, { "host0:", "host" },
    };
    *sub = "disc";
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
        size_t n = strlen(map[i].dev);
        if (!strncmp(p, map[i].dev, n)) { p += n; *sub = map[i].sub; break; }
    }
    while (*p == '/' || *p == '\\') p++;
    return p;
}

/* A path under the root: no ".." part, no drive or stream (':'). Leading slashes are gone (strip_device). */
static int inside_root(const char *rest) {
    if (strchr(rest, ':')) return 0;
    for (const char *p = rest; *p;) {
        size_t n = strcspn(p, "/\\");
        if (n == 2 && p[0] == '.' && p[1] == '.') return 0;
        p += n;
        while (*p == '/' || *p == '\\') p++;
    }
    return 1;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* A file on the disc by its path, in the ISO's ISO 9660 directories: its first sector and size. */
static int disc_file(const char *rest, uint32_t *lbn, uint32_t *size) {
    FILE *f = fopen(g_iso, "rb");
    if (!f) return 0;
    uint8_t s[SECTOR];
    int found = fseeko(f, 16ll * SECTOR, SEEK_SET) == 0 && fread(s, 1, SECTOR, f) == SECTOR && s[0] == 1 &&
                !memcmp(s + 1, "CD001", 5);
    uint32_t at = found ? le32(s + 156 + 2) : 0, len = found ? le32(s + 156 + 10) : 0, flags = 2;
    for (const char *p = rest; found && *p;) {
        size_t n = strcspn(p, "/\\");
        found = 0;
        if (!(flags & 2)) break;                                  /* a part below a file */
        for (uint32_t done = 0; !found && done < len && done < (64u << 20); done += SECTOR) {
            if (fseeko(f, ((int64_t)at * SECTOR) + done, SEEK_SET) != 0 || fread(s, 1, SECTOR, f) != SECTOR) break;
            for (uint32_t i = 0; i + 33 <= SECTOR && s[i];) {        /* records never cross a sector */
                uint32_t rl = s[i], nl = s[i + 32];
                if (rl < 34 || i + rl > SECTOR || 33 + nl > rl) break;
                const char *nm = (const char *)s + i + 33;
                size_t k = 0;
                while (k < n && k < nl && nm[k] != ';' && (nm[k] | 0x20) == (p[k] | 0x20)) k++;
                if (k == n && (k == nl || nm[k] == ';')) {
                    at = le32(s + i + 2), len = le32(s + i + 10), flags = s[i + 25], found = 1;
                    break;
                }
                i += rl;
            }
        }
        p += n;
        while (*p == '/' || *p == '\\') p++;
    }
    fclose(f);
    if (!found || (flags & 2)) return 0;
    *lbn = at, *size = len;
    return 1;
}

static void hle_Open(void) {
    char guest[512], host[1100];
    uint32_t name = psp_arg(0), flags = psp_arg(1);
    if (!name) { psp_ret(ERR_INVAL); return; }
    psp_str(name, guest, sizeof guest);

    int slot = -1;
    for (int i = 0; i < MAX_OPEN; i++) if (!g_open[i].f && !g_open[i].mem) { slot = i; break; }
    if (slot < 0) { psp_ret(ERR_MFILE); return; }

    const char *sub, *rest = strip_device(guest, &sub);
    if (!inside_root(rest)) { psp_ret(ERR_NOENT); return; }
    unsigned lbn = 0, size = 0;
    open_file o = { NULL, 0, UINT64_MAX, 0, NULL, 0, 0 };
    if (!strcmp(sub, "disc") && (sscanf(rest, "sce_lbn%x_size%x", &lbn, &size) == 2 || disc_file(rest, &lbn, &size))) {
        o.size = size;
        if (persona_mods_open(lbn, &o.mem, &o.mem_size, &o.f, &o.base)) {
            o.pad = 1;
        } else {
            o.f = fopen(g_iso, "rb");
            o.base = (uint64_t)lbn * SECTOR;
        }
    } else if (rest[0]) {
        snprintf(host, sizeof host, "%s/%s/%s", g_root, sub, rest);
        const char *mode = "rb";
        if (flags & PSP_O_TRUNC)                      mode = (flags & PSP_O_RDWR) == PSP_O_RDWR ? "w+b" : "wb";
        else if (flags & PSP_O_APPEND)                mode = "ab";
        else if ((flags & PSP_O_RDWR) == PSP_O_RDWR)  mode = "r+b";
        else if (flags & PSP_O_WRONLY)                mode = (flags & PSP_O_CREAT) ? "wb" : "r+b";
        o.f = fopen(host, mode);
        if (!o.f && (flags & PSP_O_CREAT)) o.f = fopen(host, "w+b");
    }
    if (getenv("PSPRECOMP_TRACE_IO"))
        fprintf(stderr, "io: open \"%s\" -> %s\n", guest, o.pad ? "a mod's" : o.f ? "ok" : "not found");
    if (!o.f && !o.mem) { psp_ret(ERR_NOENT); return; }
    g_open[slot] = o;
    psp_ret((uint32_t)(FD_BASE + slot));
}

static void hle_Close(void) {
    open_file *o = get(psp_arg(0));
    if (!o) { psp_ret(ERR_BADF); return; }
    if (o->f) fclose(o->f);
    memset(o, 0, sizeof *o);
    psp_ret(0);
}

static void hle_Read(void) {
    open_file *o = get(psp_arg(0));
    uint32_t buf = psp_arg(1), len = psp_arg(2);
    if (!o) { psp_ret(ERR_BADF); return; }
    if (o->pos >= o->size) { psp_ret(0); return; }
    if (len > o->size - o->pos) len = (uint32_t)(o->size - o->pos);
    void *dst = len ? psp_mem_ptr(buf, len) : NULL;
    if (len && !dst) { psp_ret(ERR_INVAL); return; }
    if (len) psp_render_vram_access(buf, len, 1);    /* a read into VRAM: a GPU renderer's copy goes stale */
    size_t n = 0;
    uint64_t at = o->base + o->pos;
    if (o->mem) {
        n = at < o->mem_size ? (size_t)(o->mem_size - at < len ? o->mem_size - at : len) : 0;
        if (n) memcpy(dst, o->mem + at, n);
    } else if (len) {
        fseeko(o->f, (long long)at, SEEK_SET);
        n = fread(dst, 1, len, o->f);
    }
    if (o->pad && n < len) {                         /* a mod's file shorter than the window the game reads */
        memset((uint8_t *)dst + n, 0, len - n);
        n = len;
    }
    o->pos += n;
    g_bytes_read += n;
    psp_ret((uint32_t)n);
}

static void hle_Write(void) {
    uint32_t fd = psp_arg(0), buf = psp_arg(1), len = psp_arg(2);
    const void *src = len ? psp_mem_ptr(buf, len) : NULL;
    if (len && !src) { psp_ret(ERR_INVAL); return; }
    if (fd == 1 || fd == 2) { fwrite(src, 1, len, fd == 1 ? stdout : stderr); psp_ret(len); return; }
    open_file *o = get(fd);
    if (!o || o->size != UINT64_MAX) { psp_ret(ERR_BADF); return; } /* the disc is read-only */
    fseeko(o->f, (long long)o->pos, SEEK_SET);
    size_t n = fwrite(src, 1, len, o->f);
    o->pos += n;
    psp_ret((uint32_t)n);
}

static void hle_Lseek(void) {
    /* o32: fd in $a0, the 64-bit offset in the aligned pair $a2:$a3, whence in $t0 */
    open_file *o = get(psp_arg(0));
    int64_t off = (int64_t)(((uint64_t)psp_arg(3) << 32) | psp_arg(2));
    uint32_t whence = psp_arg(4);
    int64_t r;
    if (!o) {
        r = (int32_t)ERR_BADF;
    } else {
        int64_t end = (int64_t)o->size;
        if (o->size == UINT64_MAX) { fseeko(o->f, 0, SEEK_END); end = ftello(o->f); }
        int64_t from = whence == 1 ? (int64_t)o->pos : whence == 2 ? end : 0;
        r = from + off < 0 ? (int32_t)ERR_INVAL : from + off;
        if (r >= 0) o->pos = (uint64_t)r;
    }
    psp_cpu.r[PSP_REG_V0] = (uint32_t)r;
    psp_cpu.r[3] = (uint32_t)((uint64_t)r >> 32); /* $v1 */
}

/* SceIoStat's dates: year, month, day, hour, minute, second as u16, UTC (PSPSDK pspiofilemgr_stat.h). */
static void stat_date(uint32_t at, time_t value) {
    struct tm d;
#ifdef _WIN32
    if (gmtime_s(&d, &value) != 0) return;
#else
    if (!gmtime_r(&value, &d)) return;
#endif
    const int f[6] = { d.tm_year + 1900, d.tm_mon + 1, d.tm_mday, d.tm_hour, d.tm_min, d.tm_sec };
    for (int i = 0; i < 6; i++) psp_write16(at + 2u * (uint32_t)i, (uint16_t)f[i]);
}

/* sceIoGetstat(path, SceIoStat *out): 88 bytes of mode, attributes, size and dates. */
static void hle_Getstat(void) {
    uint32_t name = psp_arg(0), out = psp_arg(1);
    char guest[512], host[1100];
    if (!name || !out || !psp_mem_ptr(out, 88)) { psp_ret(ERR_INVAL); return; }
    psp_str(name, guest, sizeof guest);
    const char *sub, *rest = strip_device(guest, &sub);
    if (!rest[0] || !inside_root(rest)) { psp_ret(ERR_NOENT); return; }
    uint32_t lbn, size;
    if (!strcmp(sub, "disc") && disc_file(rest, &lbn, &size)) {     /* a file on the disc, as hle_Open finds it */
        for (uint32_t i = 0; i < 88; i++) psp_write8(out + i, 0);
        psp_write32(out, 0x2000u | 0444u);
        psp_write32(out + 4, 0x20u);
        psp_write32(out + 8, size);
        psp_ret(0);
        return;
    }
    snprintf(host, sizeof host, "%s/%s/%s", g_root, sub, rest);
#ifdef _WIN32
    struct _stat64 st;
    int rc = _stat64(host, &st);
#else
    struct stat st;
    int rc = stat(host, &st);
#endif
    if (rc != 0) { psp_ret(errno == ENOENT || errno == ENOTDIR ? ERR_NOENT : 0x80010005u); return; }
#ifdef _WIN32
    int dir = (st.st_mode & _S_IFMT) == _S_IFDIR, reg = (st.st_mode & _S_IFMT) == _S_IFREG;
#else
    int dir = S_ISDIR(st.st_mode), reg = S_ISREG(st.st_mode);
#endif
    if (!dir && !reg) { psp_ret(ERR_INVAL); return; }
    for (uint32_t i = 0; i < 88; i++) psp_write8(out + i, 0);
    psp_write32(out, (dir ? 0x1000u : 0x2000u) | ((uint32_t)st.st_mode & 0777u));
    psp_write32(out + 4, dir ? 0x10u : 0x20u);
    psp_write32(out + 8, (uint32_t)(uint64_t)st.st_size);
    psp_write32(out + 12, (uint32_t)((uint64_t)st.st_size >> 32));
    stat_date(out + 16, st.st_ctime);
    stat_date(out + 32, st.st_atime);
    stat_date(out + 48, st.st_mtime);
    psp_ret(0);
}

/* Path calls Persona never makes; refused rather than mapped to host paths. */
static void hle_Refused(void) { psp_ret(ERR_NOENT); }

void persona_io_register(const char *root, const char *iso) {
    if (root) snprintf(g_root, sizeof g_root, "%s", root);
    if (iso)  snprintf(g_iso, sizeof g_iso, "%s", iso);
    psp_hle_register(0x109F50BC, "IoFileMgrForUser", "sceIoOpen",  hle_Open);
    psp_hle_register(0x810C4BC3, "IoFileMgrForUser", "sceIoClose", hle_Close);
    psp_hle_register(0x6A638D83, "IoFileMgrForUser", "sceIoRead",  hle_Read);
    psp_hle_register(0x42EC03AC, "IoFileMgrForUser", "sceIoWrite", hle_Write);
    psp_hle_register(0x27EB27B8, "IoFileMgrForUser", "sceIoLseek", hle_Lseek);
    psp_hle_register(0xACE946E8, "IoFileMgrForUser", "sceIoGetstat", hle_Getstat);
    psp_hle_register(0x779103A0, "IoFileMgrForUser", "sceIoRename", hle_Refused);
    psp_hle_register(0xB29DDF9C, "IoFileMgrForUser", "sceIoDopen", hle_Refused);
    psp_hle_register(0xE3EB004C, "IoFileMgrForUser", "sceIoDread", hle_Refused);
    psp_hle_register(0xEB092469, "IoFileMgrForUser", "sceIoDclose", hle_Refused);
}
