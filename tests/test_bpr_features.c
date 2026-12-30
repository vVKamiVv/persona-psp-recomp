/* The GPU renderer against psprecomp's software rasterizer on GE features
 * Persona's scenes don't reach: the colour test, the game's mip levels and
 * texture projection, stencil, a logic op and a partial write mask among other
 * draws, and a frame that paints over only part of the last one, drawn again
 * from the picture before (BPR_REDRAW_CHECK); then the doubled-alpha blend
 * factors, strict depth tests between near-equal depths, every texture format,
 * the 16-bit framebuffers, every blend op, the texture functions, lines, points
 * and partial clears, transformed primitives, a target drawn as a texture,
 * targets 512 and 1024 rows tall, the stencil from triangles that overlap each
 * other, depth and a palette the GPU drew read back, mip levels of their own
 * sizes, slope mode, q <= 0 and a target drawn past its stride.
 * One frame each. Run with BPR_CHECK=1 and BPR_CHECK_DIR, the renderer compares
 * the two pictures at each present and writes the pair of any frame that
 * differs; a frame fails on any pixel that differs, and the run on a texture not
 * drawn or a primitive left to the software. Without
 * BPR_CHECK the GPU draws alone and VRAM read back must hash as the software's
 * did (BPR_FEATURES_READS). BPR_FEATURES_OPTIONS=scale,msaa draws larger or with
 * MSAA, where edges can't be the software's: a frame fails on a mean over 8, and
 * the copy-backs past 100,000 pixels unlike the software's. Skipped without a GPU. */

#include "bpr/bpr.h"
#include "psprecomp/mem.h"
#include "psprecomp/render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FB     0x04000000u
#define TEX    0x08900000u
#define TEXF   0x08910000u      /* frame 8's textures, 0x2000 apart */
#define TEXM   0x08940000u      /* frame 21's levels, 0x1000 apart */
#define FRAMES 26
/* primitives left to the software: none from BaiserPortableRenderer 0.2.0; 0.1.x leaves frames 23 and 25's */
#define SOFT   (strncmp(BPR_VERSION, "0.1.", 4) == 0 ? 2 : 0)
#define ZBUF   0x04088000u
#define FB16   0x04100000u      /* the 16-bit framebuffers */
#define RTT    0x04150000u      /* a target drawn as a texture */
#define PAL    0x041C0000u      /* a palette drawn as a 256 x 1 target */
#define TALL   0x04100000u      /* a 512 x 512 8888 target: VRAM's last megabyte */
#define DEEP   0x04180000u      /* a 256 x 1024 565 target: VRAM's last 512 KB, a target of its own */
#define ZDEEP  0x04080000u      /* its depth, 256 wide (over FB's last rows and ZBUF) */

/* Every frame is the software's to the bit: the renderer takes the software's barycentrics,
 * sprite sums and divisions at the PSP's size, so a frame that differs at all fails. */

/* The pair the renderer wrote for frame f: the pixels that differ, those off by more than 8
 * in a channel in *far, and the mean difference per channel in *mad; -1 if unreadable. */
static int compare_pair(const char *dir, int f, int *far, double *mad) {
    static unsigned char px[2][1024 * 1024 * 3];   /* a target's stride by its rows */
    int w[2] = { 0, 0 }, h[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        char path[600];
        snprintf(path, sizeof path, "%s/f%06d_%s.ppm", dir, f, i ? "sw" : "gpu");
        FILE *fp = fopen(path, "rb");
        const int ok = fp && fscanf(fp, "P6 %d %d 255", &w[i], &h[i]) == 2 && w[i] > 0 && h[i] > 0 &&
                       w[i] <= 1024 && h[i] <= 1024 && fgetc(fp) == '\n' &&
                       fread(px[i], 3, (size_t)w[i] * h[i], fp) == (size_t)w[i] * h[i];
        if (fp) fclose(fp);
        if (!ok) return -1;
    }
    if (w[0] != w[1] || h[0] != h[1]) return -1;
    long long sum = 0;
    int off = 0;
    *far = 0;
    for (int i = 0; i < w[0] * h[0]; i++) {
        int worst = 0;
        for (int c = 0; c < 3; c++) {
            const int d = abs(px[0][i * 3 + c] - px[1][i * 3 + c]);
            sum += d;
            if (d > worst) worst = d;
        }
        off += worst > 0;
        *far += worst > 8;
    }
    *mad = (double)sum / ((double)w[0] * h[0] * 3.0);
    return off;
}

/* VRAM the test reads back itself after some frames, hashed (FNV-1a): under BPR_CHECK the
 * software's bytes, recorded in BPR_FEATURES_READS; drawn by the GPU alone (no BPR_CHECK), the
 * bytes the renderer copied back, which must be the same. */
