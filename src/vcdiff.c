/* VCDIFF decoding (RFC 3284), for the xdelta3 patches mods ship for single disc files.
 *
 * A patch is a header, then windows, each one building a slice of the target from its
 * own ADD and RUN bytes and from COPYs out of a "source segment" (a range of the
 * original file, VCD_SOURCE, or of the target already built, VCD_TARGET) followed by
 * the window's own output so far. Only what xdelta3 writes without -S/-C options is
 * taken: no secondary compression and the default code table. xdelta3 adds window
 * indicator bit 0x04, an Adler-32 of the window's target, which is what tells a patch
 * made for another region's file apart: its copies land in the wrong bytes.
 * Every number in a patch is untrusted, so each is checked against what is left of the
 * buffer it indexes before it is used. Written from the RFC and xdelta3's format. */
#include <stdlib.h>
#include <string.h>

#include "vcdiff.h"

/* No disc file comes near this; it keeps a patch of RUNs from asking for gigabytes,
 * and keeps every address sum below 2^32 on 32-bit hosts. */
#define MAX_OUT ((size_t)1 << 30)

typedef struct {
    const uint8_t *p;
    size_t n, i;
} rd;

static int get_byte(rd *r, uint8_t *v) {
    if (r->i >= r->n) return -1;
    *v = r->p[r->i++];
    return 0;
}

/* Base-128, most significant group first, high bit set on all but the last byte. */
static int get_int(rd *r, size_t *v) {
    size_t x = 0;
    uint8_t b;
    do {
        if (get_byte(r, &b) || x > (SIZE_MAX >> 7)) return -1;
        x = (x << 7) | (b & 0x7F);
    } while (b & 0x80);
    *v = x;
    return 0;
}

/* Takes the next len bytes as a sub-reader, so a section can't read into the next. */
static int get_span(rd *r, size_t len, rd *s) {
    if (len > r->n - r->i) return -1;
    s->p = r->p + r->i;
    s->n = len;
    s->i = 0;
    r->i += len;
    return 0;
}

enum { NOOP, ADD, RUN, COPY };
#define S_NEAR 4
#define S_SAME 3

typedef struct { uint8_t type[2], size[2], mode[2]; } code;

/* RFC 3284 section 5.6, generated as the RFC lays it out rather than typed in. */
static void default_table(code t[256]) {
    memset(t, 0, 256 * sizeof *t);
    int i = 0;
    t[i++].type[0] = RUN;
    for (int s = 0; s <= 17; s++, i++) { t[i].type[0] = ADD; t[i].size[0] = (uint8_t)s; }
    for (int m = 0; m < 9; m++) {
        t[i].type[0] = COPY; t[i].mode[0] = (uint8_t)m; i++;
        for (int s = 4; s <= 18; s++, i++) { t[i].type[0] = COPY; t[i].size[0] = (uint8_t)s; t[i].mode[0] = (uint8_t)m; }
    }
    for (int m = 0; m < 9; m++)
        for (int a = 1; a <= 4; a++)
            for (int s = 4; s <= (m < 6 ? 6 : 4); s++, i++) {
                t[i].type[0] = ADD; t[i].size[0] = (uint8_t)a;
                t[i].type[1] = COPY; t[i].size[1] = (uint8_t)s; t[i].mode[1] = (uint8_t)m;
            }
    for (int m = 0; m < 9; m++, i++) {
        t[i].type[0] = COPY; t[i].size[0] = 4; t[i].mode[0] = (uint8_t)m;
        t[i].type[1] = ADD; t[i].size[1] = 1;
    }
}

static uint32_t adler32(const uint8_t *p, size_t n) {
    uint32_t a = 1, b = 0;
    while (n) {
        size_t k = n < 5552 ? n : 5552;   /* the most bytes before b can overflow 32 bits */
        n -= k;
        while (k--) { a += *p++; b += a; }
        a %= 65521;
        b %= 65521;
    }
    return (b << 16) | a;
}

