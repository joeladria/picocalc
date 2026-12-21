#include "term.h"

#include <string.h>

void term_init(term_t *t) {
    term_clear(t);
}

void term_clear(term_t *t) {
    memset(t->ch, ' ', sizeof t->ch);
    memset(t->attr, ATTR(C_TEXT, C_BG), sizeof t->attr);
    memset(t->dirty, 1, sizeof t->dirty);
    t->cursor_row = t->cursor_col = -1;
}

void term_fill_row(term_t *t, int row, uint8_t attr) {
    if (row < 0 || row >= TERM_ROWS) return;
    memset(t->ch[row], ' ', TERM_COLS);
    memset(t->attr[row], attr, TERM_COLS);
    t->dirty[row] = 1;
}

/* Decode one UTF-8 sequence; returns bytes consumed. Non-ASCII maps to '?'. */
static int next_cell(const char *s, uint8_t *out) {
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) {
        *out = (c < 0x20) ? ' ' : c;
        return 1;
    }
    int n = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
    for (int i = 1; i < n; i++)
        if (!s[i]) { n = i; break; }
    *out = '?';
    return n;
}

static int text_len(const char *s) {
    int n = 0;
    uint8_t c;
    while (*s) {
        s += next_cell(s, &c);
        n++;
    }
    return n;
}

int term_text(term_t *t, int row, int col, uint8_t attr, const char *s, int maxw) {
    if (row < 0 || row >= TERM_ROWS || col >= TERM_COLS) return 0;
    if (maxw <= 0 || col + maxw > TERM_COLS) maxw = TERM_COLS - col;
    int w = 0;
    while (*s && w < maxw) {
        uint8_t c;
        s += next_cell(s, &c);
        t->ch[row][col + w] = c;
        t->attr[row][col + w] = attr;
        w++;
    }
    t->dirty[row] = 1;
    return w;
}

int term_text_clip(term_t *t, int row, int col, uint8_t attr, const char *s, int maxw) {
    if (maxw <= 0 || col + maxw > TERM_COLS) maxw = TERM_COLS - col;
    if (text_len(s) <= maxw) return term_text(t, row, col, attr, s, maxw);
    int w = term_text(t, row, col, attr, s, maxw - 1);
    t->ch[row][col + w] = '>';
    t->attr[row][col + w] = ATTR(C_DIM, ATTR_BG(attr));
    return w + 1;
}

void term_row_string(const term_t *t, int row, char *out) {
    memcpy(out, t->ch[row], TERM_COLS);
    int n = TERM_COLS;
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = 0;
}
