/* The system dialogs' screen (src/overlay_persona.c). */
#pragma once
#include <stdint.h>

#define PANEL_MAX_ROWS 64

typedef struct {
    const char *message;                 /* wraps to the panel; may be NULL */
    const char *rows[PANEL_MAX_ROWS];    /* choices, one per line */
    int         count, selected;
    const char *hint;                    /* small line at the bottom, e.g. "X OK  O Back" */
} persona_panel;

/* PSP button bits */
#define BTN_UP     0x0010
#define BTN_RIGHT  0x0020
#define BTN_DOWN   0x0040
#define BTN_LEFT   0x0080
#define BTN_CIRCLE 0x2000
#define BTN_CROSS  0x4000

void     persona_overlay_register(void);
void     persona_overlay_show(const persona_panel *p);
void     persona_overlay_hide(void);
void     persona_overlay_input_reset(void);   /* call when a dialog opens: held buttons don't count */
uint32_t persona_overlay_pressed(void);       /* buttons newly pressed since the last call */
