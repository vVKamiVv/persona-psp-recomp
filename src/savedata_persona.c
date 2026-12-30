/* sceUtilitySavedata: saves as plain files on the host memory stick.
 *
 * A save lives at <root>/ms/PSP/SAVEDATA/<gameName><saveName>/<fileName>, the
 * memory-stick layout, unencrypted, with the save's list text (the 0x504-byte
 * sfoParam: title, savedataTitle, detail) beside it in PARAM.BIN instead of a
 * PARAM.SFO. Persona uses seven modes: AUTOLOAD/AUTOSAVE of its system file
 * (saveName "SYSI"), SAVE/LOAD/AUTODELETE of its suspend save ("CNTI"), and
 * LISTLOAD/LISTSAVE of the slots "0000".."00NN" it passes in saveNameList.
 * The list modes show a slot picker (src/overlay_persona.c) that starts where the param's focus field says, as the firmware does;
 * overwriting asks first, and the firmware's "Saving…" and "Save completed."
 * screens (and loading's) follow the choice. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>                                    /* _commit */
#define make_dir(p) _mkdir(p)
#define remove_dir(p) _rmdir(p)
#else
#include <unistd.h>
#define make_dir(p) mkdir((p), 0777)
#define remove_dir(p) rmdir(p)
#endif

#include "host_persona.h"                          /* UTF-8 variables, MoveFileExA */
#include "overlay_persona.h"
#include "ppsspp_save.h"

/* src/hle_persona.c */
uint32_t persona_dialog_status(int *s, int done);
void persona_dialog_buttons(uint32_t params, uint32_t *ok, uint32_t *back, const char **ok_key, const char **back_key);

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
#define P_SFOPARAM    0x80   /* title[0x80], savedataTitle[0x80], detail[0x400], ... */
#define SFOPARAM_SIZE 0x504
#define P_FOCUS       0x5C8  /* where the list starts (PSP_UTILITY_SAVEDATA_FOCUS_*) */
#define P_KEY         0x5DC  /* u8[16]: the game's secure-savedata key */
#define CANCELLED     1      /* result when the player backs out of the list */

enum { AUTOLOAD = 0, AUTOSAVE = 1, LOAD = 2, SAVE = 3, LISTLOAD = 4, LISTSAVE = 5,
       AUTODELETE = 9, MODE_DELETE = 10 };   /* not DELETE: <windows.h> defines it */

#define ERR_LOAD_NO_DATA  0x80110307u
#define ERR_DELETE_NO_DATA 0x80110347u
#define ERR_LOAD_ACCESS   0x80110305u   /* read failed */
#define ERR_SAVE_ACCESS   0x80110385u   /* write failed */
#define MAX_LIST 64

static char g_root[512] = ".";
static int  g_status;

static void read_str(uint32_t a, char *out, int n) {
    for (int i = 0; i < n; i++) out[i] = (char)psp_read8(a + i);
    out[n] = 0;
}

/* A name from the guest kept to one path part: an EBOOT mod could otherwise write outside SAVEDATA. */
static void one_part(char *s) {
    if (!strcmp(s, "..") || !strcmp(s, ".")) *s = '_';
    for (; *s; s++)
        if (*s == '/' || *s == '\\' || *s == ':') *s = '_';
}

static void save_dir(uint32_t p, const char *save, char *out, size_t n) {
    char game[14], name[64];
    read_str(p + P_GAMENAME, game, 13);
    snprintf(name, sizeof name, "%s%s", game, save);
    one_part(name);
    snprintf(out, n, "%s/ms/PSP/SAVEDATA/%s", g_root, name);
}

