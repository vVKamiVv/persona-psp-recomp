/* Persona PSP recomp: host entry point.
 *
 * Loads the relocated module image, sets up the psprecomp runtime and calls
 * module_start. Usage: persona [image] [root] [seconds] [iso]
 *   image    flat image from `allegrexrecomp relocate` (default extracted/EBOOT.reloc.prx)
 *   root     folder holding disc/ (the extracted ISO) and ms/ (default extracted)
 *   seconds  0 opens a window until it is closed; above 0 runs headless for that
 *            much wall time (default 30)
 *   iso      the disc image raw sector reads come from (default
 *            "Shin Megami Tensei - Persona.iso") */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/render.h>
#include <psprecomp/window.h>
#ifdef PERSONA_BAISER
#include <bpr/bpr.h>                                 /* the GPU backend, when built with it */
#include <bpr/platform.h>                            /* the SDL3 window */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "host_persona.h"                          /* threads for stall_watch and the game */

void psp_recomp_register(void);   /* generated/persona_register.c */
void persona_hle_register(void);  /* src/hle_persona.c */
void persona_io_register(const char *root, const char *iso); /* src/io_persona.c */
uint64_t persona_io_bytes_read(void);
void persona_mpeg_register(void); /* src/mpeg_persona.c */
void persona_atrac_register(void); /* src/atrac_persona.c */
void persona_savedata_register(const char *root); /* src/savedata_persona.c */
void persona_audio_register(int speakers);        /* src/audio_persona.c */
#include "overlay_persona.h"                      /* src/overlay_persona.c */
#include "camera_persona.h"                        /* src/camera_persona.c */
#include "mods_persona.h"                          /* src/mods_persona.c */
#include "ra_persona.h"                            /* src/ra_persona.c */

/* Facts about ULUS-10432's EBOOT (see docs/research.md). */
#define BASE        0x08804000u  /* where the PSP loader puts the module */
#define IMAGE_SIZE  0x0051484Cu  /* .text through .bss, as `relocate` writes it */
#define ENTRY       (BASE + 0x114u)
#define MODINFO     (BASE + 0x17D638u)
#define GP          (BASE + 0x2634C0u + 0x962D0u)  /* module info's gp is relative to the data segment */
#define HEAP_LO     0x08C00000u  /* psprecomp's default heap start (sysmem.c) */
#define STEP_TABLE  (BASE + 0x28EAFCu)  /* steps before a dungeon's random battles can start, a byte per dungeon */
#define STEP_COUNT  38u

/* PERSONA_ENCOUNTER_STEPS=<percent> scales the steps a dungeon walk takes before random battles can
 * start: 200 doubles them, 50 halves them (100, the default, leaves the game's 9 to 12). The game copies
 * the dungeon's byte into its step countdown ([0x08CCBD5C]+0x38, at 0x0885D514 and 0x0885DDCC); once that
 * reaches zero its own roll decides each step, so this sets the quiet stretch, not the roll. */
static void encounter_steps(void) {
    const char *e = getenv("PERSONA_ENCOUNTER_STEPS");
    const long pct = e ? strtol(e, NULL, 10) : 100;
    if (pct == 100 || pct < 10 || pct > 2000) return;
    for (uint32_t a = STEP_TABLE; a < STEP_TABLE + STEP_COUNT; a++) {
        const uint32_t v = psp_read8(a);
        if (!v) continue;                              /* no countdown in that one: leave it */
        const uint32_t n = (uint32_t)((v * pct + 50) / 100);
        psp_write8(a, (uint8_t)(n < 1 ? 1 : n > 255 ? 255 : n));
    }
    fprintf(stderr, "persona: dungeon steps before battles at %ld%%\n", pct);
}

/* Scripted input for headless runs: PERSONA_INPUT="4:cross,8.5:start,12:up/2" presses
 * each button at that many seconds for PRESS_S (or holds it as long as /s
 * says; a press due while one is held cuts it short), saving the screen just before
 * as build/shot_<n>.ppm so a run can be walked through afterwards.
 * Seconds are game time: frames the game has presented / 59.94. A script and
 * its captures land on the same frames however fast the host runs. */
#define MAX_PRESSES 65536                          /* room for a long live session and its replay */
#define PRESS_S     0.15
#define FPS         59.94
static struct { double at, hold; uint32_t buttons; } g_script[MAX_PRESSES];
static int g_npress, g_next, g_held = -1;