static uint64_t g_hash[16];
static int g_nhash;
static void read_back(uint32_t addr, uint32_t size) {
    psp_render_vram_access(addr, size, 0);
    const uint8_t *p = psp_mem_ptr(addr, size);
    uint64_t h = 0xCBF29CE484222325ull;
    for (uint32_t i = 0; p && i < size; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    if (g_nhash < 16) g_hash[g_nhash++] = h;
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

/* A quad as a strip, its colour running from `left` to `right`, u and v over 32 x 32 texels. */
static void quad(const psp_draw_state *st, int x0, int y0, int x1, int y1, uint32_t left, uint32_t right) {
    const psp_vertex v[4] = { vx(x0, y0, 0, 0, left), vx(x1, y0, 32, 0, right), vx(x0, y1, 0, 32, left),
                              vx(x1, y1, 32, 32, right) };
    bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, v, 4, st);
}

/* PSP's usual dither matrix. */
static void dithered(psp_draw_state *st) {
    static const int8_t m[16] = { -4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2 };
    st->dither = 1;
    memcpy(st->dither_matrix, m, sizeof m);
}

/* Noise: any bytes are a texture in every format. */
static void noise(uint8_t *p, int n, uint32_t seed) {
    for (int i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        p[i] = (uint8_t)(seed >> 24);
    }
}

/* Frame 8's textures: format, swizzled, CLUT format (the indexed ones read 256 entries). */
static const int FMTS[14][3] = { { PSP_TPSM_565, 0, 0 }, { PSP_TPSM_5551, 0, 0 }, { PSP_TPSM_4444, 0, 0 },
                                 { PSP_TPSM_8888, 0, 0 }, { PSP_TPSM_T4, 0, 3 }, { PSP_TPSM_T8, 0, 3 },
                                 { PSP_TPSM_T16, 0, 3 }, { PSP_TPSM_T32, 0, 3 }, { PSP_TPSM_DXT1, 0, 0 },
                                 { PSP_TPSM_DXT3, 0, 0 }, { PSP_TPSM_DXT5, 0, 0 }, { PSP_TPSM_8888, 1, 0 },
                                 { PSP_TPSM_T8, 1, 3 }, { PSP_TPSM_T8, 0, 1 } };
static uint8_t g_clut[1024];

/* Frame 8's texture i, 32 x 32 texels, drawn as it is (replace, its alpha). */
static psp_draw_state ftex(int i) {
    psp_draw_state st = base();
    st.tex_enable = 1;
    st.tex_addr = TEXF + (uint32_t)i * 0x2000;
    st.tex_bw = st.tex_w = st.tex_h = 32;
    st.tex_fmt = FMTS[i][0];
    st.tex_swizzle = FMTS[i][1];
    st.tex_func = 3;
    st.tex_alpha = 1;
    st.clut = g_clut;
    st.clut_fmt = FMTS[i][2];
    st.clut_mask = 0xFF;
    st.clut_max_bytes = sizeof g_clut;  /* as the GE's CLOAD of the whole palette sets it: the renderer keys palettes by it */
    return st;
}

/* A transformed vertex at (x, y) on screen (-1..1) and depth w, through world and view
 * identity and a projection whose clip w is the model z and whose depth is 0.2 + 0.9 / w
 * (past the depth range nearer than w = 1.1); fog runs from 1 at w = 1.2 to 0 at 4. The
 * renderer's redraws transform model space again, so it is filled in. */
static const psp_xform XF = {
    .world = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 }, .view = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 },
    .proj = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.2f, 1, 0, 0, 0.9f, 0 },
    .xscale = 240, .yscale = -136, .zscale = 32000, .xpos = 240, .ypos = 136, .zpos = 32768,
    .fog_end = -4.0f, .fog_slope = -1.0f / 2.8f };
