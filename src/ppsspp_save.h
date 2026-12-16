/* PPSSPP saves into the port's plain layout (src/ppsspp_save.c). */
#ifndef PERSONA_PPSSPP_SAVE_H
#define PERSONA_PPSSPP_SAVE_H

#include <stdint.h>

/* Decrypts a mode-5 savedata file in place (key: the game's, NULL for none); returns the
 * plain length (len - 16), or -1. */
int persona_ppsspp_decrypt(uint8_t *data, int len, const uint8_t key[16]);

/* Imports every <game>* save directory under `from` (a PPSSPP PSP/SAVEDATA folder, UTF-8) into
 * `to` (the port's), decrypting `file`, unless the port already has that save. Returns
 * how many were imported, or -1 when `from` holds no <game>* entry to list (Windows) or cannot be read. */
int persona_ppsspp_import(const char *from, const char *to, const char *game, const char *file, const uint8_t key[16]);

#endif
