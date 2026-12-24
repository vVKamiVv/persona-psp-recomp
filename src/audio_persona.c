/* sceAudio to the host's speakers.
 *
 * psprecomp's sceAudio keeps the channel table and paces blocking output on the
 * host clock, but drops the samples. This replaces it: every output call mixes
 * its buffer into one ring at that channel's cursor, and the ring is played
 * through SDL3 (window mode, built with PERSONA_BAISER), else waveOut on Windows, or written
 * to a WAV file
 * (PERSONA_AUDIO_WAV=path, for headless checks). Ring positions are host time
 * (virtual time headless) in 44.1 kHz samples; a channel writes LATENCY ahead of now and a blocking call
 * waits while it is more than one buffer further ahead, which is what paces the
 * game's audio threads, as on hardware. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#ifdef PERSONA_BAISER
#include <bpr/platform.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHANNELS   8
#define RATE       44100
#define MIX_SIZE   65536u          /* frames, a power of two */
#define OUT_BUF    512u            /* frames per device buffer */
#define OUT_NBUF   4
#define LATENCY    (OUT_BUF * (uint32_t)g_ahead)
#define FMT_MONO   0x10
#define VOL_MAX    0x8000
#define AT3_FRAME  2048u            /* samples in an ATRAC3+ frame: what the game plays music and movies in */

typedef struct { int reserved; uint32_t samples, format; uint64_t cursor; } channel;
static channel  g_ch[CHANNELS];
static int32_t  g_mix[MIX_SIZE][2];
static uint64_t g_t0_us;
static int      g_ahead = OUT_NBUF + 1;            /* device buffers written ahead (PERSONA_AUDIO_LARGE_BUFFER) */
static int      g_master = 100, g_effects = 100;   /* percent */

#include "host_persona.h"                          /* host_us, the lock */
#ifdef _WIN32
#include <mmsystem.h>
#endif

/* The output clock. With a fixed clock (headless) it is virtual time: a blocking
 * output then waits a set number of yields, not however long the host takes. */
static uint64_t now_frames(void) {
    if (psp_clock_fixed()) return psp_threadman_vtime_us() * RATE / 1000000u;
    return (host_us() - g_t0_us) * RATE / 1000000u;
}

static host_lock g_lock = HOST_LOCK_INIT;
static void lock(void)   { host_lock_take(&g_lock); }
static void unlock(void) { host_lock_give(&g_lock); }

/* ---- the consumer side: take OUT_BUF frames at g_play, clamp, clear them ---- */

static uint64_t g_play;