static void save_file(uint32_t p, const char *save, char *out, size_t n) {
    char dir[600], file[14];
    save_dir(p, save, dir, sizeof dir);
    read_str(p + P_FILENAME, file, 13);
    one_part(file);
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

/* The game deletes its suspend save ("CNTI") once it has been loaded. */
static uint32_t do_delete(uint32_t p, const char *save) {
    char dir[600], path[640];
    save_dir(p, save, dir, sizeof dir);
    save_file(p, save, path, sizeof path);
    int gone = remove(path) == 0;
    snprintf(path, sizeof path, "%s/PARAM.BIN", dir);
    remove(path);
    remove_dir(dir);
    return gone ? 0 : ERR_DELETE_NO_DATA;
}

/* <root>/ms/PSP/SAVEDATA and the folders above it. */
static void make_savedata_dirs(void) {
    const char *subs[] = { "", "/ms", "/ms/PSP", "/ms/PSP/SAVEDATA" };
    for (int i = 0; i < 4; i++) {
        char d[600];
        snprintf(d, sizeof d, "%s%s", g_root, subs[i]);
        make_dir(d);
    }
}

static uint32_t do_save(uint32_t p, const char *save) {
    char dir[600], path[640];
    save_dir(p, save, dir, sizeof dir);
    make_savedata_dirs();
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
    /* on the disk before it replaces the slot: a power cut then leaves the old save or the new one, never a short one */
    ok = ok && fflush(f) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(f)) == 0;
#else
    ok = ok && fsync(fileno(f)) == 0;
#endif
    ok = (fclose(f) == 0) && ok;
#ifdef _WIN32   /* rename() there refuses an existing file; a remove before it would lose the slot to a crash between */
    if (ok) ok = MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    if (ok) ok = rename(tmp, path) == 0;
#endif
    if (!ok) { remove(tmp); return ERR_SAVE_ACCESS; }

    /* The list text; losing it only blanks the slot's row. */
    uint8_t *sfo = psp_mem_ptr(p + P_SFOPARAM, SFOPARAM_SIZE);
    snprintf(path, sizeof path, "%s/PARAM.BIN", dir);
    if (sfo && (f = fopen(path, "wb"))) { fwrite(sfo, 1, SFOPARAM_SIZE, f); fclose(f); }
    return 0;
}

/* ---- the slot picker ---- */

enum { PICK_LIST, PICK_OVERWRITE, PICK_NODATA, PICK_BUSY, PICK_DONE };

/* "Saving…" stays up this many dialog updates (about a second at the game's rate) */
#define BUSY_UPDATES 60

static struct {
    int done, phase, mode, n, sel, yes, busy;
    uint32_t p, ok_btn, back_btn, result;
    char names[MAX_LIST][21], labels[MAX_LIST][160], hint[48];
    long long time[MAX_LIST];
    int slot[MAX_LIST];            /* row -> index in names */
} g_pick;

/* A row: the save's detail lines (Persona: "name Lv / place / play time
 * difficulty"), else its title, then when it was saved. */
static void slot_label(uint32_t p, int i, char *out, size_t n) {
    char dir[600], path[640], sfo[SFOPARAM_SIZE + 1] = { 0 }, when[32];
    time_t t = (time_t)g_pick.time[i];
    struct tm lt;
    save_dir(p, g_pick.names[i], dir, sizeof dir);
    snprintf(path, sizeof path, "%s/PARAM.BIN", dir);
    FILE *f = fopen(path, "rb");
    if (f) { fread(sfo, 1, SFOPARAM_SIZE, f); fclose(f); }
    char *title = sfo + 0x80, *detail = sfo + 0x100;
    sfo[0xFF] = 0;
    char lines[0x400 * 2];                 /* the detail lines, two spaces between */
    size_t k = 0;
    for (const char *c = detail; *c && k < sizeof lines - 3; c++) {
        if (*c == '\r') continue;
        if (*c == '\n') { lines[k++] = ' '; lines[k++] = ' '; }
        else lines[k++] = *c;
    }
    lines[k] = 0;
    detail = lines;
    if (*detail) title = "";
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    strftime(when, sizeof when, "%Y-%m-%d %H:%M", &lt);
    snprintf(out, n, "%s%s%s%s%s", title, *title ? "   " : "", detail, *detail ? "   " : "", when);
}

static void pick_show(void) {
    persona_panel panel = { 0 };
    panel.hint = g_pick.hint;
    if (g_pick.phase == PICK_NODATA) {
        panel.message = "There is no save data.";
        panel.rows[0] = "OK"; panel.count = 1;
    } else if (g_pick.phase == PICK_BUSY) {
        panel.message = g_pick.mode == LISTLOAD ? "Loading…" : "Saving…";
        panel.hint = NULL;
    } else if (g_pick.phase == PICK_DONE) {
        panel.message = g_pick.mode == LISTLOAD ? "Load completed." : "Save completed.";
        panel.rows[0] = "OK"; panel.count = 1;
    } else if (g_pick.phase == PICK_OVERWRITE) {
        panel.message = "Do you want to overwrite this data?";
        panel.rows[0] = "Yes"; panel.rows[1] = "No"; panel.count = 2; panel.selected = !g_pick.yes;
    } else {
        panel.message = g_pick.mode == LISTLOAD ? "Select the data to load." : "Select where to save.";
        for (int r = 0; r < g_pick.n; r++) {
            int i = g_pick.slot[r];
            panel.rows[r] = g_pick.time[i] ? g_pick.labels[i] : "New Save Data";
        }
        panel.count = g_pick.n; panel.selected = g_pick.sel;
    }
    persona_overlay_show(&panel);
}