/* PERSONA_LIVE=<file>: a running headless game reads lines appended to the file,
 * so a run can be steered step by step. "down/2" or "cross" queues a press after
 * the ones already queued, "wait 1.5" leaves a gap, "shot" saves the screen as
 * build/live_NNN.ppm (or in the folder PERSONA_LIVE_SHOTS names) when its turn
 * comes, "quit" ends the run. In turn as well:
 * "peek ADDR [LEN]" logs LEN bytes of guest memory (default 16, up to 256),
 * "poke ADDR VALUE [SIZE]" writes once, "hold ADDR VALUE [SIZE]" writes again
 * every frame until "unhold ADDR" (SIZE 1, 2 or 4 bytes, default 4; ADDR may be
 * "*PTR+OFF" for peek, hold and unhold: OFF past the address stored at PTR, skipped
 * while that is null), "watch ADDR"
 * logs the next 8 writes to ADDR with the guest calls in flight, "watchread ADDR"
 * each function that reads it, "dump PATH" saves the 32 MB of RAM from
 * 0x08000000. Every entry but shot and quit is logged
 * as "persona: live <at>:<entry>" (a press in PERSONA_INPUT syntax). A line that
 * starts "@<at> " runs at that game time instead, so those log lines, rewritten
 * as "@<at> <entry>" in time order, replay a session exactly.
 * Two entries hold back the lines after them until the game gets somewhere, so one
 * script lands on the same scene however long loading takes (tools/scene_compare.py):
 * "settle [FRAMES] [MAX]" until FRAMES presented frames in a row (default 30) show the
 * same picture, neither of one colour nor nearly black (a load or a fade);
 * "until ADDR VALUE [SIZE] [MAX]" until memory holds VALUE. Each gives up after MAX
 * seconds (default 30) and logs "persona: live settled|reached|timeout".
 * "ignore X Y W H" leaves a box out of later settles (the HUD's turning moon is at
 * 448 0 32 32); "ignore" alone takes it back. */
#define MAX_LIVE_ACTS 256
#define MAX_HOLDS     64
static struct { int on, need, run, size; uint32_t addr, val, hash; double from, give_up; } g_wait;
static int g_ignore[4];                           /* "ignore X Y W H": a box later settles leave out */
static FILE *g_live;
static double g_live_at;                          /* when the next queued entry may start */
static double g_live_quit_at = -1;
static struct { double at; char line[192]; } g_live_act[MAX_LIVE_ACTS];  /* shots and memory entries */
static int g_live_nact, g_live_acts_done, g_live_nshot;
static struct { uint32_t ptr, addr, val; int size; } g_hold[MAX_HOLDS];  /* ptr != 0: write at *ptr + addr */
static int g_nhold;
static volatile int g_live_quit;                  /* set on the flip thread, read by main */
static uint32_t g_flips;
static double g_shot_every, g_next_shot;          /* PERSONA_SHOT_EVERY */
static uint32_t g_frames_from, g_frames_to;       /* PERSONA_FRAMES */
static uint32_t g_trace_from, g_trace_to;         /* PERSONA_TRACE_FRAMES */
static int g_shot;

/* "up", or several held together as "up+left"; 0 if any name is unknown. */
static uint32_t button_bits(const char *name) {
    static const struct { const char *name; uint32_t bit; } map[] = {
        { "select", 0x0001 }, { "start", 0x0008 }, { "up", 0x0010 }, { "right", 0x0020 },
        { "down", 0x0040 }, { "left", 0x0080 }, { "l", 0x0100 }, { "r", 0x0200 },
        { "triangle", 0x1000 }, { "circle", 0x2000 }, { "cross", 0x4000 }, { "square", 0x8000 },
    };
    uint32_t bits = 0;
    for (;;) {                                      /* "", "+up", "up+" and "up++left" give 0 */
        const size_t len = strcspn(name, "+");
        uint32_t bit = 0;
        for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
            if (strlen(map[i].name) == len && !strncmp(name, map[i].name, len)) bit = map[i].bit;
        if (!bit) return 0;
        bits |= bit;
        if (!name[len]) return bits;
        name += len + 1;
    }
}

static void script_load(const char *s) {
    while (s && *s && g_npress < MAX_PRESSES) {
        char name[64] = { 0 };
        double at, hold = PRESS_S;
        int used = 0;
        /* A name too long for the buffer stops short of '/', ',' or the end. */
        if (sscanf(s, "%lf:%63[a-z+]%n", &at, name, &used) != 2 || !strchr("/,", s[used]) || !button_bits(name) ||
            (s[used] == '/' && (sscanf(s + used + 1, "%lf", &hold) != 1 || hold <= 0))) {
            fprintf(stderr, "persona: bad PERSONA_INPUT entry near \"%s\"\n", s);
            exit(1);
        }
        g_script[g_npress].at = at;
        g_script[g_npress].hold = hold;
        g_script[g_npress++].buttons = button_bits(name);
        s = strchr(s, ',');
        if (s) s++;
    }
}

/* Sets a held write, or replaces the one already held at the same place. */
static void add_hold(uint32_t ptr, uint32_t addr, uint32_t val, int size, const char *line) {
    int i = 0;
    while (i < g_nhold && !(g_hold[i].ptr == ptr && g_hold[i].addr == addr)) i++;
    if (i == MAX_HOLDS) { fprintf(stderr, "persona: live: %d holds set, \"%s\" ignored\n", MAX_HOLDS, line); return; }
    if (i == g_nhold) g_nhold++;
    g_hold[i].ptr = ptr; g_hold[i].addr = addr; g_hold[i].val = val; g_hold[i].size = size;
}

/* "peek", "poke", "hold", "unhold", "watch", "watchread" or "dump" with its arguments; 0 if the
 * line is none of them. run = 0 only checks the line, run = 1 carries it out. */
