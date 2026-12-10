/* The system dialogs' screen: a panel drawn over the game's picture.
 *
 * On a PSP the firmware draws utility dialogs (messages, the save list) over
 * whatever the game keeps rendering. Here a dialog describes its panel -- a
 * message, a list with one row highlighted, a hint line -- and the panel is
 * rendered once with a built-in pixel font, then painted into every frame the
 * game flips to (sceDisplaySetFrameBuf) and into the current one at each dialog
 * update, so it shows whether or not the game redraws. No system font is used:
 * two headless runs froze while Windows GDI drew this panel's text (research.md).
 * Input is read the way the game reads it, from sceCtrlReadBufferPositive. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/render.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "overlay_persona.h"

#define SCR_W 480
#define SCR_H 272

static int      g_visible;
static int      g_x0, g_y0, g_x1, g_y1;      /* the panel, in screen pixels */
static uint32_t g_px[SCR_W * SCR_H];                 /* the rendered panel, 0xAABBGGRR */
static uint32_t g_fb, g_stride = 512, g_fmt = 3;

/* ---- the font ---- */

/* A 5x7 pixel font for ASCII 32-126, written out pixel by pixel: rows top to
 * bottom, '#' set. Rows 8 and 9, where given, hang below the baseline. Each
 * glyph is cropped to its set columns and drawn one pixel from the next. */
