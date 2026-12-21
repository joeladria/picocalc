/*
 * Desktop simulator: the same core and UI as the device, drawn in a terminal (40x26, the
 * PicoCalc's grid), with sockets + OpenSSL standing in for lwIP + mbedTLS.
 *
 *   cassetta_sim                       interactive (arrows, Enter, Esc, F1, Tab, /, r)
 *   cassetta_sim --keys "<f1><down>"   scripted: send keys, print the final screen as text
 *
 * Settings are kept in $CASSETTA_SIM_STORE (default ./cassetta-sim.bin).
 */
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

#include "keys.h"
#include "platform.h"
#include "ui.h"

static const char *store_path(void) {
    const char *p = getenv("CASSETTA_SIM_STORE");
    return p ? p : "cassetta-sim.bin";
}

/* ---------------- network ---------------- */

struct pf_conn {
    int fd;
    SSL_CTX *ctx;
    SSL *ssl;
};

int pf_conn_open(pf_conn **out, const char *host, uint16_t port, int tls, uint8_t fp[32], char *err, size_t errlen) {
    char portstr[8];
    snprintf(portstr, sizeof portstr, "%u", port);
    struct addrinfo hints = {0}, *res = NULL;
    hints.ai_socktype = SOCK_STREAM;
    int rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0) {
        snprintf(err, errlen, "%s", gai_strerror(rc));
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *a = res; a; a = a->ai_next) {
        fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, a->ai_addr, a->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        snprintf(err, errlen, "%s", strerror(errno));
        return -1;
    }
    pf_conn *c = calloc(1, sizeof *c);
    c->fd = fd;
    if (tls) {
        c->ctx = SSL_CTX_new(TLS_client_method());
        SSL_CTX_set_verify(c->ctx, SSL_VERIFY_NONE, NULL); /* the core pins the fingerprint */
        c->ssl = SSL_new(c->ctx);
        SSL_set_tlsext_host_name(c->ssl, host);
        SSL_set_fd(c->ssl, fd);
        if (SSL_connect(c->ssl) != 1) {
            snprintf(err, errlen, "TLS handshake failed");
            pf_conn_close(c);
            return -1;
        }
        X509 *cert = SSL_get1_peer_certificate(c->ssl);
        unsigned int n = 0;
        if (!cert || !X509_digest(cert, EVP_sha256(), fp, &n) || n != 32) {
            snprintf(err, errlen, "No server certificate");
            X509_free(cert);
            pf_conn_close(c);
            return -1;
        }
        X509_free(cert);
    }
    *out = c;
    return 0;
}

