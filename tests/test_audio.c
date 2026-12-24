/* The sound output's mixing (src/audio_persona.c) without a device or a thread: the volumes, a buffer that comes
 * late, and what is left in the ring where playback skips ahead. */
#include "../src/audio_persona.c"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define BUF   0x09000000u
#define LARGE (OUT_NBUF + 1 + 8)
static int16_t pcm[OUT_BUF * 2];

/* Sets the output clock to `frames`. It runs on from there: the checks leave it about 90 ms or more. */
static void at(uint64_t frames) { g_t0_us = host_us() - frames * 1000000u / RATE; }

static void fresh(uint32_t samples) {
    memset(g_mix, 0, sizeof g_mix);
    memset(g_ch, 0, sizeof g_ch);
    g_ch[0].reserved = 1;
    g_ch[0].samples = samples;
    g_play = 0;
    g_master = g_effects = 100;
    g_ahead = LARGE;
    for (uint32_t i = 0; i < samples * 2; i++) psp_write16(BUF + i * 2, (uint16_t)(int16_t)-10000);
}

/* Plays one buffer of -10000 and returns what is heard at its start. */
static int heard(uint32_t samples, int master, int effects) {
    fresh(samples);
    g_master = master;
    g_effects = effects;
    at(RATE);
    output(0, VOL_MAX, VOL_MAX, BUF, 0);
    g_play = g_ch[0].cursor - samples;
    at(g_play - 6000);
    take(pcm);
    return pcm[0];
}

int main(void) {
    psp_mem_init();
    CHECK(heard(256, 100, 100) == -10000);
    CHECK(heard(256, 100, 50) == -5000);
    CHECK(heard(AT3_FRAME, 100, 50) == -10000);      /* music and movies aren't effects */
    CHECK(heard(AT3_FRAME, 25, 100) == -2500);
    CHECK(heard(256, 0, 100) == 0 && heard(256, 100, 0) == 0);

    /* A buffer that comes 60 ms late still follows the last without a gap... */
    fresh(256);
    at(RATE);
    output(0, VOL_MAX, VOL_MAX, BUF, 0);
    const uint64_t end = g_ch[0].cursor;
    at(RATE + 2646);
    output(0, VOL_MAX, VOL_MAX, BUF, 0);
    CHECK(g_ch[0].cursor == end + 256);
    /* ...but once that place has been played, it starts anew at the latency point. */
    g_play = end + 257;
    output(0, VOL_MAX, VOL_MAX, BUF, 0);
    CHECK(g_ch[0].cursor >= RATE + 2646 + LATENCY + 256);
    /* The same with playback running: the next place is 100 frames ahead of what is played, then 1 behind it. */
    for (int late = 0; late < 2; late++) {
        fresh(256);
        at(RATE);
        g_play = RATE + 5000;
        const uint64_t next = g_ch[0].cursor = late ? g_play - 1 : g_play + 100;
        output(0, VOL_MAX, VOL_MAX, BUF, 0);
        CHECK(late ? g_ch[0].cursor >= RATE + LATENCY + 256 : g_ch[0].cursor == next + 256);
    }
    /* A channel's first buffer is heard at the latency point, also when the clock has only just started. */
    fresh(256);
    at(0);
    output(0, VOL_MAX, VOL_MAX, BUF, 0);
    CHECK(g_ch[0].cursor >= LATENCY + 256);

    /* Playback that fell behind skips ahead, and leaves nothing behind to sound a ring's length later. */
    for (int lap = 0; lap < 2; lap++) {
        fresh(256);
        for (uint32_t i = 0; i < MIX_SIZE; i++) g_mix[i][0] = 1;
        g_play = 1000;
        at(lap ? 10 * MIX_SIZE : 1000 + 20000);
        take(pcm);
        uint32_t left = 0;
        for (uint32_t i = 0; i < MIX_SIZE; i++) left += g_mix[i][0] != 0;
        CHECK(lap ? left == 0 : left == MIX_SIZE - (uint32_t)(g_play - 1000));
    }

    /* Playback far ahead of the clock goes back to it, and clears nothing. */
    fresh(256);
    for (uint32_t i = 0; i < MIX_SIZE; i++) g_mix[i][0] = 1;
    g_play = 40000;
    at(0);
    take(pcm);
    uint32_t left = 0;
    for (uint32_t i = 0; i < MIX_SIZE; i++) left += g_mix[i][0] != 0;
    CHECK(g_play < 40000 && left == MIX_SIZE - OUT_BUF);

    if (!failures) puts("audio: ok");
    return failures != 0;
}