static int mem_entry(const char *line, int run) {
    long long a = 0, v = 0, n = 0, p = 0;
    char path[160];
    int size = 4;
    if (sscanf(line, "peek %lli %lli", &a, &n) >= 1 || sscanf(line, "peek *%lli+%lli %lli", &p, &a, &n) >= 2) {
        if (!run) return 1;
        n = n > 0 && n <= 256 ? n : 16;
        if (p) {                                    /* through a pointer: logged empty while it is null */
            const uint32_t base = psp_mem_ptr((uint32_t)p, 4) ? psp_read32((uint32_t)p) : 0;
            if (!base) { fprintf(stderr, "persona: peek 0x00000000:\n"); return 1; }
            a += base;
        }
        /* Read directly: psp_read8 would count a mistyped address as a bad access by the game. */
        const uint8_t *m = psp_mem_ptr((uint32_t)a, (uint32_t)n);
        if (!m) {
            fprintf(stderr, "persona: live: 0x%08X is not mapped, \"%s\" ignored\n", (uint32_t)a, line);
            return 1;
        }
        char hex[256 * 3 + 1] = "";
        for (int i = 0; i < n; i++) snprintf(hex + 3 * i, 4, " %02x", m[i]);
        fprintf(stderr, "persona: peek 0x%08X:%s\n", (uint32_t)a, hex);
    } else if (sscanf(line, "poke %lli %lli %d", &a, &v, &size) >= 2 ||
               sscanf(line, "hold %lli %lli %d", &a, &v, &size) >= 2) {
        if (size != 1 && size != 2 && size != 4) return 0;
        if (!run) return 1;
        if (!psp_mem_ptr((uint32_t)a, (uint32_t)size)) {
            fprintf(stderr, "persona: live: 0x%08X is not mapped, \"%s\" ignored\n", (uint32_t)a, line);
            return 1;
        }
        if (line[0] == 'h') add_hold(0, (uint32_t)a, (uint32_t)v, size, line);
        else if (size == 1) psp_write8((uint32_t)a, (uint8_t)v);
        else if (size == 2) psp_write16((uint32_t)a, (uint16_t)v);
        else psp_write32((uint32_t)a, (uint32_t)v);
    } else if (sscanf(line, "hold *%lli+%lli %lli %d", &p, &a, &v, &size) >= 3) {   /* through a pointer */
        if (!p || (size != 1 && size != 2 && size != 4)) return 0;   /* ptr 0 would be an unchecked direct hold */
        if (run) add_hold((uint32_t)p, (uint32_t)a, (uint32_t)v, size, line);
    } else if (sscanf(line, "unhold *%lli+%lli", &p, &a) == 2 || sscanf(line, "unhold %lli", &a) == 1) {
        if (!run) return 1;
        for (int i = 0; i < g_nhold; i++)
            if (g_hold[i].ptr == (uint32_t)p && g_hold[i].addr == (uint32_t)a) g_hold[i--] = g_hold[--g_nhold];
    } else if (sscanf(line, "watch %lli", &a) == 1) {           /* psprecomp logs the next 8 writes and their callers */
        if (run) psp_mem_watch_write((uint32_t)a);
    } else if (sscanf(line, "watchread %lli", &a) == 1) {       /* and each function that reads it, once */
        if (run) psp_mem_watch_read((uint32_t)a);
    } else if (sscanf(line, "dump %159s", path) == 1) {
        if (!run) return 1;
        FILE *f = fopen(path, "wb");
        int ok = f && fwrite(psp_mem_ptr(PSP_RAM_BASE, PSP_RAM_SIZE), 1, PSP_RAM_SIZE, f) == PSP_RAM_SIZE;
        if (f && fclose(f)) ok = 0;
        if (ok) fprintf(stderr, "persona: live dump %s at frame %u\n", path, g_flips);
        else fprintf(stderr, "persona: live: cannot write %s\n", path);
    } else {
        return 0;
    }
    return 1;
}

/* The held writes, again each frame so the game cannot change them for long. */
static void apply_holds(void) {
    for (int i = 0; i < g_nhold; i++) {
        uint32_t a = g_hold[i].addr;
        if (g_hold[i].ptr) {                        /* skipped while the pointer is null or points nowhere */
            const uint32_t base = psp_mem_ptr(g_hold[i].ptr, 4) ? psp_read32(g_hold[i].ptr) : 0;
            if (!base || !psp_mem_ptr(base + a, (uint32_t)g_hold[i].size)) continue;
            a += base;
        }
        if (g_hold[i].size == 1) psp_write8(a, (uint8_t)g_hold[i].val);
        else if (g_hold[i].size == 2) psp_write16(a, (uint16_t)g_hold[i].val);
        else psp_write32(a, g_hold[i].val);
    }
}

/* The screen as shown, for a screenshot or a wait on the picture: a GPU renderer that keeps
 * the picture elsewhere puts it into VRAM first (a read, as the CPU's would be). */