/* The header up to the first window, and its application header (app NULL if none). */
static int read_header(rd *r, const uint8_t **app, size_t *app_len) {
    uint8_t m[4], ind;
    *app = NULL;
    *app_len = 0;
    for (int k = 0; k < 4; k++)
        if (get_byte(r, &m[k])) return VCDIFF_BAD;
    if (m[0] != 0xD6 || m[1] != 0xC3 || m[2] != 0xC4 || m[3] != 0) return VCDIFF_BAD;
    if (get_byte(r, &ind) || (ind & ~7)) return VCDIFF_BAD;
    if (ind & 3) return VCDIFF_UNSUPPORTED;      /* VCD_DECOMPRESS, VCD_CODETABLE */
    if (ind & 4) {
        rd s;
        if (get_int(r, app_len) || get_span(r, *app_len, &s)) return VCDIFF_BAD;
        *app = s.p;
    }
    return 0;
}

void vcdiff_source_name(const uint8_t *patch, size_t n, char *out, size_t cap) {
    rd r = { patch, n, 0 };
    const uint8_t *app;
    size_t len;
    if (!cap) return;
    out[0] = 0;
    if (read_header(&r, &app, &len) || !app) return;
    /* xdelta3 writes "%s/%s/%s/%s" (target, its compressor, source, its compressor), or
     * "%s/%s" with no source. The source field is read back from the end, since full
     * paths may hold '/' themselves; under three slashes there is no source.
     * shortcut: "/a/b.bin/" (a Unix path, no source) reads as source "b.bin"; xdelta3 on
     * Unix writes base names only, so only another tool could write it. */
    size_t slashes = 0, end = len;
    for (size_t k = 0; k < len; k++) slashes += app[k] == '/';
    if (slashes < 3) return;
    while (end && app[end - 1] != '/') end--;    /* drop the source's compressor */
    if (!end) return;
    end--;
    size_t start = end;
    while (start && app[start - 1] != '/' && app[start - 1] != '\\') start--;
    size_t k = end - start < cap - 1 ? end - start : cap - 1;
    memcpy(out, app + start, k);
    out[k] = 0;
}

typedef struct {
    const uint8_t *seg;        /* the source segment */
    size_t seg_len;
    uint8_t *t;                /* this window's target */
    size_t t_len, t_pos;
    rd data, inst, addr;
    size_t near[S_NEAR], same[S_SAME * 256];
    unsigned next_near;
} win;

/* RFC 3284 section 5.3: addresses run over the segment, then the target so far ("here"). */
static int copy_addr(win *w, unsigned mode, size_t *out) {
    size_t here = w->seg_len + w->t_pos, x, a;
    uint8_t b;
    if (mode == 0) {
        if (get_int(&w->addr, &a)) return -1;
    } else if (mode == 1) {
        if (get_int(&w->addr, &x) || x > here) return -1;
        a = here - x;
    } else if (mode < 2 + S_NEAR) {
        if (get_int(&w->addr, &x) || x > SIZE_MAX - w->near[mode - 2]) return -1;
        a = w->near[mode - 2] + x;
    } else {
        if (get_byte(&w->addr, &b)) return -1;
        a = w->same[(mode - (2 + S_NEAR)) * 256 + b];
    }
    if (a >= here) return -1;
    w->near[w->next_near] = a;
    w->next_near = (w->next_near + 1) % S_NEAR;
    w->same[a % (S_SAME * 256)] = a;
    *out = a;
    return 0;
}

static int run_inst(win *w, unsigned type, size_t size, unsigned mode) {
    uint8_t b;
    size_t a;
    if (type == NOOP) return 0;
    if (!size && get_int(&w->inst, &size)) return -1;
    if (size > w->t_len - w->t_pos) return -1;
    uint8_t *d = w->t + w->t_pos;
    switch (type) {
    case ADD:
        if (size > w->data.n - w->data.i) return -1;
        memcpy(d, w->data.p + w->data.i, size);
        w->data.i += size;
        break;
    case RUN:
        if (get_byte(&w->data, &b)) return -1;
        memset(d, b, size);
        break;
    default:
        if (copy_addr(w, mode, &a)) return -1;
        /* Byte by byte: a copy may overlap the bytes it is writing (a repeat), and may
         * start in the segment and run on into the target. a + k < here + k, so every
         * target byte read is one already written. */
        for (size_t k = 0; k < size; k++, a++)
            d[k] = a < w->seg_len ? w->seg[a] : w->t[a - w->seg_len];
        break;
    }
    w->t_pos += size;
    return 0;
}