static const char *const FONT[95] = {
    /*   */ ".....",
    /* ! */ "..#.. ..#.. ..#.. ..#.. ..#.. ..... ..#..",
    /* " */ ".#.#. .#.#.",
    /* # */ ".#.#. .#.#. ##### .#.#. ##### .#.#. .#.#.",
    /* $ */ "..#.. .#### #.#.. .###. ..#.# ####. ..#..",
    /* % */ "##..# ##..# ...#. ..#.. .#... #..## #..##",
    /* & */ ".##.. #..#. #.#.. .#... #.#.# #..#. .##.#",
    /* ' */ "..#.. ..#..",
    /* ( */ "...#. ..#.. .#... .#... .#... ..#.. ...#.",
    /* ) */ ".#... ..#.. ...#. ...#. ...#. ..#.. .#...",
    /* * */ "..... ..#.. #.#.# .###. #.#.# ..#.. .....",
    /* + */ "..... ..#.. ..#.. ##### ..#.. ..#.. .....",
    /* , */ "..... ..... ..... ..... ..... ..#.. ..#.. .#...",
    /* - */ "..... ..... ..... ##### ..... ..... .....",
    /* . */ "..... ..... ..... ..... ..... ..... ..#..",
    /* / */ "....# ....# ...#. ..#.. .#... #.... #....",
    /* 0 */ ".###. #...# #..## #.#.# ##..# #...# .###.",
    /* 1 */ "..#.. .##.. ..#.. ..#.. ..#.. ..#.. .###.",
    /* 2 */ ".###. #...# ....# ...#. ..#.. .#... #####",
    /* 3 */ "##### ...#. ..#.. ...#. ....# #...# .###.",
    /* 4 */ "...#. ..##. .#.#. #..#. ##### ...#. ...#.",
    /* 5 */ "##### #.... ####. ....# ....# #...# .###.",
    /* 6 */ "..##. .#... #.... ####. #...# #...# .###.",
    /* 7 */ "##### ....# ...#. ..#.. .#... .#... .#...",
    /* 8 */ ".###. #...# #...# .###. #...# #...# .###.",
    /* 9 */ ".###. #...# #...# .#### ....# ...#. .##..",
    /* : */ "..... ..... ..#.. ..... ..... ..#.. .....",
    /* ; */ "..... ..... ..#.. ..... ..... ..#.. ..#.. .#...",
    /* < */ "...#. ..#.. .#... #.... .#... ..#.. ...#.",
    /* = */ "..... ..... ##### ..... ##### ..... .....",
    /* > */ ".#... ..#.. ...#. ....# ...#. ..#.. .#...",
    /* ? */ ".###. #...# ....# ...#. ..#.. ..... ..#..",
    /* @ */ ".###. #...# ....# .##.# #.#.# #.#.# .###.",
    /* A */ ".###. #...# #...# ##### #...# #...# #...#",
    /* B */ "####. #...# #...# ####. #...# #...# ####.",
    /* C */ ".###. #...# #.... #.... #.... #...# .###.",
    /* D */ "###.. #..#. #...# #...# #...# #..#. ###..",
    /* E */ "##### #.... #.... ####. #.... #.... #####",
    /* F */ "##### #.... #.... ####. #.... #.... #....",
    /* G */ ".###. #...# #.... #.### #...# #...# .####",
    /* H */ "#...# #...# #...# ##### #...# #...# #...#",
    /* I */ ".###. ..#.. ..#.. ..#.. ..#.. ..#.. .###.",
    /* J */ "..### ...#. ...#. ...#. ...#. #..#. .##..",
    /* K */ "#...# #..#. #.#.. ##... #.#.. #..#. #...#",
    /* L */ "#.... #.... #.... #.... #.... #.... #####",
    /* M */ "#...# ##.## #.#.# #.#.# #...# #...# #...#",
    /* N */ "#...# #...# ##..# #.#.# #..## #...# #...#",
    /* O */ ".###. #...# #...# #...# #...# #...# .###.",
    /* P */ "####. #...# #...# ####. #.... #.... #....",
    /* Q */ ".###. #...# #...# #...# #.#.# #..#. .##.#",
    /* R */ "####. #...# #...# ####. #.#.. #..#. #...#",
    /* S */ ".#### #.... #.... .###. ....# ....# ####.",
    /* T */ "##### ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
    /* U */ "#...# #...# #...# #...# #...# #...# .###.",
    /* V */ "#...# #...# #...# #...# #...# .#.#. ..#..",
    /* W */ "#...# #...# #...# #.#.# #.#.# #.#.# .#.#.",
    /* X */ "#...# #...# .#.#. ..#.. .#.#. #...# #...#",
    /* Y */ "#...# #...# .#.#. ..#.. ..#.. ..#.. ..#..",
    /* Z */ "##### ....# ...#. ..#.. .#... #.... #####",
    /* [ */ ".###. .#... .#... .#... .#... .#... .###.",
    /* \ */ "#.... #.... .#... ..#.. ...#. ....# ....#",
    /* ] */ ".###. ...#. ...#. ...#. ...#. ...#. .###.",
    /* ^ */ "..#.. .#.#. #...#",
    /* _ */ "..... ..... ..... ..... ..... ..... #####",
    /* ` */ ".#... ..#..",
    /* a */ "..... ..... .###. ....# .#### #...# .####",
    /* b */ "#.... #.... #.##. ##..# #...# #...# ####.",
    /* c */ "..... ..... .###. #.... #.... #...# .###.",
    /* d */ "....# ....# .##.# #..## #...# #...# .####",
    /* e */ "..... ..... .###. #...# ##### #.... .###.",
    /* f */ "..##. .#..# .#... ###.. .#... .#... .#...",
    /* g */ "..... ..... .#### #...# #...# #...# .#### ....# .###.",
    /* h */ "#.... #.... #.##. ##..# #...# #...# #...#",
    /* i */ "..#.. ..... .##.. ..#.. ..#.. ..#.. .###.",
    /* j */ "...#. ..... ..##. ...#. ...#. ...#. ...#. #..#. .##..",
    /* k */ "#.... #.... #..#. #.#.. ##... #.#.. #..#.",
    /* l */ ".##.. ..#.. ..#.. ..#.. ..#.. ..#.. .###.",
    /* m */ "..... ..... ##.#. #.#.# #.#.# #.#.# #.#.#",
    /* n */ "..... ..... #.##. ##..# #...# #...# #...#",
    /* o */ "..... ..... .###. #...# #...# #...# .###.",
    /* p */ "..... ..... ####. #...# #...# #...# ####. #.... #....",
    /* q */ "..... ..... .#### #...# #...# #...# .#### ....# ....#",
    /* r */ "..... ..... #.##. ##..# #.... #.... #....",
    /* s */ "..... ..... .###. #.... .###. ....# ####.",
    /* t */ ".#... .#... ###.. .#... .#... .#..# ..##.",
    /* u */ "..... ..... #...# #...# #...# #..## .##.#",
    /* v */ "..... ..... #...# #...# #...# .#.#. ..#..",
    /* w */ "..... ..... #...# #...# #.#.# #.#.# .#.#.",
    /* x */ "..... ..... #...# .#.#. ..#.. .#.#. #...#",
    /* y */ "..... ..... #...# #...# #...# #...# .#### ....# .###.",
    /* z */ "..... ..... ##### ...#. ..#.. .#... #####",
    /* { */ "...## ..#.. ..#.. .#... ..#.. ..#.. ...##",
    /* | */ "..#.. ..#.. ..#.. ..#.. ..#.. ..#.. ..#..",
    /* } */ "##... ..#.. ..#.. ...#. ..#.. ..#.. ##...",
    /* ~ */ "..... ..... .#... #.#.# ...#.",
};
/* Beyond ASCII: the PSP's button marks for the hints, and punctuation and an
 * accent a message may carry. */