static void screen_sync(void) { psp_render_vram_access(psp_display_framebuffer(), 512u * 272u * 4u, 0); }
static int capture(const char *path) { screen_sync(); return psp_display_capture(path); }

/* Whether a settle or until entry still holds back the lines after it. */
static int live_waiting(double t) {
    if (!g_wait.on) return 0;
    if (t < g_wait.from || g_live_acts_done < g_live_nact) return 1;   /* what came before runs first */
    int met;
    if (g_wait.need) {
        static uint32_t px[480 * 272];
        uint32_t h = 2166136261u;                   /* FNV-1a over the picture shown */
        int same = 1, dark = 1, first = -1;         /* one colour or nearly black: a load or a fade, still going */
        screen_sync();
        if (psp_display_read(px) == 0)
            for (int i = 0; i < 480 * 272; i++) {   /* alpha is not shown */
                const int x = i % 480 - g_ignore[0], y = i / 480 - g_ignore[1];
                if (x >= 0 && x < g_ignore[2] && y >= 0 && y < g_ignore[3]) continue;
                const uint32_t c = px[i] & 0xFFFFFF;
                h = (h ^ c) * 16777619u;
                if (first < 0) first = (int)c;
                same &= c == (uint32_t)first;
                dark &= (c & 0xFF) <= 16 && (c >> 8 & 0xFF) <= 16 && c >> 16 <= 16;
            }
        g_wait.run = same || dark ? 0 : h == g_wait.hash ? g_wait.run + 1 : 1;
        g_wait.hash = h;
        met = g_wait.run >= g_wait.need;
    } else {
        const uint8_t *m = psp_mem_ptr(g_wait.addr, (uint32_t)g_wait.size);
        uint32_t v = 0;
        for (int i = g_wait.size - 1; m && i >= 0; i--) v = v << 8 | m[i];
        met = m && v == g_wait.val;
    }
    if (!met && t < g_wait.give_up) return 1;
    fprintf(stderr, "persona: live %s at frame %u (%.1f s)\n",
            !met ? "timeout" : g_wait.need ? "settled" : "reached", g_flips, t);
    g_wait.on = 0;
    g_live_at = t;
    return 0;
}

static void live_poll(double t) {
    char buf[256], name[64];
    while (!live_waiting(t) && fgets(buf, sizeof buf, g_live)) {
        if (!strchr(buf, '\n') && feof(g_live)) {    /* still being written: read it whole next frame */
            fseek(g_live, -(long)strlen(buf), SEEK_CUR);
            break;
        }
        const long len = (long)strlen(buf);
        buf[strcspn(buf, "\r\n")] = 0;
        double at = g_live_at > t ? g_live_at : t + 1 / FPS, v = PRESS_S;
        char *line = buf;
        int used = 0;
        if (sscanf(buf, "@%lf %n", &at, &used) == 1 && used) line = buf + used;   /* a replayed entry */
        long long wa = 0, wv = 0;
        int frames = 30, size = 4, box[4];
        double most = 30;
        if ((!strcmp(line, "settle") || sscanf(line, "settle %d %lf", &frames, &most) >= 1) ||
            (sscanf(line, "until %lli %lli %d %lf", &wa, &wv, &size, &most) >= 2 && (size == 1 || size == 2 || size == 4))) {
            g_wait.on = 1;
            g_wait.need = line[0] == 's' ? (frames > 0 ? frames : 30) : 0;
            g_wait.addr = (uint32_t)wa; g_wait.size = size;
            g_wait.val = (uint32_t)wv & (size == 4 ? 0xFFFFFFFFu : (1u << 8 * size) - 1);   /* as poke truncates */
            g_wait.run = 0; g_wait.hash = 0;
            g_wait.from = at; g_wait.give_up = at + (most > 0 ? most : 30);
            fprintf(stderr, "persona: live %.17g:%s\n", at, line);
        } else if (!strcmp(line, "ignore") || sscanf(line, "ignore %d %d %d %d", &box[0], &box[1], &box[2], &box[3]) == 4) {
            if (!strcmp(line, "ignore")) memset(box, 0, sizeof box);   /* a short line leaves the box as it was */
            memcpy(g_ignore, box, sizeof box);
            fprintf(stderr, "persona: live %.17g:%s\n", at, line);
        } else if (!strcmp(line, "shot") || mem_entry(line, 0)) {
            if (g_live_nact - g_live_acts_done == MAX_LIVE_ACTS) {   /* full: read it again once one has run, */
                fseek(g_live, -len, SEEK_CUR);                        /* so a long replay drops no poke or hold */
                break;
            }
            g_live_act[g_live_nact % MAX_LIVE_ACTS].at = at;
            snprintf(g_live_act[g_live_nact++ % MAX_LIVE_ACTS].line, sizeof g_live_act[0].line, "%s", line);
            if (strcmp(line, "shot")) fprintf(stderr, "persona: live %.17g:%s\n", at, line);
        } else if (!strcmp(line, "quit")) {
            g_live_quit_at = at;
        } else if (sscanf(line, "wait %lf", &v) == 1 && v > 0) {
            g_live_at = at + v;
        } else if (sscanf(line, "%63[a-z+]/%lf", name, &v) >= 1 && button_bits(name) && v > 0) {
            if (g_npress == MAX_PRESSES) {
                fprintf(stderr, "persona: live: %d presses used, \"%s\" ignored\n", MAX_PRESSES, line);
                continue;
            }
            g_script[g_npress].at = at;
            g_script[g_npress].hold = v;
            g_script[g_npress++].buttons = button_bits(name);
            if (g_live_at < at + v + 0.1) g_live_at = at + v + 0.1;   /* released for a moment between presses */
            /* at can sit on a frame boundary: any rounding would move the replayed press a frame */
            fprintf(stderr, "persona: live %.17g:%s/%g\n", at, name, v);
        } else if (line[0]) {
            fprintf(stderr, "persona: live: ignored \"%s\"\n", line);
        }
    }
    clearerr(g_live);                               /* at the end for now; more may be appended */
    char path[600];
    while (g_live_acts_done < g_live_nact && t >= g_live_act[g_live_acts_done % MAX_LIVE_ACTS].at) {
        const char *line = g_live_act[g_live_acts_done++ % MAX_LIVE_ACTS].line;
        if (mem_entry(line, 1)) continue;
        const char *dir = getenv("PERSONA_LIVE_SHOTS");   /* a folder of its own, for runs side by side */
        snprintf(path, sizeof path, "%s/live_%03d.ppm", dir ? dir : "build", g_live_nshot++);
        capture(path);
        fprintf(stderr, "persona: live shot %s at frame %u (%.1f s)\n", path, g_flips, t);
#ifdef PERSONA_BAISER
        int w, h;   /* and the GPU's own picture, at its scale, as live_NNN_gpu.ppm */
        uint32_t *px = bpr_backend_screenshot(&w, &h);
        FILE *f = px ? fopen((path[strlen(path) - 4] = 0, strcat(path, "_gpu.ppm")), "wb") : NULL;
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int i = 0; i < w * h; i++) fputc(px[i] & 0xFF, f), fputc(px[i] >> 8 & 0xFF, f), fputc(px[i] >> 16 & 0xFF, f);
            fclose(f);
        }
        free(px);
