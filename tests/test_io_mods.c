/* The disc and file parsers without game data: a tiny ISO 9660 image built here, the disc's files by path
 * (src/mods_persona.c) and by name through sceIoOpen (src/io_persona.c), a mod's file matched by its trailing
 * path parts and served for its own sectors only, inside_root, PARAM.SFO values with offsets past the end, the
 * ATRAC header with 6 channels and with a chunk length that would wrap, and the PPSSPP import passing over a
 * folder without PARAM.SFO. Run from the build tree, twice: without mods, then with "mods" (PERSONA_MODS set);
 * the files go under ./test_io_mods_<phase>. */
#define get atrac_get                    /* atrac_persona.c and io_persona.c both name their table lookup get() */
#include "../src/atrac_persona.c"
#undef get
#include "../src/io_persona.c"
#include "../src/ppsspp_save.c"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define GUEST 0x09000000u
#define NIMG  32                         /* sectors */
static uint8_t g_img[NIMG * SECTOR];

static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

/* A directory record at d (both-endian extent and size, as ISO 9660 has them); returns its length. */
static uint32_t rec(uint8_t *d, const char *name, uint32_t lbn, uint32_t size, int dir) {
    uint32_t nl = name[0] ? (uint32_t)strlen(name) : 1, len = (33 + nl + 1) & ~1u;
    memset(d, 0, len);
    d[0] = (uint8_t)len;
    put32(d + 2, lbn);
    for (int i = 0; i < 4; i++) d[6 + i] = (uint8_t)(lbn >> (24 - 8 * i));
    put32(d + 10, size);
    for (int i = 0; i < 4; i++) d[14 + i] = (uint8_t)(size >> (24 - 8 * i));
    d[25] = dir ? 2 : 0;
    d[32] = (uint8_t)nl;
    memcpy(d + 33, name, name[0] ? nl : 1);
    return len;
}

/* "" "." and "\1" "..", then the entries. */
static void dir(uint32_t lbn, uint32_t parent, const char *const *names, const uint32_t *lbns, const uint32_t *sizes,
                const int *dirs, int n) {
    uint8_t *d = g_img + lbn * SECTOR;
    uint32_t at = rec(d, "", lbn, SECTOR, 1);
    at += rec(d + at, "\1", parent, SECTOR, 1);
    for (int i = 0; i < n; i++) at += rec(d + at, names[i], lbns[i], sizes[i], dirs[i]);
}

/* / README.TXT (30), PSP_GAME/USRDIR/A.BIN (24-25, 2049 bytes), PSP_GAME/USRDIR/B.BIN (26),
 * PSP_GAME/OTHER/A.BIN (27). */
static void write_iso(const char *path) {
    memset(g_img, 0, sizeof g_img);
    uint8_t *pvd = g_img + 16 * SECTOR;
    pvd[0] = 1;
    memcpy(pvd + 1, "CD001", 5);
    rec(pvd + 156, "", 20, SECTOR, 1);
    const char *root[] = { "PSP_GAME", "README.TXT;1" };
    dir(20, 20, root, (const uint32_t[]){ 21, 30 }, (const uint32_t[]){ SECTOR, 5 }, (const int[]){ 1, 0 }, 2);
    const char *game[] = { "USRDIR", "OTHER" };
    dir(21, 20, game, (const uint32_t[]){ 22, 23 }, (const uint32_t[]){ SECTOR, SECTOR }, (const int[]){ 1, 1 }, 2);
    const char *usr[] = { "A.BIN;1", "B.BIN;1" };
    dir(22, 21, usr, (const uint32_t[]){ 24, 26 }, (const uint32_t[]){ 2049, 10 }, (const int[]){ 0, 0 }, 2);
    const char *other[] = { "A.BIN;1" };
    dir(23, 21, other, (const uint32_t[]){ 27 }, (const uint32_t[]){ 4 }, (const int[]){ 0 }, 1);
    memset(g_img + 24 * SECTOR, 'a', 2049);
    memcpy(g_img + 26 * SECTOR, "bbbbbbbbbb", 10);
    memcpy(g_img + 27 * SECTOR, "oooo", 4);
    memcpy(g_img + 30 * SECTOR, "hello", 5);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(g_img, 1, sizeof g_img, f); fclose(f); }
}

