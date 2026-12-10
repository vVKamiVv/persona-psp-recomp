/* RetroAchievements in casual mode (src/ra_persona.c). */
#pragma once
#include <stdint.h>

/* `persona --ra-login <folder>`: signs in with the user name and password on stdin (one line each) and keeps
 * only the token RetroAchievements sends back, in <folder>/retroachievements.json. Prints "ok" and the
 * player's name, or "error" and why, one per line. Returns the exit code. */
int  persona_ra_login(const char *dir);

/* At start: when <dir> holds a sign-in, runs RetroAchievements' set for the game on `iso`, the player's disc
 * image. Without one, nothing in this file runs. */
void persona_ra_start(const char *dir, const char *iso);

/* The vblank gate (src/hle_persona.c) calls this with the time it reads, when set; persona_ra_start sets it to
 * a check of the set's rules once a vblank. A pointer, so the HLE builds without this file (test_savedata). */
extern void (*persona_vblank_hook)(uint64_t now_us);