#endif
    }
    /* Here, after the shots, so a "shot" just before "quit" is written before the exit. */
    if (g_live_quit_at >= 0 && t >= g_live_quit_at) g_live_quit = 1;
}

/* Each presented frame: the script, then the captures and trace asked for.
 * The trace set at frame n covers the draws that make frame n + 1. */
static void on_flip(void) {
    const double t = ++g_flips / FPS;
    if (g_live) live_poll(t);
    apply_holds();
    psp_ge_trace_now = g_trace_to && g_flips >= g_trace_from && g_flips <= g_trace_to;
    if (psp_ge_trace_now) fprintf(stderr, "== frame %u shows %08X\n", g_flips, psp_display_framebuffer());
    char path[600];
    if (g_frames_to && g_flips >= g_frames_from && g_flips <= g_frames_to) {
        const char *dir = getenv("PERSONA_FRAMES_DIR");
        snprintf(path, sizeof path, "%s/f%06u.ppm", dir ? dir : "build/frames", g_flips);
        capture(path);
    }
    if (g_shot_every > 0 && t >= g_next_shot) {
        snprintf(path, sizeof path, "build/auto_%03d.ppm", g_shot++);
        capture(path);
        g_next_shot += g_shot_every;
    }
    if (g_next < g_npress && t >= g_script[g_next].at) {
        snprintf(path, sizeof path, "build/shot_%02d.ppm", g_next);
        capture(path);
        fprintf(stderr, "persona: frame %u (%.1f s): press 0x%04X (screen before: %s)\n",
                g_flips, t, g_script[g_next].buttons, path);
        g_held = g_next++;
    }
    if (g_held >= 0 && t >= g_script[g_held].at + g_script[g_held].hold) g_held = -1;
    psp_ctrl_set(g_held >= 0 ? g_script[g_held].buttons : 0, 128, 128);   /* one sample per frame */
}

/* A guest thread that spins without a syscall never lets the main loop run, so a
 * host thread notices that frames stopped and reports where the code was. The
 * loop branch and function trace need a build with -DPERSONA_TRACE=ON. */
#define STALL_S 30
static void stall_watch(void) {
    uint32_t last = 0;
    for (int still = 0;; ) {
        host_sleep_ms(1000);
        const uint32_t now = *(volatile uint32_t *)&g_flips;
        still = now == last ? still + 1 : 0;
        last = now;
        if (still < STALL_S) continue;
        fprintf(stderr, "\npersona: no frame for %d s (frame %u); last loop branch 0x%08X, %llu taken\n",
                STALL_S, now, psp_trace_loop_addr(), (unsigned long long)psp_trace_loop_hits());
        psp_trace_dump();
        psp_threadman_dump(stderr);
        fflush(stderr);
        _Exit(4);
    }
}

static void on_budget(void) {
    fprintf(stderr, "persona: dispatch budget exhausted, stopping\n");
    psp_trace_dump();
    psp_hle_dump_counts(stderr, 25);
    exit(3);
}