static void write_file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(data, 1, n, f); fclose(f); }
}

static int exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

/* sceIoOpen(path, flags) through io_persona's handler. */
static int32_t io_open(const char *path, uint32_t flags) {
    for (size_t i = 0; i <= strlen(path); i++) psp_write8(GUEST + (uint32_t)i, (uint8_t)path[i]);
    psp_cpu.r[PSP_REG_A0] = GUEST;
    psp_cpu.r[PSP_REG_A1] = flags;
    hle_Open();
    return (int32_t)psp_cpu.r[PSP_REG_V0];
}

static int32_t io_read(int32_t fd, uint32_t len) {
    psp_cpu.r[PSP_REG_A0] = (uint32_t)fd;
    psp_cpu.r[PSP_REG_A1] = GUEST + 0x1000;
    psp_cpu.r[PSP_REG_A2] = len;
    hle_Read();
    return (int32_t)psp_cpu.r[PSP_REG_V0];
}

static void io_close(int32_t fd) { psp_cpu.r[PSP_REG_A0] = (uint32_t)fd; hle_Close(); }

static void set_mods(const char *value) {
#ifdef _WIN32
    wchar_t w[256];
    MultiByteToWideChar(CP_UTF8, 0, value, -1, w, 256);
    _wputenv_s(L"PERSONA_MODS", w);      /* "" removes it */
#else
    if (*value) setenv("PERSONA_MODS", value, 1);
    else unsetenv("PERSONA_MODS");
#endif
}