static const struct { uint32_t cp; const char *rows; } EXTRA[] = {
    { 0x2715, "..... #...# .#.#. ..#.. .#.#. #...# ....." },   /* ✕ */
    { 0x25CB, "..... .###. #...# #...# #...# .###. ....." },   /* ○ */
    { 0x25B3, "..... ..#.. ..#.. .#.#. .#.#. ##### ....." },   /* △ */
    { 0x25A1, "..... ##### #...# #...# #...# ##### ....." },   /* □ */
    { 0x2026, "..... ..... ..... ..... ..... ..... #.#.#" },   /* … */
    { 0x2018, "..#.. .#... .#..." },                           /* ‘ */
    { 0x2019, "..#.. ..#.. .#..." },                           /* ’ */
    { 0x201C, ".#.#. #.#.. #.#.." },                           /* “ */
    { 0x201D, ".#.#. .#.#. #.#.." },                           /* ” */
    { 0x2013, "..... ..... ..... .###. ....." },               /* – */
    { 0x2014, "..... ..... ..... ##### ....." },               /* — */
    { 0x00D7, "..... ..... #...# .#.#. ..#.. .#.#. #...#" },   /* × */
    { 0x00E9, "...#. ..#.. .###. #...# ##### #.... .###." },   /* é */
};
#define NEXTRA ((int)(sizeof EXTRA / sizeof EXTRA[0]))
#define NGLYPH (95 + NEXTRA)

#define GLYPH_H 9
static uint8_t g_glyph[NGLYPH][GLYPH_H];      /* rows, bit 4 = the leftmost column */
static uint8_t g_left[NGLYPH], g_width[NGLYPH];

static void font_init(void) {
    static int done;
    if (done) return;
    done = 1;
    for (int c = 0; c < NGLYPH; c++) {
        const char *s = c < 95 ? FONT[c] : EXTRA[c - 95].rows;
        uint8_t used = 0;
        for (int r = 0; r < GLYPH_H && *s; r++, s += *s == ' ') {
            for (int x = 0; x < 5; x++, s++) {
                if (*s != '.' && *s != '#') {
                    fprintf(stderr, "overlay: glyph '%c' is malformed\n", c + 32);
                    abort();
                }
                if (*s == '#') g_glyph[c][r] |= (uint8_t)(0x10 >> x);
            }
            used |= g_glyph[c][r];
        }
        int l = 0, w = 2;                         /* a space: 2 pixels and the gap */
        if (used) {
            while (!(used & (0x10 >> l))) l++;
            int rgt = 4;
            while (!(used & (0x10 >> rgt))) rgt--;
            w = rgt - l + 1;
        }
        g_left[c] = (uint8_t)l;
        g_width[c] = (uint8_t)w;
    }
}