int vcdiff_apply(const uint8_t *src, size_t src_len, const uint8_t *patch, size_t n, size_t max_out,
                 uint8_t **out, size_t *out_len) {
    rd r = { patch, n, 0 };
    size_t lim = max_out && max_out < MAX_OUT ? max_out : MAX_OUT;
    const uint8_t *app;
    size_t app_len, len = 0, cap = 0;
    uint8_t *buf = NULL;
    code table[256];
    win w;
    int rc = read_header(&r, &app, &app_len);
    *out = NULL;
    *out_len = 0;
    if (rc) return rc;
    default_table(table);
    while (r.i < r.n) {
        uint8_t ind, del;
        size_t seg_len = 0, seg_pos = 0, delta_len, t_len, data_len, inst_len, addr_len;
        uint32_t sum = 0;
        rd d;
        rc = VCDIFF_BAD;
        if (get_byte(&r, &ind) || (ind & ~7) || (ind & 3) == 3) goto fail;
        if (ind & 3) {
            if (get_int(&r, &seg_len) || get_int(&r, &seg_pos)) goto fail;
            size_t have = (ind & 1) ? src_len : len;   /* VCD_SOURCE: the original; VCD_TARGET: output so far */
            if (seg_len > MAX_OUT || seg_pos > have || seg_len > have - seg_pos) goto fail;
        }
        if (get_int(&r, &delta_len) || get_span(&r, delta_len, &d)) goto fail;
        if (get_int(&d, &t_len) || t_len > lim - len || get_byte(&d, &del)) goto fail;
        if (del) { rc = VCDIFF_UNSUPPORTED; goto fail; }   /* secondary-compressed sections */
        if (get_int(&d, &data_len) || get_int(&d, &inst_len) || get_int(&d, &addr_len)) goto fail;
        if (ind & 4)
            for (int k = 0; k < 4; k++) {
                uint8_t b;
                if (get_byte(&d, &b)) goto fail;
                sum = (sum << 8) | b;
            }
        memset(&w, 0, sizeof w);
        if (get_span(&d, data_len, &w.data) || get_span(&d, inst_len, &w.inst) || get_span(&d, addr_len, &w.addr) || d.i != d.n)
            goto fail;
        if (len + t_len > cap || !buf) {
            size_t nc = cap * 2 > len + t_len ? cap * 2 : len + t_len;
            if (nc > lim) nc = lim;
            uint8_t *nb = realloc(buf, nc ? nc : 1);
            if (!nb) { rc = VCDIFF_NOMEM; goto fail; }
            buf = nb;
            cap = nc;
        }
        w.seg = (ind & 1) ? src + seg_pos : buf + seg_pos;   /* after the realloc: buf may move */
        w.seg_len = seg_len;
        w.t = buf + len;
        w.t_len = t_len;
        while (w.inst.i < w.inst.n) {
            const code *c = &table[w.inst.p[w.inst.i++]];
            if (run_inst(&w, c->type[0], c->size[0], c->mode[0]) || run_inst(&w, c->type[1], c->size[1], c->mode[1]))
                goto fail;
        }
        if (w.t_pos != t_len || w.data.i != w.data.n || w.addr.i != w.addr.n) goto fail;
        if ((ind & 4) && adler32(w.t, t_len) != sum) { rc = VCDIFF_CHECKSUM; goto fail; }
        len += t_len;
    }
    if (!buf && !(buf = malloc(1))) return VCDIFF_NOMEM;   /* no windows: an empty target */
    *out = buf;
    *out_len = len;
    return 0;
fail:
    free(buf);
    return rc;
}
