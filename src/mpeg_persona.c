/* sceMpeg, in "skip" mode: movies run to their end without being decoded.
 *
 * The ring buffer is real -- sceMpegRingbufferPut calls the game's own read
 * callback, so the game streams each movie file to EOF exactly as on hardware --
 * but nothing is demuxed or decoded. Every request for a video or audio access
 * unit answers "no data", which is how a PSP player learns a movie has ended.
 * shortcut: no picture or sound for movies; replace with PSMF demux + H.264/ATRAC3+ decode (FFmpeg) later. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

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

static uint32_t be32(uint32_t addr) {
    uint32_t v = psp_read32(addr);
    return (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}

static void hle_RingbufferQueryMemSize(void) { psp_ret(psp_arg(0) * (PACKET_SIZE + 104)); }
static void hle_QueryMemSize(void)           { psp_ret(0x10000); }

static void hle_RingbufferConstruct(void) {
    uint32_t rb = psp_arg(0), packets = psp_arg(1), data = psp_arg(2);
    psp_write32(rb + RB_PACKETS, packets);
    psp_write32(rb + RB_READ, 0);
    psp_write32(rb + RB_WRITTEN, 0);
    psp_write32(rb + RB_AVAIL, packets);
    psp_write32(rb + RB_PKTSIZE, PACKET_SIZE);
    psp_write32(rb + RB_DATA, data);
    psp_write32(rb + RB_CALLBACK, psp_arg(4));
    psp_write32(rb + RB_CBARG, psp_arg(5));
    psp_write32(rb + RB_UPPER, data + packets * PACKET_SIZE);
    psp_ret(0);
}

static void hle_Create(void) {
    psp_write32(psp_arg(0), psp_arg(1)); /* the handle is the work area */
    psp_ret(0);
}

static void hle_QueryStreamOffset(void) { psp_write32(psp_arg(2), be32(psp_arg(1) + 8));  psp_ret(0); }
static void hle_QueryStreamSize(void)   { psp_write32(psp_arg(1), be32(psp_arg(0) + 12)); psp_ret(0); }

static uint32_t g_next_stream = 0x100;
static void hle_RegistStream(void)  { psp_ret(g_next_stream++); }
static void hle_MallocAvcEsBuf(void) { psp_ret(1); }

/* Everything streamed is consumed at once, so the whole ring is always free. */
static void hle_RingbufferAvailableSize(void) {
    psp_threadman_yield(); /* the game polls this; never let a poll starve the other threads */
    psp_ret(psp_read32(psp_arg(0) + RB_PACKETS));
}

static void hle_RingbufferPut(void) {
    uint32_t rb = psp_arg(0), want = psp_arg(1), avail = psp_arg(2);
    uint32_t packets = psp_read32(rb + RB_PACKETS), written = psp_read32(rb + RB_WRITTEN);
    uint32_t n = want < avail ? want : avail;
    uint32_t to_end = packets ? packets - written % packets : 0;
    if (n > to_end) n = to_end;
    if (!n) { psp_ret(0); return; }

    /* The game's callback reads the movie file: callback(dest, packets, arg) -> packets read. */
    uint32_t saved[32];
    memcpy(saved, psp_cpu.r, sizeof saved);
    psp_cpu.r[PSP_REG_A0] = psp_read32(rb + RB_DATA) + (written % packets) * PACKET_SIZE;
    psp_cpu.r[PSP_REG_A0 + 1] = n;
    psp_cpu.r[PSP_REG_A0 + 2] = psp_read32(rb + RB_CBARG);
    psp_call_from_host(psp_read32(rb + RB_CALLBACK));
    int32_t got = (int32_t)psp_cpu.r[PSP_REG_V0];
    memcpy(psp_cpu.r, saved, sizeof saved);

    if (got > 0) psp_write32(rb + RB_WRITTEN, written + (uint32_t)got);
    psp_ret((uint32_t)got);
}

static void hle_NoData(void) {
    psp_threadman_yield();
    psp_ret(MPEG_ERROR_NO_DATA);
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
    psp_hle_register(0xF8DCB679, "sceMpeg", "sceMpegQueryAtracEsSize",        hle_ok);
    psp_hle_register(0xFE246728, "sceMpeg", "sceMpegGetAvcAu",                hle_NoData);
    psp_hle_register(0xE1CE83A7, "sceMpeg", "sceMpegGetAtracAu",              hle_NoData);
    psp_hle_register(0x800C44DF, "sceMpeg", "sceMpegAtracDecode",             hle_NoData);
    psp_hle_register(0xF0EB1125, "sceMpeg", "sceMpegAvcDecodeYCbCr",          hle_NoData);
    psp_hle_register(0xF2930C9C, "sceMpeg", "sceMpegAvcDecodeStopYCbCr",      hle_ok);
    psp_hle_register(0x4571CC64, "sceMpeg", "sceMpegAvcDecodeFlush",          hle_ok);
    psp_hle_register(0x67179B1B, "sceMpeg", "sceMpegAvcInitYCbCr",            hle_ok);
    psp_hle_register(0x211A057C, "sceMpeg", "sceMpegAvcQueryYCbCrSize",       hle_ok);
    psp_hle_register(0x31BD0272, "sceMpeg", "sceMpegAvcCsc",                  hle_ok);
}
