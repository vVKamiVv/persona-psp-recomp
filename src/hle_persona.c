/* Firmware calls Persona imports that psprecomp does not implement yet.
 *
 * Registered after psp_hle_init(). Where a call is a variant of one psprecomp
 * already implements (the async I/O family, the *CB waits), it is forwarded to
 * that handler with psp_hle_call() so there is one code path per operation.
 * The full import list and status is in docs/imports.md. */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef _WIN32                     /* the C11 Annex K names MSVC has, as POSIX spells them */
#define gmtime_s(tm, t)    gmtime_r((t), (tm))
#define localtime_s(tm, t) localtime_r((t), (tm))
#endif

#include "host_persona.h"                          /* host_us */
#include "overlay_persona.h"
#include "ra_persona.h"

void (*persona_vblank_hook)(uint64_t now_us);

#define R(n)    psp_cpu.r[n]
#define REG_V1  3

/* ---- async I/O: done synchronously, the result kept per fd until polled ---- */

#define MAX_FD (3 + 64)    /* src/io_persona.c's fds: FD_BASE 3 plus MAX_OPEN 64 slots */
static int64_t g_async_result[MAX_FD];

static void async_store(uint32_t fd, int64_t v) { if (fd < MAX_FD) g_async_result[fd] = v; }

static void hle_OpenAsync(void) {
    psp_hle_call(0x109F50BC); /* sceIoOpen: same arguments, returns the fd */
    int32_t fd = (int32_t)R(PSP_REG_V0);
    if (fd >= 0) async_store((uint32_t)fd, fd);
}
static void hle_ReadAsync(void) {
    uint32_t fd = psp_arg(0);
    psp_hle_call(0x6A638D83); /* sceIoRead */
    async_store(fd, (int32_t)R(PSP_REG_V0));
    psp_ret(0);
}
static void hle_LseekAsync(void) {
    uint32_t fd = psp_arg(0);
    psp_hle_call(0x27EB27B8); /* sceIoLseek: 64-bit result in $v0:$v1 */
    async_store(fd, (int64_t)(((uint64_t)R(REG_V1) << 32) | R(PSP_REG_V0)));
    psp_ret(0);
}
static void hle_CloseAsync(void) {
    uint32_t fd = psp_arg(0);
    psp_hle_call(0x810C4BC3); /* sceIoClose */
    async_store(fd, (int32_t)R(PSP_REG_V0));
    psp_ret(0);
}
static void hle_WaitAsync(void) { /* PollAsync and WaitAsyncCB: everything already finished */
    uint32_t fd = psp_arg(0), res = psp_arg(1);
    int64_t v = fd < MAX_FD ? g_async_result[fd] : 0;
    if (res) { psp_write32(res, (uint32_t)v); psp_write32(res + 4, (uint32_t)((uint64_t)v >> 32)); }
    psp_ret(0);
}

/* ---- UMD: the disc is always in and readable ---- */

#define UMD_PRESENT_READY_READABLE 0x32u
static void hle_UmdGetDriveStat(void) { psp_ret(UMD_PRESENT_READY_READABLE); }
static void hle_UmdCheckMedium(void)  { psp_ret(1); }

/* ---- lightweight mutexes: state lives in the guest workarea ---- */

static uint32_t current_thread(void) { psp_hle_call(0x293B45B8); return R(PSP_REG_V0); } /* sceKernelGetThreadId */

static void hle_CreateLwMutex(void) {
    uint32_t w = psp_arg(0), attr = psp_arg(2), init = psp_arg(3);
    psp_write32(w + 0, init);
    psp_write32(w + 4, init ? current_thread() : 0);
    psp_write32(w + 8, attr);
    psp_ret(0);
}
static void hle_LockLwMutex(void) {
    uint32_t w = psp_arg(0), count = psp_arg(1), self = current_thread();
    while (psp_read32(w) != 0 && psp_read32(w + 4) != self)
        psp_threadman_yield(); /* held by another guest thread: let it run */
    psp_write32(w + 0, psp_read32(w) + count);
    psp_write32(w + 4, self);
    psp_ret(0);
}
static void hle_UnlockLwMutex(void) {
    uint32_t w = psp_arg(0), count = psp_arg(1), c = psp_read32(w);
    c = c > count ? c - count : 0;
    psp_write32(w, c);
    if (!c) psp_write32(w + 4, 0);
    psp_ret(0);
}

/* ---- threads and time ---- */