static void take(int16_t *out) {
    lock();
    const uint64_t now = now_frames();   /* under the lock, as in output(): waiting for it takes time */
    /* Stay between now and the producers' write point. */
    if (g_play < now || g_play > now + LATENCY - OUT_BUF) {
        const uint64_t to = now + (OUT_NBUF - 1) * OUT_BUF;
        /* What is passed over is cleared, or it would sound when the ring comes round again. */
        for (uint64_t i = to > g_play && to - g_play > MIX_SIZE ? to - MIX_SIZE : g_play; i < to; i++)
            g_mix[i & (MIX_SIZE - 1)][0] = g_mix[i & (MIX_SIZE - 1)][1] = 0;
        g_play = to;
    }
    for (uint32_t i = 0; i < OUT_BUF; i++) {
        int32_t *m = g_mix[(g_play + i) & (MIX_SIZE - 1)];
        for (int c = 0; c < 2; c++) {
            const int32_t v = m[c] * g_master / 100;
            out[i * 2 + c] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        m[0] = m[1] = 0;
    }
    g_play += OUT_BUF;
    unlock();
}

static FILE    *g_wav;
static uint32_t g_wav_bytes;

static void wav_write(const int16_t *pcm) {
    fwrite(pcm, 4, OUT_BUF, g_wav);
    g_wav_bytes += OUT_BUF * 4;
    uint32_t riff = 36 + g_wav_bytes;   /* sizes kept current: the host exits without cleanup */
    long at = ftell(g_wav);
    fseek(g_wav, 4, SEEK_SET);  fwrite(&riff, 4, 1, g_wav);
    fseek(g_wav, 40, SEEK_SET); fwrite(&g_wav_bytes, 4, 1, g_wav);
    fseek(g_wav, at, SEEK_SET);
}

static void wav_open(const char *path) {
    static const uint8_t hdr[44] = {
        'R','I','F','F', 36,0,0,0, 'W','A','V','E', 'f','m','t',' ', 16,0,0,0, 1,0, 2,0,
        0x44,0xAC,0,0, 0x10,0xB1,0x02,0, 4,0, 16,0, 'd','a','t','a', 0,0,0,0 };
    g_wav = fopen(path, "wb");
    if (g_wav) fwrite(hdr, 1, sizeof hdr, g_wav);
    else fprintf(stderr, "audio: cannot write %s\n", path);
}

static void wav_thread(void) {
    static int16_t pcm[OUT_BUF * 2];
    for (;;) {
        while (g_play + OUT_BUF <= now_frames() + (OUT_NBUF - 1) * OUT_BUF) { take(pcm); wav_write(pcm); }
        host_sleep_ms(5);
    }
}

#ifdef _WIN32

static void device_thread(void) {
    WAVEFORMATEX wf = { WAVE_FORMAT_PCM, 2, RATE, RATE * 4, 4, 16, 0 };
    HANDLE done = CreateEventA(NULL, FALSE, FALSE, NULL);
    HWAVEOUT h;
    if (waveOutOpen(&h, WAVE_MAPPER, &wf, (DWORD_PTR)done, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        fprintf(stderr, "audio: no output device, playing nothing\n");
        return;
    }
    static int16_t pcm[OUT_NBUF][OUT_BUF * 2];
    WAVEHDR hdr[OUT_NBUF];
    memset(hdr, 0, sizeof hdr);
    for (int i = 0; i < OUT_NBUF; i++) {
        hdr[i].lpData = (LPSTR)pcm[i];
        hdr[i].dwBufferLength = OUT_BUF * 4;
        waveOutPrepareHeader(h, &hdr[i], sizeof hdr[i]);
        waveOutWrite(h, &hdr[i], sizeof hdr[i]);   /* starts on silence */
    }
    for (;;) {
        WaitForSingleObject(done, INFINITE);
        for (int i = 0; i < OUT_NBUF; i++) {
            if (!(hdr[i].dwFlags & WHDR_DONE)) continue;
            take(pcm[i]);
            waveOutWrite(h, &hdr[i], sizeof hdr[i]);
        }
    }
}
#endif

#ifdef PERSONA_BAISER
static void sdl_fill(int16_t *pcm, int frames) { (void)frames; take(pcm); }   /* frames is OUT_BUF */
#endif

/* ---- the game side ---- */

static channel *chan(uint32_t ch) { return ch < CHANNELS ? &g_ch[ch] : NULL; }

static void hle_ChReserve(void) {          /* (channel or -1, samples, format) */
    int32_t ch = (int32_t)psp_arg(0);
    for (int i = 0; ch < 0 && i < CHANNELS; i++) if (!g_ch[i].reserved) ch = i;
    if (ch < 0 || ch >= CHANNELS || g_ch[ch].reserved) { psp_ret(0x80260002); return; }   /* no channel */
    g_ch[ch].reserved = 1;
    g_ch[ch].samples = psp_arg(1);
    g_ch[ch].format = psp_arg(2);
    g_ch[ch].cursor = 0;
    psp_ret((uint32_t)ch);
}

static void hle_ChRelease(void) {
    channel *c = chan(psp_arg(0));
    if (!c) { psp_ret(0x80260003); return; }   /* invalid channel */
    c->reserved = 0;
    psp_ret(0);
}

static void hle_SetChannelDataLen(void) {
    channel *c = chan(psp_arg(0));
    if (!c) { psp_ret(0x80260003); return; }
    c->samples = psp_arg(1);
    psp_ret(0);
}

static void hle_ChangeChannelConfig(void) {
    channel *c = chan(psp_arg(0));
    if (!c) { psp_ret(0x80260003); return; }
    c->format = psp_arg(1);
    psp_ret(0);
}

/* Mix one buffer into the ring; with `block`, wait until the channel is at most
 * one buffer past the latency point. Returns the sample count, as the kernel does. */
static void output(uint32_t ch, uint32_t vl, uint32_t vr, uint32_t buf, int block) {
    channel *c = chan(ch);
    if (!c) { psp_ret(0x80260003); return; }
    uint32_t n = c->samples, stereo = !(c->format & FMT_MONO);
    if (vl > VOL_MAX) vl = VOL_MAX;
    if (vr > VOL_MAX) vr = VOL_MAX;
    if (n != AT3_FRAME) {                          /* the Sas mixer's grains: the sound effects */
        vl = vl * (uint32_t)g_effects / 100;
        vr = vr * (uint32_t)g_effects / 100;
    }
    const int16_t *s = buf ? psp_mem_ptr(buf, n * (stereo ? 4 : 2)) : NULL;
    lock();
    const uint64_t now = now_frames(), ready = now + LATENCY;
    /* A buffer that comes late still goes right after the channel's last one while that place has not been
     * played, so the sound has no gap; after that, or at a start, it goes at the latency point. Headless runs
     * keep to the clock alone, as they must repeat. */
    if (!c->cursor || c->cursor < (psp_clock_fixed() ? ready : g_play > now ? g_play : now)) c->cursor = ready;
    if (s && n <= MIX_SIZE / 4) {
        for (uint32_t i = 0; i < n; i++) {
            int32_t l = stereo ? s[i * 2] : s[i], r = stereo ? s[i * 2 + 1] : s[i];
            int32_t *m = g_mix[(c->cursor + i) & (MIX_SIZE - 1)];
            m[0] += (l * (int32_t)vl) >> 15;
            m[1] += (r * (int32_t)vr) >> 15;
        }
    }
    unlock();
    c->cursor += n;
    while (block && c->cursor > now_frames() + LATENCY + n) psp_threadman_yield();
    psp_ret(n);
}

static void hle_OutputBlocking(void)       { output(psp_arg(0), psp_arg(1), psp_arg(1), psp_arg(2), 1); }
static void hle_OutputPannedBlocking(void) { output(psp_arg(0), psp_arg(1), psp_arg(2), psp_arg(3), 1); }
static void hle_OutputPanned(void)         { output(psp_arg(0), psp_arg(1), psp_arg(2), psp_arg(3), 0); }

/* Samples still queued past the latency point: 0 means "ready for more". */
static void hle_GetChannelRestLength(void) {
    channel *c = chan(psp_arg(0));
    if (!c) { psp_ret(0x80260003); return; }
    uint64_t ready = now_frames() + LATENCY;
    psp_ret(c->cursor > ready ? (uint32_t)(c->cursor - ready) : 0);
}

static void hle_ok(void) { psp_ret(0); }

/* Stands in for the Sas mixer's reverb: adds nothing, so the effects play dry. */
static void no_echo(const int16_t *send, int16_t *mix, int frames, int rate) {
    (void)send; (void)mix; (void)frames; (void)rate;
}

/* `speakers`: play through the default device (window mode). PERSONA_AUDIO_WAV
 * writes the mix to a file instead, which also works headless. The music's and the
 * movies' volumes are applied where they are decoded (atrac_persona.c, mpeg_persona.c). */
void persona_audio_register(int speakers) {
    g_master = host_volume("PERSONA_MASTER_VOLUME");
    g_effects = host_volume("PERSONA_EFFECTS_VOLUME");
    const char *echo = getenv("PERSONA_ECHO"), *large = getenv("PERSONA_AUDIO_LARGE_BUFFER");
    if (echo && *echo && !atoi(echo)) psp_sas_set_effect(no_echo);
    if (large && atoi(large)) g_ahead = OUT_NBUF + 1 + 8;           /* about 151 ms instead of 58 */
    g_t0_us = host_us();
    psp_hle_register(0x5EC81C55, "sceAudio", "sceAudioChReserve",            hle_ChReserve);
    psp_hle_register(0x6FC46853, "sceAudio", "sceAudioChRelease",            hle_ChRelease);
    psp_hle_register(0x136CAF51, "sceAudio", "sceAudioOutputBlocking",       hle_OutputBlocking);
    psp_hle_register(0x13F592BC, "sceAudio", "sceAudioOutputPannedBlocking", hle_OutputPannedBlocking);
    psp_hle_register(0xE2D56B2D, "sceAudio", "sceAudioOutputPanned",         hle_OutputPanned);
    psp_hle_register(0xB011922F, "sceAudio", "sceAudioGetChannelRestLength", hle_GetChannelRestLength);
    psp_hle_register(0xCB2E439E, "sceAudio", "sceAudioSetChannelDataLen",    hle_SetChannelDataLen);
    psp_hle_register(0x95FD0C2D, "sceAudio", "sceAudioChangeChannelConfig",  hle_ChangeChannelConfig);
    psp_hle_register(0xB7E1D8E7, "sceAudio", "sceAudioChangeChannelVolume",  hle_ok);
    const char *wav = getenv("PERSONA_AUDIO_WAV");
    if (wav && *wav) {
        wav_open(wav);
        if (g_wav) host_thread(wav_thread, 0);
    } else if (speakers) {
#ifdef PERSONA_BAISER
        if (bpr_audio_start(RATE, OUT_BUF, sdl_fill) == 0) return;   /* SDL3 */
#endif
#ifdef _WIN32
        host_thread(device_thread, 0);                                /* waveOut */
#endif
    }
}