/* PERSONA_FRAME_LOG=1, trace build only: each distinct call of the game's
 * frame step 0x08804EF0(n) -- one game frame, then n-1 more vblanks showing
 * the same picture -- by caller (research.md item 33). */
static void frame_log(uint32_t addr) {
    (void)addr;
    static uint64_t seen[512];
    static int n;
    const uint32_t ra = psp_cpu.r[PSP_REG_RA], arg = psp_cpu.r[PSP_REG_A0];
    const uint64_t key = (uint64_t)ra << 32 | arg;
    for (int i = 0; i < n; i++) if (seen[i] == key) return;
    if (n < 512) seen[n++] = key;
    fprintf(stderr, "persona: frame step n %u from 0x%08X at frame %u\n", arg, ra - 8, g_flips);
}

/* And each distinct caller of sceDisplaySetFrameBuf (import stub 0x0898117C),
 * with its buffer and sync argument: a game frame sets the buffer twice. */
static void flip_log(uint32_t addr) {
    (void)addr;
    static uint64_t seen[64];
    static int n;
    const uint32_t ra = psp_cpu.r[PSP_REG_RA], top = psp_cpu.r[PSP_REG_A0], sync = psp_cpu.r[PSP_REG_A3];
    const uint64_t key = (uint64_t)ra << 32 | (top & 0x00FFFFFFu) | (uint64_t)sync << 24;
    for (int i = 0; i < n; i++) if (seen[i] == key) return;
    if (n < 64) seen[n++] = key;
    fprintf(stderr, "persona: SetFrameBuf 0x%08X sync %u from 0x%08X at frame %u (game frame %u)\n",
            top, sync, ra - 8, g_flips, psp_read32(0x08AF5804u));
}

/* seconds = 0 opens a window and runs until it is closed. */
static double run_seconds(int argc, char **argv) { return argc > 3 ? atof(argv[3]) : 30.0; }

static double wall_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static int g_sdl_window;   /* main() runs the SDL3 window; the game runs on a thread of its own */

static int run(int argc, char **argv) {
    const char *image = argc > 1 ? argv[1] : "extracted/EBOOT.reloc.prx";
    const char *root  = argc > 2 ? argv[2] : "extracted";

    FILE *f = fopen(image, "rb");
    if (!f) { fprintf(stderr, "persona: cannot open %s\n", image); return 1; }
    static uint8_t buf[IMAGE_SIZE + 1];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != IMAGE_SIZE) {
        fprintf(stderr, "persona: %s is %zu bytes, expected %u (wrong dump or not relocated to 0x%08X?)\n",
                image, n, IMAGE_SIZE, BASE);
        return 1;
    }

    if (psp_mem_init() != 0) { fprintf(stderr, "persona: memory init failed\n"); return 1; }
    psp_cpu_reset();
    psp_hle_init();
    persona_hle_register();
    psp_io_set_root(root);               /* psprecomp's own path calls, all replaced by persona_io_register */
    persona_io_register(root, argc > 4 ? argv[4] : NULL);
    persona_mods_load(argc > 4 ? argv[4] : "Shin Megami Tensei - Persona.iso");   /* PERSONA_MODS */
    persona_mpeg_register();
    persona_atrac_register();
    persona_overlay_register();
#ifdef PERSONA_BAISER
    /* PERSONA_RENDERER=baiser draws with the GPU. VRAM gets the GPU's picture when the
     * game's CPU or a screenshot reads it; BPR_SOFTWARE=1 or BPR_CHECK has the software
     * rasterizer draw into VRAM beside it as well. */
    if (getenv("PERSONA_RENDERER") && strcmp(getenv("PERSONA_RENDERER"), "baiser") == 0) {
        /* PERSONA_SCALE (1-8, 0 = the display's), PERSONA_MSAA (2, 4, 8), PERSONA_FULL_COLOUR=1,
         * PERSONA_ANISOTROPY (2-16 samples for textures seen at a slant): beyond the PSP's picture. */
        const char *sc = getenv("PERSONA_SCALE");
        bpr_backend_options(sc && (atoi(sc) > 0 || strcmp(sc, "0") == 0) ? atoi(sc) : 1,   /* junk: 1, not 0 */
                            getenv("PERSONA_MSAA") ? atoi(getenv("PERSONA_MSAA")) : 1,
                            getenv("PERSONA_FULL_COLOUR") && atoi(getenv("PERSONA_FULL_COLOUR")) != 0);
        if (getenv("PERSONA_ANISOTROPY")) bpr_backend_anisotropy(atoi(getenv("PERSONA_ANISOTROPY")));
        /* A PPSSPP texture pack where PPSSPP keeps it (or PERSONA_TEXTURES);
         * PERSONA_TEXTURE_DUMP=<dir> saves each new texture under its pack name. */
        char pack[1024];
        snprintf(pack, sizeof pack, "%s/ms/PSP/TEXTURES/ULUS10432", root);
        /* the mods' packs first, in their order, then that one */
        const char *packs[40];
        int npacks = 0;
        for (const char *const *m = persona_mods_packs(); *m && npacks < 39; m++) packs[npacks++] = *m;
        /* shortcut: narrow getenv, as the renderer opens packs with fopen (ANSI code page on Windows; the mods'
         * UTF-8 pack paths too): a folder outside it is not found. Upgrade when BaiserPortableRenderer opens UTF-8 paths. */
        packs[npacks++] = getenv("PERSONA_TEXTURES") ? getenv("PERSONA_TEXTURES") : pack;
        bpr_backend_textures(NULL, getenv("PERSONA_TEXTURE_DUMP"));
        bpr_backend_texture_packs(packs, npacks);
        bpr_backend_game("ULUS10432");
        /* PERSONA_SMOOTH=1: a new picture every display refresh, not only every game frame. */
        bpr_backend_smooth(getenv("PERSONA_SMOOTH") && atoi(getenv("PERSONA_SMOOTH")) != 0);
        bpr_backend_camera(persona_camera_capture, persona_camera_move);   /* the dungeon's walks and turns */
        if (bpr_backend.init(480, 272) == 0) psp_render_use(&bpr_backend);
        else fprintf(stderr, "persona: no GPU backend, drawing in software\n");
    }