static void hle_WaitSemaCB(void)            { psp_hle_call(0x4E3A1105); } /* sceKernelWaitSema */
static void hle_TerminateDeleteThread(void) { psp_hle_call(0x616403BA); psp_hle_call(0x9FA03CD3); }
static void hle_GetSystemTimeLow(void)      { psp_ret((uint32_t)psp_threadman_vtime_us()); }

/* SceKernelEventFlagInfo: the current pattern is read with a non-clearing
 * sceKernelPollEventFlag(uid, all bits, OR), which writes it before testing.
 * shortcut: name, attributes and waiter count read as zero. */
#define EVF_INFO_CURRENT 44
#define EVF_INFO_END     0x34
#define PSP_EVENT_WAITOR 1u
static void hle_ReferEventFlagStatus(void) {
    uint32_t uid = psp_arg(0), info = psp_arg(1);
    for (uint32_t i = 4; i < EVF_INFO_END; i += 4) psp_write32(info + i, 0);
    uint32_t saved[4] = { R(PSP_REG_A0), R(PSP_REG_A0 + 1), R(PSP_REG_A0 + 2), R(PSP_REG_A0 + 3) };
    R(PSP_REG_A0) = uid;
    R(PSP_REG_A0 + 1) = 0xFFFFFFFFu;
    R(PSP_REG_A0 + 2) = PSP_EVENT_WAITOR;
    R(PSP_REG_A0 + 3) = info + EVF_INFO_CURRENT;
    psp_hle_call(0x30FD48F0); /* sceKernelPollEventFlag */
    for (int i = 0; i < 4; i++) R(PSP_REG_A0 + i) = saved[i];
    psp_ret(R(PSP_REG_V0) == SCE_KERNEL_ERROR_UNKNOWN_UID ? SCE_KERNEL_ERROR_UNKNOWN_UID : 0);
}

/* ---- display ---- */

/* psprecomp's intrman runs every enabled sub-interrupt handler at every wait
 * point, whatever the interrupt. Persona's vblank handler (intr 30, sets an event
 * flag) ran ~1.75 M times in 95 s and the threads it wakes spun. Tying it to the
 * game's vblank waits instead stalled loading: threads wait on that flag while
 * the main thread is not drawing. So the handler is registered behind a gate at
 * a host-only address, and the gate passes at most one call per 1/59.94 s of host
 * time (virtual time in headless runs), the vblank rate on hardware. psprecomp
 * still does the delivery and the enable/release bookkeeping. */
#define VBLANK_INTR   30
#define VBLANK_GATE   0x0FFF0000u            /* outside RAM; only the dispatch table knows it */
#define VBLANK_US     16683u
#define MAX_VBLANK_SUB 32
static uint32_t g_vblank_fn[MAX_VBLANK_SUB];
static uint64_t g_vblank_due[MAX_VBLANK_SUB];

static void vblank_gate(void) {           /* handler(subintr, arg), called by psprecomp */
    uint32_t sub = R(PSP_REG_A0);
    if (sub >= MAX_VBLANK_SUB || !g_vblank_fn[sub]) return;
    uint64_t now = psp_clock_fixed() ? psp_threadman_vtime_us() : host_us();   /* headless: virtual time */
    if (persona_vblank_hook) persona_vblank_hook(now);   /* RetroAchievements' rules (src/ra_persona.c) */
    if (now < g_vblank_due[sub]) { psp_ret(0); return; }
    /* A late tick fires once, not once per missed vblank, like a latched interrupt. */
    g_vblank_due[sub] = (now - g_vblank_due[sub] > VBLANK_US ? now : g_vblank_due[sub]) + VBLANK_US;
    psp_call_from_host(g_vblank_fn[sub]);
}

static void hle_RegisterSubIntrHandler(void) {
    uint32_t sub = psp_arg(1);
    if (psp_arg(0) == VBLANK_INTR && sub < MAX_VBLANK_SUB && psp_arg(2)) {
        g_vblank_fn[sub] = psp_arg(2);
        R(PSP_REG_A2) = VBLANK_GATE;
        psp_register(VBLANK_GATE, vblank_gate);
    }
    /* psprecomp's handler is static: put it back for this one call, then this one on top. */
    psp_intrman_register();
    psp_hle_call(0xCA04A2B9);
    psp_hle_register(0xCA04A2B9, "InterruptManager", "sceKernelRegisterSubIntrHandler", hle_RegisterSubIntrHandler);
}

