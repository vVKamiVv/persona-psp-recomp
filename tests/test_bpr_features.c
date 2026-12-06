/* The GPU renderer against psprecomp's software rasterizer on GE features
 * Persona's scenes don't reach: the colour test, the game's mip levels and
 * texture projection, which the GPU draws, and stencil, a logic op and a
 * partial write mask, which the software draws a primitive at a time while the
 * GPU draws the rest, and a frame that paints over only part of the last one,
 * drawn again from the picture before (BPR_REDRAW_CHECK); then the doubled-alpha
 * blend factors and strict depth tests between near-equal depths. One frame each; run
 * with BPR_CHECK=1 and BPR_CHECK_DIR,
 * the renderer compares the two pictures at each present and writes the pair
 * of any frame that differs there; a frame fails on a pixel off by more than 8
 * (beyond its allowance) or a mean difference over 0.1, and the run fails on a
 * blend approximated, a texture not drawn or a primitive in software no frame
 * asks for. Skipped without a GPU. */

#include "bpr/bpr.h"
#include "psprecomp/mem.h"
#include "psprecomp/render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FB     0x04000000u
#define TEX    0x08900000u
#define FRAMES 8
#define ZBUF   0x04088000u

/* Pixels off by more than 8 in a channel each frame may have: texture
 * projection's u / q lands a float either side of a texel edge on a few dozen
 * (frame 2); every other frame none. */
static const int ALLOW_OFF[FRAMES] = { 0, 0, 100, 0, 0, 0, 0, 0 };

/* The pair the renderer wrote for frame f: the pixels off by more than 8 in a
 * channel, and the mean difference per channel in *mad; -1 if unreadable. */
static int compare_pair(const char *dir, int f, double *mad) {
    static unsigned char px[2][480 * 272 * 3];
    for (int i = 0; i < 2; i++) {
        char path[600];
        snprintf(path, sizeof path, "%s/f%06d_%s.ppm", dir, f, i ? "sw" : "gpu");
        FILE *fp = fopen(path, "rb");
        int w = 0, h = 0;
        const int ok = fp && fscanf(fp, "P6 %d %d 255", &w, &h) == 2 && w == 480 && h == 272 && fgetc(fp) == '\n' &&
                       fread(px[i], 1, sizeof px[i], fp) == sizeof px[i];
        if (fp) fclose(fp);
        if (!ok) return -1;
    }
    long long sum = 0;
    int off = 0;
    for (int i = 0; i < 480 * 272; i++) {
        int worst = 0;
        for (int c = 0; c < 3; c++) {
            const int d = abs(px[0][i * 3 + c] - px[1][i * 3 + c]);
            sum += d;
            if (d > worst) worst = d;
        }
        off += worst > 8;
    }
    *mad = (double)sum / (480.0 * 272.0 * 3.0);
    return off;
}

static psp_draw_state base(void) {
    psp_draw_state st;
    memset(&st, 0, sizeof st);
    st.gouraud = 1;
    st.sc_x1 = 479;
    st.sc_y1 = 271;
    st.maxz = 65535;
    return st;
}

static psp_vertex vx(int x, int y, float u, float v, uint32_t rgba) {
    psp_vertex p;
    memset(&p, 0, sizeof p);
    p.x = x * 16;
    p.y = y * 16;
    p.u = u;
    p.v = v;
    p.rgba = rgba;
    p.fog = 1.0f;
    p.q = 1.0f;
    return p;
}

static void sprite(const psp_draw_state *st, int x0, int y0, int x1, int y1, float u0, float v0, float u1, float v1,
                   uint32_t rgba) {
    const psp_vertex v[2] = { vx(x0, y0, u0, v0, rgba), vx(x1, y1, u1, v1, rgba) };
    bpr_backend.draw(PSP_PRIM_SPRITES, v, 2, st);
}

static void clear(uint32_t rgba) {
    psp_draw_state st = base();
    st.clear = st.clear_color = st.clear_alpha = 1;
    sprite(&st, 0, 0, 480, 272, 0, 0, 0, 0, rgba);
}

