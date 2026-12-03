/* Round trip through src/savedata_persona.c without the game: list-save, save
 * again to the same slot, list-load the newest, and "no data" for a missing
 * file. Run from the build tree; saves go under ./test_savedata_tmp. */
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

static uint32_t run(uint32_t mode, const char *save, const char *data) {
    for (uint32_t i = 0; i < 0x600; i += 4) psp_write32(PARAM + i, 0);
    psp_write32(PARAM, 0x600);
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
    CHECK(run(4, "0000", NULL) == 0x80110307u);    /* LISTLOAD, nothing saved */
    CHECK(run(5, "0000", "first") == 0);           /* LISTSAVE -> first empty slot, 0000 */
    CHECK(run(5, "0001", "second") == 0);          /* same slot again, not 0001 */
    FILE *f = fopen(SLOT0, "rb");
    char got[16] = { 0 };
    CHECK(f != NULL);
    if (f) { fread(got, 1, sizeof got - 1, f); fclose(f); }
    CHECK(!strcmp(got, "second"));
    CHECK(run(4, "", NULL) == 0);                  /* LISTLOAD -> newest, 0000 */
    CHECK(psp_read32(PARAM + 0x7C) == 6);
    CHECK(psp_read8(BUF) == 's' && psp_read8(PARAM + 0x4C) == '0' && psp_read8(PARAM + 0x4F) == '0');
    CHECK(run(1, "SYSI", "sys") == 0);             /* AUTOSAVE */
    CHECK(run(0, "SYSI", NULL) == 0 && psp_read32(PARAM + 0x7C) == 3);

    puts(failures ? "test_savedata: FAILED" : "test_savedata: ok");
    return failures != 0;
}
