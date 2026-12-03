/* Persona PSP recomp: host entry point.
 *
 * Loads the relocated module image, sets up the psprecomp runtime and calls
 * module_start. Usage: persona [image] [root] [seconds] [iso]
 *   image  flat image from `allegrexrecomp relocate` (default extracted/EBOOT.reloc.prx)
 *   root   folder holding disc/ (the extracted ISO) and ms/ (default extracted) */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/module.h>

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

void psp_recomp_register(void);   /* generated/persona_register.c */
void persona_hle_register(void);  /* src/hle_persona.c */
void persona_io_register(const char *root, const char *iso); /* src/io_persona.c */
uint64_t persona_io_bytes_read(void);

/* Facts about ULUS-10432's EBOOT (see docs/research.md). */
#define BASE        0x08804000u  /* where the PSP loader puts the module */
#define IMAGE_SIZE  0x0051484Cu  /* .text through .bss, as `relocate` writes it */
#define ENTRY       (BASE + 0x114u)
#define MODINFO     (BASE + 0x17D638u)
#define GP          (BASE + 0x2634C0u + 0x962D0u)  /* module info's gp is relative to the data segment */
#define HEAP_LO     0x08C00000u  /* psprecomp's default heap start (sysmem.c) */

static void on_budget(void) {
    fprintf(stderr, "persona: dispatch budget exhausted, stopping\n");
    psp_trace_dump();
    psp_hle_dump_counts(stderr, 25);
    exit(3);
}

int main(int argc, char **argv) {
    const char *image = argc > 1 ? argv[1] : "extracted/EBOOT.reloc.prx";
    const char *root  = argc > 2 ? argv[2] : "extracted";

    FILE *f = fopen(image, "rb");
    if (!f) { fprintf(stderr, "persona: cannot open %s\n", image); return 1; }
    static uint8_t buf[IMAGE_SIZE + 1];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != IMAGE_SIZE) {
        fprintf(stderr, "persona: %s is %zu bytes, expected %u (wrong dump or not relocated to 0x%08X?)\n",
                image, n, IMAGE_SIZE, BASE);
        return 1;
    }

    if (psp_mem_init() != 0) { fprintf(stderr, "persona: memory init failed\n"); return 1; }
    psp_cpu_reset();
    psp_hle_init();
    persona_hle_register();
    psp_io_set_root(root);               /* still used by psprecomp's sceIoGetstat/sceIoRename */
    persona_io_register(root, argc > 4 ? argv[4] : NULL);

    if (psp_mem_write_block(BASE, buf, IMAGE_SIZE) != 0) {
        fprintf(stderr, "persona: cannot place the image at 0x%08X\n", BASE);
        return 1;
    }
    /* Our image runs past the heap's start; reserve the overlap so the
     * allocator never hands out memory the module occupies.
     * shortcut: relies on first-fit from the heap bottom; replace with a heap-range API if psprecomp grows one. */
    uint32_t reserved = psp_sysmem_alloc(BASE + IMAGE_SIZE - HEAP_LO, 0);
    if (reserved != HEAP_LO) {
        fprintf(stderr, "persona: heap reservation landed at 0x%08X, expected 0x%08X\n", reserved, HEAP_LO);
        return 1;
    }

    psp_module m = { BASE, BASE + IMAGE_SIZE, ENTRY, psp_read32(MODINFO + 32), 0, 0 };
    if (m.gp != GP) {
        fprintf(stderr, "persona: module info gp is 0x%08X, expected 0x%08X\n", m.gp, GP);
        return 1;
    }

    psp_recomp_register();
    psp_dispatch_set_budget(2000000000ull, on_budget); /* a hung run reports instead of spinning forever */

    fprintf(stderr, "persona: starting module_start at 0x%08X (gp 0x%08X)\n", m.entry, m.gp);
    uint32_t rc = psp_module_start(&m);
    fprintf(stderr, "persona: module_start returned 0x%08X after %llu dispatched calls\n",
            rc, (unsigned long long)psp_dispatch_calls());

    /* With PSPRECOMP_REAL_THREADS, module_start only starts the game's threads;
     * they run while the boot thread keeps yielding (docs/THREADING.md). */
    const double seconds = argc > 3 ? atof(argv[3]) : 30.0;
    const clock_t until = clock() + (clock_t)(seconds * CLOCKS_PER_SEC);
    while (!psp_exit_requested() && clock() < until)
        psp_threadman_yield();

    fprintf(stderr, "\npersona: stopped after %.0f s%s\n", seconds, psp_exit_requested() ? " (game asked to exit)" : "");
    fprintf(stderr, "  dispatched calls  %llu\n", (unsigned long long)psp_dispatch_calls());
    fprintf(stderr, "  vblanks           %llu\n", (unsigned long long)psp_display_vblanks());
    fprintf(stderr, "  GE commands       %llu\n", (unsigned long long)psp_ge_command_count());
    fprintf(stderr, "  disc bytes read   %llu\n", (unsigned long long)persona_io_bytes_read());
    fprintf(stderr, "  threads created/started %llu/%llu, switches %llu\n",
            (unsigned long long)psp_threadman_created(), (unsigned long long)psp_threadman_started(),
            (unsigned long long)psp_threadman_switches());
    fprintf(stderr, "  unimplemented firmware calls %llu\n", (unsigned long long)psp_hle_unimplemented_calls());
    if (psp_display_capture("build/last_frame.ppm") == 0)
        fprintf(stderr, "  screen saved to build/last_frame.ppm\n");
    psp_threadman_dump(stderr);
    psp_hle_dump_counts(stderr, 30);
    fflush(stderr);
    _exit(0); /* guest host threads are still live; skip teardown (THREADING.md) */
}