int pf_conn_write(pf_conn *c, const void *data, size_t len) {
    const char *p = data;
    while (len) {
        int n = c->ssl ? SSL_write(c->ssl, p, (int)len) : (int)write(c->fd, p, len);
        if (n <= 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

int pf_conn_read(pf_conn *c, void *buf, size_t cap, uint32_t timeout_ms) {
    if (!(c->ssl && SSL_pending(c->ssl))) {
        struct pollfd pfd = {c->fd, POLLIN, 0};
        int r = poll(&pfd, 1, (int)timeout_ms);
        if (r == 0) return PF_TIMEOUT;
        if (r < 0) return -1;
    }
    if (c->ssl) {
        int n = SSL_read(c->ssl, buf, (int)cap);
        if (n > 0) return n;
        int e = SSL_get_error(c->ssl, n);
        return (e == SSL_ERROR_ZERO_RETURN || e == SSL_ERROR_SYSCALL) ? 0 : -1;
    }
    ssize_t n = read(c->fd, buf, cap);
    return n < 0 ? -1 : (int)n;
}

void pf_conn_close(pf_conn *c) {
    if (!c) return;
    if (c->ssl) {
        SSL_shutdown(c->ssl);
        SSL_free(c->ssl);
    }
    if (c->ctx) SSL_CTX_free(c->ctx);
    if (c->fd >= 0) close(c->fd);
    free(c);
}

/* ---------------- Wi-Fi (the desktop is already online) ---------------- */

static int wifi_up;
int pf_wifi_connect(const char *ssid, const char *pass, char *err, size_t errlen) {
    (void)ssid, (void)pass, (void)err, (void)errlen;
    wifi_up = 1;
    return 0;
}
int pf_wifi_is_up(void) { return wifi_up; }

/* ---------------- settings file ---------------- */

int pf_store_load(uint8_t *buf, size_t cap) {
    FILE *f = fopen(store_path(), "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap, f);
    fclose(f);
    return n ? (int)n : -1;
}

int pf_store_save(const uint8_t *buf, size_t len) {
    FILE *f = fopen(store_path(), "wb");
    if (!f) return -1;
    fwrite(buf, 1, len, f);
    fclose(f);
    return 0;
}

int pf_store_erase(void) { return remove(store_path()) == 0 ? 0 : -1; }
int pf_battery_percent(void) { return -1; }

/* ---------------- screen ---------------- */

static int scripted;
static const uint32_t palette[C_COUNT] = {0x0A0F14, 0xF4F7FA, 0x8A99A8, 0x2DD4BF, 0x0F1B26, 0x0D9488, 0xF59E0B, 0xF87171};

void pf_present(term_t *t) {
    if (scripted) return;
    printf("\x1b[H");
    for (int r = 0; r < TERM_ROWS; r++) {
        int last = -1;
        for (int c = 0; c < TERM_COLS; c++) {
            int a = t->attr[r][c];
            if (a != last) {
                uint32_t fg = palette[ATTR_FG(a)], bg = palette[ATTR_BG(a)];
                printf("\x1b[38;2;%u;%u;%um\x1b[48;2;%u;%u;%um", fg >> 16, (fg >> 8) & 255, fg & 255, bg >> 16,
                       (bg >> 8) & 255, bg & 255);
                last = a;
            }
            putchar(t->ch[r][c]);
        }
        printf("\x1b[0m\r\n");
        t->dirty[r] = 0;
    }
    if (t->cursor_row >= 0) printf("\x1b[%d;%dH\x1b[?25h", t->cursor_row + 1, t->cursor_col + 1);
    else printf("\x1b[?25l");
    fflush(stdout);
}

static void print_text(term_t *t) {
    char row[TERM_COLS + 1];
    for (int r = 0; r < TERM_ROWS; r++) {
        term_row_string(t, r, row);
        printf("|%s\n", row);
    }
}

/* ---------------- keys ---------------- */

static int parse_token(const char **s) {
    static const struct {
        const char *name;
        int key;
    } names[] = {
        {"<up>", KEY_UP},     {"<down>", KEY_DOWN}, {"<left>", KEY_LEFT}, {"<right>", KEY_RIGHT},
        {"<enter>", KEY_ENTER}, {"<esc>", KEY_ESC}, {"<f1>", KEY_F1},     {"<tab>", KEY_TAB},
        {"<bs>", KEY_BACKSPACE}, {"<del>", KEY_DEL}, {"<pgdn>", KEY_PAGE_DOWN}, {"<pgup>", KEY_PAGE_UP},
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        size_t l = strlen(names[i].name);
        if (strncmp(*s, names[i].name, l) == 0) {
            *s += l;
            return names[i].key;
        }
    }
    return (unsigned char)*(*s)++;
}

static int read_byte(int timeout_ms) {
    struct pollfd pfd = {0, POLLIN, 0};
    if (poll(&pfd, 1, timeout_ms) <= 0) return -1;
    unsigned char c;
    return read(0, &c, 1) == 1 ? c : -1;
}

static int read_key(void) {
    int c = read_byte(-1);
    if (c == 0x1b) {
        int c1 = read_byte(30);
        if (c1 < 0) return KEY_ESC;
        int c2 = read_byte(30);
        if (c1 == 'O' && c2 == 'P') return KEY_F1;
        if (c1 == '[') {
            switch (c2) {
            case 'A': return KEY_UP;
            case 'B': return KEY_DOWN;
            case 'C': return KEY_RIGHT;
            case 'D': return KEY_LEFT;
            case '3': read_byte(30); return KEY_DEL;
            case '5': read_byte(30); return KEY_PAGE_UP;
            case '6': read_byte(30); return KEY_PAGE_DOWN;
            case '1': { /* \e[11~ = F1 on some terminals */
                int c3 = read_byte(30);
                if (c3 == '1') { read_byte(30); return KEY_F1; }
                return -1;
            }
            }
        }
        return -1;
    }
    if (c == '\r' || c == '\n') return KEY_ENTER;
    if (c == 0x7f) return KEY_BACKSPACE;
    return c;
}

int main(int argc, char **argv) {
    static term_t term;
    static ui_t ui;
    const char *keys = NULL;
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc) keys = argv[++i];
    term_init(&term);
    ui_init(&ui, &term);
    if (keys) {
        scripted = 1;
        ui_start(&ui);
        while (*keys) ui_key(&ui, parse_token(&keys));
        print_text(&term);
        return 0;
    }
    struct termios old, raw;
    tcgetattr(0, &old);
    raw = old;
    cfmakeraw(&raw);
    tcsetattr(0, TCSANOW, &raw);
    printf("\x1b[2J");
    ui_start(&ui);
    pf_present(&term);
    for (;;) {
        int k = read_key();
        if (k == 3 || k == 17) break; /* Ctrl-C, Ctrl-Q */
        if (k < 0) continue;
        ui_key(&ui, k);
        pf_present(&term);
    }
    tcsetattr(0, TCSANOW, &old);
    printf("\x1b[0m\x1b[?25h\n");
    return 0;
}
