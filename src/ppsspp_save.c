/* Saves made by PPSSPP, imported into the port's plain layout (src/savedata_persona.c).
 *
 * Persona uses secure savedata, so PPSSPP keeps each data file encrypted the way the
 * PSP's firmware does (sceChnnlsv over the KIRK engine): a 16-byte header, then the data
 * XORed with a keystream. The keystream's blocks are AES-128 decryptions, with a KIRK
 * key picked by the save's mode, of counter blocks: 12 bytes derived from the header and
 * the game's own 16-byte key, then a 32-bit counter from 1. Each decrypted block is also
 * XORed with the counter block before it (zero before the first), as KIRK's CBC mode does
 * with a zero IV. PARAM.SFO's SAVEDATA_PARAMS first byte names the mode; PPSSPP and
 * games built with SDK 4 or later use mode 5 (0x41), the only one handled here.
 * Rules from PPSSPP's sceChnnlsv/SavedataParam behaviour; written fresh. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define make_dir(p) _mkdir(p)
#else
#include <dirent.h>
#define make_dir(p) mkdir((p), 0777)
#endif

#include "host_persona.h"         /* UTF-8 paths: PPSSPP's folder can be anywhere */
#include "ppsspp_save.h"
#include "crypto/aes.h"          /* psprecomp's allegrexrecomp, FIPS-197 checked */

/* ---- the savedata cipher, mode 5 ---- */

/* KIRK command 7 keys 0x12 and 0x64, and the two masks mode 5 puts around the header's
 * decryption. Public PSP constants. */
static const uint8_t KIRK_12[16] = { 0x5D, 0xC7, 0x11, 0x39, 0xD0, 0x19, 0x38, 0xBC, 0x02, 0x7F, 0xDD, 0xDC, 0xB0, 0x83, 0x7D, 0x9D };
static const uint8_t KIRK_64[16] = { 0x03, 0xB3, 0x02, 0xE8, 0x5F, 0xF3, 0x81, 0xB1, 0x3B, 0x8D, 0xAA, 0x2A, 0x90, 0xFF, 0x5E, 0x61 };
static const uint8_t MASK_IN[16] = { 0xEC, 0x6D, 0x29, 0x59, 0x26, 0x35, 0xA5, 0x7F, 0x97, 0x2A, 0x0D, 0xBC, 0xA3, 0x26, 0x33, 0x00 };
static const uint8_t MASK_OUT[16] = { 0x70, 0x44, 0xA3, 0xAE, 0xEF, 0x5D, 0xA5, 0xF2, 0x85, 0x7F, 0xF2, 0xD6, 0x94, 0xF5, 0x36, 0x3B };

static void counter_block(const uint8_t seed[16], uint32_t n, uint8_t out[16]) {
    memcpy(out, seed, 12);
    for (int k = 0; k < 4; k++) out[12 + k] = (uint8_t)(n >> (8 * k));     /* little-endian */
}

int persona_ppsspp_decrypt(uint8_t *data, int len, const uint8_t key[16]) {
    if (len <= 16) return -1;
    aes_ctx k12, k64;
    aes_init(&k12, KIRK_12, 128);
    aes_init(&k64, KIRK_64, 128);
    uint8_t seed[16];
    for (int i = 0; i < 16; i++) seed[i] = data[i] ^ (key ? key[i] : 0) ^ MASK_IN[i];
    aes_decrypt_block(&k12, seed, seed);
    for (int i = 0; i < 16; i++) seed[i] ^= MASK_OUT[i];
    uint8_t prev[16] = { 0 }, cb[16], ks[16];
    for (int off = 16, n = 1; off < len; off += 16, n++) {
        counter_block(seed, (uint32_t)n, cb);
        aes_decrypt_block(&k64, cb, ks);
        for (int i = 0; i < 16 && off + i < len; i++) data[off + i] ^= ks[i] ^ prev[i];
        memcpy(prev, cb, 16);
    }
    memmove(data, data + 16, (size_t)len - 16);
    return len - 16;
}

/* ---- import ---- */

