/* Persona PSP recomp: host entry point.
 *
 * Loads the relocated module image, sets up the psprecomp runtime and calls
 * module_start. Usage: persona [image] [root] [seconds] [iso]
 *   image  flat image from `allegrexrecomp relocate` (default extracted/EBOOT.reloc.prx)
 *   root   folder holding disc/ (the extracted ISO) and ms/ (default extracted) */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>
#include <psprecomp/window.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>                               /* stall_watch's thread */
#endif

void psp_recomp_register(void);   /* generated/persona_register.c */
void persona_hle_register(void);  /* src/hle_persona.c */
void persona_io_register(const char *root, const char *iso); /* src/io_persona.c */
uint64_t persona_io_bytes_read(void);
void persona_mpeg_register(void); /* src/mpeg_persona.c */
void persona_atrac_register(void); /* src/atrac_persona.c */
void persona_savedata_register(const char *root); /* src/savedata_persona.c */
void persona_audio_register(int speakers);        /* src/audio_persona.c */
#include "overlay_persona.h"                      /* src/overlay_persona.c */

/* Facts about ULUS-10432's EBOOT (see docs/research.md). */
#define BASE        0x08804000u  /* where the PSP loader puts the module */
#define IMAGE_SIZE  0x0051484Cu  /* .text through .bss, as `relocate` writes it */
#define ENTRY       (BASE + 0x114u)
#define MODINFO     (BASE + 0x17D638u)
#define GP          (BASE + 0x2634C0u + 0x962D0u)  /* module info's gp is relative to the data segment */
#define HEAP_LO     0x08C00000u  /* psprecomp's default heap start (sysmem.c) */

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
 * build/live_NNN.ppm when its turn comes, "quit" ends the run. Each press is
 * logged as "persona: live <at>:<button>/<hold>", PERSONA_INPUT syntax, so the
 * session replays exactly. */
#define MAX_LIVE_SHOTS 256
static FILE *g_live;
static double g_live_at;                          /* when the next queued entry may start */
static double g_live_shot[MAX_LIVE_SHOTS], g_live_quit_at = -1;
static int g_live_nshot, g_live_shots_done;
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

static void live_poll(double t) {
    char line[64], name[64];
    while (fgets(line, sizeof line, g_live)) {
        if (!strchr(line, '\n') && feof(g_live)) {  /* still being written: read it whole next frame */
            fseek(g_live, -(long)strlen(line), SEEK_CUR);
            break;
        }
        line[strcspn(line, "\r\n")] = 0;
        double at = g_live_at > t ? g_live_at : t + 1 / FPS, v = PRESS_S;
        if (!strcmp(line, "shot")) {
            if (g_live_nshot - g_live_shots_done < MAX_LIVE_SHOTS) g_live_shot[g_live_nshot++ % MAX_LIVE_SHOTS] = at;
            else fprintf(stderr, "persona: live: %d shots already waiting, \"shot\" ignored\n", MAX_LIVE_SHOTS);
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
            g_live_at = at + v + 0.1;               /* released for a moment between presses */
            /* at can sit on a frame boundary: any rounding would move the replayed press a frame */
            fprintf(stderr, "persona: live %.17g:%s/%g\n", at, name, v);
        } else if (line[0]) {
            fprintf(stderr, "persona: live: ignored \"%s\"\n", line);
        }
    }
    clearerr(g_live);                               /* at the end for now; more may be appended */
    char path[64];
    while (g_live_shots_done < g_live_nshot && t >= g_live_shot[g_live_shots_done % MAX_LIVE_SHOTS]) {
        snprintf(path, sizeof path, "build/live_%03d.ppm", g_live_shots_done++);
        psp_display_capture(path);
        fprintf(stderr, "persona: live shot %s at frame %u (%.1f s)\n", path, g_flips, t);
    }
    /* Here, after the shots, so a "shot" just before "quit" is written before the exit. */
    if (g_live_quit_at >= 0 && t >= g_live_quit_at) g_live_quit = 1;
}

/* Each presented frame: the script, then the captures and trace asked for.
 * The trace set at frame n covers the draws that make frame n + 1. */
