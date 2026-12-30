/* Mods: each a folder, unpacked as it came (from GameBanana or elsewhere), read once at start.
 *  - A folder holding textures.ini is a PPSSPP texture pack; the GPU renderer layers them.
 *  - An .xdelta or .vcdiff patch is applied to the disc file its header names (xdelta3 keeps the source's
 *    name), or else the one its own file name gives; one made for another region's file fails its checksum
 *    and is passed over. One made for the EBOOT or the whole disc image is the launcher's, which
 *    applies it when it builds the game.
 *  - Any other file named like one of the disc's replaces it. Folders named for another region (JP,
 *    PAL, ...) are passed over: mods often carry a copy per region.
 * Persona reads the disc by sector (disc0:/sce_lbn..., src/io_persona.c), never by name, so a file is
 * found by its sectors in the disc image's ISO 9660 directory. That directory is read even without mods:
 * src/io_persona.c finds a disc file asked for by name in it (persona_mods_disc_file).
 * The game reads the size its own tables give: a replacement of another size is cut or padded to it, as a rebuilt disc would be.
 * The first mod in the list wins a file. */
#include "host_persona.h"                          /* UTF-8 paths */
#include "mods_persona.h"
#include "vcdiff.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#define fseeko _fseeki64
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define SECTOR    2048u
#define MAX_PACKS 32
#define MAX_DEPTH 16
#define MAX_DIRS  4096      /* a damaged image's directories can point back at themselves */
#define MAX_FILES 65536

typedef struct {
    char       *path;       /* "PSP_GAME/USRDIR/sdata/SE_BOX.BIN" */
    const char *name;       /* its last part */
    uint32_t    lbn, size;
    char       *host;       /* a mod's file in its place (UTF-8 path), or */
    uint8_t    *mem;        /* the disc's file, patched */
    uint64_t    mem_size;
} disc_file;

static disc_file *g_files;
static int        g_nfiles, g_cap, g_ndirs;
static uint32_t   g_dir_lbn[MAX_DIRS];   /* the directories read so far: one pointing back at another is read once */
static int       *g_changed, g_nchanged;  /* the changed files, by sector */
static char      *g_packs[MAX_PACKS + 1];
static int        g_npacks;

