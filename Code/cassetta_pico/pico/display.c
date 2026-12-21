/*
 * The text grid on the PicoCalc's 320x320 SPI panel (ST7365P, driven like an ILI9488 in 18-bit
 * mode by Code/picocalc_helloworld/lcdspi). Only cells that changed since the last frame are
 * sent; each cell is one 8x12 window written in a single SPI burst.
 */
#include <string.h>

#include "hardware/spi.h"
#include "lcdspi.h"
#include "platform.h"

extern const unsigned char font1[];
extern void define_region_spi(int xstart, int ystart, int xend, int yend, int rw);
extern void draw_rect_spi(int x1, int y1, int x2, int y2, int c);

#define CELL_W 8
#define CELL_H 12
#define FONT_FIRST 0x20
#define FONT_COUNT 0xE0

/* Cassetta's dark theme (see core/term.h) */
static const uint32_t palette[C_COUNT] = {
    0x0A0F14, /* C_BG night */
    0xF4F7FA, /* C_TEXT paper */
    0x8A99A8, /* C_DIM */
    0x2DD4BF, /* C_ACCENT teal */
    0x0F1B26, /* C_BAR ink */
    0x0D9488, /* C_SEL deep teal */
    0xF59E0B, /* C_WARN amber */
    0xF87171, /* C_ERR red */
};

static uint8_t shown_ch[TERM_ROWS][TERM_COLS];
static uint8_t shown_attr[TERM_ROWS][TERM_COLS];
static int shown_valid;
static int shown_cursor_row = -1, shown_cursor_col = -1;

static void draw_cell(int row, int col, uint8_t ch, uint8_t attr, int cursor) {
    static uint8_t px[CELL_W * CELL_H * 3];
    uint32_t fg = palette[ATTR_FG(attr) % C_COUNT], bg = palette[ATTR_BG(attr) % C_COUNT];
    if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) ch = '?';
    const unsigned char *glyph = font1 + 4 + (ch - FONT_FIRST) * CELL_H;
    uint8_t *p = px;
    for (int y = 0; y < CELL_H; y++) {
        uint8_t bits = glyph[y];
        if (cursor && y >= CELL_H - 2) bits = 0xFF; /* underline cursor */
        for (int x = 0; x < CELL_W; x++) {
            uint32_t c = (bits & (0x80 >> x)) ? fg : bg;
            *p++ = (uint8_t)(c >> 16);
            *p++ = (uint8_t)(c >> 8);
            *p++ = (uint8_t)c;
        }
    }
    int x0 = col * CELL_W, y0 = row * CELL_H;
    define_region_spi(x0, y0, x0 + CELL_W - 1, y0 + CELL_H - 1, 1);
    hw_send_spi(px, sizeof px);
    lcd_spi_raise_cs();
}

void display_init(void) {
    lcd_init();
    draw_rect_spi(0, 0, LCD_WIDTH - 1, LCD_HEIGHT - 1, (int)palette[C_BG]);
    shown_valid = 0;
}

void pf_present(term_t *t) {
    for (int r = 0; r < TERM_ROWS; r++) {
        int cursor_row = (r == t->cursor_row) || (r == shown_cursor_row);
        if (!t->dirty[r] && shown_valid && !cursor_row) continue;
        for (int c = 0; c < TERM_COLS; c++) {
            int cursor = (r == t->cursor_row && c == t->cursor_col);
            int was_cursor = (r == shown_cursor_row && c == shown_cursor_col);
            if (shown_valid && !cursor && !was_cursor && shown_ch[r][c] == t->ch[r][c] && shown_attr[r][c] == t->attr[r][c])
                continue;
            draw_cell(r, c, t->ch[r][c], t->attr[r][c], cursor);
            shown_ch[r][c] = t->ch[r][c];
            shown_attr[r][c] = t->attr[r][c];
        }
        t->dirty[r] = 0;
    }
    shown_cursor_row = t->cursor_row;
    shown_cursor_col = t->cursor_col;
    shown_valid = 1;
}
