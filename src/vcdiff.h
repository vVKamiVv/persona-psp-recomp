/* VCDIFF (RFC 3284) patches as xdelta3 writes them, applied to one disc file (src/vcdiff.c). */
#ifndef PERSONA_VCDIFF_H
#define PERSONA_VCDIFF_H

#include <stddef.h>
#include <stdint.h>

/* vcdiff_apply's failures, so a caller can tell a patch for another region's file apart. */
enum {
    VCDIFF_BAD = 1,          /* malformed, truncated, or a copy outside the source */
    VCDIFF_UNSUPPORTED = 2,  /* secondary compression or a custom code table */
    VCDIFF_CHECKSUM = 3,     /* a window's Adler-32 doesn't match: made for another file */
    VCDIFF_NOMEM = 4
};

/* The base name of the source file an xdelta3 patch names in its application header
   ("<target>/<comp>/<source>/<comp>/", Windows or Unix paths), or "" when it names none. */
void vcdiff_source_name(const uint8_t *patch, size_t n, char *out, size_t cap);

/* Applies a VCDIFF patch to src. 0 and a malloc'd *out / *out_len on success; nonzero for a malformed
   patch, a secondary compressor (not supported), a copy outside the source, or a window whose
   xdelta3 Adler-32 checksum doesn't match (a patch made for another region's file). A patch whose output
   would pass max_out bytes is malformed (0: up to 1 GiB). */
int vcdiff_apply(const uint8_t *src, size_t src_len, const uint8_t *patch, size_t n, size_t max_out,
                 uint8_t **out, size_t *out_len);

#endif
