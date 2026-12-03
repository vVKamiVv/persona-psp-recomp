/* The system dialogs' screen: a panel drawn over the game's picture.
 *
 * On a PSP the firmware draws utility dialogs (messages, the save list) over
 * whatever the game keeps rendering. Here a dialog describes its panel -- a
 * message, a list with one row highlighted, a hint line -- and the panel is
 * rendered once with Windows GDI into a host bitmap, then painted into every
 * frame the game flips to (sceDisplaySetFrameBuf) and into the current one at
 * each dialog update, so it shows whether or not the game redraws.
 * Input is read the way the game reads it, from sceCtrlReadBufferPositive.
 * shortcut: no text off Windows (the panel is an empty box there); draw with a
 * bundled font if this ever builds elsewhere. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "overlay_persona.h"

#define SCR_W 480
#define SCR_H 272

static int      g_visible;
static int      g_x0, g_y0, g_x1, g_y1;      /* the panel, in screen pixels */
static uint32_t g_px[SCR_W * SCR_H];                 /* the rendered panel, 0xAABBGGRR */
static uint32_t g_fb, g_stride = 512, g_fmt = 3;

/* ---- rendering ---- */

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HDC      g_dc;
static uint32_t *g_dib;                      /* BGRA, top-down */
static HFONT    g_font, g_small;

static void gdi_init(void) {
    if (g_dc) return;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = SCR_W;
    bi.bmiHeader.biHeight = -SCR_H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void **)&g_dib, NULL, 0);
    SelectObject(g_dc, bmp);
    g_font  = CreateFontW(-15, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    g_small = CreateFontW(-13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Segoe UI");
    SetBkMode(g_dc, TRANSPARENT);
}

static int text(const char *utf8, RECT *r, UINT flags, HFONT font, COLORREF color) {
    wchar_t w[1024];
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, w, 1024);
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, utf8, -1, w, 1024);
    if (n <= 0) return 0;
    SelectObject(g_dc, font);
    SetTextColor(g_dc, color);
    return DrawTextW(g_dc, w, -1, r, flags);
}

static void fill(int x0, int y0, int x1, int y1, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    RECT r = { x0, y0, x1, y1 };
    FillRect(g_dc, &r, b);
    DeleteObject(b);
}

#define PANEL_W  420
#define PAD      12
#define ROW_H    20
#define MAX_ROWS 8

static void render(const persona_panel *p) {
    gdi_init();
    const int inner = PANEL_W - 2 * PAD;
    /* Measure: the message wraps to the panel width. */
    RECT m = { 0, 0, inner, 0 };
    int msg_h = p->message && *p->message ? text(p->message, &m, DT_WORDBREAK | DT_CALCRECT, g_font, 0) : 0;
    int rows = p->count < MAX_ROWS ? p->count : MAX_ROWS;
    int h = PAD + msg_h + (msg_h && rows ? PAD : 0) + rows * ROW_H + PAD + (p->hint ? 18 : 0);
    if (h > SCR_H - 8) h = SCR_H - 8;
    g_x0 = (SCR_W - PANEL_W) / 2; g_x1 = g_x0 + PANEL_W;
    g_y0 = (SCR_H - h) / 2;       g_y1 = g_y0 + h;

    fill(g_x0, g_y0, g_x1, g_y1, RGB(200, 200, 210));                 /* border */
    fill(g_x0 + 1, g_y0 + 1, g_x1 - 1, g_y1 - 1, RGB(22, 24, 38));
    int y = g_y0 + PAD;
    if (msg_h) {
        RECT r = { g_x0 + PAD, y, g_x1 - PAD, y + msg_h };
        text(p->message, &r, DT_WORDBREAK, g_font, RGB(240, 240, 240));
        y += msg_h + (rows ? PAD : 0);
    }
    /* A window of rows that keeps the selection in view. */
    int first = p->selected - rows / 2;
    if (first > p->count - rows) first = p->count - rows;
    if (first < 0) first = 0;
    for (int i = first; i < first + rows; i++, y += ROW_H) {
        int sel = i == p->selected;
        if (sel) fill(g_x0 + PAD - 4, y, g_x1 - PAD + 4, y + ROW_H, RGB(52, 84, 168));
        RECT r = { g_x0 + PAD, y, g_x1 - PAD, y + ROW_H };
        text(p->rows[i], &r, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS, g_font,
             sel ? RGB(255, 255, 255) : RGB(190, 192, 205));
    }
    if (p->hint) {
        RECT r = { g_x0 + PAD, g_y1 - PAD - 16, g_x1 - PAD, g_y1 - PAD + 2 };
        text(p->hint, &r, DT_SINGLELINE | DT_RIGHT | DT_VCENTER, g_small, RGB(160, 165, 185));
    }
    GdiFlush();
    for (int yy = g_y0; yy < g_y1; yy++)
        for (int x = g_x0; x < g_x1; x++) {
            uint32_t c = g_dib[yy * SCR_W + x];                         /* BGRA to 0xAABBGGRR */
            g_px[yy * SCR_W + x] = 0xFF000000u | ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
        }
}
#else
static void render(const persona_panel *p) {
    (void)p;
    g_x0 = 60; g_x1 = 420; g_y0 = 96; g_y1 = 176;
    for (int y = g_y0; y < g_y1; y++)
        for (int x = g_x0; x < g_x1; x++) g_px[y * SCR_W + x] = 0xFF261816u;
}
#endif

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

static void paint(uint32_t fb, uint32_t stride, uint32_t fmt) {
    if (!g_visible || !fb) return;
    uint32_t bpp = fmt == 3 ? 4 : 2;
    for (int y = g_y0; y < g_y1; y++) {
        uint8_t *row = psp_mem_ptr(fb + ((uint32_t)y * stride + (uint32_t)g_x0) * bpp, (uint32_t)(g_x1 - g_x0) * bpp);
        if (!row) return;
        for (int x = g_x0; x < g_x1; x++) {
            uint32_t v = pack(g_px[y * SCR_W + x], fmt);
            if (bpp == 4) memcpy(row + (x - g_x0) * 4, &v, 4);
            else { uint16_t s = (uint16_t)v; memcpy(row + (x - g_x0) * 2, &s, 2); }
        }
    }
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
