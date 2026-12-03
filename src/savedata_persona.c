/* sceUtilitySavedata: saves as plain files on the host memory stick.
 *
 * A save lives at <root>/ms/PSP/SAVEDATA/<gameName><saveName>/<fileName>, the
 * memory-stick layout, unencrypted. Persona uses four modes: AUTOLOAD/AUTOSAVE
 * of its system file (saveName "SYSI") and LISTLOAD/LISTSAVE of the slots
 * "0000".."00NN" it passes in saveNameList.
 *
 * shortcut: there is no slot picker. The firmware draws one; here LISTLOAD takes
 * the newest save and LISTSAVE writes to the slot last loaded or saved (else the
 * first empty one). Draw a picker when more than one playthrough matters. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0777)
#endif

uint32_t persona_dialog_status(int *s);   /* src/hle_persona.c */

/* SceUtilitySavedataParam offsets (pspsdk psputility_savedata.h) */
#define P_RESULT      0x1C
#define P_MODE        0x30
#define P_GAMENAME    0x3C   /* char[13] */
#define P_SAVENAME    0x4C   /* char[20] */
#define P_NAMELIST    0x60   /* char (*)[20], ends at an empty name */
#define P_FILENAME    0x64   /* char[13] */
#define P_DATABUF     0x74
#define P_DATABUFSIZE 0x78
#define P_DATASIZE    0x7C

enum { AUTOLOAD = 0, AUTOSAVE = 1, LOAD = 2, SAVE = 3, LISTLOAD = 4, LISTSAVE = 5 };

#define ERR_LOAD_NO_DATA  0x80110307u
#define ERR_LOAD_ACCESS   0x80110305u   /* read failed */
#define ERR_SAVE_ACCESS   0x80110385u   /* write failed */
#define MAX_LIST 64

static char g_root[512] = ".";
static char g_slot[21];                 /* the list slot last loaded or saved */
static int  g_status;

static void read_str(uint32_t a, char *out, int n) {
    for (int i = 0; i < n; i++) out[i] = (char)psp_read8(a + i);
    out[n] = 0;
}

static void save_dir(uint32_t p, const char *save, char *out, size_t n) {
    char game[14];
    read_str(p + P_GAMENAME, game, 13);
    snprintf(out, n, "%s/ms/PSP/SAVEDATA/%s%s", g_root, game, save);
}

static void save_file(uint32_t p, const char *save, char *out, size_t n) {
    char dir[600], file[14];
    save_dir(p, save, dir, sizeof dir);
    read_str(p + P_FILENAME, file, 13);
    snprintf(out, n, "%s/%s", dir, file);
}

/* Modification time of a slot's data file, or 0 if it has none. */
static long long slot_time(uint32_t p, const char *save) {
    char path[640];
    struct stat st;
    save_file(p, save, path, sizeof path);
    return stat(path, &st) == 0 ? (long long)st.st_mtime : 0;
}

static int list_names(uint32_t p, char names[][21]) {
    int n = 0;
    for (uint32_t l = psp_read32(p + P_NAMELIST); l && n < MAX_LIST; l += 20) {
        read_str(l, names[n], 20);
        if (!names[n][0]) break;
        n++;
    }
    return n;
}