static void pick_finish(uint32_t result) {
    psp_write32(g_pick.p + P_RESULT, result);
    persona_overlay_hide();
    g_pick.done = 1;
    if (getenv("PERSONA_TRACE_SAVE"))
        fprintf(stderr, "savedata: list mode %d -> 0x%08X\n", g_pick.mode, result);
}

static void pick_slot(void) {
    const char *save = g_pick.names[g_pick.slot[g_pick.sel]];
    for (int i = 0; i < 20; i++) psp_write8(g_pick.p + P_SAVENAME + i, (uint8_t)save[i]);
    uint32_t r = g_pick.mode == LISTLOAD ? do_load(g_pick.p, save) : do_save(g_pick.p, save);
    if (r) { pick_finish(r); return; }    /* the game shows its own message for a failure */
    g_pick.result = r;
    g_pick.phase = PICK_BUSY;
    g_pick.busy = BUSY_UPDATES;
    pick_show();
}

static void pick_step(void) {
    if (g_status != 2 || g_pick.done) return;
    uint32_t b = persona_overlay_pressed();
    if (g_pick.phase == PICK_BUSY) return;   /* no input while "saving" */
    int ok = (b & g_pick.ok_btn) != 0, back = (b & g_pick.back_btn) != 0;
    int up = (b & BTN_UP) != 0, down = (b & BTN_DOWN) != 0;
    if (!(ok || back || up || down)) return;

    if (g_pick.phase == PICK_NODATA || g_pick.phase == PICK_DONE) {
        if (ok || back) pick_finish(g_pick.phase == PICK_NODATA ? ERR_LOAD_NO_DATA : g_pick.result);
        return;
    }
    if (g_pick.phase == PICK_OVERWRITE) {
        if (up || down) g_pick.yes = up;
        if (ok && g_pick.yes) { pick_slot(); return; }
        if (ok || back) g_pick.phase = PICK_LIST;
        pick_show();
        return;
    }
    if (back) { pick_finish(CANCELLED); return; }
    if (up && g_pick.sel > 0) g_pick.sel--;
    if (down && g_pick.sel < g_pick.n - 1) g_pick.sel++;
    if (ok) {
        if (g_pick.mode == LISTSAVE && g_pick.time[g_pick.slot[g_pick.sel]]) {
            g_pick.phase = PICK_OVERWRITE; g_pick.yes = 0;
        } else { pick_slot(); return; }
    }
    pick_show();
}

static void pick_start(uint32_t p, uint32_t mode) {
    const char *ok_key, *back_key;
    memset(&g_pick, 0, sizeof g_pick);
    g_pick.p = p;
    g_pick.mode = (int)mode;
    persona_dialog_buttons(p, &g_pick.ok_btn, &g_pick.back_btn, &ok_key, &back_key);
    snprintf(g_pick.hint, sizeof g_pick.hint, "%s OK    %s Back", ok_key, back_key);

    char focus_name[21];
    read_str(p + P_SAVENAME, focus_name, 20);
    int count = list_names(p, g_pick.names);
    int named = -1, newest = -1, oldest = -1, first_data = -1, last_data = -1, first_empty = -1, last_empty = -1;
    for (int i = 0; i < count; i++) {
        g_pick.time[i] = slot_time(p, g_pick.names[i]);
        if (g_pick.time[i]) slot_label(p, i, g_pick.labels[i], sizeof g_pick.labels[i]);
        if (mode == LISTLOAD && !g_pick.time[i]) continue;   /* loading lists only saves */
        int row = g_pick.n++;
        g_pick.slot[row] = i;
        long long t = g_pick.time[i];
        if (!strcmp(g_pick.names[i], focus_name)) named = row;
        if (t) {
            if (newest < 0 || t > g_pick.time[g_pick.slot[newest]]) newest = row;
            if (oldest < 0 || t < g_pick.time[g_pick.slot[oldest]]) oldest = row;
            if (first_data < 0) first_data = row;
            last_data = row;
        } else {
            if (first_empty < 0) first_empty = row;
            last_empty = row;
        }
    }
    /* PSP_UTILITY_SAVEDATA_FOCUS_*: 0 the slot named in saveName (Persona's, with "0000"), then
     * first and last row, newest and oldest save, first and last save, first and last empty slot */
    const int by_focus[] = { named, 0, g_pick.n - 1, newest, oldest, first_data, last_data, first_empty, last_empty };
    uint32_t focus = psp_read32(p + P_FOCUS);
    g_pick.sel = focus < sizeof by_focus / sizeof by_focus[0] ? by_focus[focus] : 0;
    if (g_pick.sel < 0) g_pick.sel = 0;
    g_pick.phase = g_pick.n ? PICK_LIST : PICK_NODATA;
    persona_overlay_input_reset();
    pick_show();
}

