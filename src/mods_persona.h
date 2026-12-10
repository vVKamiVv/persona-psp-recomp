/* Mods (src/mods_persona.c): folders of replacement files, xdelta patches and texture packs. */
#pragma once
#include <stdint.h>
#include <stdio.h>

/* Reads the mods in PERSONA_MODS (folders, one per line, the first winning over later ones) against
 * the disc image's directory. Called once, before the game starts. */
void persona_mods_load(const char *iso);

/* The texture packs among the mods, first one first; NULL-terminated. */
const char *const *persona_mods_packs(void);

/* How many of the disc's files the mods replace or patch (texture packs aren't counted). */
int persona_mods_changed_files(void);

/* A mod's version of the disc window at `lbn`, if a mod changes the file it lies in: either *mem/*size
 * (a patched file, kept for the run) or an open *f; *offset is where the window starts in it. */
int persona_mods_open(uint32_t lbn, const uint8_t **mem, uint64_t *size, FILE **f, uint64_t *offset);
