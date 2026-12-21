/*
 * A character grid the UI draws into. The platform turns dirty rows into pixels (8x12 font on
 * the PicoCalc's 320x320 panel = 40x26 cells), ANSI escapes (simulator) or nothing (tests).
 * 40*26*2 bytes: no framebuffer needed (a 320x320 RGB565 framebuffer would be 200 KB).
 */
#ifndef CASSETTA_TERM_H
#define CASSETTA_TERM_H

#include <stdint.h>

#define TERM_COLS 40
#define TERM_ROWS 26

/* Colors: index into the platform palette (Cassetta's dark theme). */
enum {
    C_BG = 0,     /* night #0A0F14 */
    C_TEXT = 1,   /* paper #F4F7FA */
    C_DIM = 2,    /* silver #B8C5D1 at half */
    C_ACCENT = 3, /* teal #2DD4BF */
    C_BAR = 4,    /* header/footer background #0F1B26 */
    C_SEL = 5,    /* selection background #0D9488 */
    C_WARN = 6,   /* amber #F59E0B */
    C_ERR = 7,    /* red #F87171 */
    C_COUNT
};

#define ATTR(fg, bg) ((uint8_t)(((bg) << 4) | (fg)))
#define ATTR_FG(a) ((a) & 15)
#define ATTR_BG(a) ((a) >> 4)

typedef struct {
    uint8_t ch[TERM_ROWS][TERM_COLS];
    uint8_t attr[TERM_ROWS][TERM_COLS];
    uint8_t dirty[TERM_ROWS];
    int cursor_row, cursor_col; /* -1 when hidden */
} term_t;

void term_init(term_t *t);
void term_clear(term_t *t);
void term_fill_row(term_t *t, int row, uint8_t attr);
/* Draw UTF-8 text at (row, col), at most maxw cells (maxw <= 0: to the right edge). Characters
 * outside ASCII become '?'. Returns the number of cells written. */
int term_text(term_t *t, int row, int col, uint8_t attr, const char *s, int maxw);
/* Like term_text, but ends with '>' when the text did not fit. */
int term_text_clip(term_t *t, int row, int col, uint8_t attr, const char *s, int maxw);
/* Read back a row as a NUL-terminated string (for tests). */
void term_row_string(const term_t *t, int row, char *out);

#endif