/* Every frame waits a vblank (the call returning to FRAME_WAIT_RET). Dungeon frames set DUNGEON_FLAG and may
 * wait a second one (the call returning to DUNGEON_WAIT_RET): only when the frame before measured fast, and that
 * measure includes the second wait, so they alternate one and two vblanks (40 a second, uneven).
 * PERSONA_DUNGEON_FPS=60, 30 or 20 instead gives every dungeon frame 1, 2 or 3 vblanks. The game moves a fixed
 * step each frame, so 60 doubles the speed and 20 is the PlayStation original's pace. */
#define FRAME_WAIT_RET   0x0880585Cu
#define DUNGEON_WAIT_RET 0x08805964u
#define DUNGEON_FLAG     0x08AF5828u
static int g_dungeon_vblanks;                        /* 0 = the game's own pacing */
static void hle_WaitVblankCB(void) {                  /* sceDisplayWaitVblankStartCB, as many times as wanted */
    int n = 1;
    if (g_dungeon_vblanks && psp_cpu.r[31] == DUNGEON_WAIT_RET) n = 0;
    else if (g_dungeon_vblanks && psp_cpu.r[31] == FRAME_WAIT_RET && psp_read32(DUNGEON_FLAG)) n = g_dungeon_vblanks;
    if (!n) { psp_ret(0); return; }
    while (n--) psp_hle_call(0x46F186C3);
}
static void hle_GetVcount(void)       { psp_ret((uint32_t)psp_display_vblanks()); }
static void hle_GetFramePerSec(void)  { psp_cpu.f[0] = 59.9400599f; }

/* ---- RTC, from the host clock ---- */

#define RTC_DAYS_TO_1970 719162   /* days from 0001-01-01 to the Unix epoch */

/* sceRtcGetTick(const ScePspDateTime *date, u64 *tick): microseconds since
 * 0001-01-01 for that date. Persona times play with it (local clock -> tick). */
static void hle_RtcGetTick(void) {
    uint32_t d = psp_arg(0), out = psp_arg(1);
    int64_t y = psp_read16(d), m = psp_read16(d + 2), day = psp_read16(d + 4);
    if (!out || m < 1 || m > 12 || day < 1 || day > 31) { psp_ret(0x80000102u); return; }   /* invalid value */
    /* Days from 1970-01-01 to y-m-day (proleptic Gregorian, H. Hinnant's days_from_civil). */
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468 + RTC_DAYS_TO_1970;
    uint64_t secs = (uint64_t)days * 86400u + psp_read16(d + 6) * 3600u + psp_read16(d + 8) * 60u + psp_read16(d + 10);
    uint64_t t = secs * 1000000u + psp_read32(d + 12);
    psp_write32(out, (uint32_t)t);
    psp_write32(out + 4, (uint32_t)(t >> 32));
    psp_ret(0);
}
static void hle_RtcGetCurrentClockLocalTime(void) {
    struct timespec ts;
    struct tm lt;
    if (psp_clock_fixed()) {            /* headless: the fixed clock, as UTC */
        const uint64_t us = psp_clock_now_us();
        ts.tv_sec = (time_t)(us / 1000000u);
        ts.tv_nsec = (long)(us % 1000000u) * 1000;
        gmtime_s(&lt, &ts.tv_sec);
    } else {
        timespec_get(&ts, TIME_UTC);
        time_t now = ts.tv_sec;
        localtime_s(&lt, &now);
    }
    uint32_t p = psp_arg(0); /* ScePspDateTime */
    psp_write16(p + 0, (uint16_t)(lt.tm_year + 1900));
    psp_write16(p + 2, (uint16_t)(lt.tm_mon + 1));
    psp_write16(p + 4, (uint16_t)lt.tm_mday);
    psp_write16(p + 6, (uint16_t)lt.tm_hour);
    psp_write16(p + 8, (uint16_t)lt.tm_min);
    psp_write16(p + 10, (uint16_t)lt.tm_sec);
    psp_write32(p + 12, (uint32_t)(ts.tv_nsec / 1000));
    psp_ret(0);
}

/* ---- utility dialogs ----
 * Savedata is in src/savedata_persona.c; both draw with src/overlay_persona.c. */

/* The dialog life cycle a game drives: InitStart -> VISIBLE (game calls Update
 * each frame) -> QUIT (game calls ShutdownStart) -> FINISHED -> NONE.
 * A dialog stays VISIBLE until `done`, which is when the player has answered. */
enum { STATUS_NONE, STATUS_INIT, STATUS_VISIBLE, STATUS_QUIT, STATUS_FINISHED };