/* A w x h 8888 level: 4-texel checks of two colours. */
static void put_level(uint32_t addr, int w, int h, uint32_t a, uint32_t b) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) psp_write32(addr + (uint32_t)(y * w + x) * 4, ((x >> 2) ^ (y >> 2)) & 1 ? a : b);
}

/* A 32 x 32 texture with three levels after it, `levels` of them in use. */
static psp_draw_state textured(int levels) {
    psp_draw_state st = base();
    st.tex_enable = 1;
    st.tex_addr = TEX;
    st.tex_bw = st.tex_w = st.tex_h = 32;
    st.tex_fmt = PSP_TPSM_8888;
    st.tex_func = 3;                    /* replace */
    st.tex_alpha = 1;
    st.tex_levels = levels;
    uint32_t a = TEX;
    for (int l = 0; l <= 3; l++) {
        st.tex_mip_addr[l] = a;
        st.tex_mip_bw[l] = st.tex_mip_w[l] = st.tex_mip_h[l] = 32 >> l;
        a += (uint32_t)(32 >> l) * (uint32_t)(32 >> l) * 4;
    }
    return st;
}

int main(void) {
    const char *dir = getenv("BPR_CHECK_DIR");
    if (!getenv("BPR_CHECK") || !dir) { fprintf(stderr, "test_bpr_features: wants BPR_CHECK and BPR_CHECK_DIR\n"); return 1; }
    char path[600];
    for (int f = 0; f < FRAMES; f++) {      /* an earlier run's pairs */
        snprintf(path, sizeof path, "%s/f%06d_gpu.ppm", dir, f);
        remove(path);
        snprintf(path, sizeof path, "%s/f%06d_sw.ppm", dir, f);
        remove(path);
    }
    char log[600];                          /* the renderer's report, read back at the end */
    snprintf(log, sizeof log, "%s/test_bpr_features.log", dir);
    if (!freopen(log, "w", stderr)) return 1;
    if (psp_mem_init() != 0) return 1;
    if (bpr_backend.init(480, 272) != 0) { printf("test_bpr_features: no GPU, skipped\n"); return 0; }
    psp_render_use(&bpr_backend);
    static const uint32_t colours[4][2] = { { 0xFF0000FF, 0xFF00FFFF }, { 0xFF00FF00, 0xFFFFFF00 },
                                            { 0xFFFF0000, 0xFFFF00FF }, { 0xFFFFFFFF, 0xFF808080 } };
    psp_draw_state st = textured(3);
    for (int l = 0; l <= 3; l++) put_level(st.tex_mip_addr[l], 32 >> l, 32 >> l, colours[l][0], colours[l][1]);

    /* 0: the colour test: all but red, then nothing at all. */
    bpr_backend.set_target(FB, 512, 3);
    clear(0xFF404040);
    st = textured(0);
    st.ctest = 1;
    st.ctest_func = 3;
    st.ctest_ref = 0x0000FF;
    st.ctest_mask = 0xFFFFFF;
    sprite(&st, 10, 10, 330, 250, 0, 0, 32, 32, 0xFFFFFFFF);
    st.ctest_func = 0;
    sprite(&st, 340, 10, 470, 250, 0, 0, 32, 32, 0xFFFFFFFF);
    bpr_backend.present(FB, 512, 3);

    /* 1: the game's levels, one and two at a time, in sprites shrinking the texture 1.5 to 12 times. */
    clear(0xFF404040);
    st = textured(3);
    static const float shrink[5] = { 1.5f, 2.5f, 3.2f, 6.0f, 12.0f };
    for (int i = 0; i < 5; i++) {
        st.tex_mip_linear = i & 1;
        sprite(&st, 10, 10 + i * 52, 470, 58 + i * 52, 0, 0, 460 * shrink[i], 48 * shrink[i], 0xFFFFFFFF);
    }
    bpr_backend.present(FB, 512, 3);

    /* 2: texture projection: u and v over q, in two triangles of different q. */
    clear(0xFF404040);
    st = textured(0);
    st.tex_proj = 1;
    psp_vertex t[6] = { vx(20, 20, 0, 0, ~0u), vx(460, 20, 64, 0, ~0u), vx(20, 250, 0, 48, ~0u),
                        vx(460, 20, 64, 0, ~0u), vx(460, 250, 64, 48, ~0u), vx(20, 250, 0, 48, ~0u) };
    static const float q[6] = { 1.0f, 2.0f, 0.5f, 2.0f, 3.0f, 0.5f };
    for (int i = 0; i < 6; i++) { t[i].q = q[i]; t[i].u *= q[i]; t[i].v *= q[i]; }
    bpr_backend.draw(PSP_PRIM_TRIANGLES, t, 6, &st);
    bpr_backend.present(FB, 512, 3);

    /* 3: stencil, a logic op and a partial write mask among GPU draws. */
    clear(0xFF404040);
    st = textured(0);
    sprite(&st, 0, 0, 480, 272, 0, 0, 64, 32, 0xFFFFFFFF);
    psp_draw_state s = base();
    s.stest = 1;
    s.stest_func = 1;                   /* always */
    s.sop_zpass = 2;                    /* replace */
    s.stest_ref = 0x80;
    s.stest_mask = 0xFF;
    sprite(&s, 20, 20, 160, 250, 0, 0, 0, 0, 0xFF30C0F0);
    s = base();
    s.logic = 1;
    s.logic_op = 6;                     /* xor */
    sprite(&s, 170, 20, 310, 250, 0, 0, 0, 0, 0xFFFFFFFF);
    s = base();
    s.write_mask = 0x00F0F0F0;          /* the high four bits of each channel kept */
    sprite(&s, 320, 20, 460, 250, 0, 0, 0, 0, 0xFF0F0F0F);
    sprite(&st, 100, 100, 380, 180, 0, 0, 32, 16, 0xFFFFFFFF);    /* the GPU again, over all three */
    bpr_backend.present(FB, 512, 3);

    /* 4, 5: a frame that paints over only part of the last one, as a game that doesn't
     * clear: BPR_REDRAW_CHECK draws it again, from the picture before, against the game's. */
    clear(0xFF204060);
    sprite(&st, 0, 0, 480, 272, 0, 0, 64, 32, 0xFFFFFFFF);
    bpr_backend.present(FB, 512, 3);
    s = base();
    sprite(&s, 200, 60, 300, 200, 0, 0, 0, 0, 0xFF00C0FF);
    bpr_backend.present(FB, 512, 3);

    /* 6: the doubled-alpha blend factors (2 * As, 1 - 2 * As on either side; 2 * Ad
     * and 1 - 2 * Ad, which the software draws), over bands of destination alpha. */
    for (int b = 0; b < 4; b++) {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = 1;
        static const uint32_t band[4] = { 0x00402010, 0x50103060, 0xA0606020, 0xFF204080 };
        sprite(&c, 0, b * 68, 480, b * 68 + 68, 0, 0, 0, 0, band[b]);
    }
    static const int factors[6][3] = { { 6, 7, 0 }, { 2, 6, 0 }, { 6, 0, 0 }, { 8, 9, 0 }, { 7, 1, 1 }, { 4, 7, 0 } };
    for (int i = 0; i < 6; i++) {
        s = base();
        s.blend = 1;
        s.blend_src = factors[i][0];
        s.blend_dst = factors[i][1];
        s.blend_op = factors[i][2];
        const int x0 = 4 + i * 79, x1 = x0 + 75;
        const psp_vertex q4[4] = { vx(x0, 0, 0, 0, 0x003080F0), vx(x1, 0, 0, 0, 0xFF3080F0),
                                   vx(x0, 272, 0, 0, 0x00F08030), vx(x1, 272, 0, 0, 0xFFF08030) };
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, q4, 4, &s);
    }
    bpr_backend.present(FB, 512, 3);

    /* 7: strict depth tests between near-equal depths: a grid of quads, then the same
     * grid split the other way a third of a unit nearer (less, top) and farther
     * (greater, bottom). Each pixel's depth lies at least 0.0375 from a rounding step,
     * so the software's rounding decides every one. */
    {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZBUF;
        c.zbw = 512;
        sprite(&c, 0, 0, 480, 272, 0, 0, 0, 0, 0xFF000000);
        for (int pass = 0; pass < 2; pass++) {
            psp_draw_state d = c;
            d.clear = d.clear_color = d.clear_alpha = d.clear_depth = 0;
            d.ztest = d.zwrite = 1;
            const uint32_t col = pass ? 0xFF00FFFF : 0xFF804020;
            for (int gy = 0; gy < 272; gy += 34)
                for (int gx = 0; gx < 480; gx += 40) {
                    psp_vertex g[4] = { vx(gx, gy, 0, 0, col), vx(gx + 40, gy, 0, 0, col),
                                        vx(gx, gy + 34, 0, 0, col), vx(gx + 40, gy + 34, 0, 0, col) };
                    const float off = !pass ? 0.0f : gy < 136 ? -0.3f : 0.3f;
                    d.zfunc = !pass ? 1 : gy < 136 ? 4 : 6;     /* always, less, greater */
                    for (int k = 0; k < 4; k++) g[k].z = 1000.0f + 37.3f * (float)(gx + 40 * (k & 1)) +
                                                         11.7f * (float)(gy + 34 * (k >> 1)) + off;
                    if (pass) {
                        const psp_vertex h[6] = { g[0], g[1], g[3], g[0], g[3], g[2] };
                        bpr_backend.draw(PSP_PRIM_TRIANGLES, h, 6, &d);
                    } else {
                        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, g, 4, &d);
                    }
                }
        }
    }
    bpr_backend.present(FB, 512, 3);
    bpr_backend_report();

    /* The renderer writes the pair of every frame that differs at all (BPR_CHECK_MIN=0). */
    int failures = 0;
    for (int f = 0; f < FRAMES; f++) {
        snprintf(path, sizeof path, "%s/f%06d_gpu.ppm", dir, f);
        FILE *fp = fopen(path, "rb");
        if (!fp) continue;
        fclose(fp);
        double mad = 0;
        const int off = compare_pair(dir, f, &mad);
        if (off < 0 || off > ALLOW_OFF[f] || mad > 0.1) {
            printf("FAIL frame %d: %d pixels off by more than 8 (%d allowed), mean %.3f (%s)\n", f, off, ALLOW_OFF[f],
                   mad, path);
            failures++;
        }
    }
    bpr_backend.shutdown();
    /* The redraws: none different from the game's frame, and the partial one drawn again. */
    fflush(stderr);
    FILE *lf = fopen(log, "rb");
    char line[1024];
    int from_before = 0, counted = 0;
    while (lf && fgets(line, sizeof line, lf)) {
        const char *m = strstr(line, "drawn again: mad ");
        if (m && atof(m + 17) > 0) { printf("FAIL a redraw differs: %s", line); failures++; }
        /* What the GPU didn't draw as the software does: no texture left out, no blend approximated,
         * and in software only frame 3's three primitives and frame 6's 2 * Ad strip. */
        unsigned long long untextured, inexact, soft;
        if ((m = strstr(line, "not drawn: ")) != NULL &&
            sscanf(m, "not drawn: %llu textures; %llu blends approximated; %llu primitives", &untextured, &inexact,
                   &soft) == 3) {
            counted = 1;
            if (untextured || inexact || soft != 4) {
                printf("FAIL %llu textures not drawn, %llu blends approximated, %llu primitives in software "
                       "(want 0, 0, 4)\n", untextured, inexact, soft);
                failures++;
            }
        }
        if ((m = strstr(line, " drawn again from the picture before")) != NULL) {
            while (m > line && m[-1] >= '0' && m[-1] <= '9') m--;
            from_before = atoi(m);
        }
    }
    if (lf) fclose(lf);
    if (!counted) { printf("FAIL the renderer's report is missing\n"); failures++; }
    if (from_before < 1) { printf("FAIL the partial frame was not drawn again from the picture before\n"); failures++; }
    printf("test_bpr_features: %d failures in %d frames\n", failures, FRAMES);
    return failures != 0;
}
