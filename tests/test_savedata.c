/* src/savedata_persona.c and the message dialog without the game: the slot
 * picker driven by button presses (list-save, overwrite, back out, list-load,
 * "no data"), the auto modes, and Yes/No/Back on a message. Run from the build
 * tree; saves go under ./test_savedata_tmp. */
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <stdio.h>
#include <string.h>

void persona_hle_register(void);
void persona_savedata_register(const char *root);

#define PARAM 0x09000000u
#define LIST  0x09001000u
#define BUF   0x09002000u
#define ROOT  "test_savedata_tmp"
#define SLOT0 ROOT "/ms/PSP/SAVEDATA/ULUS104320000/PERSONA.SAV"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void put_str(uint32_t a, const char *s, int n) {
    for (int i = 0; i < n; i++) psp_write8(a + i, (uint8_t)(i < (int)strlen(s) ? s[i] : 0));
}

#define CROSS  0x4000u   /* confirms: buttonSwap is 1 below */
#define CIRCLE 0x2000u
#define UP     0x0010u
#define DOWN   0x0040u

/* One frame with `buttons` held, then one with none, as the game drives a dialog. */
static void press_on(uint32_t update_nid, uint32_t buttons) {
    psp_ctrl_set(buttons, 128, 128);
    psp_hle_call(update_nid);
    psp_ctrl_set(0, 128, 128);
    psp_hle_call(update_nid);
}
static void press(uint32_t buttons) { press_on(0xD4B95FFB, buttons); }   /* sceUtilitySavedataUpdate */

/* The message dialog Persona shows after an empty load list (V3, Yes/No,
 * starting on No), answered with `keys`; returns buttonPressed. */
static uint32_t cancel_load(const uint32_t *keys, int n) {
    for (uint32_t i = 0; i < 708; i += 4) psp_write32(PARAM + i, 0);
    psp_write32(PARAM, 708);
    psp_write32(PARAM + 8, 1);                     /* buttonSwap: cross confirms */
    psp_write32(PARAM + 0x34, 1);                  /* text */
    put_str(PARAM + 0x3C, "Cancel load?", 512);
    psp_write32(PARAM + 0x23C, 0x111);             /* YESNO | DEFAULT_NO, as the game passes */
    psp_cpu.r[PSP_REG_A0] = PARAM;
    psp_hle_call(0x2AD8E239);                      /* sceUtilityMsgDialogInitStart */
    for (int i = 0; i < n; i++) press_on(0x95FC253B, keys[i]);   /* sceUtilityMsgDialogUpdate */
    psp_hle_call(0x9A1C91D7);                      /* GetStatus: VISIBLE, then QUIT */
    psp_hle_call(0x9A1C91D7);
    int quit = psp_cpu.r[PSP_REG_V0] == 3;
    psp_hle_call(0x67AF3428);                      /* ShutdownStart */
    psp_hle_call(0x9A1C91D7);                      /* FINISHED, then NONE */
    return quit ? psp_read32(PARAM + 0x240) : 0xFFFFFFFFu;
}

static uint32_t status(void) {
    psp_hle_call(0x8874DBE0);                      /* sceUtilitySavedataGetStatus */
    return psp_cpu.r[PSP_REG_V0];
}

/* Answered: the dialog reports VISIBLE once more, then QUIT. */
static int closed(void) { return status() == 2 && status() == 3; }

static uint32_t run(uint32_t mode, const char *save, const char *data) {
    for (uint32_t i = 0; i < 0x600; i += 4) psp_write32(PARAM + i, 0);
    psp_write32(PARAM, 0x600);
    psp_write32(PARAM + 8, 1);                     /* buttonSwap: cross confirms */
    put_str(PARAM + 0x80 + 0x80, "Persona test", 0x80);   /* sfoParam.savedataTitle */
    psp_write32(PARAM + 0x30, mode);
    put_str(PARAM + 0x3C, "ULUS10432", 13);
    put_str(PARAM + 0x4C, save, 20);
    psp_write32(PARAM + 0x60, LIST);
    put_str(PARAM + 0x64, "PERSONA.SAV", 13);
    psp_write32(PARAM + 0x74, BUF);
    psp_write32(PARAM + 0x78, 64);
    psp_write32(PARAM + 0x7C, data ? (uint32_t)strlen(data) : 0);
    put_str(BUF, data ? data : "", 64);
    psp_cpu.r[PSP_REG_A0] = PARAM;
    psp_hle_call(0x50C4CD57);                      /* sceUtilitySavedataInitStart */
    return psp_read32(PARAM + 0x1C);
}