uint32_t persona_dialog_status(int *s, int done) {
    int now = *s;
    if (now == STATUS_VISIBLE && done) *s = STATUS_QUIT;
    if (now == STATUS_FINISHED) *s = STATUS_NONE;   /* FINISHED is reported once */
    return (uint32_t)now;
}

/* Which of cross and circle confirms: pspUtilityDialogCommon.buttonSwap, 1 = cross.
 * The hints name the PSP's buttons, as the game's own screens do. */
void persona_dialog_buttons(uint32_t params, uint32_t *ok, uint32_t *back, const char **ok_key, const char **back_key) {
    int cross = psp_read32(params + 8) == 1;
    *ok   = cross ? BTN_CROSS : BTN_CIRCLE;  *ok_key   = cross ? "✕" : "○";
    *back = cross ? BTN_CIRCLE : BTN_CROSS;  *back_key = cross ? "○" : "✕";
}

/* SceUtilityMsgDialogParams, after the 0x30-byte common header (PPSSPP's
 * semantics for versions: V1 572 bytes, V2 580, V3 708). */
#define MSG_RESULT   0x30
#define MSG_TYPE     0x34      /* 0 error code, 1 text */
#define MSG_ERRORNUM 0x38
#define MSG_STRING   0x3C      /* char[512] */
#define MSG_OPTIONS  0x23C
#define MSG_PRESSED  0x240
#define OPT_YESNO     0x10
#define OPT_OK        0x20     /* V3 only */
#define OPT_NOCANCEL  0x80     /* V3 only */
#define OPT_DEFAULT_NO 0x100

static struct {
    int status, done, yesno, ok_row, cancel, cancel_code, sel;
    uint32_t p, ok_btn, back_btn;
    char text[520], hint[64];
} g_msg;

static void msg_show(void) {
    persona_panel panel = { g_msg.text, { 0 }, 0, g_msg.sel, g_msg.hint };
    if (g_msg.yesno)       { panel.rows[0] = "Yes"; panel.rows[1] = "No"; panel.count = 2; }
    else if (g_msg.ok_row) { panel.rows[0] = "OK"; panel.count = 1; }
    persona_overlay_show(&panel);
}

static void msg_answer(uint32_t pressed) {
    psp_write32(g_msg.p + MSG_RESULT, 0);
    psp_write32(g_msg.p + MSG_PRESSED, pressed);
    persona_overlay_hide();
    g_msg.done = 1;
}

static void msg_step(void) {
    if (g_msg.status != STATUS_VISIBLE || g_msg.done) return;
    uint32_t b = persona_overlay_pressed();
    int confirm = g_msg.yesno || g_msg.ok_row || !g_msg.cancel;   /* never a dialog with no way out */
    if (g_msg.yesno && (b & (BTN_UP | BTN_LEFT)) && g_msg.sel)     { g_msg.sel = 0; msg_show(); }
    if (g_msg.yesno && (b & (BTN_DOWN | BTN_RIGHT)) && !g_msg.sel) { g_msg.sel = 1; msg_show(); }
    if (confirm && (b & g_msg.ok_btn))           msg_answer(g_msg.yesno ? (uint32_t)(g_msg.sel ? 2 : 1) : 1);
    else if (g_msg.cancel && (b & g_msg.back_btn)) msg_answer((uint32_t)g_msg.cancel_code);
}