/* The glyph of the character at *s (UTF-8), stepping past it; '?' for one the font lacks. */
static int glyph_at(const char **s) {
    unsigned char ch = (unsigned char)*(*s)++;
    uint32_t cp = ch;
    if (ch >= 0x80) {
        int more = ch >= 0xF0 ? 3 : ch >= 0xE0 ? 2 : 1;
        cp = ch & (0x3Fu >> more);
        while ((**s & 0xC0) == 0x80) cp = cp << 6 | (uint32_t)(*(*s)++ & 0x3F);
    }
    if (cp >= 32 && cp <= 126) return (int)cp - 32;
    for (int i = 0; i < NEXTRA; i++)
        if (EXTRA[i].cp == cp) return 95 + i;
    return '?' - 32;
}

static int advance(int g) { return g_width[g] + 1; }

static int text_width(const char *s, const char *end) {
    int w = 0;
    while (s < end) w += advance(glyph_at(&s));
    return w;
}

/* ---- rendering into g_px ---- */

#define RGBA(r, g, b) (0xFF000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))

/* What fill draws into: the panel's g_px, or the popup's g_toast_px (which is TOAST_H_MAX rows). */
static uint32_t *g_dst = g_px;
static int g_dst_h = SCR_H;

static void fill(int x0, int y0, int x1, int y1, uint32_t c) {
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < g_dst_h; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < SCR_W; x++) g_dst[y * SCR_W + x] = c;
}

static int glyph(int x, int y, int g, uint32_t c) {
    for (int r = 0; r < GLYPH_H; r++)
        for (int col = 0; col < g_width[g]; col++)
            if (g_glyph[g][r] & (0x10 >> (g_left[g] + col))) fill(x + col, y + r, x + col + 1, y + r + 1, c);
    return x + advance(g);
}

/* s..end from (x, y), in at most maxw pixels: what does not fit becomes "...". */
static void draw(int x, int y, const char *s, const char *end, int maxw, uint32_t c) {
    const int dot = '.' - 32, x1 = x + maxw;
    const int fits = text_width(s, end) <= maxw;
    while (s < end) {
        int g = glyph_at(&s);
        if (!fits && x + advance(g) > x1 - 3 * advance(dot)) break;
        x = glyph(x, y, g, c);
    }
    if (!fits)
        for (int i = 0; i < 3; i++) x = glyph(x, y, dot, c);
}

/* Breaks s into lines of at most maxw pixels, at spaces and newlines (inside a
 * word only when the word alone is too wide). Line i is st[i]..en[i]. */
static int wrap(const char *s, int maxw, const char **st, const char **en, int max) {
    int n = 0;
    while (*s && n < max) {
        const char *e = s, *cut = NULL;
        int w = 0;
        while (*e && *e != '\n') {
            const char *next = e;
            int a = advance(glyph_at(&next));
            if (*e == ' ') cut = e;
            if (w + a > maxw && e > s) {
                if (cut) e = cut;
                break;
            }
            w += a;
            e = next;
        }
        st[n] = s;
        en[n++] = e;
        s = e + (*e == '\n');
        while (*e == ' ' && *s == ' ') s++;       /* a line broken at spaces goes on at the next word */
    }
    return n;
}

#define PANEL_W   420
#define PAD       10
#define LINE_H    11
#define ROW_H     13
#define MAX_ROWS  12
#define MAX_LINES 12

