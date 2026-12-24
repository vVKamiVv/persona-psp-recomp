/* sceMpeg: PSMF movies, decoded with FFmpeg's H.264 decoder and the ATRAC3+
 * decoder in third_party/at3_standalone.
 *
 * The ring buffer is real: sceMpegRingbufferPut calls the game's own read
 * callback, and each batch it reads is copied out to a host buffer at once; the
 * ring reports the packets put and not yet demuxed as its fill level (an empty
 * ring made the game stream the whole file and end the movie unseen). A small
 * MPEG-PS demuxer walks that buffer one
 * 2048-byte pack at a time: video PES payloads go through FFmpeg's H.264 parser
 * into whole access units, and private-stream-1 payloads (ATRAC3+, frames with
 * an 8-byte 0x0FD0 header) into a byte queue. Timestamps come from the PES
 * headers. The game uses the YCbCr path: AvcDecodeYCbCr decodes one frame into
 * a host RGBA image, AvcCsc copies a range of it out in ABGR8888, the default
 * pixel mode. Semantics follow PPSSPP's sceMpeg.cpp and MpegDemux.cpp.
 *
 * Without FFmpeg (configure with -DFFMPEG_DIR=...) the movies run in "skip"
 * mode instead: they stream to the end, every access-unit request answers "no
 * data", and nothing is shown or heard. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/render.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPEG_ERROR_NO_DATA  0x80618001u
#define PACKET_SIZE         2048u

/* SceMpegRingbuffer */
#define RB_PACKETS   0
#define RB_READ      4
#define RB_WRITTEN   8
#define RB_AVAIL     12
#define RB_PKTSIZE   16
#define RB_DATA      20
#define RB_CALLBACK  24
#define RB_CBARG     28
#define RB_UPPER     32

static uint32_t g_stream_size;   /* from QueryStreamSize: the end of a stream put without its header */

static uint32_t be32(uint32_t addr) {
    uint32_t v = psp_read32(addr);
    return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}

#ifdef PERSONA_HAVE_FFMPEG
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
#include "at3_decoders.h"
#include "host_persona.h"                          /* host_volume */

#define ATRAC_FRAME_SAMPLES 2048
#define AUDIO_PTS_STEP      (ATRAC_FRAME_SAMPLES * 90000 / 44100)

typedef struct { uint8_t *data; int size; int64_t pts; } au;

static struct {
    int      active;
    uint8_t *data;  size_t len, cap, pos, total;    /* the stream as Put so far; demux position */
    /* video */
    AVCodecContext       *vctx;
    AVCodecParserContext *parser;
    AVFrame  *frame;
    au       *vq;   int vq_len, vq_cap;
    uint8_t  *rgba; int width, height;
    int64_t   vpts;
    int       drained;  /* the decoder gave back every frame it held at the end of the stream */
    /* audio */
    at3_decoder *adec; int adec_align;
    uint8_t  *aq;   size_t aq_len, aq_cap, aq_off;   /* audio bytes, consumed from aq_off */
    int64_t   apts, apts_pending;                     /* pending: PES pts for the next frame */
} g_mv;

static void mv_free(void) {
    for (int i = 0; i < g_mv.vq_len; i++) free(g_mv.vq[i].data);
    free(g_mv.vq); free(g_mv.data); free(g_mv.aq); free(g_mv.rgba);
    if (g_mv.parser) av_parser_close(g_mv.parser);
    if (g_mv.vctx) avcodec_free_context(&g_mv.vctx);
    if (g_mv.frame) av_frame_free(&g_mv.frame);
    at3_close(g_mv.adec);
    memset(&g_mv, 0, sizeof g_mv);
}

static void mv_start(void) {
    mv_free();
    static int registered;
    if (!registered) { avcodec_register_all(); registered = 1; }
    AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_H264);
    g_mv.vctx = codec ? avcodec_alloc_context3(codec) : NULL;
    if (!g_mv.vctx || avcodec_open2(g_mv.vctx, codec, NULL) < 0) {
        fprintf(stderr, "mpeg: H.264 decoder unavailable\n");
        return;
    }
    g_mv.parser = av_parser_init(AV_CODEC_ID_H264);
    g_mv.frame = av_frame_alloc();
    g_mv.apts_pending = -1;
    g_mv.active = 1;
}