static void hle_MsgDialogInitStart(void) {
    uint32_t p = psp_arg(0), size = psp_read32(p), opt = psp_read32(p + MSG_OPTIONS);
    int v3 = size >= 708;
    const char *ok_key, *back_key;
    memset(&g_msg, 0, sizeof g_msg);
    g_msg.p = p;
    g_msg.yesno  = (opt & OPT_YESNO) != 0;
    g_msg.ok_row = !g_msg.yesno && v3 && (opt & OPT_OK);
    g_msg.cancel = !(v3 && (opt & OPT_NOCANCEL));
    g_msg.cancel_code = v3 || (size == 580 && g_msg.yesno) ? 3 : 0;
    g_msg.sel = g_msg.yesno && (opt & OPT_DEFAULT_NO);
    persona_dialog_buttons(p, &g_msg.ok_btn, &g_msg.back_btn, &ok_key, &back_key);

    if (psp_read32(p + MSG_TYPE) == 0)
        snprintf(g_msg.text, sizeof g_msg.text, "An error occurred. (%08X)", psp_read32(p + MSG_ERRORNUM));
    else
        for (int i = 0; i < 512 && (g_msg.text[i] = (char)psp_read8(p + MSG_STRING + i)); i++) {}
    int confirm = g_msg.yesno || g_msg.ok_row || !g_msg.cancel;
    snprintf(g_msg.hint, sizeof g_msg.hint, "%s%s%s%s%s", confirm ? ok_key : "", confirm ? " OK" : "",
             confirm && g_msg.cancel ? "    " : "", g_msg.cancel ? back_key : "", g_msg.cancel ? " Back" : "");
    if (getenv("PERSONA_TRACE_DIALOG"))
        fprintf(stderr, "msgdialog: size %u options 0x%X \"%s\"\n", size, opt, g_msg.text);

    psp_write32(p + MSG_RESULT, 0);
    persona_overlay_input_reset();
    msg_show();
    g_msg.status = STATUS_VISIBLE;
    psp_ret(0);
}
static void hle_MsgDialogUpdate(void)        { msg_step(); psp_ret(0); }
static void hle_MsgDialogGetStatus(void)     { msg_step(); psp_ret(persona_dialog_status(&g_msg.status, g_msg.done)); }
static void hle_MsgDialogShutdownStart(void) { persona_overlay_hide(); g_msg.status = STATUS_FINISHED; psp_ret(0); }

/* ---- sceSas extras: remembered, not yet acted on ---- */

static uint32_t g_sas_grain = 256, g_sas_outputmode;
static void hle_SasGetGrain(void)       { psp_ret(g_sas_grain); }
static void hle_SasSetGrain(void)       { g_sas_grain = psp_arg(1); psp_ret(0); }
static void hle_SasGetOutputmode(void)  { psp_ret(g_sas_outputmode); }
static void hle_SasSetOutputmode(void)  { g_sas_outputmode = psp_arg(1); psp_ret(0); }
/* shortcut: reports every voice silent; read the real heights, as psprecomp's __sceSasGetEnvelopeHeight
 * (sascore.c) does for one voice, if the game turns out to need them. */
static void hle_SasGetAllEnvelopeHeights(void) {
    uint32_t heights = psp_arg(1);
    for (uint32_t i = 0; i < 32; i++) psp_write32(heights + i * 4, 0);
    psp_ret(0);
}

/* ---- calls that only need to succeed ---- */

static void hle_ok(void) { psp_ret(0); }
static void hle_LoadModule(void) { psp_ret(0x00002000u); } /* a positive module id */