int main(void) {
    remove(SLOT0);
    remove(ROOT "/ms/PSP/SAVEDATA/ULUS10432SYSI/PERSONA.SAV");
    psp_mem_init();
    psp_cpu_reset();
    psp_hle_init();
    persona_hle_register();
    persona_savedata_register(ROOT);
    put_str(LIST, "0000", 20); put_str(LIST + 20, "0001", 20); put_str(LIST + 40, "", 20);

    CHECK(run(0, "SYSI", NULL) == 0x80110307u);    /* AUTOLOAD, nothing saved */
    CHECK(closed());                          /* VISIBLE once, then QUIT */

    run(4, "0000", NULL);                          /* LISTLOAD, nothing saved: a message */
    CHECK(status() == 2);                          /* waits for the player */
    press(CROSS);
    CHECK(psp_read32(PARAM + 0x1C) == 0x80110307u && closed());

    run(5, "0000", "first");                       /* LISTSAVE starts on the first empty slot */
    press(CROSS);
    CHECK(psp_read32(PARAM + 0x1C) == 0 && closed());

    run(5, "0001", "second");                      /* starts on 0000 again, which is used */
    press(CROSS);                                  /* asks to overwrite, on "No" */
    CHECK(status() == 2);
    press(UP);                                     /* "Yes" */
    press(CROSS);
    CHECK(psp_read32(PARAM + 0x1C) == 0 && closed());
    FILE *f = fopen(SLOT0, "rb");
    char got[16] = { 0 };
    CHECK(f != NULL);
    if (f) { fread(got, 1, sizeof got - 1, f); fclose(f); }
    CHECK(!strcmp(got, "second"));

    run(5, "", "third");                           /* back out: result 1, nothing written */
    press(DOWN);
    press(CIRCLE);
    CHECK(psp_read32(PARAM + 0x1C) == 1 && closed());

    run(4, "", NULL);                              /* LISTLOAD lists 0000 only */
    press(CROSS);
    CHECK(psp_read32(PARAM + 0x1C) == 0 && psp_read32(PARAM + 0x7C) == 6);
    CHECK(psp_read8(BUF) == 's' && psp_read8(PARAM + 0x4C) == '0' && psp_read8(PARAM + 0x4F) == '0');

    CHECK(run(1, "SYSI", "sys") == 0);             /* AUTOSAVE */
    CHECK(run(0, "SYSI", NULL) == 0 && psp_read32(PARAM + 0x7C) == 3);

    const uint32_t no[] = { CROSS }, yes[] = { UP, CROSS }, back[] = { CIRCLE };
    CHECK(cancel_load(no, 1) == 2);
    CHECK(cancel_load(yes, 2) == 1);
    CHECK(cancel_load(back, 1) == 3);              /* V3: Back answers 3 */

    /* AUTODELETE, as the game drops its suspend save once loaded. */
    CHECK(run(9, "SYSI", NULL) == 0);
    CHECK(run(0, "SYSI", NULL) == 0x80110307u);
    CHECK(run(9, "SYSI", NULL) == 0x80110347u);

    /* sceRtcGetTick(date, &tick), which Persona's play-time clock uses. */
    psp_write16(BUF, 2000); psp_write16(BUF + 2, 3); psp_write16(BUF + 4, 1);
    psp_write16(BUF + 6, 12); psp_write16(BUF + 8, 34); psp_write16(BUF + 10, 56);
    psp_write32(BUF + 12, 789);
    psp_cpu.r[PSP_REG_A0] = BUF;
    psp_cpu.r[PSP_REG_A1] = BUF + 32;
    psp_hle_call(0x6FF40ACC);
    uint64_t tick = psp_read32(BUF + 32) | (uint64_t)psp_read32(BUF + 36) << 32;
    CHECK(psp_cpu.r[PSP_REG_V0] == 0 && tick == 63087510896000789ull);   /* from Python's datetime */

    puts(failures ? "test_savedata: FAILED" : "test_savedata: ok");
    return failures != 0;
}