static void without_mods(const char *dirname, const char *iso) {
    uint32_t lbn = 0, size = 0;
    set_mods("");
    persona_mods_load(iso);
    CHECK(persona_mods_changed_files() == 0);
    CHECK(persona_mods_disc_file("PSP_GAME/USRDIR/A.BIN", &lbn, &size) && lbn == 24 && size == 2049);
    CHECK(persona_mods_disc_file("psp_game\\usrdir//b.bin/", &lbn, &size) && lbn == 26 && size == 10);
    CHECK(persona_mods_disc_file("readme.txt", &lbn, &size) && lbn == 30 && size == 5);
    CHECK(!persona_mods_disc_file("PSP_GAME/USRDIR/A.BIN;1", &lbn, &size));   /* the ";1" is the disc's, not the path's */
    CHECK(!persona_mods_disc_file("PSP_GAME/USRDIR", &lbn, &size));           /* a folder */
    CHECK(!persona_mods_disc_file("README.TXT/X", &lbn, &size));
    CHECK(!persona_mods_disc_file("PSP_GAME/USRDIR/C.BIN", &lbn, &size));
    CHECK(!persona_mods_disc_file("", &lbn, &size));

    /* by name through sceIoOpen, and Getstat's size */
    int32_t fd = io_open("disc0:/PSP_GAME/USRDIR/b.bin", 1);
    CHECK(fd >= FD_BASE && io_read(fd, 64) == 10 && psp_read8(GUEST + 0x1000) == 'b');
    io_close(fd);
    CHECK(io_open("disc0:/PSP_GAME/USRDIR/missing.bin", 1) == (int32_t)ERR_NOENT);

    CHECK(inside_root("a/b") && inside_root("a..b/c"));
    CHECK(!inside_root("a/../b") && !inside_root("..") && !inside_root("a\\..") && !inside_root("x:y"));

    /* WRONLY|CREAT without TRUNC keeps what the file holds, as a PSP does */
    char path[600];
    snprintf(path, sizeof path, "%s/ms/keep.txt", dirname);
    write_file(path, "kept", 4);
    fd = io_open("ms0:/keep.txt", PSP_O_WRONLY | PSP_O_CREAT);
    CHECK(fd >= FD_BASE);
    io_close(fd);
    long n = 0;
    uint8_t *kept = slurp(path, &n);
    CHECK(kept && n == 4 && !memcmp(kept, "kept", 4));
    free(kept);

    /* PARAM.SFO: one key at 0x14 + 16, its value after it; then the key's offset past the end */
    uint8_t sfo[64] = { 0, 'P', 'S', 'F', 1, 1, 0, 0 };
    put32(sfo + 8, 36);                  /* keys */
    put32(sfo + 12, 44);                 /* values */
    put32(sfo + 16, 1);
    put32(sfo + 20 + 4, 4);              /* value length */
    memcpy(sfo + 36, "TITLE", 6);
    memcpy(sfo + 44, "abcd", 4);
    uint32_t vl = 0;
    const uint8_t *v = sfo_value(sfo, 48, "TITLE", &vl);
    CHECK(v == sfo + 44 && vl == 4);
    sfo[20] = 0xF0;                      /* key offset 36 + 0xF0 */
    CHECK(!sfo_value(sfo, 48, "TITLE", &vl));
    sfo[20] = 0;
    put32(sfo + 20 + 12, 0xFFFFFFF0u);   /* value offset wrapping */
    CHECK(!sfo_value(sfo, 48, "TITLE", &vl));

    /* ATRAC: 6 channels in fmt, then a chunk whose length would wrap the walk back onto itself */
    static track t;
    const uint32_t riff = GUEST + 0x4000;
    for (uint32_t i = 0; i < 0x100; i += 4) psp_write32(riff + i, 0);
    psp_write32(riff, 0x46464952u);
    psp_write32(riff + 8, 0x45564157u);  /* "WAVE" */
    psp_write32(riff + 12, 0x20746D66u); /* "fmt " */
    psp_write32(riff + 16, 32);
    psp_write16(riff + 20, 0xFFFE);
    psp_write16(riff + 22, 6);
    psp_write16(riff + 32, 0x118);
    psp_write32(riff + 52, 0x61746164u); /* "data" */
    psp_write32(riff + 56, 0x1000);
    memset(&t, 0, sizeof t);
    parse_header(&t, riff, 0x100);
    CHECK(t.channels == 2 && !t.dec && t.data_off == 60);
    psp_write32(riff + 12, 0x6B6E756Au); /* "junk" */
    psp_write32(riff + 16, 0xFFFFFFF8u); /* 12 + 8 + this wraps to 12 */
    memset(&t, 0, sizeof t);
    parse_header(&t, riff, 0x100);       /* returns */
    CHECK(t.data_off == 0 && t.channels == 2);

    /* PPSSPP import: AAAA has no PARAM.SFO and is passed over; BBBB's (no crypt mode) is copied */
    char from[600], to[600], key[16] = { 1 };
    snprintf(from, sizeof from, "%s/ppsspp", dirname);
    snprintf(to, sizeof to, "%s/port", dirname);
    make_dir(from);
    make_dir(to);
    snprintf(path, sizeof path, "%s/ULUS10432AAAA", from); make_dir(path);
    snprintf(path, sizeof path, "%s/ULUS10432AAAA/DATA.BIN", from); write_file(path, "still encrypted!xxxx", 20);
    snprintf(path, sizeof path, "%s/ULUS10432BBBB", from); make_dir(path);
    snprintf(path, sizeof path, "%s/ULUS10432BBBB/DATA.BIN", from); write_file(path, "plain", 5);
    put32(sfo + 16, 0);
    snprintf(path, sizeof path, "%s/ULUS10432BBBB/PARAM.SFO", from); write_file(path, sfo, 20);
    for (const char *const *d = (const char *const[]){ "AAAA", "BBBB", NULL }; *d; d++) {   /* an earlier run's */
        snprintf(path, sizeof path, "%s/ULUS10432%s/DATA.BIN", to, *d); remove(path);
        snprintf(path, sizeof path, "%s/ULUS10432%s/PARAM.BIN", to, *d); remove(path);
    }
    CHECK(persona_ppsspp_import(from, to, "ULUS10432", "DATA.BIN", (const uint8_t *)key) == 1);
    snprintf(path, sizeof path, "%s/ULUS10432AAAA/DATA.BIN", to);
    CHECK(!exists(path));
    snprintf(path, sizeof path, "%s/ULUS10432BBBB/DATA.BIN", to);
    CHECK(exists(path));
    snprintf(path, sizeof path, "%s/missing", dirname);
    CHECK(persona_ppsspp_import(path, to, "ULUS10432", "DATA.BIN", (const uint8_t *)key) == -1);
}