static psp_vertex xv(float x, float y, float w, float u, float v, uint32_t rgba) {
    psp_vertex p;
    memset(&p, 0, sizeof p);
    p.pos[0] = x * w;
    p.pos[1] = y * w;
    p.pos[2] = w;
    p.clip[0] = p.pos[0];
    p.clip[1] = p.pos[1];
    p.clip[2] = 0.2f * w + 0.9f;
    p.clip[3] = w;
    p.behind = !psp_project(&XF, p.clip, &p);
    p.w = w;
    p.u = u;
    p.v = v;
    p.rgba = rgba;
    p.fog = psp_fog(&XF, w);
    p.q = 1.0f;
    return p;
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
    const char *dir = getenv("BPR_CHECK_DIR"), *reads = getenv("BPR_FEATURES_READS");
    const int written = !getenv("BPR_CHECK");   /* the GPU alone: its copy-backs written to VRAM */
    const char *opts = getenv("BPR_FEATURES_OPTIONS");
    int scale = 1, msaa = 1;
    if (opts && sscanf(opts, "%d,%d", &scale, &msaa) != 2) { fprintf(stderr, "test_bpr_features: options scale,msaa\n"); return 1; }
    const int approx = scale != 1 || msaa != 1;     /* edges not the software's: within a tolerance */
    if (!dir || !reads) { fprintf(stderr, "test_bpr_features: wants BPR_CHECK_DIR and BPR_FEATURES_READS\n"); return 1; }
    char path[600];
    for (int f = 0; !written && f < FRAMES; f++) {      /* an earlier run's pairs */
        snprintf(path, sizeof path, "%s/f%06d_gpu.ppm", dir, f);
        remove(path);
        snprintf(path, sizeof path, "%s/f%06d_sw.ppm", dir, f);
        remove(path);
    }
    char log[600];                          /* the renderer's report, read back at the end */
    snprintf(log, sizeof log, "%s/test_bpr_features%s.log", dir, written ? "_written" : "");
    if (!freopen(log, "w", stderr)) return 1;
    setvbuf(stderr, NULL, _IONBF, 0);       /* what a crash leaves in the log */
    if (psp_mem_init() != 0) return 1;
    bpr_backend_options(scale, msaa, 0);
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
     * and 1 - 2 * Ad, which the renderer blends in its shader), over bands of destination alpha. */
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

    /* 8: every texture format, swizzled 8888 and T8, and T8 through a 5551 CLUT: 32 x 32
     * texels of noise each, nearest in the top two rows, bilinear in the bottom two. */
    noise(g_clut, sizeof g_clut, 99);
    clear(0xFF404040);
    for (int i = 0; i < 14; i++) {
        psp_draw_state t = ftex(i);
        noise(psp_mem_ptr(t.tex_addr, 0x2000), 0x2000, (uint32_t)i + 1);
        for (int f = 0; f < 2; f++) {
            t.tex_min_linear = t.tex_mag_linear = f;
            const int x = 4 + (i % 7) * 68, y = 4 + (i / 7) * 68 + f * 136;
            sprite(&t, x, y, x + 64, y + 64, 0, 0, 32, 32, 0xFFFFFFFF);
        }
    }
    bpr_backend.present(FB, 512, 3);

    /* 9-11: 565, 5551 and 4444 framebuffers: a dithered gradient, two blends stacked with
     * dither, a blend on the destination's colour with dither, and one on its alpha. */
    for (int fmt = 0; fmt < 3; fmt++) {
        bpr_backend.set_target(FB16, 512, fmt);
        clear(0x80402010);
        psp_draw_state g = base();
        dithered(&g);
        quad(&g, 0, 0, 480, 136, 0xFF000000, 0xFFFFFFFF);
        g.blend = 1;
        g.blend_src = 2;
        g.blend_dst = 3;
        quad(&g, 20, 20, 300, 250, 0x20F08030, 0xE03080F0);
        quad(&g, 160, 60, 460, 200, 0x9020F040, 0x40F02090);
        g.blend_src = 0;                    /* the destination's colour */
        quad(&g, 20, 150, 200, 260, 0x00F0C080, 0xFF80C0F0);
        g.blend_src = 4;                    /* its alpha */
        g.blend_dst = 5;
        quad(&g, 260, 150, 460, 260, 0xFF40F0F0, 0xFFF04040);
        bpr_backend.present(FB16, 512, fmt);
    }
    read_back(FB16, 512 * 272 * 2);
    bpr_backend.set_target(FB, 512, 3);

    /* 12: every blend op, then min and add with two fixed colours, and a blend on the
     * destination's colour with dither, over a gradient. */
    clear(0xFF000000);
    {
        psp_draw_state g = base();
        quad(&g, 0, 0, 480, 272, 0xFF0040FF, 0xFFFF8000);
        static const int ops[9][3] = { { 2, 3, 0 }, { 2, 3, 1 }, { 2, 3, 2 }, { 2, 3, 3 }, { 2, 3, 4 },
                                       { 2, 3, 5 }, { 10, 10, 3 }, { 10, 10, 0 }, { 0, 3, 0 } };
        for (int i = 0; i < 9; i++) {
            g = base();
            g.blend = 1;
            g.blend_src = ops[i][0];
            g.blend_dst = ops[i][1];
            g.blend_op = ops[i][2];
            g.blend_sfix = 0x406080;
            g.blend_dfix = 0x204060;
            if (i == 8) dithered(&g);
            quad(&g, 4 + i * 53, 10, 53 + i * 53, 262, 0x00F0A030, 0xFF30A0F0);
        }
    }
    bpr_backend.present(FB, 512, 3);

    /* 13: the texture functions (columns), without and with texture alpha, then colour
     * doubled (rows), blended by their alpha. */
    clear(0xFF204060);
    for (int fn = 0; fn < 5; fn++)
        for (int r = 0; r < 4; r++) {
            psp_draw_state t = ftex(3);
            t.tex_func = fn;
            t.tex_alpha = r & 1;
            t.tex_double = r >> 1;
            t.tex_env = 0x30A0F0;
            t.blend = 1;
            t.blend_src = 2;
            t.blend_dst = 3;
            quad(&t, 4 + fn * 95, 4 + r * 67, 95 + fn * 95, 67 + r * 67, 0x80FF4020, 0xFF20C0FF);
        }
    bpr_backend.present(FB, 512, 3);

    /* 14: textured lines, a line strip and points; clears of colour alone, of alpha alone
     * (shown by a blend on the destination's alpha) and through a partial write mask. */
    clear(0xFF303030);
    {
        psp_draw_state t = ftex(3);
        t.tex_func = 0;                     /* modulate */
        psp_vertex l[16], ls[10], pt[30];
        for (int i = 0; i < 8; i++) {
            l[2 * i] = vx(20 + i * 20, 20, 0, 0, 0xFF2080FF);
            l[2 * i + 1] = vx(60 + i * 25, 130 - i * 9, 32, 32, 0xFFFF8020);
        }
        for (int i = 0; i < 10; i++) ls[i] = vx(240 + i * 22, i & 1 ? 20 : 130, (float)(i * 3), 16, 0xFF000000 | (uint32_t)i * 0x1A1A1A);
        for (int i = 0; i < 30; i++) pt[i] = vx(20 + (i % 6) * 7, 150 + (i / 6) * 7, (float)i, (float)i, 0xFFFFFFFF);
        bpr_backend.draw(PSP_PRIM_LINES, l, 16, &t);
        bpr_backend.draw(PSP_PRIM_LINE_STRIP, ls, 10, &t);
        bpr_backend.draw(PSP_PRIM_POINTS, pt, 30, &t);
        psp_draw_state c = base();
        c.clear = c.clear_color = 1;
        sprite(&c, 80, 150, 150, 260, 0, 0, 0, 0, 0x00FF8040);
        c.clear_color = 0;
        c.clear_alpha = 1;
        sprite(&c, 170, 150, 300, 260, 0, 0, 0, 0, 0x40FFFFFF);
        c = base();
        c.blend = 1;
        c.blend_src = 4;
        c.blend_dst = 5;
        sprite(&c, 160, 140, 310, 265, 0, 0, 0, 0, 0xFFFFFFFF);
        c = base();
        c.clear = c.clear_color = 1;
        c.write_mask = 0x00F0F0F0;
        sprite(&c, 320, 150, 460, 260, 0, 0, 0, 0, 0xFF0F0F0F);
    }
    bpr_backend.present(FB, 512, 3);

    /* 15: transformed primitives: a textured floor going back in perspective with fog, a
     * triangle crossing it (greater-or-equal) whose near corner goes past the depth range,
     * one cut by MINZ and MAXZ, and one with a corner behind the eye. */
    {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZBUF;
        c.zbw = 512;
        sprite(&c, 0, 0, 480, 272, 0, 0, 0, 0, 0xFF402020);
        psp_draw_state d = ftex(3);
        d.tex_func = 0;
        d.xf = &XF;
        d.zaddr = ZBUF;
        d.zbw = 512;
        d.ztest = d.zwrite = 1;
        d.zfunc = 7;
        d.fog = 1;
        d.fog_color = 0x808080;
        const psp_vertex floor_[4] = { xv(-0.9f, -0.9f, 1.2f, 0, 32, 0xFFFFFFFF), xv(0.9f, -0.9f, 1.2f, 32, 32, 0xFF80FFFF),
                                       xv(-0.5f, 0.9f, 4, 0, 0, 0xFFFFFF80), xv(0.5f, 0.9f, 4, 32, 0, 0xFFFF80FF) };
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, floor_, 4, &d);
        d.tex_enable = d.fog = 0;
        const psp_vertex cross[3] = { xv(-0.8f, 0.0f, 1, 0, 0, 0xFF0000FF), xv(0.8f, 0.2f, 3, 0, 0, 0xFF00FF00),
                                      xv(0.0f, -0.8f, 2, 0, 0, 0xFFFF0000) };
        bpr_backend.draw(PSP_PRIM_TRIANGLES, cross, 3, &d);
        d.zfunc = 1;
        d.minz = 30000;
        d.maxz = 50000;
        const psp_vertex cut[3] = { xv(0.55f, 0.95f, 1.5f, 0, 0, 0xFF00FFFF), xv(0.95f, 0.95f, 8, 0, 0, 0xFFFF00FF),
                                    xv(0.75f, -0.95f, 3, 0, 0, 0xFFFFFF00) };
        bpr_backend.draw(PSP_PRIM_TRIANGLES, cut, 3, &d);
        d.minz = 0;
        d.maxz = 65535;
        const psp_vertex near_[3] = { xv(-0.95f, 0.5f, 2, 0, 0, 0xFF8080FF), xv(-0.4f, 0.9f, 2, 0, 0, 0xFF80FF80),
                                      xv(-0.7f, 0.3f, -1, 0, 0, 0xFFFF8080) };     /* behind the eye */
        bpr_backend.draw(PSP_PRIM_TRIANGLES, near_, 3, &d);
    }
    bpr_backend.present(FB, 512, 3);

    /* 16: render to texture: a pattern drawn into a 256-wide 5551 target and drawn as a
     * texture, then the same VRAM drawn as a 512-wide 8888 target and drawn as that. */
    for (int k = 0; k < 2; k++) {
        bpr_backend.set_target(RTT, k ? 512 : 256, k ? 3 : 1);
        psp_draw_state c = base();
        c.sc_x1 = 255;
        c.sc_y1 = 127;
        c.clear = c.clear_color = c.clear_alpha = 1;
        sprite(&c, 0, 0, 256, 128, 0, 0, 0, 0, 0xFF000000);
        c.clear = c.clear_color = c.clear_alpha = 0;
        quad(&c, 0, 0, 256, 128, k ? 0xFF2040F0 : 0xFFF04020, 0xFF40F020);
        sprite(&c, 40 + k * 60, 30, 120 + k * 60, 100, 0, 0, 0, 0, 0xFFFFFFFF);
        bpr_backend.set_target(FB, 512, 3);
        if (!k) clear(0xFF404040);
        psp_draw_state t = base();
        t.tex_enable = 1;
        t.tex_addr = RTT;
        t.tex_bw = k ? 512 : 256;
        t.tex_w = 256;
        t.tex_h = 128;
        t.tex_fmt = k ? PSP_TPSM_8888 : PSP_TPSM_5551;
        t.tex_func = 3;
        sprite(&t, 10 + k * 230, 60, 230 + k * 230, 170, 0, 0, 256, 128, 0xFFFFFFFF);
    }
    bpr_backend.present(FB, 512, 3);

    read_back(RTT, 512 * 128 * 4);

    /* 17: a 512 x 512 target, past the 480 x 272 a screen shows (shown whole, so the check
     * compares all of it): a gradient, a texture across column 480 and row 272, a fan and
     * lines down the rows below 272. */
    {
        bpr_backend.set_target(TALL, 512, 3);
        psp_draw_state c = base();
        c.sc_x1 = c.sc_y1 = 511;
        c.clear = c.clear_color = c.clear_alpha = 1;
        sprite(&c, 0, 0, 512, 512, 0, 0, 0, 0, 0xFF101010);
        c.clear = c.clear_color = c.clear_alpha = 0;
        quad(&c, 0, 0, 512, 512, 0xFF2060F0, 0xFFF06020);
        psp_draw_state t = ftex(3);
        t.sc_x1 = t.sc_y1 = 511;
        sprite(&t, 400, 231, 512, 512, 0, 0, 64, 128, 0xFFFFFFFF);   /* no row lands on a texel edge */
        const psp_vertex fan[6] = { vx(240, 380, 0, 0, 0xFFFFFFFF), vx(120, 250, 0, 0, 0xFF0000FF), vx(360, 260, 0, 0, 0xFF00FF00),
                                    vx(380, 500, 0, 0, 0xFFFF0000), vx(100, 490, 0, 0, 0xFF00FFFF), vx(120, 250, 0, 0, 0xFFFF00FF) };
        bpr_backend.draw(PSP_PRIM_TRIANGLE_FAN, fan, 6, &c);
        psp_vertex l[8];
        for (int i = 0; i < 4; i++) {
            l[2 * i] = vx(20 + i * 30, 200, 0, 0, 0xFFFFFFFF);
            l[2 * i + 1] = vx(60 + i * 40, 505, 0, 0, 0xFF000000);
        }
        bpr_backend.draw(PSP_PRIM_LINES, l, 8, &c);
        bpr_backend.present(TALL, 512, 3);
        read_back(TALL, 512 * 512 * 4);
        bpr_backend.set_target(FB, 512, 3);
    }

    /* 18: the stencil from triangles of one primitive that overlap each other: counted up
     * where both tests pass, zeroed past 2 where the stencil test fails, inverted where
     * depth fails (behind a wall on the left), each triangle blended with dither over the
     * last; then a blended sprite for each stencil value shows where it ended. */
    {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZBUF;
        c.zbw = 512;
        psp_vertex cv[2] = { vx(0, 0, 0, 0, 0x00303030), vx(480, 272, 0, 0, 0x00303030) };
        cv[0].z = cv[1].z = 40000.0f;
        bpr_backend.draw(PSP_PRIM_SPRITES, cv, 2, &c);
        psp_draw_state w = c;
        w.clear = w.clear_color = w.clear_alpha = w.clear_depth = 0;
        w.ztest = w.zwrite = 1;
        w.zfunc = 1;
        psp_vertex wall[4] = { vx(0, 0, 0, 0, 0xFF402010), vx(240, 0, 0, 0, 0xFF402010), vx(0, 272, 0, 0, 0xFF402010),
                               vx(240, 272, 0, 0, 0xFF402010) };
        for (int k = 0; k < 4; k++) wall[k].z = 20000.0f;
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, wall, 4, &w);
        psp_draw_state s = w;
        s.zwrite = 0;
        s.zfunc = 4;                        /* less: fails behind the wall */
        s.stest = 1;
        s.stest_func = 7;                   /* passes while 2 >= the stencil */
        s.stest_ref = 2;
        s.stest_mask = 0xFF;
        s.sop_fail = 1;                     /* zero */
        s.sop_zfail = 3;                    /* invert */
        s.sop_zpass = 4;                    /* increment */
        s.blend = 1;
        s.blend_src = 2;
        s.blend_dst = 3;
        dithered(&s);
        psp_vertex t[12] = { vx(100, 40, 0, 0, 0x80F04020), vx(400, 60, 0, 0, 0x80F04020), vx(200, 230, 0, 0, 0x80F04020),
                             vx(140, 20, 0, 0, 0x8020F040), vx(380, 200, 0, 0, 0x8020F040), vx(90, 180, 0, 0, 0x8020F040),
                             vx(240, 30, 0, 0, 0x804020F0), vx(300, 250, 0, 0, 0x804020F0), vx(60, 120, 0, 0, 0x804020F0),
                             vx(180, 100, 0, 0, 0x80F0F040), vx(460, 90, 0, 0, 0x80F0F040), vx(330, 260, 0, 0, 0x80F0F040) };
        for (int k = 0; k < 12; k++) t[k].z = 30000.0f;
        bpr_backend.draw(PSP_PRIM_TRIANGLES, t, 12, &s);
        static const uint32_t SHOW[7][2] = { { 0, 0xA0000000 }, { 1, 0xA00000FF }, { 2, 0xA000FF00 }, { 3, 0xA0FF0000 },
                                             { 0xFF, 0xA0FFFF00 }, { 0xFE, 0xA0FF00FF }, { 0xFD, 0xA000FFFF } };
        psp_draw_state v = base();
        v.stest = 1;
        v.stest_func = 2;                   /* equal */
        v.stest_mask = 0xFF;
        v.blend = 1;
        v.blend_src = 2;
        v.blend_dst = 3;
        for (int k = 0; k < 7; k++) {
            v.stest_ref = (int)SHOW[k][0];
            sprite(&v, 0, 0, 480, 272, 0, 0, 0, 0, SHOW[k][1]);
        }
    }
    bpr_backend.present(FB, 512, 3);

    /* 19: depth the GPU wrote, read as a 565 texture through VRAM's linear-depth mirror
     * (0x04600000 on): the renderer builds the texture on the GPU where it can, and with
     * BPR_CHECK also copies the depth back and compares it with the software's (counted
     * in the report). Depths run 64 a pixel from a whole number, so no pixel lies near a rounding step. */
    {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZBUF;
        c.zbw = 512;
        sprite(&c, 0, 0, 480, 272, 0, 0, 0, 0, 0xFF000000);
        psp_draw_state d = c;
        d.clear = d.clear_color = d.clear_alpha = d.clear_depth = 0;
        d.ztest = d.zwrite = 1;
        d.zfunc = 1;
        psp_vertex g[4] = { vx(0, 0, 0, 0, 0xFF204060), vx(480, 0, 0, 0, 0xFF204060), vx(0, 272, 0, 0, 0xFF204060),
                            vx(480, 272, 0, 0, 0xFF204060) };
        g[0].z = g[2].z = 1000.0f;
        g[1].z = g[3].z = 1000.0f + 64.0f * 480.0f;
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, g, 4, &d);
        d.zfunc = 7;                        /* greater or equal */
        psp_vertex h[4] = { vx(100, 60, 0, 0, 0xFF60A020), vx(300, 60, 0, 0, 0xFF60A020), vx(100, 200, 0, 0, 0xFF60A020),
                            vx(300, 200, 0, 0, 0xFF60A020) };
        for (int k = 0; k < 4; k++) h[k].z = 40000.0f;
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, h, 4, &d);
        psp_draw_state t = base();
        t.tex_enable = 1;
        t.tex_addr = 0x04600000u + (ZBUF - FB);
        t.tex_bw = t.tex_w = t.tex_h = 512;
        t.tex_fmt = PSP_TPSM_565;
        t.tex_func = 3;
        psp_mem_vram_quiet(+1);             /* as the GE draws: the renderer handles its own reads of VRAM */
        sprite(&t, 0, 0, 480, 272, 0, 0, 480, 272, 0xFFFFFFFF);
        psp_mem_vram_quiet(-1);
    }
    bpr_backend.present(FB, 512, 3);

    read_back(ZBUF, 512 * 272 * 2);

    /* 20: a palette the GPU drew (a gradient row on a 256-wide target) loaded as the GE's
     * CLOAD does: reported as a read, so the renderer copies its picture to VRAM first,
     * then copied out; a T8 texture through it. */
    {
        bpr_backend.set_target(PAL, 256, 3);
        psp_draw_state g = base();
        g.sc_x1 = 255;
        psp_mem_vram_quiet(+1);             /* as the GE draws: the software's own reads aren't the game's */
        quad(&g, 0, 0, 256, 1, 0xFF0020F0, 0xFFF0E010);
        psp_mem_vram_quiet(-1);
        static uint8_t pal[1024];
        psp_render_vram_access(PAL, sizeof pal, 0);
        memcpy(pal, psp_mem_ptr(PAL, sizeof pal), sizeof pal);
        bpr_backend.set_target(FB, 512, 3);
        psp_draw_state t = ftex(5);         /* T8 */
        t.clut = pal;
        t.clut_fmt = 3;
        sprite(&t, 0, 0, 480, 272, 0, 0, 32, 32, 0xFFFFFFFF);
    }
    bpr_backend.present(FB, 512, 3);

    read_back(PAL, 1024);

    /* 21: levels of their own sizes (32 x 32, 32 x 8, 16 x 16, 8 x 2), CLUT4 with a palette per
     * level: shrinking sprites (auto mode), then each level and the blend between two by
     * TEXLEVEL's bias (constant mode). */
    {
        clear(0xFF404040);
        static const int LW[4] = { 32, 32, 16, 8 }, LH[4] = { 32, 8, 16, 2 };
        static uint8_t pal[1024];
        noise(pal, 64 * 4, 7);
        for (int i = 0; i < 64; i++) pal[i * 4 + 3] = 0xFF;
        psp_draw_state m = base();
        m.tex_enable = 1;
        m.tex_fmt = PSP_TPSM_T4;
        m.tex_func = 3;
        m.tex_alpha = 1;
        m.clut = pal;
        m.clut_fmt = 3;
        m.clut_mask = 0xFF;
        m.clut_max_bytes = sizeof pal;
        m.clut_per_level = 1;
        m.tex_levels = 3;
        m.tex_min_linear = 1;
        for (int l = 0; l <= 3; l++) {
            m.tex_mip_addr[l] = TEXM + (uint32_t)l * 0x1000;
            m.tex_mip_w[l] = LW[l];
            m.tex_mip_h[l] = LH[l];
            m.tex_mip_bw[l] = 32;
            noise(psp_mem_ptr(m.tex_mip_addr[l], 16 * 32), 16 * 32, 100u + (uint32_t)l);
        }
        m.tex_addr = m.tex_mip_addr[0];
        m.tex_w = m.tex_h = m.tex_bw = 32;
        static const float shrink[4] = { 1.5f, 2.5f, 4.5f, 9.0f };
        for (int i = 0; i < 4; i++) {
            m.tex_mip_linear = i & 1;
            sprite(&m, 10, 10 + i * 32, 470, 38 + i * 32, 0, 0, 460 * shrink[i], 28 * shrink[i], 0xFFFFFFFF);
        }
        m.tex_level_mode = 1;
        m.tex_mip_linear = 1;
        for (int i = 0; i < 6; i++) {
            m.tex_level_bias = i * 10;
            sprite(&m, 10 + i * 77, 150, 82 + i * 77, 262, 0, 0, 36, 56, 0xFFFFFFFF);
        }
    }
    bpr_backend.present(FB, 512, 3);

    /* 22: slope mode: a floor going back from w 1.2 to 8, its level from each pixel's w (one
     * half blending levels with bilinear minify, the other nearest); a triangle and a sprite
     * at one w, whose level the primitive takes. */
    {
        clear(0xFF404040);
        psp_draw_state d = textured(3);
        d.xf = &XF;
        d.tex_level_mode = 2;
        d.tex_lod_slope = 0.4f;
        d.tex_mag_linear = 1;
        d.tex_min_linear = 1;
        d.tex_mip_linear = 1;
        const psp_vertex left[4] = { xv(-0.9f, -0.9f, 1.2f, 0, 256, ~0u), xv(0.0f, -0.9f, 1.2f, 64, 256, ~0u),
                                     xv(-0.5f, 0.9f, 8, 0, 0, ~0u), xv(0.0f, 0.9f, 8, 64, 0, ~0u) };
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, left, 4, &d);
        d.tex_min_linear = d.tex_mip_linear = 0;
        d.tex_level_bias = -4;
        const psp_vertex right[4] = { xv(0.0f, -0.9f, 1.2f, 64, 256, ~0u), xv(0.9f, -0.9f, 1.2f, 128, 256, ~0u),
                                      xv(0.0f, 0.9f, 8, 64, 0, ~0u), xv(0.5f, 0.9f, 8, 128, 0, ~0u) };
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, right, 4, &d);
        d.tex_level_bias = 0;
        d.tex_mip_linear = 1;
        const psp_vertex flat[3] = { xv(0.55f, 0.9f, 2.5f, 0, 0, ~0u), xv(0.95f, 0.9f, 2.5f, 32, 0, ~0u),
                                     xv(0.75f, 0.5f, 2.5f, 16, 32, ~0u) };
        bpr_backend.draw(PSP_PRIM_TRIANGLES, flat, 3, &d);
        d.tex_lod_slope = 0.9f;
        const psp_vertex sp[2] = { xv(-0.95f, 0.95f, 3, 0, 0, ~0u), xv(-0.6f, 0.6f, 3, 64, 64, ~0u) };
        bpr_backend.draw(PSP_PRIM_SPRITES, sp, 2, &d);
    }
    bpr_backend.present(FB, 512, 3);

    /* 23: a projected texture with a corner at q <= 0 (past the projector's horizon), between
     * draws with depth: the GPU divides u and v by q per pixel, as the software does, and the
     * last quad tests against the depth it wrote. */
    {
        psp_draw_state c = base();
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZBUF;
        c.zbw = 512;
        sprite(&c, 0, 0, 480, 272, 0, 0, 0, 0, 0xFF203040);
        psp_draw_state g = base();
        g.zaddr = ZBUF;
        g.zbw = 512;
        g.ztest = g.zwrite = 1;
        g.zfunc = 7;
        psp_vertex back[4] = { vx(20, 20, 0, 0, 0xFF4080C0), vx(460, 20, 0, 0, 0xFF80C040),
                               vx(20, 252, 0, 0, 0xFFC04080), vx(460, 252, 0, 0, 0xFF40C080) };
        for (int i = 0; i < 4; i++) back[i].z = 20000;
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, back, 4, &g);
        psp_draw_state t = textured(0);
        t.tex_proj = 1;
        t.zaddr = ZBUF;
        t.zbw = 512;
        t.ztest = t.zwrite = 1;
        t.zfunc = 7;
        psp_vertex tri[3] = { vx(40, 30, 0, 0, ~0u), vx(440, 60, 64, 0, ~0u), vx(200, 250, 0, 48, ~0u) };
        static const float q[3] = { 1.0f, -0.5f, 2.0f };
        for (int i = 0; i < 3; i++) { tri[i].q = q[i]; tri[i].u *= q[i]; tri[i].v *= q[i]; tri[i].z = 30000; }
        bpr_backend.draw(PSP_PRIM_TRIANGLES, tri, 3, &t);
        psp_vertex front[4] = { vx(100, 80, 0, 0, 0xFFFFFFFF), vx(380, 80, 0, 0, 0xFF808080),
                                vx(100, 200, 0, 0, 0xFF808080), vx(380, 200, 0, 0, 0xFFFFFFFF) };
        for (int i = 0; i < 4; i++) front[i].z = 25000;
        bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, front, 4, &g);
    }
    bpr_backend.present(FB, 512, 3);
    read_back(FB, 512 * 272 * 4);
    read_back(ZBUF, 512 * 272 * 2);

    /* 24: a target 1024 rows tall (256 x 1024, 565) drawn down in steps, so its textures grow
     * twice (272, 512, 1024 rows), with depth: the rows grown into take what VRAM has there.
     * Its depth lies over ZBUF, so the software tests against frame 23's there. */
    {
        bpr_backend.set_target(DEEP, 256, 0);
        psp_draw_state c = base();
        c.sc_x1 = 255;
        c.sc_y1 = 1023;
        c.clear = c.clear_color = c.clear_alpha = c.clear_depth = 1;
        c.zaddr = ZDEEP;
        c.zbw = 256;
        sprite(&c, 0, 0, 256, 200, 0, 0, 0, 0, 0xFF102030);
        psp_draw_state g = base();
        g.sc_x1 = 255;
        g.sc_y1 = 1023;
        g.zaddr = ZDEEP;
        g.zbw = 256;
        g.ztest = g.zwrite = 1;
        g.zfunc = 7;
        /* Down to 300 (512 rows), 480 (the rows covered grow, the texture doesn't: depth there is
         * VRAM's, what frame 23 left in ZBUF), then 1000 (1024 rows). */
        static const int band[4][3] = { { 0, 300, 20000 }, { 200, 480, 25000 }, { 300, 1000, 30000 },
                                        { 100, 900, 25000 } };
        static const uint32_t col[4][2] = { { 0xFF2040F0, 0xFF40F020 }, { 0xFF40A0F0, 0xFFA02040 },
                                            { 0xFFF02040, 0xFF20F0F0 }, { 0xFFF0F0F0, 0xFF808080 } };
        for (int i = 0; i < 4; i++) {
            psp_vertex q[4] = { vx(10 + i * 20, band[i][0], 0, 0, col[i][0]), vx(246 - i * 20, band[i][0], 0, 0, col[i][1]),
                                vx(10 + i * 20, band[i][1], 0, 0, col[i][1]), vx(246 - i * 20, band[i][1], 0, 0, col[i][0]) };
            for (int k = 0; k < 4; k++) q[k].z = (float)band[i][2];
            bpr_backend.draw(PSP_PRIM_TRIANGLE_STRIP, q, 4, &g);
        }
        bpr_backend.present(DEEP, 256, 0);
        read_back(DEEP, 256 * 1024 * 2);
        read_back(ZDEEP, 256 * 1024 * 2);
        bpr_backend.set_target(FB, 512, 3);
    }

    /* 25: a 256-wide target drawn past its stride: the PSP and the software go on into the
     * next rows, which the GPU draws as a copy per stride (each quad narrower than it). The
     * target sits inside DEEP's bytes, which frame 24 drew: the rows it doesn't draw over show
     * those. */
    {
        bpr_backend.set_target(PAL, 256, 3);
        psp_draw_state g = base();
        g.sc_x1 = 511;
        g.sc_y1 = 63;
        psp_draw_state c = base();          /* cleared within it: clear() is 480 wide, and would wrap */
        c.sc_x1 = 255;
        c.clear = c.clear_color = c.clear_alpha = 1;
        sprite(&c, 0, 0, 256, 64, 0, 0, 0, 0, 0xFF302010);
        quad(&g, 20, 4, 120, 60, 0xFF20F040, 0xFFF04020);
        quad(&g, 150, 10, 330, 40, 0xFF2040F0, 0xFFF0F020);
        quad(&g, 60, 30, 200, 50, 0xFFF020F0, 0xFF20F0F0);
        bpr_backend.present(PAL, 256, 3);
        read_back(PAL, 256 * 64 * 4);
        bpr_backend.set_target(FB, 512, 3);
    }
    bpr_backend_report();

    /* What the test read back: recorded, or against the record. */
    int failures = 0;
    FILE *rf = approx ? NULL : fopen(reads, written ? "r" : "w");
    for (int i = 0; i < g_nhash; i++) {
        unsigned long long want = 0;
        if (!written) { if (rf) fprintf(rf, "%llu\n", (unsigned long long)g_hash[i]); }
        else if (!rf || fscanf(rf, "%llu", &want) != 1 || want != g_hash[i]) {
            printf("FAIL read back %d: VRAM unlike the software's\n", i);
            failures++;
        }
    }
    if (rf) fclose(rf);
    if (!rf && !approx) { printf("FAIL %s unreadable\n", reads); failures++; }

    /* The renderer writes the pair of every frame that differs at all (BPR_CHECK_MIN=0). */
    for (int f = 0; !written && f < FRAMES; f++) {
        snprintf(path, sizeof path, "%s/f%06d_gpu.ppm", dir, f);
        FILE *fp = fopen(path, "rb");
        if (!fp) continue;
        fclose(fp);
        double mad = 0;
        int far = 0;
        const int off = compare_pair(dir, f, &far, &mad);
        /* Larger or with MSAA, the GPU samples elsewhere in each PSP pixel: edges, texel
         * steps and filtered textures differ (mean up to 7.3), so only a frame far off fails.
         * Frame 7's depths are set for the PSP's sample points alone, and left out. */
        if (approx && f == 7) continue;
        if (approx ? off < 0 || mad > 8.0 : off != 0) {     /* -1: unreadable */
            printf("FAIL frame %d: %d pixels differ, %d by more than 8, mean %.3f (%s)\n", f, off, far, mad, path);
            failures++;
        }
    }
    bpr_backend.shutdown();
    /* The redraws: none different from the game's frame, and the partial one drawn again. */
    fflush(stderr);
    FILE *lf = fopen(log, "rb");
    char line[1024];
    int from_before = 0, counted = 0, zcounted = 0;
    while (lf && fgets(line, sizeof line, lf)) {
        const char *m = strstr(line, "drawn again: mad ");
        if (m && atof(m + 17) > 0) { printf("FAIL a redraw differs: %s", line); failures++; }
        /* What the GPU didn't draw: no texture left out, no primitive left to the software. */
        unsigned long long untextured, soft;
        if ((m = strstr(line, "not drawn: ")) != NULL &&
            sscanf(m, "not drawn: %llu textures; %llu primitives", &untextured, &soft) == 2) {
            counted = 1;
            if (untextured || soft != (unsigned long long)SOFT) {
                printf("FAIL %llu textures not drawn, %llu primitives in software (want none, %d)\n",
                       untextured, soft, SOFT);
                failures++;
            }
        }
        /* What the renderer copied back to VRAM (pictures and depth, for the frames above and
         * read_back), each like the software's. */
        unsigned long long copies, cmiss, zcopies, zmiss;
        if ((m = strstr(line, "runs read their target; ")) != NULL &&
            sscanf(m, "runs read their target; %llu pictures copied back to VRAM (%llu pixels unlike the software's); "
                      "%llu depth buffers copied back (%llu pixels", &copies, &cmiss, &zcopies, &zmiss) == 4) {
            zcounted = 1;
            /* Larger or with MSAA: colour within a bound (24420 pixels at 2x, 52229 with MSAA;
             * one reading the wrong pixels is over a million off). Depth is only counted: at 2x it
             * is read a quarter pixel from the software's point, and with MSAA the GPU draws
             * triangles where the GE puts them, without the software's 1/16 pixel nudge
             * (BaiserPortableRenderer 0.1.1), so a steep slope's whole buffer is off either way. */
            if (!copies || !zcopies || (approx ? cmiss > 100000 : cmiss || zmiss)) {
                printf("FAIL copied back: %llu pictures, %llu pixels unlike the software's; %llu depth buffers, "
                       "%llu pixels unlike (want some, none)\n", copies, cmiss, zcopies, zmiss);
                failures++;
            }
        }
        if ((m = strstr(line, " drawn again from the picture before")) != NULL) {
            while (m > line && m[-1] >= '0' && m[-1] <= '9') m--;
            from_before = atoi(m);
        }
    }
    if (lf) fclose(lf);
    if (!counted || !zcounted) { printf("FAIL the renderer's report is missing\n"); failures++; }
    if (from_before < 1 && msaa == 1) {     /* MSAA keeps no picture before (its samples aren't copied) */ printf("FAIL the partial frame was not drawn again from the picture before\n"); failures++; }
    printf("test_bpr_features: %d failures in %d frames\n", failures, FRAMES);
    return failures != 0;
}
