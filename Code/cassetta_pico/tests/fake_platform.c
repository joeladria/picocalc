/*
 * The platform for unit tests: a transport that answers requests with recorded fixtures, sent
 * chunked and in small reads to exercise the streaming parsers; an in-memory settings store.
 */
#include "fake_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fixtures.h"

fake_state fake;

struct pf_conn {
    char req[2048];
    size_t req_len;
    char *resp;
    size_t resp_len, resp_off;
    int tls;
};

void fake_reset(void) {
    memset(&fake, 0, sizeof fake);
    fake.read_size = 7;
    fake.wifi_ok = 1;
    for (int i = 0; i < 32; i++) fake.cert_fp[i] = (uint8_t)(0xA0 + i);
}

void fake_route(const char *method_path_query, const char *fixture_name) {
    for (int i = 0; i < FAKE_MAX_ROUTES; i++) {
        if (!fake.routes[i].from[0]) {
            snprintf(fake.routes[i].from, sizeof fake.routes[i].from, "%s", method_path_query);
            snprintf(fake.routes[i].fixture, sizeof fake.routes[i].fixture, "%s", fixture_name);
            return;
        }
    }
}

int pf_conn_open(pf_conn **out, const char *host, uint16_t port, int tls, uint8_t fp[32], char *err, size_t errlen) {
    (void)port;
    fake.opens++;
    snprintf(fake.last_host, sizeof fake.last_host, "%s", host);
    if (fake.fail_connect) {
        snprintf(err, errlen, "Host not found");
        return -1;
    }
    pf_conn *c = calloc(1, sizeof *c);
    c->tls = tls;
    if (tls) memcpy(fp, fake.cert_fp, 32);
    *out = c;
    return 0;
}

static void build_response(pf_conn *c) {
    /* request line: METHOD /prefix/path?query HTTP/1.1 */
    char method[8] = "", target[512] = "";
    sscanf(c->req, "%7s %511s", method, target);
    snprintf(fake.last_request, sizeof fake.last_request, "%s", c->req);
    snprintf(fake.last_target, sizeof fake.last_target, "%s %s", method, target);
    fake.requests++;
    char *q = strchr(target, '?');
    const char *query = "";
    if (q) { *q = 0; query = q + 1; }
    char full[600];
    snprintf(full, sizeof full, "%s %s%s%s", method, target, *query ? "?" : "", query);
    const fixture *fx = NULL;
    for (int i = 0; i < FAKE_MAX_ROUTES && fake.routes[i].from[0]; i++)
        if (strcmp(fake.routes[i].from, full) == 0) fx = fixture_get(fake.routes[i].fixture);
    if (!fx) fx = fixture_match(method, target, query);
    const char *body = fx ? fx->body : "<html>not recorded</html>";
    size_t blen = fx ? fx->body_len : strlen(body);
    int status = fx ? fx->status : 404;
    if (!fx) fprintf(stderr, "  (fake) no fixture for %s\n", full);

    size_t cap = blen * 2 + 512;
    c->resp = malloc(cap);
    size_t o = (size_t)snprintf(c->resp, cap, "HTTP/1.1 %d X\r\nContent-Type: %s\r\n%s\r\n", status,
                                fx ? "application/json" : "text/html",
                                fake.content_length ? "" : "Transfer-Encoding: chunked\r\n");
    if (fake.content_length) {
        /* rewrite with Content-Length instead */
        o = (size_t)snprintf(c->resp, cap, "HTTP/1.1 %d X\r\nContent-Length: %zu\r\n\r\n", status, blen);
        memcpy(c->resp + o, body, blen);
        o += blen;
    } else {
        size_t off = 0, chunk = 13;
        while (off < blen) {
            size_t n = blen - off < chunk ? blen - off : chunk;
            o += (size_t)snprintf(c->resp + o, cap - o, "%zx\r\n", n);
            memcpy(c->resp + o, body + off, n);
            o += n;
            memcpy(c->resp + o, "\r\n", 2);
            o += 2;
            off += n;
            chunk = chunk * 3 % 997 + 1; /* vary chunk sizes */
        }
        o += (size_t)snprintf(c->resp + o, cap - o, "0\r\n\r\n");
    }
    c->resp_len = o;
}

int pf_conn_write(pf_conn *c, const void *data, size_t len) {
    if (c->req_len + len >= sizeof c->req) return -1;
    memcpy(c->req + c->req_len, data, len);
    c->req_len += len;
    c->req[c->req_len] = 0;
    /* a complete request: headers end, plus the body if any */
    char *end = strstr(c->req, "\r\n\r\n");
    if (end && !c->resp) {
        const char *cl = strstr(c->req, "Content-Length: ");
        size_t need = (size_t)(end + 4 - c->req) + (cl ? (size_t)atoi(cl + 16) : 0);
        if (c->req_len >= need) build_response(c);
    }
    return 0;
}

int pf_conn_read(pf_conn *c, void *buf, size_t cap, uint32_t timeout_ms) {
    (void)timeout_ms;
    if (!c->resp) return PF_TIMEOUT;
    if (c->resp_off >= c->resp_len) return 0;
    size_t n = c->resp_len - c->resp_off;
    if (n > (size_t)fake.read_size) n = (size_t)fake.read_size;
    if (n > cap) n = cap;
    memcpy(buf, c->resp + c->resp_off, n);
    c->resp_off += n;
    return (int)n;
}

void pf_conn_close(pf_conn *c) {
    if (!c) return;
    free(c->resp);
    free(c);
}

int pf_wifi_connect(const char *ssid, const char *pass, char *err, size_t errlen) {
    (void)pass;
    fake.wifi_joins++;
    snprintf(fake.wifi_ssid, sizeof fake.wifi_ssid, "%s", ssid);
    if (!fake.wifi_ok) {
        snprintf(err, errlen, "wrong password");
        return -1;
    }
    fake.wifi_up = 1;
    return 0;
}

int pf_wifi_is_up(void) { return fake.wifi_up; }

int pf_store_load(uint8_t *buf, size_t cap) {
    if (!fake.store_len) return -1;
    size_t n = fake.store_len < cap ? fake.store_len : cap;
    memcpy(buf, fake.store, n);
    return (int)n;
}

int pf_store_save(const uint8_t *buf, size_t len) {
    if (len > sizeof fake.store) return -1;
    memcpy(fake.store, buf, len);
    fake.store_len = len;
    fake.saves++;
    return 0;
}

int pf_store_erase(void) {
    memset(fake.store, 0xFF, sizeof fake.store);
    fake.store_len = 0;
    return 0;
}

void pf_present(term_t *t) {
    (void)t;
    fake.presents++;
}

int pf_battery_percent(void) { return 87; }