static void *grow(void *p, size_t need, size_t *cap, size_t elem) {
    if (need <= *cap) return p;
    size_t n = *cap ? *cap : 4096;
    while (n < need) n *= 2;
    void *q = realloc(p, n * elem);
    if (!q) { fprintf(stderr, "mpeg: out of memory\n"); exit(1); }
    *cap = n;
    return q;
}

static void vq_push(const uint8_t *d, int size, int64_t pts) {
    size_t cap = (size_t)g_mv.vq_cap;
    g_mv.vq = grow(g_mv.vq, (size_t)g_mv.vq_len + 1, &cap, sizeof *g_mv.vq);
    g_mv.vq_cap = (int)cap;
    uint8_t *copy = NULL;               /* none: a frame the decoder held, already in g_mv.frame */
    if (d) {
        if (!(copy = malloc((size_t)size + AV_INPUT_BUFFER_PADDING_SIZE))) return;
        memcpy(copy, d, (size_t)size);
        memset(copy + size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    }
    g_mv.vq[g_mv.vq_len++] = (au){ copy, size, pts };
}

static void video_es(const uint8_t *d, int n, int64_t pts) {
    while (n > 0 || !d) {
        uint8_t *out; int out_n;
        int used = av_parser_parse2(g_mv.parser, g_mv.vctx, &out, &out_n, d, n,
                                    pts >= 0 ? pts : AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (out_n > 0) vq_push(out, out_n, g_mv.parser->pts);
        if (!d) break;                      /* flush: one call drains the parser */
        /* A frame that ends where this payload starts comes back with 0 bytes
         * used; only "nothing used, nothing out" means the parser is stuck. */
        if (used < 0 || (used == 0 && out_n == 0)) break;
        d += used; n -= used;
        pts = -1;
    }
}

static void audio_es(const uint8_t *d, int n, int64_t pts) {
    if (g_mv.aq_off > (1u << 20)) {        /* compact now and then */
        memmove(g_mv.aq, g_mv.aq + g_mv.aq_off, g_mv.aq_len - g_mv.aq_off);
        g_mv.aq_len -= g_mv.aq_off; g_mv.aq_off = 0;
    }
    if (pts >= 0 && g_mv.aq_len == g_mv.aq_off) g_mv.apts_pending = pts;
    g_mv.aq = grow(g_mv.aq, g_mv.aq_len + (size_t)n, &g_mv.aq_cap, 1);
    memcpy(g_mv.aq + g_mv.aq_len, d, (size_t)n);
    g_mv.aq_len += (size_t)n;
}

static int64_t read_pts(const uint8_t *p) {
    return ((int64_t)(p[0] & 0x0E) << 29) | ((int64_t)p[1] << 22) | ((int64_t)(p[2] & 0xFE) << 14) |
           ((int64_t)p[3] << 7) | (p[4] >> 1);
}

/* One PES packet at p (after its 6-byte start code + length), `len` bytes. */
static void pes(uint32_t code, const uint8_t *p, int len) {
    if (len < 3 || (p[0] & 0xC0) != 0x80) return;   /* PSMF uses MPEG-2 PES headers */
    int flags = p[1], hlen = p[2];
    int64_t pts = (flags & 0x80) && hlen >= 5 && len >= 8 ? read_pts(p + 3) : -1;   /* reads p[3..7] */
    p += 3 + hlen; len -= 3 + hlen;
    if (code == 0x1BD) {                    /* private stream 1: channel byte + 3 header bytes */
        if (len < 4) return;
        p += 4; len -= 4;
        if (len > 0) audio_es(p, len, pts);
    } else if (len > 0) {
        video_es(p, len, pts);
    }
}

/* Demux the pack at g_mv.pos. Returns 0 when there is not a whole pack yet. */
static int demux_pack(void) {
    if (g_mv.pos == 0 && g_mv.len >= 16 && !memcmp(g_mv.data, "PSMF", 4)) {
        const uint8_t *h = g_mv.data;
        g_mv.pos = (size_t)h[8] << 24 | h[9] << 16 | h[10] << 8 | h[11];
        g_mv.total = g_mv.pos + ((size_t)h[12] << 24 | h[13] << 16 | h[14] << 8 | h[15]);
    } else if (!g_mv.total) {
        g_mv.total = g_stream_size;
    }
    if (g_mv.pos + PACKET_SIZE > g_mv.len) return 0;
    const uint8_t *pk = g_mv.data + g_mv.pos, *end = pk + PACKET_SIZE;
    g_mv.pos += PACKET_SIZE;
    if (pk[0] || pk[1] || pk[2] != 1 || pk[3] != 0xBA) return 1;   /* not a pack: skip it */
    const uint8_t *p = pk + 14 + (pk[13] & 7);
    while (p + 6 <= end && !p[0] && !p[1] && p[2] == 1) {
        uint32_t code = 0x100u | p[3];
        int len = p[4] << 8 | p[5];
        if (p + 6 + len > end) break;
        if (code == 0x1BD || (code >= 0x1E0 && code <= 0x1EF)) pes(code, p + 6, len);
        p += 6 + len;
    }
    return 1;
}

static int at_eof(void) { return g_mv.total && g_mv.pos + PACKET_SIZE > g_mv.total; }

/* Packets put but not yet demuxed are what the ring holds (its packetsAvail). */
static uint32_t g_rb;
static void sync_ring(void) {
    if (g_rb) psp_write32(g_rb + RB_AVAIL, (uint32_t)((g_mv.len - g_mv.pos) / PACKET_SIZE));
}

/* Size of the complete ATRAC frame at the head of the audio queue (header
 * included), or 0 if there is not one yet. */
static int audio_frame_size(void) {
    size_t have = g_mv.aq_len - g_mv.aq_off;
    const uint8_t *a = g_mv.aq + g_mv.aq_off;
    if (have < 8 || a[0] != 0x0F || a[1] != 0xD0) return 0;
    int size = (((a[2] & 0x03) << 8) | (a[3] * 8)) + 0x10;
    return (size_t)size <= have ? size : 0;
}

static int need_video(void) {
    while (!g_mv.vq_len && demux_pack()) {}
    if (!g_mv.vq_len && at_eof() && g_mv.parser) { video_es(NULL, 0, -1); }
    /* At the end the decoder still holds the frames it reordered: an empty packet gives
     * back one at a time, each shown as one more access unit. Persona's movies have no
     * B-frames, so nothing is held there (MV1C: all 3,736 frames shown). */
    if (!g_mv.vq_len && at_eof() && !g_mv.drained && g_mv.vctx) {
        AVPacket pkt;
        av_init_packet(&pkt);
        pkt.data = NULL; pkt.size = 0;
        int got = 0;
        if (avcodec_decode_video2(g_mv.vctx, g_mv.frame, &got, &pkt) >= 0 && got) vq_push(NULL, 0, g_mv.vpts + 3003);
        else {
            g_mv.drained = 1;
            if (getenv("PERSONA_TRACE_MPEG")) fprintf(stderr, "mpeg: end of stream, decoder empty\n");
        }
    }
    sync_ring();
    return g_mv.vq_len > 0;
}

static int need_audio(void) {
    while (!audio_frame_size() && demux_pack()) {}
    sync_ring();
    return audio_frame_size() > 0;
}

static void write_au(uint32_t a, int64_t pts) {
    psp_write32(a + 0, (uint32_t)((uint64_t)pts >> 32)); psp_write32(a + 4, (uint32_t)pts);
    int64_t dts = pts - 3003;
    psp_write32(a + 8, (uint32_t)((uint64_t)dts >> 32)); psp_write32(a + 12, (uint32_t)dts);
}

static void to_rgba(const AVFrame *f) {
    int w = f->width, h = f->height;
    if (w != g_mv.width || h != g_mv.height || !g_mv.rgba) {
        free(g_mv.rgba);
        g_mv.rgba = malloc((size_t)w * h * 4);
        g_mv.width = g_mv.rgba ? w : 0; g_mv.height = g_mv.rgba ? h : 0;
        if (!g_mv.rgba) return;
    }
    for (int y = 0; y < h; y++) {                       /* BT.601, limited range */
        const uint8_t *Y = f->data[0] + y * f->linesize[0];
        const uint8_t *U = f->data[1] + (y / 2) * f->linesize[1];
        const uint8_t *V = f->data[2] + (y / 2) * f->linesize[2];
        uint8_t *o = g_mv.rgba + (size_t)y * w * 4;
        for (int x = 0; x < w; x++, o += 4) {
            int c = 298 * (Y[x] - 16), d = U[x / 2] - 128, e = V[x / 2] - 128;
            int r = (c + 409 * e + 128) >> 8, g = (c - 100 * d - 208 * e + 128) >> 8, b = (c + 516 * d + 128) >> 8;
            o[0] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            o[1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            o[2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
            o[3] = 0xFF;
        }
    }
}

/* GetAvcAu(mpeg, stream, *au, *attr) */
static void hle_GetAvcAu(void) {
    int ok = g_mv.active && need_video();
    static int traced;
    if (getenv("PERSONA_TRACE_MPEG") && traced++ < 40)
        fprintf(stderr, "mpeg: GetAvcAu -> %s; stream %zu/%zu bytes (total %zu), %d AUs queued, head %02X%02X%02X%02X\n",
                ok ? "ok" : "no data", g_mv.pos, g_mv.len, g_mv.total, g_mv.vq_len,
                g_mv.len > 3 ? g_mv.data[0] : 0, g_mv.len > 3 ? g_mv.data[1] : 0,
                g_mv.len > 3 ? g_mv.data[2] : 0, g_mv.len > 3 ? g_mv.data[3] : 0);
    if (!ok) { psp_threadman_yield(); psp_ret(MPEG_ERROR_NO_DATA); return; }
    write_au(psp_arg(2), g_mv.vq[0].pts != AV_NOPTS_VALUE ? g_mv.vq[0].pts : g_mv.vpts + 3003);
    if (psp_arg(3)) psp_write32(psp_arg(3), 1);
    psp_ret(0);
}

/* AvcDecodeYCbCr(mpeg, *au, *buffer, *init) */
static void hle_AvcDecodeYCbCr(void) {
    if (!g_mv.active || !g_mv.vq_len) { psp_ret(MPEG_ERROR_NO_DATA); return; }
    au a = g_mv.vq[0];
    memmove(g_mv.vq, g_mv.vq + 1, (size_t)--g_mv.vq_len * sizeof *g_mv.vq);
    int got = 0;
    if (!a.data) got = 1;               /* a held frame, drained by need_video */
    else {
        AVPacket pkt;
        av_init_packet(&pkt);
        pkt.data = a.data; pkt.size = a.size; pkt.pts = a.pts;
        if (avcodec_decode_video2(g_mv.vctx, g_mv.frame, &got, &pkt) < 0) got = 0;
    }
    if (got) to_rgba(g_mv.frame);
    if (getenv("PERSONA_TRACE_MPEG")) fprintf(stderr, "mpeg: decode %s -> %s\n", a.data ? "au" : "held", got ? "frame" : "none");
    free(a.data);
    g_mv.vpts = a.pts != AV_NOPTS_VALUE ? a.pts : g_mv.vpts + 3003;
    write_au(psp_arg(1), g_mv.vpts);
    if (psp_arg(3)) psp_write32(psp_arg(3), g_mv.rgba ? 1 : 0);
    psp_ret(0);
}

/* AvcCsc(mpeg, ycbcr, *range{x, y, w, h}, frameWidth, dest): the range of the
 * last frame, written from dest's top-left in ABGR8888. */
static void hle_AvcCsc(void) {
    uint32_t range = psp_arg(2), stride = psp_arg(3), dest = psp_arg(4);
    int x = (int)psp_read32(range), y = (int)psp_read32(range + 4);
    int w = (int)psp_read32(range + 8), h = (int)psp_read32(range + 12);
    if (x < 0 || y < 0 || w < 0 || h < 0) { psp_ret(0x800200D2u); return; }   /* invalid value */
    if (!stride) stride = 512;
    if (!g_mv.rgba) { psp_ret(0); return; }
    if (w > g_mv.width - x)  w = g_mv.width - x;
    if (h > g_mv.height - y) h = g_mv.height - y;
    if (w > (int)stride) w = (int)stride;
    static uint32_t logged[4];  /* PSPRECOMP_VRAM_LOG: where movie frames go, each buffer once */
    if (getenv("PSPRECOMP_VRAM_LOG")) {
        int i = 0;
        while (i < 4 && logged[i] && logged[i] != dest) i++;
        if (i < 4 && !logged[i]) {
            logged[i] = dest;
            fprintf(stderr, "vram: movie frame %dx%d to 0x%08X stride %u\n", w, h, dest, stride);
        }
    }
    for (int r = 0; r < h; r++) {
        void *o = psp_mem_ptr(dest + (uint32_t)r * stride * 4, (uint32_t)w * 4);
        if (!o) continue;
        psp_render_vram_access(dest + (uint32_t)r * stride * 4, (uint32_t)w * 4, 1);   /* host writes: a GPU backend's copy is stale */
        memcpy(o, g_mv.rgba + ((size_t)(y + r) * g_mv.width + x) * 4, (size_t)w * 4);
    }
    psp_render_video(dest, (uint32_t)h * stride * 4);           /* and it is a video: filtered as one */
    psp_ret(0);
}

/* GetAtracAu(mpeg, stream, *au, *attr) */
static void hle_GetAtracAu(void) {
    if (!g_mv.active || !need_audio()) { psp_threadman_yield(); psp_ret(MPEG_ERROR_NO_DATA); return; }
    write_au(psp_arg(2), g_mv.apts_pending >= 0 ? g_mv.apts_pending : g_mv.apts);
    if (psp_arg(3)) psp_write32(psp_arg(3), 0);
    psp_ret(0);
}

/* AtracDecode(mpeg, *au, buffer, init): one frame, 2048 stereo samples. */
static void hle_AtracDecode(void) {
    uint32_t out = psp_arg(2);
    void *o = psp_mem_ptr(out, ATRAC_FRAME_SAMPLES * 4);
    if (o) memset(o, 0, ATRAC_FRAME_SAMPLES * 4);
    int size = g_mv.active ? audio_frame_size() : 0;
    if (!size) { psp_ret(0); return; }
    const uint8_t *frame = g_mv.aq + g_mv.aq_off + 8;
    int align = size - 8;
    if (!g_mv.adec || g_mv.adec_align != align) {
        at3_close(g_mv.adec);
        g_mv.adec = at3_open(1, 2, align, NULL, 0);
        g_mv.adec_align = align;
    }
    static float l[AT3_MAX_SAMPLES], r[AT3_MAX_SAMPLES];
    int n = 0;
    if (g_mv.adec && o && at3_decode(g_mv.adec, frame, align, l, r, &n) >= 0) {
        static float gain = -1.0f;
        if (gain < 0.0f) gain = 32768.0f * (float)host_volume("PERSONA_MOVIE_VOLUME") / 100.0f;
        int16_t *s = o;
        for (int i = 0; i < n && i < ATRAC_FRAME_SAMPLES; i++) {
            float v[2] = { l[i] * gain, r[i] * gain };
            for (int c = 0; c < 2; c++)
                s[i * 2 + c] = (int16_t)(v[c] > 32767 ? 32767 : v[c] < -32768 ? -32768 : v[c]);
        }
    }
    g_mv.aq_off += (size_t)size;
    g_mv.apts = (g_mv.apts_pending >= 0 ? g_mv.apts_pending : g_mv.apts) + AUDIO_PTS_STEP;
    g_mv.apts_pending = -1;
    write_au(psp_arg(1), g_mv.apts);
    psp_ret(0);
}

/* Keep what the game's callback just read. */
static void keep(uint32_t addr, uint32_t bytes) {
    const void *src = psp_mem_ptr(addr, bytes);
    if (!g_mv.active || !src) return;
    g_mv.data = grow(g_mv.data, g_mv.len + bytes, &g_mv.cap, 1);
    memcpy(g_mv.data + g_mv.len, src, bytes);
    g_mv.len += bytes;
}
#else
/* Skip mode: everything put is consumed at once, so the ring always reads empty
 * and the game ends each movie once its file is read. */
static uint32_t g_rb;
static void keep(uint32_t addr, uint32_t bytes) { (void)addr; (void)bytes; }
static void mv_start(void) {}
static void sync_ring(void) { if (g_rb) psp_write32(g_rb + RB_AVAIL, 0); }
#endif

static void hle_RingbufferQueryMemSize(void) { psp_ret(psp_arg(0) * (PACKET_SIZE + 104)); }
static void hle_QueryMemSize(void)           { psp_ret(0x10000); }

static void hle_RingbufferConstruct(void) {
    uint32_t rb = psp_arg(0), packets = psp_arg(1), data = psp_arg(2);
    psp_write32(rb + RB_PACKETS, packets);
    psp_write32(rb + RB_READ, 0);
    psp_write32(rb + RB_WRITTEN, 0);
    psp_write32(rb + RB_AVAIL, 0);
    g_rb = rb;
    psp_write32(rb + RB_PKTSIZE, PACKET_SIZE);
    psp_write32(rb + RB_DATA, data);
    psp_write32(rb + RB_CALLBACK, psp_arg(4));
    psp_write32(rb + RB_CBARG, psp_arg(5));
    psp_write32(rb + RB_UPPER, data + packets * PACKET_SIZE);
    psp_ret(0);
}

static void hle_Create(void) {
    psp_write32(psp_arg(0), psp_arg(1)); /* the handle is the work area */
    mv_start();                          /* one movie at a time: a new handle starts afresh */
    psp_ret(0);
}

static void hle_QueryStreamOffset(void) { psp_write32(psp_arg(2), be32(psp_arg(1) + 8));  psp_ret(0); }
static void hle_QueryStreamSize(void) {
    g_stream_size = be32(psp_arg(0) + 12);
    psp_write32(psp_arg(1), g_stream_size);
    psp_ret(0);
}

static uint32_t g_next_stream = 0x100;
static void hle_RegistStream(void)  { psp_ret(g_next_stream++); }
static void hle_MallocAvcEsBuf(void) { psp_ret(1); }

/* Free packets: the ring's size less what was put and not yet demuxed. */
static void hle_RingbufferAvailableSize(void) {
    psp_threadman_yield(); /* the game polls this; never let a poll starve the other threads */
    uint32_t rb = psp_arg(0), packets = psp_read32(rb + RB_PACKETS), held = psp_read32(rb + RB_AVAIL);
    psp_ret(held < packets ? packets - held : 0);
}

static void hle_RingbufferPut(void) {
    uint32_t rb = psp_arg(0), want = psp_arg(1), avail = psp_arg(2);
    uint32_t packets = psp_read32(rb + RB_PACKETS), written = psp_read32(rb + RB_WRITTEN);
    uint32_t n = want < avail ? want : avail;
    uint32_t to_end = packets ? packets - written % packets : 0;
    if (n > to_end) n = to_end;
    if (!n) { psp_ret(0); return; }

    /* The game's callback reads the movie file: callback(dest, packets, arg) -> packets read. */
    uint32_t dest = psp_read32(rb + RB_DATA) + (written % packets) * PACKET_SIZE;
    uint32_t saved[32];
    memcpy(saved, psp_cpu.r, sizeof saved);
    psp_cpu.r[PSP_REG_A0] = dest;
    psp_cpu.r[PSP_REG_A0 + 1] = n;
    psp_cpu.r[PSP_REG_A0 + 2] = psp_read32(rb + RB_CBARG);
    psp_call_from_host(psp_read32(rb + RB_CALLBACK));
    int32_t got = (int32_t)psp_cpu.r[PSP_REG_V0];
    memcpy(psp_cpu.r, saved, sizeof saved);

    if (got > 0) {
        if ((uint32_t)got > n) got = (int32_t)n;
        keep(dest, (uint32_t)got * PACKET_SIZE);
        psp_write32(rb + RB_WRITTEN, written + (uint32_t)got);
        psp_write32(rb + RB_READ, psp_read32(rb + RB_READ) + (uint32_t)got);
        sync_ring();
    }
    psp_ret((uint32_t)got);
}

static void hle_NoData(void) {
    psp_threadman_yield();
    psp_ret(MPEG_ERROR_NO_DATA);
}

/* AvcQueryYCbCrSize(mpeg, mode, width, height, *size) */
static void hle_AvcQueryYCbCrSize(void) {
    uint32_t w = psp_arg(2), h = psp_arg(3);
    if (psp_arg(4)) psp_write32(psp_arg(4), (w / 2) * (h / 2) * 6 + 128);
    psp_ret(0);
}

/* QueryAtracEsSize(mpeg, *esSize, *outSize): the sizes PPSSPP reports. */
static void hle_QueryAtracEsSize(void) {
    if (psp_arg(1)) psp_write32(psp_arg(1), 2112);
    if (psp_arg(2)) psp_write32(psp_arg(2), 8192);
    psp_ret(0);
}

static void hle_ok(void) { psp_ret(0); }

void persona_mpeg_register(void) {
    psp_hle_register(0xD7A29F46, "sceMpeg", "sceMpegRingbufferQueryMemSize",  hle_RingbufferQueryMemSize);
    psp_hle_register(0xC132E22F, "sceMpeg", "sceMpegQueryMemSize",            hle_QueryMemSize);
    psp_hle_register(0x37295ED8, "sceMpeg", "sceMpegRingbufferConstruct",     hle_RingbufferConstruct);
    psp_hle_register(0x13407F13, "sceMpeg", "sceMpegRingbufferDestruct",      hle_ok);
    psp_hle_register(0xB5F6DC87, "sceMpeg", "sceMpegRingbufferAvailableSize", hle_RingbufferAvailableSize);
    psp_hle_register(0xB240A59E, "sceMpeg", "sceMpegRingbufferPut",           hle_RingbufferPut);
    psp_hle_register(0x682A619B, "sceMpeg", "sceMpegInit",                    hle_ok);
    psp_hle_register(0x874624D6, "sceMpeg", "sceMpegFinish",                  hle_ok);
    psp_hle_register(0xD8C5F121, "sceMpeg", "sceMpegCreate",                  hle_Create);
    psp_hle_register(0x606A4649, "sceMpeg", "sceMpegDelete",                  hle_ok);
    psp_hle_register(0x21FF80E4, "sceMpeg", "sceMpegQueryStreamOffset",       hle_QueryStreamOffset);
    psp_hle_register(0x611E9E11, "sceMpeg", "sceMpegQueryStreamSize",         hle_QueryStreamSize);
    psp_hle_register(0x42560F23, "sceMpeg", "sceMpegRegistStream",            hle_RegistStream);
    psp_hle_register(0x591A4AA2, "sceMpeg", "sceMpegUnRegistStream",          hle_ok);
    psp_hle_register(0x707B7629, "sceMpeg", "sceMpegFlushAllStream",          hle_ok);
    psp_hle_register(0x167AFD9E, "sceMpeg", "sceMpegInitAu",                  hle_ok);
    psp_hle_register(0xA780CF7E, "sceMpeg", "sceMpegMallocAvcEsBuf",          hle_MallocAvcEsBuf);
    psp_hle_register(0xCEB870B1, "sceMpeg", "sceMpegFreeAvcEsBuf",            hle_ok);
    psp_hle_register(0xF8DCB679, "sceMpeg", "sceMpegQueryAtracEsSize",        hle_QueryAtracEsSize);
    psp_hle_register(0xF2930C9C, "sceMpeg", "sceMpegAvcDecodeStopYCbCr",      hle_ok);
    psp_hle_register(0x4571CC64, "sceMpeg", "sceMpegAvcDecodeFlush",          hle_ok);
    psp_hle_register(0x67179B1B, "sceMpeg", "sceMpegAvcInitYCbCr",            hle_ok);
    psp_hle_register(0x211A057C, "sceMpeg", "sceMpegAvcQueryYCbCrSize",       hle_AvcQueryYCbCrSize);
#ifdef PERSONA_HAVE_FFMPEG
    psp_hle_register(0xFE246728, "sceMpeg", "sceMpegGetAvcAu",                hle_GetAvcAu);
    psp_hle_register(0xE1CE83A7, "sceMpeg", "sceMpegGetAtracAu",              hle_GetAtracAu);
    psp_hle_register(0x800C44DF, "sceMpeg", "sceMpegAtracDecode",             hle_AtracDecode);
    psp_hle_register(0xF0EB1125, "sceMpeg", "sceMpegAvcDecodeYCbCr",          hle_AvcDecodeYCbCr);
    psp_hle_register(0x31BD0272, "sceMpeg", "sceMpegAvcCsc",                  hle_AvcCsc);
#else
    psp_hle_register(0xFE246728, "sceMpeg", "sceMpegGetAvcAu",                hle_NoData);
    psp_hle_register(0xE1CE83A7, "sceMpeg", "sceMpegGetAtracAu",              hle_NoData);
    psp_hle_register(0x800C44DF, "sceMpeg", "sceMpegAtracDecode",             hle_NoData);
    psp_hle_register(0xF0EB1125, "sceMpeg", "sceMpegAvcDecodeYCbCr",          hle_NoData);
    psp_hle_register(0x31BD0272, "sceMpeg", "sceMpegAvcCsc",                  hle_ok);
#endif
}