static uint8_t *slurp(const char *path, long *n) {
    FILE *f = host_fopen_utf8(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = *n > 0 ? malloc((size_t)*n + 16) : NULL;
    if (b && fread(b, 1, (size_t)*n, f) != (size_t)*n) { free(b); b = NULL; }
    fclose(f);
    return b;
}

/* A PARAM.SFO value by key: its bytes and length, or NULL. */
static const uint8_t *sfo_value(const uint8_t *b, long n, const char *name, uint32_t *len) {
    if (n < 20 || memcmp(b, "\0PSF", 4)) return NULL;
    const uint32_t keys = b[8] | b[9] << 8 | b[10] << 16 | (uint32_t)b[11] << 24;
    const uint32_t vals = b[12] | b[13] << 8 | b[14] << 16 | (uint32_t)b[15] << 24;
    const uint32_t count = b[16] | b[17] << 8 | b[18] << 16 | (uint32_t)b[19] << 24;
    for (uint32_t i = 0; i < count && 20 + 16 * (i + 1) <= (uint32_t)n; i++) {
        const uint8_t *e = b + 20 + 16 * i;
        /* 64-bit: offsets and lengths from the file must not wrap past its end */
        const uint64_t ko = (uint64_t)keys + (e[0] | e[1] << 8), vl = e[4] | e[5] << 8 | e[6] << 16 | (uint32_t)e[7] << 24;
        const uint64_t vo = (uint64_t)vals + (e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24);
        if (ko + strlen(name) >= (uint64_t)n || vo + vl > (uint64_t)n || memcmp(b + ko, name, strlen(name) + 1)) continue;
        *len = (uint32_t)vl;
        return b + vo;
    }
    return NULL;
}

static void sfo_str(const uint8_t *sfo, long n, const char *name, uint8_t *out, uint32_t cap) {
    uint32_t len = 0;
    const uint8_t *v = sfo_value(sfo, n, name, &len);
    if (v) memcpy(out, v, len < cap - 1 ? len : cap - 1);
}

/* One save directory: decrypt `file` into dst and write PARAM.BIN (title, savedataTitle,
 * detail, parental level) as the port does. 1 imported, 0 skipped, -1 failed. */
static int import_one(const char *src, const char *dst, const char *file, const uint8_t key[16]) {
    char path[1200];
    snprintf(path, sizeof path, "%s/%s", dst, file);
    struct stat st;
    if (stat(path, &st) == 0) return 0;     /* the port has this save: never overwritten */
    long sn = 0, dn = 0;
    snprintf(path, sizeof path, "%s/PARAM.SFO", src);
    uint8_t *sfo = slurp(path, &sn);
    snprintf(path, sizeof path, "%s/%s", src, file);
    uint8_t *data = slurp(path, &dn);
    int ok = -1;
    uint32_t pl = 0;
    const uint8_t *params = sfo ? sfo_value(sfo, sn, "SAVEDATA_PARAMS", &pl) : NULL;
    const int mode = params && pl ? params[0] : 0;
    if (!data || !sfo) goto out;            /* no PARAM.SFO: no crypt mode, and still-encrypted data would stay for good */
    if (mode && mode != 0x41) { fprintf(stderr, "savedata: %s: crypt mode 0x%02X not handled\n", src, mode); goto out; }
    const int plain = mode ? persona_ppsspp_decrypt(data, (int)dn, key) : (int)dn;
    if (plain < 0) goto out;
    make_dir(dst);
    snprintf(path, sizeof path, "%s/%s", dst, file);
    FILE *f = fopen(path, "wb");
    if (!f) goto out;
    ok = fwrite(data, 1, (size_t)plain, f) == (size_t)plain;
    ok = (fclose(f) == 0 && ok) ? 1 : -1;
    if (ok < 0) remove(path);               /* a partial file would count as the port's save next run */
    if (ok == 1 && sfo) {
        uint8_t bin[0x504] = { 0 };
        sfo_str(sfo, sn, "TITLE", bin, 0x80);
        sfo_str(sfo, sn, "SAVEDATA_TITLE", bin + 0x80, 0x80);
        sfo_str(sfo, sn, "SAVEDATA_DETAIL", bin + 0x100, 0x400);
        uint32_t ll = 0;
        const uint8_t *lv = sfo_value(sfo, sn, "PARENTAL_LEVEL", &ll);
        if (lv && ll) bin[0x500] = lv[0];
        snprintf(path, sizeof path, "%s/PARAM.BIN", dst);
        if ((f = fopen(path, "wb"))) { fwrite(bin, 1, sizeof bin, f); fclose(f); }
    }
out:
    free(sfo);
    free(data);
    return ok;
}

int persona_ppsspp_import(const char *from, const char *to, const char *game, const char *file, const uint8_t key[16]) {
    char src[1100], dst[1100];
    int n = 0;
#ifdef _WIN32
    char pattern[1100], name[1024];
    wchar_t wide[1100];
    snprintf(pattern, sizeof pattern, "%s/%s*", from, game);
    struct _wfinddata_t fd;
    intptr_t h = MultiByteToWideChar(CP_UTF8, 0, pattern, -1, wide, 1100) ? _wfindfirst(wide, &fd) : -1;
    if (h == -1) return -1;
    do {
        if (!(fd.attrib & _A_SUBDIR) || !WideCharToMultiByte(CP_UTF8, 0, fd.name, -1, name, sizeof name, NULL, NULL)) continue;
#else
    DIR *dir = opendir(from);
    if (!dir) return -1;
    for (struct dirent *e; (e = readdir(dir));) {
        const char *name = e->d_name;
        if (strncmp(name, game, strlen(game))) continue;
#endif
        snprintf(src, sizeof src, "%s/%s", from, name);
        snprintf(dst, sizeof dst, "%s/%s", to, name);
        const int r = import_one(src, dst, file, key);
        if (r > 0) n++;
        if (r < 0) fprintf(stderr, "savedata: could not import %s\n", src);
#ifdef _WIN32
    } while (_wfindnext(h, &fd) == 0);
    _findclose(h);
#else
    }
    closedir(dir);
#endif
    return n;
}
