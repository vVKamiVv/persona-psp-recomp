/* src/vcdiff.c on hand-built patches: every instruction kind, copies from the source,
 * from the target (overlapping) and across the two, all three address modes and their
 * caches, a VCD_TARGET window, xdelta3's Adler-32 passing and failing, the application
 * header's source name, and malformed input. No game data. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/vcdiff.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static const uint8_t SRC[] = "ABCDEFGHIJ";
#define SRC_LEN 10

/* Default code table (RFC 3284 5.6) codes used below: 0x00 RUN (size follows),
 * 0x03/0x04 ADD 2/3, 0x13 COPY mode 0 (size follows), 0x14 COPY 4 mode 0 (VCD_SELF),
 * 0x24 COPY 4 mode 1 (VCD_HERE), 0x26 COPY 6 mode 1, 0x44 COPY 4 mode 3 (near[1]),
 * 0x74 COPY 4 mode 6 (same, block 0), 0xA3 ADD 1 + COPY 4 mode 0. */
static const uint8_t PATCH[] = {
    0xD6, 0xC3, 0xC4, 0x00,   /* "VCD", version 0 */
    0x00,                     /* header indicator: nothing optional */
    /* Window 1, from the source. Address space: source 0..9, then the target from 10. */
    0x01, 0x0A, 0x00,         /* VCD_SOURCE: segment of 10 bytes at 0 */
    0x1C,                     /* 28 bytes of delta encoding follow */
    0x29, 0x00,               /* target 41 bytes, no secondary compression */
    0x05, 0x0B, 0x07,         /* data, instruction and address section lengths */
    'x', 'y', 'z', 'Q', '!',  /* data */
    0x14,                     /* COPY 4 @0 (self)            "ABCD"   near[0]=0 */
    0x04,                     /* ADD 3                       "xyz" */
    0x00, 0x05,               /* RUN 5 of 'Q'                "QQQQQ" */
    0x24,                     /* COPY 4 @22-12=10 (here)     "ABCD"   near[1]=10, the target's start */
    0x44,                     /* COPY 4 @near[1]+4=14        "xyzQ"   near[2]=14 */
    0x74,                     /* COPY 4 @same[14]            "xyzQ"   near[3]=14 */
    0x26,                     /* COPY 6 @34-1=33 (here)      "QQQQQQ" overlapping its own output */
    0xA3,                     /* ADD 1 + COPY 4 @6           "!" "GHIJ" */
    0x13, 0x06,               /* COPY 6 @8                   "IJABCD" from the source on into the target */
    0x00, 0x0C, 0x04, 0x0E, 0x01, 0x06, 0x08,   /* addresses, in instruction order */
    /* Window 2, from window 1's output, with xdelta3's checksum. */
    0x06, 0x04, 0x04,         /* VCD_TARGET | VCD_ADLER32: 4 bytes at 4 ("xyzQ") */
    0x0E,                     /* 14 bytes of delta encoding */
    0x06, 0x00, 0x02, 0x02, 0x01,
    0x09, 0x57, 0x02, 0x97,   /* Adler-32 of "xyzQok", big-endian */
    'o', 'k',
    0x14, 0x03,               /* COPY 4 @0 "xyzQ", ADD 2 "ok" */
    0x00,
};
#define W1_END 37             /* where window 2 starts: a cut there is a valid one-window patch */
#define SUM_AT 46             /* the checksum's first byte */
static const char WANT[] = "ABCDxyzQQQQQABCDxyzQxyzQQQQQQQ!GHIJIJABCD" "xyzQok";

static int apply(const uint8_t *src, size_t src_len, const uint8_t *p, size_t n, uint8_t **o, size_t *ol) {
    int rc = vcdiff_apply(src, src_len, p, n, 0, o, ol);
    CHECK(rc ? *o == NULL : *o != NULL);
    return rc;
}

static int apply_bytes(const uint8_t *p, size_t n) {
    uint8_t *o;
    size_t ol;
    int rc = apply(SRC, SRC_LEN, p, n, &o, &ol);
    free(o);
    return rc;
}

static void test_apply(void) {
    uint8_t *o, p[sizeof PATCH];
    size_t ol;
    CHECK(apply(SRC, SRC_LEN, PATCH, sizeof PATCH, &o, &ol) == 0);
    CHECK(ol == strlen(WANT) && o && memcmp(o, WANT, ol) == 0);
    free(o);

    /* The caller's cap: exactly the output fits, one byte less is refused. */
    CHECK(vcdiff_apply(SRC, SRC_LEN, PATCH, sizeof PATCH, strlen(WANT), &o, &ol) == 0);
    free(o);
    CHECK(vcdiff_apply(SRC, SRC_LEN, PATCH, sizeof PATCH, strlen(WANT) - 1, &o, &ol) == VCDIFF_BAD && !o);

    memcpy(p, PATCH, sizeof p);
    p[SUM_AT + 3] ^= 1;                     /* the region check: the checksum no longer matches */
    CHECK(apply_bytes(p, sizeof p) == VCDIFF_CHECKSUM);
    memcpy(p, PATCH, sizeof p);
    p[SUM_AT + 4] = 'O';                    /* or the target differs from the one summed */
    CHECK(apply_bytes(p, sizeof p) == VCDIFF_CHECKSUM);

    CHECK(apply(SRC, 9, PATCH, sizeof PATCH, &o, &ol) == VCDIFF_BAD);   /* source shorter than its segment */
    CHECK(apply(SRC, SRC_LEN, PATCH, 5, &o, &ol) == 0 && ol == 0);      /* no windows: an empty target */
    free(o);
}