static int lower(unsigned char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int same_nocase(const char *a, const char *b) {
    for (; *a && *b; a++, b++)
        if (lower(*a) != lower(*b) && !(*a == '/' && *b == '\\') && !(*a == '\\' && *b == '/')) return 0;
    return !*a && !*b;
}

/* Mod paths are UTF-8. */
static FILE *open_utf8(const char *path) { return host_fopen_utf8(path, "rb"); }

static uint8_t *read_all(FILE *f, uint64_t at, uint64_t n) {
    uint8_t *b = malloc(n ? (size_t)n : 1);
    if (b && (fseeko(f, (long long)at, SEEK_SET) != 0 || fread(b, 1, (size_t)n, f) != n)) { free(b); b = NULL; }
    return b;
}

static uint8_t *read_file(const char *path, uint64_t *n) {
    FILE *f = open_utf8(path);
    if (!f) return NULL;
    long long len = fseeko(f, 0, SEEK_END) == 0 ?
#ifdef _WIN32
        _ftelli64(f)
#else
        ftello(f)
#endif
        : -1;
    uint8_t *b = len >= 0 && len < (1ll << 31) ? read_all(f, 0, (uint64_t)len) : NULL;
    fclose(f);
    if (b) *n = (uint64_t)len;
    return b;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void add_file(const char *path, uint32_t lbn, uint32_t size) {
    if (g_nfiles == MAX_FILES) return;
    if (g_nfiles == g_cap) {
        int cap = g_cap ? g_cap * 2 : 1024;
        disc_file *n = realloc(g_files, sizeof *n * (size_t)cap);
        if (!n) return;
        g_files = n;
        g_cap = cap;
    }
    disc_file *f = &g_files[g_nfiles++];
    memset(f, 0, sizeof *f);
    f->path = strdup(path);
    const char *slash = f->path ? strrchr(f->path, '/') : NULL;
    f->name = slash ? slash + 1 : f->path;
    f->lbn = lbn;
    f->size = size;
}

/* A directory's records, which never cross a sector: a zero length skips to the next one. */
static void scan_dir(FILE *iso, uint32_t lbn, uint32_t size, const char *prefix, int depth) {
    if (depth > MAX_DEPTH || size > (1u << 24) || g_ndirs >= MAX_DIRS) return;
    for (int i = 0; i < g_ndirs; i++) if (g_dir_lbn[i] == lbn) return;
    g_dir_lbn[g_ndirs++] = lbn;
    uint8_t *d = read_all(iso, (uint64_t)lbn * SECTOR, size);
    if (!d) return;
    for (uint32_t at = 0; at < size;) {
        uint32_t len = d[at];
        if (!len) { at = (at / SECTOR + 1) * SECTOR; continue; }
        if (len < 34 || at + len > size || 33u + d[at + 32] > len) break;
        const uint8_t *r = d + at;
        uint32_t nl = r[32];
        if (!(nl == 1 && r[33] <= 1)) {                  /* not "." or ".." */
            char name[256], path[1024];
            memcpy(name, r + 33, nl);
            name[nl] = 0;
            char *version = strchr(name, ';');
            if (version) *version = 0;
            snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", name);
            if (r[25] & 2) scan_dir(iso, le32(r + 2), le32(r + 10), path, depth + 1);
            else add_file(path, le32(r + 2), le32(r + 10));
        }
        at += len;
    }
    free(d);
}

static int by_lbn(const void *a, const void *b) {
    uint32_t x = ((const disc_file *)a)->lbn, y = ((const disc_file *)b)->lbn;
    return x < y ? -1 : x > y;
}

/* ---- walking a mod's folder ---- */

typedef void (*visit_fn)(const char *full, const char *rel, int is_dir, void *ctx);

static void walk(const char *dir, const char *rel, int depth, visit_fn fn, void *ctx) {
    if (depth > MAX_DEPTH) return;
    char full[2048], sub[1024];
#ifdef _WIN32
    wchar_t pattern[1100];
    char glob[2048];
    snprintf(glob, sizeof glob, "%s/*", dir);
    if (!MultiByteToWideChar(CP_UTF8, 0, glob, -1, pattern, 1100)) return;
    WIN32_FIND_DATAW e;
    HANDLE h = FindFirstFileW(pattern, &e);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        char name[1024];
        if (!WideCharToMultiByte(CP_UTF8, 0, e.cFileName, -1, name, sizeof name, NULL, NULL)) continue;
        if (e.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;   /* links: see below */
        int is_dir = (e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *name = e->d_name;
        struct stat st;
        snprintf(full, sizeof full, "%s/%s", dir, name);
        /* Links are passed over: a folder linking to itself would be walked k^16 times. */
        if (lstat(full, &st) != 0 || S_ISLNK(st.st_mode)) continue;
        int is_dir = S_ISDIR(st.st_mode);
#endif
        if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
        snprintf(full, sizeof full, "%s/%s", dir, name);
        snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", name);
        fn(full, sub, is_dir, ctx);
        if (is_dir) walk(full, sub, depth + 1, fn, ctx);
#ifdef _WIN32
    } while (FindNextFileW(h, &e));
    FindClose(h);
#else
    }
    closedir(d);
#endif
}

typedef struct {
    const char *mod;
    FILE       *iso;
    char       *packs[MAX_PACKS];   /* this mod's pack folders, relative */
    int         npacks;
} mod_ctx;

static int other_region(const char *rel);

static void find_packs(const char *full, const char *rel, int is_dir, void *ctx) {
    mod_ctx *m = ctx;
    const char *slash = strrchr(rel, '/');
    if (is_dir || !same_nocase(slash ? slash + 1 : rel, "textures.ini") || m->npacks == MAX_PACKS || other_region(rel)) return;
    size_t dir_len = slash ? (size_t)(slash - rel) : 0;
    m->packs[m->npacks] = malloc(dir_len + 1);
    if (!m->packs[m->npacks]) return;
    memcpy(m->packs[m->npacks], rel, dir_len);
    m->packs[m->npacks++][dir_len] = 0;
    if (g_npacks < MAX_PACKS) {
        size_t n = strlen(full) - strlen("textures.ini");
        if ((g_packs[g_npacks] = malloc(n)) != NULL) {
            memcpy(g_packs[g_npacks], full, n - 1);     /* without the slash */
            g_packs[g_npacks++][n - 1] = 0;
            fprintf(stderr, "mods: %s: texture pack %s\n", m->mod, *m->packs[m->npacks - 1] ? m->packs[m->npacks - 1] : ".");
        }
    }
}

/* In a folder for another region: mods often carry a copy per region. */
static int other_region(const char *rel) {
    static const char *const other[] = { "jp", "jpn", "japan", "pal", "eu", "eur", "europe" };
    char part[256];
    for (const char *p = rel, *end; (end = strchr(p, '/')) != NULL; p = end + 1) {
        size_t n = (size_t)(end - p) < sizeof part - 1 ? (size_t)(end - p) : sizeof part - 1;
        memcpy(part, p, n);
        part[n] = 0;
        for (size_t i = 0; i < sizeof other / sizeof other[0]; i++)
            if (same_nocase(part, other[i])) return 1;
    }
    return 0;
}

/* In one of this mod's texture packs, or in a folder for another region. */
static int passed_over(const mod_ctx *m, const char *rel) {
    for (int i = 0; i < m->npacks; i++) {
        size_t n = strlen(m->packs[i]);
        if (!n || (!strncmp(rel, m->packs[i], n) && rel[n] == '/')) return 1;
    }
    return other_region(rel);
}

/* How many of `rel`'s last parts `path` ends with. */
static int parts_in_common(const char *path, const char *rel) {
    const char *a = path + strlen(path), *b = rel + strlen(rel);
    int parts = 0;
    for (;;) {
        const char *pa = a, *pb = b;
        while (pa > path && pa[-1] != '/') pa--;
        while (pb > rel && pb[-1] != '/') pb--;
        if ((size_t)(a - pa) != (size_t)(b - pb)) return parts;
        for (const char *x = pa, *y = pb; x < a; x++, y++)
            if (lower(*x) != lower(*y)) return parts;
        parts++;
        if (pa == path || pb == rel) return parts;
        a = pa - 1;
        b = pb - 1;
    }
}

static int changed(const disc_file *f) { return f->host || f->mem; }

static void replace(mod_ctx *m, const char *full, const char *rel) {
    const char *slash = strrchr(rel, '/');
    const char *base = slash ? slash + 1 : rel;
    int best = -1, best_parts = 0, tie = 0;
    for (int i = 0; i < g_nfiles; i++) {
        if (!g_files[i].name || !same_nocase(g_files[i].name, base)) continue;
        int p = parts_in_common(g_files[i].path, rel);
        if (p > best_parts) { best = i; best_parts = p; tie = 0; }
        else if (p == best_parts) tie = 1;
    }
    if (best < 0) return;                                  /* not a disc file: a readme, a picture */
    disc_file *f = &g_files[best];
    if (tie) { fprintf(stderr, "mods: %s: %s matches several files of the disc, left out\n", m->mod, rel); return; }
    if (changed(f)) { fprintf(stderr, "mods: %s: %s is already changed by an earlier mod\n", m->mod, f->path); return; }
    if (!(f->host = strdup(full))) return;
    FILE *h = open_utf8(full);
    long long n = -1;
    if (h) {
        if (fseeko(h, 0, SEEK_END) == 0)
#ifdef _WIN32
            n = _ftelli64(h);
#else
            n = ftello(h);
#endif
        fclose(h);
    }
    fprintf(stderr, "mods: %s: %s replaces %s\n", m->mod, rel, f->path);
    if (n >= 0 && (uint64_t)n != f->size)
        fprintf(stderr, "mods: %s is %lld bytes where the disc's is %u: the game reads %u\n", rel, n, f->size, f->size);
}

/* The file a patch is made for, from its header alone (a disc's patch is large): the name xdelta3 kept,
 * else the patch's own without its extension (launcher/src/mods.rs patch_kind). 0 if it cannot be read. */
static int patch_source(const char *full, const char *rel, char *source, size_t cap) {
    FILE *h = open_utf8(full);
    if (!h) return 0;
    static uint8_t head[1 << 16];
    size_t n = fread(head, 1, sizeof head, h);
    fclose(h);
    vcdiff_source_name(head, n, source, cap);
    if (!*source) {
        const char *slash = strrchr(rel, '/');
        snprintf(source, cap, "%s", slash ? slash + 1 : rel);
        char *dot = strrchr(source, '.');
        if (dot) *dot = 0;
    }
    return 1;
}

/* Made for the EBOOT, whose code is recompiled, or for the whole disc image: the launcher applies these when
 * it builds the game (launcher/src/setup.rs apply_mods). */
static int built_in(const mod_ctx *m, const char *rel, const char *source) {
    char low[256];
    size_t k = strlen(source) < sizeof low - 1 ? strlen(source) : sizeof low - 1;
    for (size_t i = 0; i < k; i++) low[i] = (char)lower((unsigned char)source[i]);
    low[k] = 0;
    if ((k > 4 && !strcmp(low + k - 4, ".iso")) || strstr(low, "eboot")) {
        fprintf(stderr, "mods: %s: %s is built into the game by the launcher\n", m->mod, rel);
        return 1;
    }
    return 0;
}

static void patch(mod_ctx *m, const char *full, const char *rel) {
    char source[256];
    if (!patch_source(full, rel, source, sizeof source) || built_in(m, rel, source)) return;
    uint64_t n;
    uint8_t *p = read_file(full, &n);
    if (!p) return;
    /* the disc's files of that name, the 16 sharing most of the patch's folders first */
    char target[1024 + sizeof source];
    const char *slash = strrchr(rel, '/');
    snprintf(target, sizeof target, "%.*s%s", slash ? (int)(slash - rel + 1) : 0, rel, source);
    int cand[16], parts[16], nc = 0;
    for (int i = 0; i < g_nfiles; i++) {
        if (!g_files[i].name || !same_nocase(g_files[i].name, source)) continue;
        int p = parts_in_common(g_files[i].path, target);
        if (nc == 16 && p <= parts[15]) continue;
        int j = nc < 16 ? nc++ : 15;
        for (; j > 0 && parts[j - 1] < p; j--) cand[j] = cand[j - 1], parts[j] = parts[j - 1];
        cand[j] = i;
        parts[j] = p;
    }
    int done = 0, taken = 0;
    for (int c = 0; c < nc && !done; c++) {
        disc_file *f = &g_files[cand[c]];
        if (changed(f)) { taken = 1; continue; }
        uint8_t *orig = read_all(m->iso, (uint64_t)f->lbn * SECTOR, f->size);
        uint8_t *out = NULL;
        size_t out_len = 0;
        /* The game reads only f->size bytes: room for a little growth, not gigabytes of RUNs. */
        size_t max_out = ((size_t)f->size + SECTOR - 1) / SECTOR * SECTOR + ((size_t)1 << 20);
        if (orig && vcdiff_apply(orig, f->size, p, (size_t)n, max_out, &out, &out_len) == 0) {
            f->mem = out;
            f->mem_size = out_len;
            done = 1;
            fprintf(stderr, "mods: %s: %s patches %s\n", m->mod, rel, f->path);
        }
        free(orig);
    }
    if (!done)
        fprintf(stderr, taken ? "mods: %s: %s: %s is already changed by an earlier mod\n"
                              : "mods: %s: %s fits no file of this disc (%s)\n", m->mod, rel, source);
    free(p);
}

static int is_patch(const char *rel) {
    size_t n = strlen(rel);
    return (n > 7 && same_nocase(rel + n - 7, ".xdelta")) || (n > 7 && same_nocase(rel + n - 7, ".vcdiff"));
}

static void use_file(const char *full, const char *rel, int is_dir, void *ctx) {
    mod_ctx *m = ctx;
    if (is_dir || passed_over(m, rel)) return;
    if (is_patch(rel)) patch(m, full, rel);
    else replace(m, full, rel);
}

void persona_mods_load(const char *iso) {
    FILE *f = fopen(iso, "rb");
    uint8_t pvd[SECTOR];
    if (f && fseeko(f, 16ll * SECTOR, SEEK_SET) == 0 && fread(pvd, 1, SECTOR, f) == SECTOR && pvd[0] == 1 &&
        !memcmp(pvd + 1, "CD001", 5))
        scan_dir(f, le32(pvd + 156 + 2), le32(pvd + 156 + 10), "", 0);
    if (g_nfiles > 1) qsort(g_files, (size_t)g_nfiles, sizeof *g_files, by_lbn);
    char *copy = host_getenv_utf8("PERSONA_MODS");   /* Windows' getenv would turn it into the ANSI code page */
    if (!copy || !*copy || !f) {
        if (copy && *copy) fprintf(stderr, "mods: cannot open %s: mods left out\n", iso);
        free(copy);
        if (f) fclose(f);
        return;
    }
    for (char *line = strtok(copy, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        const char *slash = strrchr(line, '/'), *back = strrchr(line, '\\');
        if (back > slash) slash = back;
        mod_ctx m = { slash ? slash + 1 : line, f, { 0 }, 0 };
        walk(line, "", 0, find_packs, &m);
        walk(line, "", 0, use_file, &m);
        for (int i = 0; i < m.npacks; i++) free(m.packs[i]);
    }
    free(copy);
    fclose(f);
    g_changed = malloc(sizeof *g_changed * (size_t)(g_nfiles ? g_nfiles : 1));
    for (int i = 0; g_changed && i < g_nfiles; i++)
        if (changed(&g_files[i]) && g_files[i].size) g_changed[g_nchanged++] = i;
}

const char *const *persona_mods_packs(void) { return (const char *const *)g_packs; }

int persona_mods_changed_files(void) { return g_nchanged; }

int persona_mods_disc_file(const char *path, uint32_t *lbn, uint32_t *size) {
    char want[1024];
    size_t k = 0;
    for (const char *p = path; *p && k < sizeof want - 1; p++) {   /* one '/' between parts, none at the ends */
        if (*p != '/' && *p != '\\') want[k++] = *p;
        else if (k && want[k - 1] != '/') want[k++] = '/';
    }
    if (k && want[k - 1] == '/') k--;
    want[k] = 0;
    for (int i = 0; k && i < g_nfiles; i++)
        if (g_files[i].path && same_nocase(g_files[i].path, want)) { *lbn = g_files[i].lbn; *size = g_files[i].size; return 1; }
    return 0;
}

int persona_mods_open(uint32_t lbn, const uint8_t **mem, uint64_t *size, FILE **f, uint64_t *offset) {
    int lo = 0, hi = g_nchanged - 1, at = -1;
    while (lo <= hi) {                                    /* the last changed file starting at or before lbn */
        int mid = (lo + hi) / 2;
        if (g_files[g_changed[mid]].lbn <= lbn) { at = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    if (at < 0) return 0;
    const disc_file *d = &g_files[g_changed[at]];
    if (lbn - d->lbn >= ((uint64_t)d->size + SECTOR - 1) / SECTOR) return 0;
    *offset = (uint64_t)(lbn - d->lbn) * SECTOR;
    *mem = d->mem;
    *size = d->mem_size;
    *f = d->host ? open_utf8(d->host) : NULL;
    return d->mem || *f;
}
