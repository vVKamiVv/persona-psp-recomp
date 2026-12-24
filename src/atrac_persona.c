/* sceAtrac3plus over the ATRAC3/ATRAC3+ decoder in third_party/at3_standalone.
 *
 * The game hands over a whole RIFF/WAVE file in memory. Positions the game sees
 * ("samples") start at the first audible sample; the decoder's output starts
 * 0x170 (ATRAC3+) or 0x45 (ATRAC3) samples plus fact[1] earlier, and loop points
 * in the smpl chunk are shifted by fact[1] - fact[2] -- the same mapping PPSSPP
 * uses (Core/Util/AtracTrack.cpp). Each DecodeData returns one frame's worth of
 * samples, stops at the loop end and jumps back to the loop start while loops
 * remain.
 * shortcut: streaming (AddStreamData into a partial buffer) is not modelled;
 * frames past the buffer the game gave decode as silence. Persona loads each
 * track whole, so it has not mattered. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "at3_decoders.h"
#include "host_persona.h"                          /* host_volume */

#define ATRAC_ERROR_NO_ATRACID           0x80630003u
#define ATRAC_ERROR_BAD_ATRACID          0x80630005u
#define ATRAC_ERROR_SECOND_BUFFER_NOT_NEEDED 0x80630022u
#define ATRAC_ERROR_ALL_DATA_DECODED     0x80630024u
#define ALLDATA_IS_ON_MEMORY             0xFFFFFFFFu  /* GetRemainFrame's -1 */
#define WAVE_FORMAT_ATRAC3               0x0270u
#define MAX_IDS 6

typedef struct {
    int      used, plus;
    uint32_t buf, size, data_off, align, channels, frame_samples;
    uint32_t end, pos, skip;          /* end: sample count; skip: decoder lead-in */
    int32_t  loop_start, loop_end;    /* inclusive, -1 when the track has none */
    int32_t  loops;                   /* -1 forever */
    at3_decoder *dec;
    int32_t  cache_frame, last_frame; /* frame in pcm[], frame the decoder last saw */
    int16_t  pcm[AT3_MAX_SAMPLES * 2];
} track;

static track g_track[MAX_IDS];

static track *get(uint32_t id) { return id < MAX_IDS && g_track[id].used ? &g_track[id] : NULL; }

/* Read the codec, channels, frame size, length, lead-in and loop from the RIFF header. */
static void parse_header(track *t, uint32_t buf, uint32_t size) {
    uint32_t fact1 = 0, fact2 = 0, fact_len = 0, smpl_start = 0, smpl_end = 0, extra = 0, extra_len = 0;
    int has_loop = 0;
    t->channels = 2;
    t->plus = 1;
    t->end = 0x7FFFFFFF;
    t->loop_start = t->loop_end = -1;
    if (psp_read32(buf) != 0x46464952u /* "RIFF" */) return;
    for (uint32_t off = 12; off + 8 <= size;) {
        uint32_t id = psp_read32(buf + off), len = psp_read32(buf + off + 4), c = buf + off + 8;
        if (id == 0x20746D66u /* "fmt " */) {
            t->plus = psp_read16(c) != WAVE_FORMAT_ATRAC3;
            t->channels = psp_read16(c + 2);
            t->align = psp_read16(c + 12);
            if (!t->plus && len >= 18) { extra = c + 18; extra_len = psp_read16(c + 16); }
        } else if (id == 0x74636166u /* "fact" */) {
            fact_len = len;
            t->end = psp_read32(c);
            if (len >= 8)  fact1 = psp_read32(c + 4);
            if (len >= 12) fact2 = psp_read32(c + 8);
        } else if (id == 0x6C706D73u /* "smpl" */ && len >= 36 + 24 && psp_read32(c + 28)) {
            has_loop = 1;
            smpl_start = psp_read32(c + 36 + 8);
            smpl_end   = psp_read32(c + 36 + 12);
        } else if (id == 0x61746164u /* "data" */) {
            t->data_off = off + 8;
            break;
        }
        if (len > size - off - 8) break;   /* a length past the buffer would wrap off and walk forever */
        off += 8 + len;
    }
    t->frame_samples = t->plus ? 2048 : 1024;
    t->skip = (t->plus ? 0x170 : 0x45) + fact1;
    if (has_loop) {
        int32_t adjust = fact_len >= 12 ? (int32_t)(fact1 - fact2) : 0;
        t->loop_start = (int32_t)smpl_start + adjust - (int32_t)fact1;
        t->loop_end   = (int32_t)smpl_end   + adjust - (int32_t)fact1;
    }
    /* extra data the header points past guest memory with is treated as none, not handed on as NULL with a length */
    const uint8_t *ex = extra_len ? psp_mem_ptr(extra, extra_len) : NULL;
    if (t->align && t->channels && t->channels <= 2)
        t->dec = at3_open(t->plus, (int)t->channels, (int)t->align, ex, ex ? (int)extra_len : 0);
    if (!t->dec) fprintf(stderr, "atrac: track at 0x%08X not decodable, playing silence\n", buf);
    if (!t->channels || t->channels > 2) t->channels = 2;   /* pcm[] holds two: copy_samples steps by channels */
    if (getenv("PERSONA_TRACE_ATRAC"))
        fprintf(stderr, "atrac: 0x%08X size %u %s ch %u align %u end %u skip %u loop %d..%d\n",
                buf, size, t->plus ? "AT3+" : "AT3", t->channels, t->align, t->end, t->skip,
                t->loop_start, t->loop_end);
}