void persona_hle_register(void) {
    const char *fps = getenv("PERSONA_DUNGEON_FPS");
    g_dungeon_vblanks = !fps ? 0 : atoi(fps) == 60 ? 1 : atoi(fps) == 30 ? 2 : atoi(fps) == 20 ? 3 : 0;
    if (g_dungeon_vblanks) fprintf(stderr, "persona: dungeons at %s frames a second\n", fps);
    psp_hle_register(0x89AA9906, "IoFileMgrForUser", "sceIoOpenAsync",   hle_OpenAsync);
    psp_hle_register(0xA0B5A7C2, "IoFileMgrForUser", "sceIoReadAsync",   hle_ReadAsync);
    psp_hle_register(0x71B19E77, "IoFileMgrForUser", "sceIoLseekAsync",  hle_LseekAsync);
    psp_hle_register(0xFF5940B6, "IoFileMgrForUser", "sceIoCloseAsync",  hle_CloseAsync);
    psp_hle_register(0x3251EA56, "IoFileMgrForUser", "sceIoPollAsync",   hle_WaitAsync);
    psp_hle_register(0x35DBD746, "IoFileMgrForUser", "sceIoWaitAsyncCB", hle_WaitAsync);
    psp_hle_register(0x54F5FB11, "IoFileMgrForUser", "sceIoDevctl",      hle_ok);

    psp_hle_register(0x6B4A146C, "sceUmdUser", "sceUmdGetDriveStat",    hle_UmdGetDriveStat);
    psp_hle_register(0x46EBB729, "sceUmdUser", "sceUmdCheckMedium",     hle_UmdCheckMedium);
    psp_hle_register(0xC6183D47, "sceUmdUser", "sceUmdActivate",        hle_ok);
    psp_hle_register(0xE83742BA, "sceUmdUser", "sceUmdDeactivate",      hle_ok);
    psp_hle_register(0x8EF08FCE, "sceUmdUser", "sceUmdWaitDriveStat",   hle_ok);
    psp_hle_register(0x4A9E5E29, "sceUmdUser", "sceUmdWaitDriveStatCB", hle_ok);
    psp_hle_register_unnamed(0x6AF9B50A, "sceUmdUser", hle_ok);

    psp_hle_register(0x19CFF145, "ThreadManForUser", "sceKernelCreateLwMutex", hle_CreateLwMutex);
    psp_hle_register(0x60107536, "ThreadManForUser", "sceKernelDeleteLwMutex", hle_ok);
    psp_hle_register(0xBEA46419, "Kernel_Library",   "sceKernelLockLwMutex",   hle_LockLwMutex);
    psp_hle_register(0x15B6446B, "Kernel_Library",   "sceKernelUnlockLwMutex", hle_UnlockLwMutex);

    psp_hle_register(0x6D212BAC, "ThreadManForUser", "sceKernelWaitSemaCB",            hle_WaitSemaCB);
    psp_hle_register(0x383F7BCC, "ThreadManForUser", "sceKernelTerminateDeleteThread", hle_TerminateDeleteThread);
    psp_hle_register(0x369ED59D, "ThreadManForUser", "sceKernelGetSystemTimeLow",      hle_GetSystemTimeLow);
    psp_hle_register(0xA66B0120, "ThreadManForUser", "sceKernelReferEventFlagStatus",  hle_ReferEventFlagStatus);

    psp_hle_register(0x8EB9EC49, "sceDisplay", "sceDisplayWaitVblankCB",   hle_WaitVblankCB);
    psp_hle_register(0xCA04A2B9, "InterruptManager", "sceKernelRegisterSubIntrHandler", hle_RegisterSubIntrHandler);
    psp_hle_register(0x9C6EAAD7, "sceDisplay", "sceDisplayGetVcount",      hle_GetVcount);
    psp_hle_register(0x4D4E10EC, "sceDisplay", "sceDisplayIsVblank",       hle_ok);
    psp_hle_register(0xDBA6C4C4, "sceDisplay", "sceDisplayGetFramePerSec", hle_GetFramePerSec);

    psp_hle_register(0x6FF40ACC, "sceRtc", "sceRtcGetTick",                  hle_RtcGetTick);
    psp_hle_register(0xE7C27D1B, "sceRtc", "sceRtcGetCurrentClockLocalTime", hle_RtcGetCurrentClockLocalTime);

    psp_hle_register(0x2AD8E239, "sceUtility", "sceUtilityMsgDialogInitStart",     hle_MsgDialogInitStart);
    psp_hle_register(0x9A1C91D7, "sceUtility", "sceUtilityMsgDialogGetStatus",     hle_MsgDialogGetStatus);
    psp_hle_register(0x95FC253B, "sceUtility", "sceUtilityMsgDialogUpdate",        hle_MsgDialogUpdate);
    psp_hle_register(0x67AF3428, "sceUtility", "sceUtilityMsgDialogShutdownStart", hle_MsgDialogShutdownStart);
    psp_hle_register(0x2A2B3DE0, "sceUtility", "sceUtilityLoadModule",             hle_ok);

    psp_hle_register(0xBD11B7C2, "sceSasCore", "__sceSasGetGrain",              hle_SasGetGrain);
    psp_hle_register(0xD1E0A01E, "sceSasCore", "__sceSasSetGrain",              hle_SasSetGrain);
    psp_hle_register(0xE175EF66, "sceSasCore", "__sceSasGetOutputmode",         hle_SasGetOutputmode);
    psp_hle_register(0xE855BF76, "sceSasCore", "__sceSasSetOutputmode",         hle_SasSetOutputmode);
    psp_hle_register(0x07F58C24, "sceSasCore", "__sceSasGetAllEnvelopeHeights", hle_SasGetAllEnvelopeHeights);
    psp_hle_register(0xE1CD9561, "sceSasCore", "__sceSasSetVoicePCM",           hle_ok);

    psp_hle_register(0x36AA6E91, "sceImpose",        "sceImposeSetLanguageMode",      hle_ok);
    psp_hle_register(0x3EE30821, "UtilsForUser",     "sceKernelDcacheWritebackRange", hle_ok);
    psp_hle_register(0x977DE386, "ModuleMgrForUser", "sceKernelLoadModule",           hle_LoadModule);
    psp_hle_register_unnamed(0x8F2DF740, "ModuleMgrForUser", hle_ok);
    psp_hle_register_unnamed(0x91DE343C, "SysMemUserForUser", hle_ok);
}