static void on_flip(void) {
    const double t = ++g_flips / FPS;
    if (g_live) live_poll(t);
    psp_ge_trace_now = g_trace_to && g_flips >= g_trace_from && g_flips <= g_trace_to;
    if (psp_ge_trace_now) fprintf(stderr, "== frame %u shows %08X\n", g_flips, psp_display_framebuffer());
    char path[600];
    if (g_frames_to && g_flips >= g_frames_from && g_flips <= g_frames_to) {
        const char *dir = getenv("PERSONA_FRAMES_DIR");
        snprintf(path, sizeof path, "%s/f%06u.ppm", dir ? dir : "build/frames", g_flips);
        psp_display_capture(path);
    }
    if (g_shot_every > 0 && t >= g_next_shot) {
        snprintf(path, sizeof path, "build/auto_%03d.ppm", g_shot++);
        psp_display_capture(path);
        g_next_shot += g_shot_every;
    }
    if (g_next < g_npress && t >= g_script[g_next].at) {
        snprintf(path, sizeof path, "build/shot_%02d.ppm", g_next);
        psp_display_capture(path);
        fprintf(stderr, "persona: frame %u (%.1f s): press 0x%04X (screen before: %s)\n",
                g_flips, t, g_script[g_next].buttons, path);
        g_held = g_next++;
    }
    if (g_held >= 0 && t >= g_script[g_held].at + g_script[g_held].hold) g_held = -1;
    psp_ctrl_set(g_held >= 0 ? g_script[g_held].buttons : 0, 128, 128);   /* one sample per frame */
}

#ifdef _WIN32
/* A guest thread that spins without a syscall never lets the main loop run, so a
 * host thread notices that frames stopped and reports where the code was. The
 * loop branch and function trace need a build with -DPERSONA_TRACE=ON. */
#define STALL_S 30
static DWORD WINAPI stall_watch(void *unused) {
    (void)unused;
    uint32_t last = 0;
    for (int still = 0;; ) {
        Sleep(1000);
        const uint32_t now = *(volatile uint32_t *)&g_flips;
        still = now == last ? still + 1 : 0;
        last = now;
        if (still < STALL_S) continue;
        fprintf(stderr, "\npersona: no frame for %d s (frame %u); last loop branch 0x%08X, %llu taken\n",
                STALL_S, now, psp_trace_loop_addr(), (unsigned long long)psp_trace_loop_hits());
        psp_trace_dump();
        psp_threadman_dump(stderr);
        fflush(stderr);
        _exit(4);
    }
}
#endif

static void on_budget(void) {
    fprintf(stderr, "persona: dispatch budget exhausted, stopping\n");
    psp_trace_dump();
    psp_hle_dump_counts(stderr, 25);
    exit(3);
}

int main(int argc, char **argv) {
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
    psp_io_set_root(root);               /* still used by psprecomp's sceIoGetstat/sceIoRename */
    persona_io_register(root, argc > 4 ? argv[4] : NULL);
    persona_mpeg_register();
    persona_atrac_register();
    persona_overlay_register();
    persona_savedata_register(root);
    /* seconds = 0 opens a window and runs until it is closed. */
    const double seconds = argc > 3 ? atof(argv[3]) : 30.0;
    /* Headless runs repeat: every clock the game reads follows virtual time,
     * from a fixed date, and psprecomp fixes the thread order, so host speed
     * cannot change what the game does. */
    if (seconds > 0) psp_clock_set_fixed(1);
    persona_audio_register(seconds <= 0);              /* speakers in window mode only */

    if (psp_mem_write_block(BASE, buf, IMAGE_SIZE) != 0) {
        fprintf(stderr, "persona: cannot place the image at 0x%08X\n", BASE);
        return 1;
    }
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
        if (psp_window_start("Persona", 0) != 0) { fprintf(stderr, "persona: cannot open a window\n"); return 1; }
        while (!psp_exit_requested() && !psp_window_closed())
            psp_threadman_yield();
        fflush(stderr);
        _exit(0);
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
#ifdef _WIN32
    CloseHandle(CreateThread(NULL, 0, stall_watch, NULL, 0, NULL));
#endif
    const clock_t until = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
    while (!psp_exit_requested() && clock() < until && !g_live_quit)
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
    if (psp_display_capture("build/last_frame.ppm") == 0)
        fprintf(stderr, "  screen saved to build/last_frame.ppm\n");
    psp_threadman_dump(stderr);
    psp_hle_dump_counts(stderr, getenv("PERSONA_COUNTS") ? atoi(getenv("PERSONA_COUNTS")) : 30);
    fflush(stderr);
    _exit(0); /* guest host threads are still live; skip teardown (THREADING.md) */
}
