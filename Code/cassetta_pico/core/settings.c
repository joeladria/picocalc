#include "settings.h"

#include <string.h>

#define MAGIC "CSTA"
#define VERSION 1

uint32_t settings_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

typedef struct {
    uint8_t *p;
    size_t len, cap;
    int err;
} writer;

static void put(writer *w, const void *d, size_t n) {
    if (w->len + n > w->cap) { w->err = 1; return; }
    memcpy(w->p + w->len, d, n);
    w->len += n;
}

static void put_str(writer *w, const char *s) {
    uint8_t n = (uint8_t)strnlen(s, 255);
    put(w, &n, 1);
    put(w, s, n);
}

int settings_encode(const settings_t *s, uint8_t *blob, size_t cap) {
    writer w = {blob, 0, cap, 0};
    uint8_t v = VERSION;
    put(&w, MAGIC, 4);
    put(&w, &v, 1);
    put_str(&w, s->wifi_ssid);
    put_str(&w, s->wifi_pass);
    put_str(&w, s->url);
    put_str(&w, s->token);
    put(&w, &s->pinned, 1);
    put(&w, s->pin, 32);
    uint32_t crc = settings_crc32(blob, w.len);
    uint8_t c[4] = {(uint8_t)crc, (uint8_t)(crc >> 8), (uint8_t)(crc >> 16), (uint8_t)(crc >> 24)};
    put(&w, c, 4);
    return w.err ? -1 : (int)w.len;
}

typedef struct {
    const uint8_t *p;
    size_t len, off;
    int err;
} reader;

static void get(reader *r, void *d, size_t n) {
    if (r->off + n > r->len) { r->err = 1; return; }
    memcpy(d, r->p + r->off, n);
    r->off += n;
}

static void get_str(reader *r, char *out, size_t cap) {
    uint8_t n = 0;
    get(r, &n, 1);
    if (r->err || n >= cap || r->off + n > r->len) { r->err = 1; out[0] = 0; return; }
    memcpy(out, r->p + r->off, n);
    out[n] = 0;
    r->off += n;
}

int settings_decode(settings_t *s, const uint8_t *blob, size_t len) {
    memset(s, 0, sizeof(*s));
    if (len < 9 || memcmp(blob, MAGIC, 4) != 0 || blob[4] != VERSION) return -1;
    reader r = {blob, len, 5, 0};
    get_str(&r, s->wifi_ssid, sizeof s->wifi_ssid);
    get_str(&r, s->wifi_pass, sizeof s->wifi_pass);
    get_str(&r, s->url, sizeof s->url);
    get_str(&r, s->token, sizeof s->token);
    get(&r, &s->pinned, 1);
    get(&r, s->pin, 32);
    if (r.err || r.off + 4 > len) { memset(s, 0, sizeof(*s)); return -1; }
    uint32_t want = settings_crc32(blob, r.off);
    const uint8_t *c = blob + r.off;
    uint32_t got = (uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24);
    if (want != got) { memset(s, 0, sizeof(*s)); return -1; }
    return 0;
}