/* A mod's USRDIR/a.bin: the disc's PSP_GAME/USRDIR/A.BIN, which shares two parts, not OTHER/A.BIN. */
static void with_mods(const char *dirname, const char *iso) {
    char path[600];
    snprintf(path, sizeof path, "%s/mod1", dirname); make_dir(path);
    snprintf(path, sizeof path, "%s/mod1/USRDIR", dirname); make_dir(path);
    snprintf(path, sizeof path, "%s/mod1/USRDIR/a.bin", dirname); write_file(path, "MOD", 3);
    snprintf(path, sizeof path, "%s/mod1", dirname);
    set_mods(path);
    persona_mods_load(iso);
    CHECK(persona_mods_changed_files() == 1);
    const uint8_t *mem;
    uint64_t size, offset;
    FILE *f = NULL;
    CHECK(persona_mods_open(24, &mem, &size, &f, &offset) && f && offset == 0);
    if (f) fclose(f);
    f = NULL;
    CHECK(persona_mods_open(25, &mem, &size, &f, &offset) && f && offset == SECTOR);   /* the file's last sector */
    if (f) fclose(f);
    f = NULL;
    CHECK(!persona_mods_open(26, &mem, &size, &f, &offset));     /* the next file's */
    CHECK(!persona_mods_open(27, &mem, &size, &f, &offset));     /* OTHER/A.BIN */
    CHECK(!persona_mods_open(23, &mem, &size, &f, &offset));

    int32_t fd = io_open("disc0:/PSP_GAME/USRDIR/A.BIN", 1);       /* by name: the mod's, padded to the disc's size */
    CHECK(fd >= FD_BASE && io_read(fd, 8) == 8 && psp_read8(GUEST + 0x1000) == 'M' && psp_read8(GUEST + 0x1003) == 0);
    io_close(fd);
    fd = io_open("disc0:/sce_lbn0x1b_size0x4", 1);                 /* by sector: OTHER/A.BIN, the disc's */
    CHECK(fd >= FD_BASE && io_read(fd, 8) == 4 && psp_read8(GUEST + 0x1000) == 'o');
    io_close(fd);
}

int main(int argc, char **argv) {
    const int mods = argc > 1 && !strcmp(argv[1], "mods");
    const char *dirname = mods ? "test_io_mods_mods" : "test_io_mods_plain";
    char iso[600], ms[600];
    make_dir(dirname);
    snprintf(ms, sizeof ms, "%s/ms", dirname);
    make_dir(ms);
    snprintf(iso, sizeof iso, "%s/disc.iso", dirname);
    write_iso(iso);
    psp_mem_init();
    psp_cpu_reset();
    psp_hle_init();
    persona_io_register(dirname, iso);
    if (mods) with_mods(dirname, iso);
    else without_mods(dirname, iso);
    if (failures) { fprintf(stderr, "%d failed\n", failures); return 1; }
    printf("io/mods (%s): all passed\n", mods ? "with mods" : "without mods");
    return 0;
}
