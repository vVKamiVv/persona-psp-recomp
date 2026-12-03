/* Persona PSP recomp: host entry point.
 *
 * For now this only registers every recompiled function, which forces the
 * linker to resolve the whole generated corpus against the psprecomp runtime.
 * Loading the module image and calling module_start comes next. */
#include <stdio.h>

void psp_recomp_register(void); /* generated/persona_register.c */

int main(void) {
    psp_recomp_register();
    puts("persona: recompiled functions registered");
    return 0;
}