static void test_malformed(void) {
    /* Every cut short of a window's end fails, whichever field it lands in. */
    for (size_t n = 0; n < sizeof PATCH; n++)
        if (n != 5 && n != W1_END) CHECK(apply_bytes(PATCH, n) != 0);

    /* COPY 4 at 2 with a 2-byte segment and nothing written yet: past "here". */
    static const uint8_t past[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x01, 0x02, 0x00, 0x07, 0x04, 0x00, 0x00, 0x01, 0x01, 0x14, 0x02 };
    CHECK(apply_bytes(past, sizeof past) == VCDIFF_BAD);
    /* The same through VCD_HERE, reaching back before address 0. */
    static const uint8_t before[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x01, 0x02, 0x00, 0x07, 0x04, 0x00, 0x00, 0x01, 0x01, 0x24, 0x03 };
    CHECK(apply_bytes(before, sizeof before) == VCDIFF_BAD);
    /* A segment past the source's end (8 bytes at 4 of 10). */
    static const uint8_t seg[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x01, 0x08, 0x04, 0x07, 0x04, 0x00, 0x00, 0x01, 0x01, 0x14, 0x00 };
    CHECK(apply_bytes(seg, sizeof seg) == VCDIFF_BAD);

    /* Huge lengths: a target of 2^63, a varint too wide for any size_t, a delta encoding
     * longer than the patch, and an ADD of 2^21 into a 4-byte target. */
    static const uint8_t tgt[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x00, 0x0F, 0x81, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0, 0, 0 };
    CHECK(apply_bytes(tgt, sizeof tgt) == VCDIFF_BAD);
    static const uint8_t wide[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F };
    CHECK(apply_bytes(wide, sizeof wide) == VCDIFF_BAD);
    static const uint8_t delta[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x00, 0x8F, 0xFF, 0xFF, 0xFF, 0x7F, 0x01, 0x00 };
    CHECK(apply_bytes(delta, sizeof delta) == VCDIFF_BAD);
    static const uint8_t add[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x00, 0x0B, 0x04, 0x00, 0x01, 0x05, 0x00, 'a', 0x01, 0x81, 0x80, 0x80, 0x00 };
    CHECK(apply_bytes(add, sizeof add) == VCDIFF_BAD);

    static const uint8_t magic[] = { 0xD6, 0xC3, 0xC5, 0, 0 };
    CHECK(apply_bytes(magic, sizeof magic) == VCDIFF_BAD);
    static const uint8_t decompress[] = { 0xD6, 0xC3, 0xC4, 0, 0x01, 0x02 };   /* secondary compressor 2 (LZMA) */
    CHECK(apply_bytes(decompress, sizeof decompress) == VCDIFF_UNSUPPORTED);
    static const uint8_t codetable[] = { 0xD6, 0xC3, 0xC4, 0, 0x02, 0x00 };
    CHECK(apply_bytes(codetable, sizeof codetable) == VCDIFF_UNSUPPORTED);
    static const uint8_t datacomp[] = { 0xD6, 0xC3, 0xC4, 0, 0, 0x00, 0x05, 0x01, 0x01, 0x00, 0x00, 0x00 };
    CHECK(apply_bytes(datacomp, sizeof datacomp) == VCDIFF_UNSUPPORTED);

    /* Random damage must only ever fail cleanly (run under a sanitizer to see more). */
    uint32_t seed = 12345;
    for (int k = 0; k < 20000; k++) {
        uint8_t p[sizeof PATCH];
        memcpy(p, PATCH, sizeof p);
        for (int j = 0; j < 1 + k % 4; j++) {
            seed = seed * 1103515245u + 12345u;
            p[5 + (seed >> 8) % (sizeof p - 5)] = (uint8_t)(seed >> 24);
        }
        apply_bytes(p, sizeof p);
    }
}

static void name_of(const char *app, char *out, size_t cap) {
    uint8_t p[256] = { 0xD6, 0xC3, 0xC4, 0, 0x04 };
    size_t n = strlen(app);                 /* under 128: a one-byte length */
    p[5] = (uint8_t)n;
    memcpy(p + 6, app, n);
    vcdiff_source_name(p, 6 + n, out, cap);
}

static void test_source_name(void) {
    char s[64];
    name_of("C:\\mods\\new\\SE_SYS.BIN//C:\\disc\\orig\\SE_BOX.BIN/", s, sizeof s);
    CHECK(strcmp(s, "SE_BOX.BIN") == 0);
    name_of("/home/u/new/ENDALL.BIN//home/u/disc/pack/end/ENDALL.BIN/", s, sizeof s);
    CHECK(strcmp(s, "ENDALL.BIN") == 0);
    name_of("new.bin/G/old.bin/G", s, sizeof s);   /* gzip-compressed source and target */
    CHECK(strcmp(s, "old.bin") == 0);
    name_of("new.bin/", s, sizeof s);              /* no source named */
    CHECK(strcmp(s, "") == 0);
    name_of("C:\\x\\new.bin//C:\\y\\SE_BOX.BIN/", s, 4);   /* cut to fit */
    CHECK(strcmp(s, "SE_") == 0);
    strcpy(s, "x");
    vcdiff_source_name(PATCH, sizeof PATCH, s, sizeof s);   /* no application header */
    CHECK(strcmp(s, "") == 0);
    static const uint8_t cut[] = { 0xD6, 0xC3, 0xC4, 0, 0x04, 0x40, 'a', '/', '/' };   /* longer than the patch */
    vcdiff_source_name(cut, sizeof cut, s, sizeof s);
    CHECK(strcmp(s, "") == 0);
}

int main(void) {
    test_apply();
    test_malformed();
    test_source_name();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("vcdiff: all checks passed\n");
    return 0;
}