/* Decode frame k into pcm[]. The decoder overlaps each frame with the one before,
 * so a jump decodes (and discards) the previous frame first. */
static void load_frame(track *t, int32_t k) {
    if (k == t->cache_frame) return;
    if (t->dec && k != t->last_frame + 1) {
        at3_flush(t->dec);
        if (k > 0) { t->last_frame = k - 2; t->cache_frame = -2; load_frame(t, k - 1); }
    }
    int16_t *out = t->pcm;
    memset(out, 0, sizeof t->pcm);
    t->cache_frame = k;
    if (!t->dec) return;
    t->last_frame = k;
    uint32_t at = t->data_off + (uint32_t)k * t->align;
    if (at + t->align > t->size) return;   /* past what the game loaded: silence */
    const uint8_t *frame = psp_mem_ptr(t->buf + at, t->align);
    static float l[AT3_MAX_SAMPLES], r[AT3_MAX_SAMPLES];
    int n = 0;
    if (!frame || at3_decode(t->dec, frame, (int)t->align, l, r, &n) < 0) return;
    static float gain = -1.0f;
    if (gain < 0.0f) gain = 32768.0f * (float)host_volume("PERSONA_MUSIC_VOLUME") / 100.0f;
    for (int i = 0; i < n && i < AT3_MAX_SAMPLES; i++) {
        float s[2] = { l[i], r[i] };
        for (uint32_t ch = 0; ch < t->channels; ch++) {
            float v = s[ch] * gain;
            out[i * t->channels + ch] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
}

/* Copy n samples starting at position pos to guest memory at out. */
static void copy_samples(track *t, uint32_t out, uint32_t pos, uint32_t n) {
    while (n) {
        uint32_t d = pos + t->skip, k = d / t->frame_samples, o = d % t->frame_samples;
        uint32_t m = t->frame_samples - o;
        if (m > n) m = n;
        load_frame(t, (int32_t)k);
        void *dst = psp_mem_ptr(out, m * t->channels * 2);
        if (dst) memcpy(dst, &t->pcm[o * t->channels], m * t->channels * 2);
        out += m * t->channels * 2;
        pos += m;
        n -= m;
    }
}

static void hle_SetDataAndGetID(void) {
    for (uint32_t i = 0; i < MAX_IDS; i++) {
        if (g_track[i].used) continue;
        track *t = &g_track[i];
        memset(t, 0, offsetof(track, pcm));
        t->used = 1;
        t->buf = psp_arg(0);
        t->size = psp_arg(1);
        t->cache_frame = t->last_frame = -2;
        parse_header(t, t->buf, t->size);
        psp_ret(i);
        return;
    }
    psp_ret(ATRAC_ERROR_NO_ATRACID);
}

static void hle_ReleaseAtracID(void) {
    track *t = get(psp_arg(0));
    if (t) { at3_close(t->dec); t->dec = NULL; t->used = 0; }
    psp_ret(t ? 0 : ATRAC_ERROR_BAD_ATRACID);
}

/* Where the current pass stops: the loop end while loops remain, else the end. */
static uint32_t limit(const track *t) {
    return t->loops != 0 && t->loop_end >= 0 ? (uint32_t)t->loop_end + 1 : t->end;
}

/* DecodeData(id, out samples, *count, *end, *remainFrame) */
static void hle_DecodeData(void) {
    track *t = get(psp_arg(0));
    uint32_t out = psp_arg(1), count = psp_arg(2), end = psp_arg(3), remain = psp_arg(4);
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    if (t->pos >= limit(t)) {
        if (t->loops == 0) {
            if (count) psp_write32(count, 0);
            if (end) psp_write32(end, 1);
            psp_ret(ATRAC_ERROR_ALL_DATA_DECODED);
            return;
        }
        if (t->loops > 0) t->loops--;
        t->pos = t->loop_start >= 0 ? (uint32_t)t->loop_start : 0;
    }
    uint32_t n = t->frame_samples, lim = limit(t);
    if (n > lim - t->pos) n = lim - t->pos;
    if (out) copy_samples(t, out, t->pos, n);
    t->pos += n;
    if (count)  psp_write32(count, n);
    if (end)    psp_write32(end, t->pos >= t->end && t->loops == 0);
    if (remain) psp_write32(remain, ALLDATA_IS_ON_MEMORY);
    psp_ret(0);
}

static void hle_GetRemainFrame(void) {
    if (!get(psp_arg(0))) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), ALLDATA_IS_ON_MEMORY);
    psp_ret(0);
}

