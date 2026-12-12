/* RetroAchievements in casual mode, through the RecompAchievements SDK (external/RecompAchievements).
 *
 * RetroAchievements lets recomps use a game's existing set in casual mode. Its rules read the PSP's memory,
 * and the port keeps the PSP's 32 MB of RAM where the PSP has it, at 0x08000000: rcheevos's PSP addresses
 * 0x00000000-0x01FFFFFF (kernel and user RAM) are that block from its start. The SDK sends every request
 * with this game's own User-Agent, has no hardcore mode, and never sends the account to RecompLauncher.
 *
 * Signing in happens in the launcher, which runs `persona --ra-login <folder>` (persona_ra_login): only the
 * token RetroAchievements answers with is kept, in <folder>/retroachievements.json, never the password. A run
 * whose save folder holds that file turns RetroAchievements on; without it nothing here runs. */
#include "ra_persona.h"
#include "mods_persona.h"
#include "overlay_persona.h"

#include <psprecomp/mem.h>
#include <rl_achievements.h>
#include <rl_retroachievements.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#ifndef PERSONA_VERSION
#define PERSONA_VERSION "0.0.0"      /* CMakeLists.txt sets the release's */
#endif
#define RA_NAME    "PersonaPSPRecomp"
#define TOKEN_FILE "retroachievements.json"
#define VBLANK_US  16683u

static int      g_held;
static uint64_t g_due;

static uint32_t read_ram(uint32_t address, uint8_t *buffer, uint32_t num_bytes, void *ud) {
    (void)ud;
    if (!psp_mem.ram || !buffer || !num_bytes || address >= PSP_RAM_SIZE) return 0;
    if (num_bytes > PSP_RAM_SIZE - address) num_bytes = PSP_RAM_SIZE - address;
    memcpy(buffer, psp_mem.ram + address, num_bytes);
    return num_bytes;
}

/* Logs a line of server or rcheevos text: control characters become spaces, so it can't fake log lines. */
static void log_line(const char *what, const char *a, const char *sep, const char *b) {
    char line[512];
    snprintf(line, sizeof line, "%s%s%s", a, sep, b);
    for (char *c = line; *c; c++)
        if ((unsigned char)*c < 0x20 || *c == 0x7f) *c = ' ';
    fprintf(stderr, "persona: %s: %s\n", what, line);
}

static void on_log(const char *line, void *ud) {
    (void)ud;
    if (strstr(line, "log in") || strstr(line, "logged in")) return;   /* they name the player; logs get shared */
    log_line("rcheevos", line, "", "");
}

/* Every notice goes to the log; the ones a player should see also to a popup, labelled RetroAchievements
 * so it isn't taken for one of RecompLauncher's own. */
static void on_notice(const rl_ra_notice_t *n, void *ud) {
    (void)ud;
    char head[64], text[256];
    if (n->kind == RL_RA_NOTICE_SIGNED_IN || n->kind == RL_RA_NOTICE_COMPLETED)   /* their text names the player */
        log_line("RetroAchievements", n->kind == RL_RA_NOTICE_SIGNED_IN ? "Signed in" : "Set completed", "", "");
    else
        log_line("RetroAchievements", n->title, n->title[0] && n->text[0] ? ": " : "", n->text);
    switch (n->kind) {
    case RL_RA_NOTICE_UNLOCK:
        snprintf(head, sizeof head, "RetroAchievements  +%u", (unsigned)n->points);
        persona_overlay_toast(head, n->title, n->text, 6.0);
        break;
    case RL_RA_NOTICE_COMPLETED:
        persona_overlay_toast("RetroAchievements", n->title, n->text, 8.0);
        break;
    case RL_RA_NOTICE_GAME_READY:
        snprintf(text, sizeof text, "%s%s", n->text,
                 g_held ? " Paused: mods change the game's files." : "");
        persona_overlay_toast("RetroAchievements (casual)", n->title, text, 6.0);
        break;
    case RL_RA_NOTICE_PROGRESS:
        persona_overlay_toast("RetroAchievements", n->title, n->text, 3.0);
        break;
    case RL_RA_NOTICE_SIGN_IN_AGAIN:
        persona_overlay_toast("RetroAchievements", "Sign in again",
                              "Your sign-in stopped working. Sign in again on the launcher's Achievements screen.", 8.0);
        break;
    case RL_RA_NOTICE_GAME_NOT_FOUND:
    case RL_RA_NOTICE_SERVER_ERROR:
    case RL_RA_NOTICE_DISCONNECTED:
    case RL_RA_NOTICE_RECONNECTED:
        persona_overlay_toast("RetroAchievements", n->title, n->text, 5.0);
        break;
    default:                         /* signed in, challenge badges, hiding progress: the log is enough */
        break;
    }
}

