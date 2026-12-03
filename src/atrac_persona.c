/* sceAtrac3plus, in "silent" mode: tracks play out in time, but as silence.
 *
 * The track header is read for real (channels, frame size, length), the play
 * position advances one frame per decode, and a track ends or loops as the
 * game asked -- only the samples are zero. Every track is treated as fully in
 * memory, so the game never needs to stream more data.
 * shortcut: no music; replace the zero fill with an ATRAC3/ATRAC3+ decoder later. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <string.h>

#define ATRAC_ERROR_NO_ATRACID           0x80630003u
#define ATRAC_ERROR_BAD_ATRACID          0x80630005u
#define ATRAC_ERROR_SECOND_BUFFER_NOT_NEEDED 0x80630022u
#define ATRAC_ERROR_ALL_DATA_DECODED     0x80630024u
#define ALLDATA_IS_ON_MEMORY             0xFFFFFFFFu  /* GetRemainFrame's -1 */
#define WAVE_FORMAT_ATRAC3               0x0270u
#define MAX_IDS 6

typedef struct {
    int      used;
    uint32_t buf, channels, frame_samples, end_sample, pos;
    int32_t  loops;  /* -1 forever */
} track;

static track g_track[MAX_IDS];

static track *get(uint32_t id) { return id < MAX_IDS && g_track[id].used ? &g_track[id] : NULL; }

/* Read channels, frame size and length from the RIFF/WAVE header. */
static void parse_header(track *t, uint32_t buf, uint32_t size) {
    t->channels = 2;
    t->frame_samples = 1024;
    t->end_sample = 0x7FFFFFFF;
    if (psp_read32(buf) != 0x46464952u /* "RIFF" */) return;
    for (uint32_t off = 12; off + 8 <= size;) {
        uint32_t id = psp_read32(buf + off), len = psp_read32(buf + off + 4);
        if (id == 0x20746D66u /* "fmt " */) {
            uint32_t tag = psp_read16(buf + off + 8);
            t->channels = psp_read16(buf + off + 10);
            t->frame_samples = tag == WAVE_FORMAT_ATRAC3 ? 1024 : 2048;
        } else if (id == 0x74636166u /* "fact" */) {
            t->end_sample = psp_read32(buf + off + 8);
        } else if (id == 0x61746164u /* "data" */) {
            break;
        }
        off += 8 + len;
    }
}

static void hle_SetDataAndGetID(void) {
    for (uint32_t i = 0; i < MAX_IDS; i++) {
        if (g_track[i].used) continue;
        memset(&g_track[i], 0, sizeof g_track[i]);
        g_track[i].used = 1;
        g_track[i].buf = psp_arg(0);
        g_track[i].loops = 0;
        parse_header(&g_track[i], psp_arg(0), psp_arg(1));
        psp_ret(i);
        return;
    }
    psp_ret(ATRAC_ERROR_NO_ATRACID);
}

static void hle_ReleaseAtracID(void) {
    track *t = get(psp_arg(0));
    if (t) t->used = 0;
    psp_ret(t ? 0 : ATRAC_ERROR_BAD_ATRACID);
}

/* DecodeData(id, out samples, *count, *end, *remainFrame) */
static void hle_DecodeData(void) {
    track *t = get(psp_arg(0));
    uint32_t out = psp_arg(1), count = psp_arg(2), end = psp_arg(3), remain = psp_arg(4);
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    if (t->pos >= t->end_sample) {
        if (t->loops == 0) {
            if (count) psp_write32(count, 0);
            if (end) psp_write32(end, 1);
            psp_ret(ATRAC_ERROR_ALL_DATA_DECODED);
            return;
        }
        if (t->loops > 0) t->loops--;
        t->pos = 0;
    }
    uint32_t n = t->frame_samples;
    if (n > t->end_sample - t->pos) n = t->end_sample - t->pos;
    if (out) for (uint32_t i = 0; i < n * t->channels * 2; i += 4) psp_write32(out + i, 0);
    t->pos += n;
    if (count)  psp_write32(count, n);
    if (end)    psp_write32(end, t->pos >= t->end_sample && t->loops == 0);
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
    psp_ret(t->pos >= t->end_sample && t->loops == 0 ? ATRAC_ERROR_ALL_DATA_DECODED : 0);
}

/* GetSoundSample(id, *endSample, *loopStart, *loopEnd) */
static void hle_GetSoundSample(void) {
    track *t = get(psp_arg(0));
    if (!t) { psp_ret(ATRAC_ERROR_BAD_ATRACID); return; }
    psp_write32(psp_arg(1), t->end_sample - 1);
    psp_write32(psp_arg(2), 0xFFFFFFFFu);
    psp_write32(psp_arg(3), 0xFFFFFFFFu);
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