static void hle_GetNextDecodePosition(void) {
    track *t = get(psp_arg(0));
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), t->pos);
    psp_ret(t->pos >= t->end && t->loops == 0 ? ATRAC_ERROR_ALL_DATA_DECODED : 0);
}

/* GetSoundSample(id, *endSample, *loopStart, *loopEnd) */
static void hle_GetSoundSample(void) {
    track *t = get(psp_arg(0));
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), t->end - 1);
    psp_write32(psp_arg(2), (uint32_t)t->loop_start);
    psp_write32(psp_arg(3), (uint32_t)t->loop_end);
    psp_ret(0);
}

static void hle_SetLoopNum(void) {
    track *t = get(psp_arg(0));
    if (t) t->loops = (int32_t)psp_arg(1);
    psp_ret(t ? 0 : ATRAC_ERROR_BAD_ATRACID);
}

static void hle_ResetPlayPosition(void) {
    track *t = get(psp_arg(0));
    if (t) t->pos = psp_arg(1);
    psp_ret(t ? 0 : ATRAC_ERROR_BAD_ATRACID);
}

/* GetStreamDataInfo(id, *writePtr, *availableBytes, *readOffset): nothing more to stream. */
static void hle_GetStreamDataInfo(void) {
    track *t = get(psp_arg(0));
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), t->buf);
    psp_write32(psp_arg(2), 0);
    psp_write32(psp_arg(3), 0);
    psp_ret(0);
}

static void hle_GetSecondBufferInfo(void) {
    psp_write32(psp_arg(1), 0);
    psp_write32(psp_arg(2), 0);
    psp_ret(ATRAC_ERROR_SECOND_BUFFER_NOT_NEEDED);
}

/* GetBufferInfoForResetting(id, sample, *info): two {writePos, writable, minWrite, filePos} records. */
static void hle_GetBufferInfoForResetting(void) {
    uint32_t info = psp_arg(2);
    for (uint32_t i = 0; i < 32; i += 4) psp_write32(info + i, 0);
    psp_ret(get(psp_arg(0)) ? 0 : ATRAC_ERROR_BAD_ATRACID);
}

static void hle_GetInternalErrorInfo(void) { psp_write32(psp_arg(1), 0); psp_ret(0); }
static void hle_ok(void) { psp_ret(0); }

void persona_atrac_register(void) {
    psp_hle_register(0x7A20E7AF, "sceAtrac3plus", "sceAtracSetDataAndGetID",           hle_SetDataAndGetID);
    psp_hle_register(0x61EB33F5, "sceAtrac3plus", "sceAtracReleaseAtracID",            hle_ReleaseAtracID);
    psp_hle_register(0x6A8C3CD5, "sceAtrac3plus", "sceAtracDecodeData",                hle_DecodeData);
    psp_hle_register(0x9AE849A7, "sceAtrac3plus", "sceAtracGetRemainFrame",            hle_GetRemainFrame);
    psp_hle_register(0xE23E3A35, "sceAtrac3plus", "sceAtracGetNextDecodePosition",     hle_GetNextDecodePosition);
    psp_hle_register(0xA2BBA8BE, "sceAtrac3plus", "sceAtracGetSoundSample",            hle_GetSoundSample);
    psp_hle_register(0x868120B5, "sceAtrac3plus", "sceAtracSetLoopNum",                hle_SetLoopNum);
    psp_hle_register(0x644E5607, "sceAtrac3plus", "sceAtracResetPlayPosition",         hle_ResetPlayPosition);
    psp_hle_register(0x5D268707, "sceAtrac3plus", "sceAtracGetStreamDataInfo",         hle_GetStreamDataInfo);
    psp_hle_register(0x7DB31251, "sceAtrac3plus", "sceAtracAddStreamData",             hle_ok);
    psp_hle_register(0x83E85EA0, "sceAtrac3plus", "sceAtracGetSecondBufferInfo",       hle_GetSecondBufferInfo);
    psp_hle_register(0x83BF7AFD, "sceAtrac3plus", "sceAtracSetSecondBuffer",           hle_ok);
    psp_hle_register(0x2DD3E298, "sceAtrac3plus", "sceAtracGetBufferInfoForResetting", hle_GetBufferInfoForResetting);
    psp_hle_register(0xE88F759B, "sceAtrac3plus", "sceAtracGetInternalErrorInfo",      hle_GetInternalErrorInfo);
}