static void ra_vblank(uint64_t now_us) {
    if (now_us < g_due) return;
    /* A late tick checks once, as the vblank gate fires once. */
    g_due = (now_us - g_due > VBLANK_US ? now_us : g_due) + VBLANK_US;
    rl_ach_frame();
}

static int token_path(char *out, size_t size, const char *dir) {
    int n = snprintf(out, size, "%s/%s", dir, TOKEN_FILE);
    return n >= 0 && (size_t)n < size;
}

static void wipe(char *s, size_t size) {
    for (volatile char *p = s; size--; p++) *p = 0;
}

void persona_ra_start(const char *dir, const char *iso) {
    char path[1024];
    FILE *f;
    if (!dir || !iso || !token_path(path, sizeof path, dir) || !(f = fopen(path, "rb"))) return;
    fclose(f);
    rl_ach_init("psp", read_ram, NULL);
    rl_ra_on_notice(on_notice, NULL);
    rl_ra_on_log(on_log, NULL);
    rl_ra_set_data_dir(dir);                 /* before enabling: signs in with the kept token */
    if (!rl_ra_enable(RA_NAME, PERSONA_VERSION)) {
        fprintf(stderr, "persona: RetroAchievements could not start\n");
        return;
    }
    /* The set's rules expect the original game: mods that change its files pause them, and so do the EBOOT and
     * disc mods the launcher built into it (PERSONA_BUILT_MODS, launcher/src/play.rs). */
    g_held = persona_mods_changed_files() > 0 || getenv("PERSONA_BUILT_MODS");
    rl_ra_hold(g_held);
    fprintf(stderr, "persona: RetroAchievements on (casual), as %s%s\n", rl_ra_user_agent(),
            g_held ? "; paused while mods change the game's files" : "");
    rl_ra_load_game_file(iso);
    persona_vblank_hook = ra_vblank;
}


/* ---- signing in, for the launcher ---- */

static void pause_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts = { 0, (long)ms * 1000000L };
    nanosleep(&ts, NULL);
#endif
}

static int g_login;                                /* 0 waiting, 1 signed in, -1 failed */
static char g_login_text[256];

static void on_login_notice(const rl_ra_notice_t *n, void *ud) {
    (void)ud;
    if (n->kind == RL_RA_NOTICE_SIGNED_IN) g_login = 1;
    else if (n->kind == RL_RA_NOTICE_SIGN_IN_FAILED || n->kind == RL_RA_NOTICE_SERVER_ERROR) g_login = -1;
    else return;
    snprintf(g_login_text, sizeof g_login_text, "%s", n->kind == RL_RA_NOTICE_SIGNED_IN ? rl_ra_user() : n->text);
}

static void chomp(char *s) { s[strcspn(s, "\r\n")] = 0; }

/* One line out: the launcher reads it; a newline inside would end it early. */
static void put_line(const char *s) {
    for (; *s; s++) putchar(*s == '\n' || *s == '\r' ? ' ' : *s);
    putchar('\n');
}

int persona_ra_login(const char *dir) {
    char user[128] = "", password[256] = "", path[1024];
    setvbuf(stdin, NULL, _IONBF, 0);            /* no copy of the password in stdin's own buffer */
    int ok = fgets(user, sizeof user, stdin) && fgets(password, sizeof password, stdin);
    chomp(user);
    chomp(password);
    if (!ok || !user[0] || !password[0] || !token_path(path, sizeof path, dir)) {
        put_line("error");
        put_line("Enter your RetroAchievements user name and password.");
        wipe(password, sizeof password);
        return 2;
    }
    remove(path);                               /* a new sign-in replaces the last; none is tried meanwhile */
    rl_ach_init("psp", read_ram, NULL);         /* the SDK wants a reader; with no game loaded it reads nothing */
    rl_ra_on_notice(on_login_notice, NULL);
    rl_ra_set_data_dir(dir);
    if (!rl_ra_enable(RA_NAME, PERSONA_VERSION)) {
        put_line("error");
        put_line("RetroAchievements could not start.");
        wipe(password, sizeof password);
        return 1;
    }
    rl_ra_login(user, password);
    /* rcheevos built its request from the password in that call; this copy isn't needed any more. */
    wipe(password, sizeof password);
    for (int i = 0; i < 600 && !g_login; i++) {    /* 30 s */
        rl_ra_idle();
        pause_ms(50);
    }
    FILE *kept = g_login > 0 ? fopen(path, "rb") : NULL;  /* the SDK says signed in even if it couldn't save */
    if (kept) fclose(kept);
    else if (g_login > 0) {
        g_login = -1;
        snprintf(g_login_text, sizeof g_login_text, "The sign-in couldn't be saved in %s.", dir);
    }
    put_line(g_login > 0 ? "ok" : "error");
    put_line(g_login ? g_login_text : "RetroAchievements didn't answer. Check your connection and try again.");
    rl_ra_shutdown();
    fflush(stdout);
    return g_login > 0 ? 0 : 1;
}