#endif
    /* PERSONA_SAVE_ROOT=<dir> keeps a run's saves in <dir>/ms instead, so runs side by side don't share them. */
    persona_savedata_register(getenv("PERSONA_SAVE_ROOT") ? getenv("PERSONA_SAVE_ROOT") : root);
    const double seconds = run_seconds(argc, argv);
    /* RetroAchievements, when the launcher signed in (src/ra_persona.c). Played runs only: headless ones
     * must repeat exactly. */
    if (seconds <= 0)
        persona_ra_start(getenv("PERSONA_SAVE_ROOT") ? getenv("PERSONA_SAVE_ROOT") : root,
                         argc > 4 ? argv[4] : "Shin Megami Tensei - Persona.iso");
    /* Headless runs repeat: every clock the game reads follows virtual time,
     * from a fixed date, and psprecomp fixes the thread order, so host speed
     * cannot change what the game does. */
    if (seconds > 0) psp_clock_set_fixed(1);
    /* PERSONA_PSP_SPEED=1: frames take as many vblanks as their work would on a PSP, so
     * rooms that slowed down there slow down here too (off: a steady 60). */
    psp_clock_set_psp_speed(getenv("PERSONA_PSP_SPEED") && atoi(getenv("PERSONA_PSP_SPEED")) != 0);
    persona_audio_register(seconds <= 0);              /* speakers in window mode only */

    if (psp_mem_write_block(BASE, buf, IMAGE_SIZE) != 0) {
        fprintf(stderr, "persona: cannot place the image at 0x%08X\n", BASE);
        return 1;
    }
    encounter_steps();
    /* The image runs past the heap's start; reserve the overlap so the
     * allocator never hands out memory the module occupies.
     * shortcut: relies on first-fit from the heap bottom; replace with a heap-range API if psprecomp grows one. */
    uint32_t reserved = psp_sysmem_alloc(BASE + IMAGE_SIZE - HEAP_LO, 0);
    if (reserved != HEAP_LO) {
        fprintf(stderr, "persona: heap reservation landed at 0x%08X, expected 0x%08X\n", reserved, HEAP_LO);
        return 1;
    }

    psp_module m = { BASE, BASE + IMAGE_SIZE, ENTRY, psp_read32(MODINFO + 32), 0, 0 };
    if (m.gp != GP) {
        fprintf(stderr, "persona: module info gp is 0x%08X, expected 0x%08X\n", m.gp, GP);
        return 1;
    }

    psp_recomp_register();
    psp_dispatch_set_budget(2000000000ull, on_budget); /* a hung run reports instead of spinning forever */

    fprintf(stderr, "persona: starting module_start at 0x%08X (gp 0x%08X)\n", m.entry, m.gp);
    uint32_t rc = psp_module_start(&m);
    fprintf(stderr, "persona: module_start returned 0x%08X after %llu dispatched calls\n",
            rc, (unsigned long long)psp_dispatch_calls());

    /* With PSPRECOMP_REAL_THREADS, module_start only starts the game's threads;
     * they run while the boot thread keeps yielding (docs/THREADING.md). */
    if (seconds <= 0) {
        int (*closed)(void) = psp_window_closed;
#ifdef PERSONA_BAISER
        if (g_sdl_window) closed = bpr_window_closed;
        else
#endif
        if (psp_window_start("Persona", 0) != 0) { fprintf(stderr, "persona: cannot open a window\n"); return 1; }
        /* PERSONA_LIVE in a window too, for tests at real speed; its input replaces the keyboard's */
        if (getenv("PERSONA_LIVE") && (g_live = fopen(getenv("PERSONA_LIVE"), "rb"))) persona_flip_hook = on_flip;
        while (!psp_exit_requested() && !closed() && !g_live_quit)
            psp_threadman_yield();
        fflush(stderr);
        _Exit(0);
    }
    /* Headless: seconds is wall time to run. PERSONA_SHOT_EVERY=s saves the screen
     * every s seconds of game time as build/auto_NNN.ppm; PERSONA_FRAMES=a-b saves
     * every presented frame a..b as fNNNNNN.ppm in PERSONA_FRAMES_DIR (default
     * build/frames; the folder must exist). PERSONA_TRACE_FRAMES=a-b logs every GE
     * command and primitive drawn for frames a+1..b+1 to stderr. */
    script_load(getenv("PERSONA_INPUT"));
    if (getenv("PERSONA_LIVE")) {
        if (!(g_live = fopen(getenv("PERSONA_LIVE"), "rb"))) {   /* binary: fseek back by bytes */
            fprintf(stderr, "persona: cannot open PERSONA_LIVE file %s\n", getenv("PERSONA_LIVE"));
            return 1;
        }
        /* Live entries queue after the scripted ones, so a replayed session can go on. */
        if (g_npress) g_live_at = g_script[g_npress - 1].at + g_script[g_npress - 1].hold + 0.1;
    }
    g_shot_every = g_next_shot = getenv("PERSONA_SHOT_EVERY") ? atof(getenv("PERSONA_SHOT_EVERY")) : 0;
    if (getenv("PERSONA_FRAMES") && sscanf(getenv("PERSONA_FRAMES"), "%u-%u", &g_frames_from, &g_frames_to) != 2) {
        fprintf(stderr, "persona: PERSONA_FRAMES wants first-last, e.g. 3000-3600\n");
        return 1;
    }
    if (getenv("PERSONA_TRACE_FRAMES") &&
        sscanf(getenv("PERSONA_TRACE_FRAMES"), "%u-%u", &g_trace_from, &g_trace_to) != 2) {
        fprintf(stderr, "persona: PERSONA_TRACE_FRAMES wants first-last, e.g. 3570-3576\n");
        return 1;
    }
    persona_flip_hook = on_flip;
    if (getenv("PERSONA_FRAME_LOG")) {
        psp_trace_watch_add(0x08804EF0u, frame_log);
        psp_trace_watch_add(0x0898117Cu, flip_log);
    }
    host_thread(stall_watch, 0);
    const double until = wall_s() + seconds;
    while (!psp_exit_requested() && wall_s() < until && !g_live_quit)
        psp_threadman_yield();

    fprintf(stderr, "\npersona: stopped after %.0f s, %u frames presented%s\n", seconds, g_flips,
            psp_exit_requested() ? " (game asked to exit)" : "");
    fprintf(stderr, "  dispatched calls  %llu\n", (unsigned long long)psp_dispatch_calls());
    fprintf(stderr, "  vblanks           %llu\n", (unsigned long long)psp_display_vblanks());
    fprintf(stderr, "  GE commands       %llu\n", (unsigned long long)psp_ge_command_count());
    fprintf(stderr, "  disc bytes read   %llu\n", (unsigned long long)persona_io_bytes_read());
    fprintf(stderr, "  threads created/started %llu/%llu, switches %llu\n",
            (unsigned long long)psp_threadman_created(), (unsigned long long)psp_threadman_started(),
            (unsigned long long)psp_threadman_switches());
    fprintf(stderr, "  unimplemented firmware calls %llu\n", (unsigned long long)psp_hle_unimplemented_calls());
    if (capture("build/last_frame.ppm") == 0)
        fprintf(stderr, "  screen saved to build/last_frame.ppm\n");
    psp_ge_dump_stats(stderr);   /* incl. the GE commands not decoded: what the renderer lacks */
    psp_threadman_dump(stderr);
    psp_hle_dump_counts(stderr, getenv("PERSONA_COUNTS") ? atoi(getenv("PERSONA_COUNTS")) : 30);