static void render(const persona_panel *p) {
    font_init();
    const int inner = PANEL_W - 2 * PAD;
    const char *ls[MAX_LINES], *le[MAX_LINES];
    int lines = p->message ? wrap(p->message, inner, ls, le, MAX_LINES) : 0;
    int msg_h = lines * LINE_H;
    int rows = p->count < MAX_ROWS ? p->count : MAX_ROWS;
    int h = PAD + msg_h + (msg_h && rows ? PAD : 0) + rows * ROW_H + PAD + (p->hint ? LINE_H + 2 : 0);
    if (h > SCR_H - 8) h = SCR_H - 8;
    g_x0 = (SCR_W - PANEL_W) / 2; g_x1 = g_x0 + PANEL_W;
    g_y0 = (SCR_H - h) / 2;       g_y1 = g_y0 + h;

    fill(g_x0, g_y0, g_x1, g_y1, RGBA(200, 200, 210));                 /* border */
    fill(g_x0 + 1, g_y0 + 1, g_x1 - 1, g_y1 - 1, RGBA(22, 24, 38));
    int y = g_y0 + PAD;
    for (int i = 0; i < lines; i++, y += LINE_H)
        draw(g_x0 + PAD, y, ls[i], le[i], inner, RGBA(240, 240, 240));
    if (lines && rows) y += PAD;
    /* A window of rows that keeps the selection in view. */
    int first = p->selected - rows / 2;
    if (first > p->count - rows) first = p->count - rows;
    if (first < 0) first = 0;
    for (int i = first; i < first + rows; i++, y += ROW_H) {
        int sel = i == p->selected;
        if (sel) fill(g_x0 + PAD - 4, y, g_x1 - PAD + 4, y + ROW_H, RGBA(52, 84, 168));
        const char *r = p->rows[i] ? p->rows[i] : "";
        draw(g_x0 + PAD, y + (ROW_H - 7) / 2, r, r + strlen(r), inner,
             sel ? RGBA(255, 255, 255) : RGBA(190, 192, 205));
    }
    if (p->hint) {
        const char *e = p->hint + strlen(p->hint);
        int w = text_width(p->hint, e);
        draw(g_x1 - PAD - (w < inner ? w : inner), g_y1 - PAD - 7, p->hint, e, inner, RGBA(160, 165, 185));
    }
}

/* ---- the popup: a small panel in the top right corner for a few seconds ---- */

#define TOAST_W     232
#define TOAST_H_MAX 72               /* 8 + 5 lines of 11 + 4 */
#define TOAST_X     (SCR_W - TOAST_W - 6)
#define TOAST_Y     6
static uint32_t g_toast_px[SCR_W * TOAST_H_MAX];      /* rows 0..g_toast_h, columns TOAST_X.. */
static int      g_toast_h;
static double   g_toast_until;