/* PERSONA_IMPORT_PPSSPP=<PPSSPP's memstick or its PSP/SAVEDATA folder>: on the game's
 * first savedata call, when its key is known, PPSSPP's saves are decrypted into the
 * port's folder; a save the port already has is kept. */
static void import_ppsspp(uint32_t p) {
    static int done;
    if (done) return;
    char src[600], dst[600], game[14], file[14];
    read_str(p + P_GAMENAME, game, 13);
    read_str(p + P_FILENAME, file, 13);
    one_part(game);
    one_part(file);
    uint8_t key[16], any = 0;
    for (int i = 0; i < 16; i++) any |= key[i] = psp_read8(p + P_KEY + (uint32_t)i);
    if (!any || !game[0] || !file[0]) return;   /* not known yet: a later call has them */
    done = 1;
    char *from = host_getenv_utf8("PERSONA_IMPORT_PPSSPP");   /* the port's own folders stay in the ANSI code page */
    if (!from || !*from) { free(from); return; }
    snprintf(dst, sizeof dst, "%s/ms/PSP/SAVEDATA", g_root);
    make_savedata_dirs();
    snprintf(src, sizeof src, "%s/PSP/SAVEDATA", from);
    int n = persona_ppsspp_import(src, dst, game, file, key);
    if (n < 0) {                                /* not a memstick: the SAVEDATA folder itself */
        snprintf(src, sizeof src, "%s", from);
        n = persona_ppsspp_import(src, dst, game, file, key);
    }
    fprintf(stderr, "savedata: imported %d PPSSPP saves from %s\n", n < 0 ? 0 : n, src);
    free(from);
}

static void hle_SavedataInitStart(void) {
    uint32_t p = psp_arg(0), mode = psp_read32(p + P_MODE), result = 0;
    char save[21];
    import_ppsspp(p);
    read_str(p + P_SAVENAME, save, 20);
    if (getenv("PERSONA_TRACE_SAVE"))
        fprintf(stderr, "savedata: start mode %u focus %u save '%s'\n", mode, psp_read32(p + P_FOCUS), save);
    psp_write32(p + P_RESULT, 0);
    g_status = 2;   /* VISIBLE: the game calls Update until it sees QUIT */

    if (mode == LISTLOAD || mode == LISTSAVE) {
        pick_start(p, mode);   /* the player answers, through Update */
        psp_ret(0);
        return;
    }
    if (mode == AUTOLOAD || mode == LOAD) {
        result = do_load(p, save);
    } else if (mode == AUTOSAVE || mode == SAVE) {
        result = do_save(p, save);
    } else if (mode == AUTODELETE || mode == MODE_DELETE) {
        result = do_delete(p, save);
    } else {
        fprintf(stderr, "savedata: mode %u not implemented, reporting no data\n", mode);
        result = ERR_LOAD_NO_DATA;
    }
    if (getenv("PERSONA_TRACE_SAVE"))
        fprintf(stderr, "savedata: mode %u save '%s' -> 0x%08X\n", mode, save, result);
    psp_write32(p + P_RESULT, result);
    g_pick.done = 1;
    psp_ret(0);
}

static void hle_SavedataGetStatus(void)     { pick_step(); psp_ret(persona_dialog_status(&g_status, g_pick.done)); }
static void hle_SavedataShutdownStart(void) { persona_overlay_hide(); g_status = 4; psp_ret(0); }   /* FINISHED */
static void hle_SavedataUpdate(void) {
    if (g_pick.phase == PICK_BUSY && !g_pick.done && --g_pick.busy <= 0) {
        g_pick.phase = PICK_DONE;
        persona_overlay_input_reset();   /* a button held through "Saving…" doesn't close the next screen */
        pick_show();
    }
    pick_step();
    psp_ret(0);
}

void persona_savedata_register(const char *root) {
    if (root) snprintf(g_root, sizeof g_root, "%s", root);
    psp_hle_register(0x50C4CD57, "sceUtility", "sceUtilitySavedataInitStart",     hle_SavedataInitStart);
    psp_hle_register(0x8874DBE0, "sceUtility", "sceUtilitySavedataGetStatus",     hle_SavedataGetStatus);
    psp_hle_register(0xD4B95FFB, "sceUtility", "sceUtilitySavedataUpdate",        hle_SavedataUpdate);
    psp_hle_register(0x9790B33C, "sceUtility", "sceUtilitySavedataShutdownStart", hle_SavedataShutdownStart);
}