#ifdef PERSONA_BAISER
    bpr_backend_report();
#endif
    fflush(stderr);
    _Exit(0); /* guest host threads are still live; skip teardown (THREADING.md) */
}

#ifdef PERSONA_BAISER
static int g_argc;
static char **g_argv;
static void game_thread(void) {
    const int rc = run(g_argc, g_argv);
    fflush(stderr);
    _Exit(rc);
}
#endif

int main(int argc, char **argv) {
    /* The launcher's RetroAchievements sign-in: no window, no game. */
    if (argc > 2 && strcmp(argv[1], "--ra-login") == 0) return persona_ra_login(argv[2]);
#ifdef PERSONA_BAISER
    /* Window mode: the SDL3 window takes the main thread (macOS requires it), and
     * the whole game runs on a thread of its own, since psprecomp's boot thread is
     * whichever thread sets it up. 16 MB of stack, as psprecomp gives guest threads. */
    if (run_seconds(argc, argv) <= 0 && bpr_window_open("Persona", 0) == 0) {
        g_sdl_window = 1;
        g_argc = argc;
        g_argv = argv;
        if (host_thread(game_thread, 16u << 20) != 0) { fprintf(stderr, "persona: cannot start the game\n"); return 1; }
        bpr_window_run(psp_exit_requested);
        fflush(stderr);
        _Exit(0);
    }
#endif
    return run(argc, argv);
}