static uint32_t do_load(uint32_t p, const char *save) {
    char path[640];
    save_file(p, save, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return ERR_LOAD_NO_DATA;
    uint32_t cap = psp_read32(p + P_DATABUFSIZE), buf = psp_read32(p + P_DATABUF);
    uint8_t *host = psp_mem_ptr(buf, cap);
    size_t got = host && cap ? fread(host, 1, cap, f) : 0;
    int bad = ferror(f);
    fclose(f);
    if (bad) return ERR_LOAD_ACCESS;
    psp_write32(p + P_DATASIZE, (uint32_t)got);
    return 0;
}

static uint32_t do_save(uint32_t p, const char *save) {
    char dir[600], path[640];
    save_dir(p, save, dir, sizeof dir);
    const char *subs[] = { "", "/ms", "/ms/PSP", "/ms/PSP/SAVEDATA" };
    for (int i = 0; i < 4; i++) {
        char d[600];
        snprintf(d, sizeof d, "%s%s", g_root, subs[i]);
        make_dir(d);
    }
    make_dir(dir);
    save_file(p, save, path, sizeof path);

    uint32_t size = psp_read32(p + P_DATASIZE), buf = psp_read32(p + P_DATABUF);
    uint8_t *host = psp_mem_ptr(buf, size);
    if (size && !host) return ERR_SAVE_ACCESS;
    /* Written beside the save, then renamed over it, so a failed write never
     * destroys the previous save. */
    char tmp[660];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return ERR_SAVE_ACCESS;
    int ok = fwrite(host, 1, size, f) == size;
    ok = (fclose(f) == 0) && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) { remove(tmp); return ERR_SAVE_ACCESS; }
    return 0;
}

static void hle_SavedataInitStart(void) {
    uint32_t p = psp_arg(0), mode = psp_read32(p + P_MODE), result;
    char save[21], names[MAX_LIST][21];
    read_str(p + P_SAVENAME, save, 20);

    if (mode == LISTLOAD || mode == LISTSAVE) {
        int n = list_names(p, names), pick = -1;
        long long best = 0;
        for (int i = 0; i < n; i++) {
            long long t = slot_time(p, names[i]);
            if (mode == LISTLOAD && t > best) { best = t; pick = i; }
            if (mode == LISTSAVE && !strcmp(names[i], g_slot)) pick = i;
        }
        for (int i = 0; mode == LISTSAVE && pick < 0 && i < n; i++)
            if (!slot_time(p, names[i])) pick = i;
        if (mode == LISTSAVE && pick < 0 && n) pick = 0;   /* all full: overwrite the first */
        if (pick >= 0) {
            snprintf(save, sizeof save, "%s", names[pick]);
            for (int i = 0; i < 20; i++) psp_write8(p + P_SAVENAME + i, (uint8_t)save[i]);
        }
        if (pick < 0) result = mode == LISTLOAD ? ERR_LOAD_NO_DATA : ERR_SAVE_ACCESS;
        else result = mode == LISTLOAD ? do_load(p, save) : do_save(p, save);
        if (!result) snprintf(g_slot, sizeof g_slot, "%s", save);
    } else if (mode == AUTOLOAD || mode == LOAD) {
        result = do_load(p, save);
    } else if (mode == AUTOSAVE || mode == SAVE) {
        result = do_save(p, save);
    } else {
        fprintf(stderr, "savedata: mode %u not implemented, reporting no data\n", mode);
        result = ERR_LOAD_NO_DATA;
    }
    if (getenv("PERSONA_TRACE_SAVE"))
        fprintf(stderr, "savedata: mode %u save '%s' -> 0x%08X\n", mode, save, result);

    psp_write32(p + P_RESULT, result);
    g_status = 2;   /* VISIBLE: the game calls Update, then sees QUIT */
    psp_ret(0);
}

static void hle_SavedataGetStatus(void)     { psp_ret(persona_dialog_status(&g_status)); }
static void hle_SavedataShutdownStart(void) { g_status = 4; psp_ret(0); }   /* FINISHED */
static void hle_SavedataUpdate(void)        { psp_ret(0); }

void persona_savedata_register(const char *root) {
    if (root) snprintf(g_root, sizeof g_root, "%s", root);
    psp_hle_register(0x50C4CD57, "sceUtility", "sceUtilitySavedataInitStart",     hle_SavedataInitStart);
    psp_hle_register(0x8874DBE0, "sceUtility", "sceUtilitySavedataGetStatus",     hle_SavedataGetStatus);
    psp_hle_register(0xD4B95FFB, "sceUtility", "sceUtilitySavedataUpdate",        hle_SavedataUpdate);
    psp_hle_register(0x9790B33C, "sceUtility", "sceUtilitySavedataShutdownStart", hle_SavedataShutdownStart);
}