static double now_s(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

void persona_overlay_toast(const char *head, const char *title, const char *text, double seconds) {
    font_init();
    const int inner = TOAST_W - 2 * 8, x = TOAST_X + 8;
    const char *ls[3], *le[3];
    int lines = text && *text ? wrap(text, inner, ls, le, 3) : 0;
    int has_title = title && *title;
    int h = 8 + LINE_H * (1 + has_title + lines) + 4;
    g_dst = g_toast_px;
    g_dst_h = TOAST_H_MAX;
    fill(TOAST_X, 0, TOAST_X + TOAST_W, h, RGBA(200, 200, 210));       /* border */
    fill(TOAST_X + 1, 1, TOAST_X + TOAST_W - 1, h - 1, RGBA(22, 24, 38));
    int y = 8;
    draw(x, y, head, head + strlen(head), inner, RGBA(232, 192, 96));
    if (has_title) draw(x, y += LINE_H, title, title + strlen(title), inner, RGBA(255, 255, 255));
    for (int i = 0; i < lines; i++) draw(x, y += LINE_H, ls[i], le[i], inner, RGBA(190, 192, 205));
    g_dst = g_px;
    g_dst_h = SCR_H;
    g_toast_h = h < TOAST_H_MAX ? h : TOAST_H_MAX;
    g_toast_until = now_s() + seconds;
}

/* ---- painting into the game's framebuffer ---- */

static uint32_t pack(uint32_t c, uint32_t fmt) {   /* 0xAABBGGRR to the display format */
    uint32_t r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    switch (fmt) {
    case 0:  return (r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11);                    /* 565 */
    case 1:  return (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10) | 0x8000;           /* 5551 */
    case 2:  return (r >> 4) | ((g >> 4) << 4) | ((b >> 4) << 8) | 0xF000;            /* 4444 */
    default: return c;                                                                /* 8888 */
    }
}

/* src's rows y0..y1, columns x0..x1, into the framebuffer dy rows lower. */
static void blit(uint32_t fb, uint32_t stride, uint32_t fmt, const uint32_t *src, int x0, int y0, int x1, int y1, int dy) {
    uint32_t bpp = fmt == 3 ? 4 : 2;
    /* Written past psp_write: a renderer that keeps the framebuffer elsewhere is told first,
     * a row at a time, so it can take back the panel alone. */
    for (int y = y0; y < y1; y++) {
        uint32_t at = fb + ((uint32_t)(y + dy) * stride + (uint32_t)x0) * bpp;
        uint8_t *row = psp_mem_ptr(at, (uint32_t)(x1 - x0) * bpp);
        if (!row) return;
        psp_render_vram_access(at, (uint32_t)(x1 - x0) * bpp, 1);
        for (int x = x0; x < x1; x++) {
            uint32_t v = pack(src[y * SCR_W + x], fmt);
            if (bpp == 4) memcpy(row + (x - x0) * 4, &v, 4);
            else { uint16_t s = (uint16_t)v; memcpy(row + (x - x0) * 2, &s, 2); }
        }
    }
}

static void paint(uint32_t fb, uint32_t stride, uint32_t fmt) {
    if (!fb) return;
    if (g_visible) blit(fb, stride, fmt, g_px, g_x0, g_y0, g_x1, g_y1, 0);
    if (g_toast_h && now_s() < g_toast_until) blit(fb, stride, fmt, g_toast_px, TOAST_X, 0, TOAST_X + TOAST_W, g_toast_h, TOAST_Y);
}

/* sceDisplaySetFrameBuf(topaddr, width, format, sync): paint the panel into the
 * frame being shown, then hand over to psprecomp's own handler, which is static:
 * it is put back for this one call and this one on top again, as for the sub-
 * interrupt handler in hle_persona.c. */
static void hle_SetFrameBuf(void) {
    if (psp_arg(0)) {
        g_fb = psp_arg(0);
        g_stride = psp_arg(1) ? psp_arg(1) : 512;
        g_fmt = psp_arg(2);
        paint(g_fb, g_stride, g_fmt);
    }
    psp_display_register();
    psp_hle_call(0x289D82FE);
    psp_hle_register(0x289D82FE, "sceDisplay", "sceDisplaySetFrameBuf", hle_SetFrameBuf);
    if (psp_arg(0) && persona_flip_hook) {
        uint32_t v0 = psp_cpu.r[PSP_REG_V0];
        persona_flip_hook();
        psp_cpu.r[PSP_REG_V0] = v0;
    }
}

void (*persona_flip_hook)(void);

/* ---- the interface dialogs use ---- */

void persona_overlay_show(const persona_panel *p) {
    render(p);
    g_visible = 1;
    paint(g_fb, g_stride, g_fmt);
}

void persona_overlay_hide(void) { g_visible = 0; }

/* The controller, read as the game reads it, into a scratch buffer of the port's own. */
static uint32_t buttons_now(void) {
    static uint32_t scratch;
    if (!scratch) scratch = psp_sysmem_alloc(64, 1);
    if (!scratch) return 0;
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[PSP_REG_A0] = scratch;
    psp_cpu.r[PSP_REG_A0 + 1] = 1;
    psp_hle_call(0x1F803938);                /* sceCtrlReadBufferPositive */
    psp_cpu = saved;
    return psp_read32(scratch + 4);
}

static uint32_t g_held;

void persona_overlay_input_reset(void) { g_held = buttons_now(); }

uint32_t persona_overlay_pressed(void) {
    uint32_t now = buttons_now(), pressed = now & ~g_held;
    g_held = now;
    if (g_visible) paint(g_fb, g_stride, g_fmt);   /* keep the panel up between flips */
    return pressed;
}

void persona_overlay_register(void) {
    psp_hle_register(0x289D82FE, "sceDisplay", "sceDisplaySetFrameBuf", hle_SetFrameBuf);
}
