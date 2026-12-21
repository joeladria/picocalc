/* Host unit tests for the portable core, against responses recorded from a real NetBox. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fake_platform.h"
#include "fixtures.h"
#include "http_resp.h"
#include "json_stream.h"
#include "keys.h"
#include "netbox.h"
#include "settings.h"
#include "term.h"
#include "ui.h"

static int failures, checks;
#define CHECK(c)                                                                \
    do {                                                                        \
        checks++;                                                               \
        if (!(c)) {                                                             \
            failures++;                                                         \
            fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);      \
        }                                                                       \
    } while (0)
#define CHECK_STR(a, b)                                                                          \
    do {                                                                                         \
        checks++;                                                                                \
        const char *a_ = (a), *b_ = (b);                                                         \
        if (!a_ || !b_ || strcmp(a_, b_) != 0) {                                                 \
            failures++;                                                                          \
            fprintf(stderr, "  FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, a_ ? a_ : "(null)", \
                    b_ ? b_ : "(null)");                                                         \
        }                                                                                        \
    } while (0)

/* ---------------- json_stream ---------------- */

/* Fold every event and its path into a hash, to compare parses chunked differently. */
typedef struct {
    uint32_t h;
    int events;
    int max_depth;
} trace;

static void hash_str(uint32_t *h, const char *s) {
    for (; s && *s; s++) *h = (*h ^ (uint8_t)*s) * 16777619u;
    *h = (*h ^ 0xFF) * 16777619u;
}

static void trace_cb(void *user, js_parser *p, js_type t, const char *v, size_t len) {
    (void)len;
    trace *tr = user;
    tr->events++;
    int d = js_depth(p);
    if (d > tr->max_depth) tr->max_depth = d;
    char tmp[16];
    snprintf(tmp, sizeof tmp, "%d:%d", (int)t, d);
    hash_str(&tr->h, tmp);
    for (int i = 0; i < p->depth; i++) {
        const char *k = js_key(p, i);
        if (k) hash_str(&tr->h, k);
        else {
            snprintf(tmp, sizeof tmp, "[%d]", js_index(p, i));
            hash_str(&tr->h, tmp);
        }
    }
    if (v) hash_str(&tr->h, v);
}

static int parse_chunked(const char *doc, size_t len, size_t chunk, trace *tr) {
    js_parser p;
    memset(tr, 0, sizeof *tr);
    tr->h = 2166136261u;
    js_init(&p, trace_cb, tr);
    for (size_t off = 0; off < len; off += chunk) {
        size_t n = len - off < chunk ? len - off : chunk;
        if (js_feed(&p, doc + off, n) != 0) return -1;
    }
    return js_finish(&p);
}

static void test_json_fixtures_any_chunking(void) {
    for (int i = 0; i < fixture_count(); i++) {
        const fixture *f = fixture_at(i);
        if (f->body[0] != '{' && f->body[0] != '[') continue;
        trace whole, part;
        CHECK(parse_chunked(f->body, f->body_len, f->body_len, &whole) == 0);
        CHECK(whole.events > 2);
        for (size_t chunk = 1; chunk <= 17; chunk++) {
            CHECK(parse_chunked(f->body, f->body_len, chunk, &part) == 0);
            CHECK(part.h == whole.h && part.events == whole.events);
        }
    }
}

typedef struct {
    char vals[8][JS_VAL_MAX];
    int n;
    int truncated;
} collect;

static void collect_cb(void *user, js_parser *p, js_type t, const char *v, size_t len) {
    (void)len;
    collect *c = user;
    if (v && c->n < 8) snprintf(c->vals[c->n++], JS_VAL_MAX, "%s", v);
    if (p->truncated) c->truncated = 1;
    (void)t;
}

static void test_json_edge_cases(void) {
    js_parser p;
    collect c = {0};
    js_init(&p, collect_cb, &c);
    const char *doc = "{\"a\":\"caf\\u00e9 \\ud83d\\ude00\",\"b\":[1,-2.5e3,true,false,null],\"c\":\"x\\\"y\\\\z\\n\"}";
    CHECK(js_feed(&p, doc, strlen(doc)) == 0);
    CHECK(js_finish(&p) == 0);
    CHECK(c.n == 7);
    CHECK_STR(c.vals[0], "caf\xc3\xa9 \xf0\x9f\x98\x80");
    CHECK_STR(c.vals[1], "1");
    CHECK_STR(c.vals[2], "-2.5e3");
    CHECK_STR(c.vals[3], "true");
    CHECK_STR(c.vals[6], "x\"y\\z\n");

    /* long strings are truncated but parsing goes on */
    static char big[2000];
    memset(big, 0, sizeof big);
    strcpy(big, "{\"long\":\"");
    memset(big + strlen(big), 'q', 1000);
    strcat(big, "\",\"after\":\"ok\"}");
    collect c2 = {0};
    js_init(&p, collect_cb, &c2);
    CHECK(js_feed(&p, big, strlen(big)) == 0 && js_finish(&p) == 0);
    CHECK(c2.n == 2 && strlen(c2.vals[0]) == JS_VAL_MAX - 1 && c2.truncated);
    CHECK_STR(c2.vals[1], "ok");

    /* containers nested past JS_MAX_DEPTH are skipped, the rest still parses */
    char deep[256] = "{\"x\":";
    for (int i = 0; i < 20; i++) strcat(deep, "[");
    strcat(deep, "{\"k\":1},2");
    for (int i = 0; i < 20; i++) strcat(deep, "]");
    strcat(deep, ",\"y\":\"after\"}");
    trace tr;
    CHECK(parse_chunked(deep, strlen(deep), 3, &tr) == 0);
    CHECK(tr.max_depth <= JS_MAX_DEPTH + 1);
    collect c3 = {0};
    js_init(&p, collect_cb, &c3);
    CHECK(js_feed(&p, deep, strlen(deep)) == 0 && js_finish(&p) == 0);
    CHECK(c3.n == 1);
    CHECK_STR(c3.vals[0], "after");

    /* syntax errors */
    const char *bad[] = {"{\"a\" 1}", "{\"a\":}", "[1,]x", "{\"a\":tru}", "<html>", "{\"a\":1}}"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        js_init(&p, NULL, NULL);
        int rc = js_feed(&p, bad[i], strlen(bad[i]));
        if (rc == 0) rc = js_finish(&p);
        CHECK(rc != 0);
    }
    /* incomplete document */
    js_init(&p, NULL, NULL);
    CHECK(js_feed(&p, "{\"a\":[1,2", 9) == 0 && js_finish(&p) != 0);
}

/* ---------------- http_resp ---------------- */

typedef struct {
    char body[256];
    size_t len;
} sink;

static void sink_cb(void *user, const char *d, size_t n) {
    sink *s = user;
    if (s->len + n < sizeof s->body) {
        memcpy(s->body + s->len, d, n);
        s->len += n;
        s->body[s->len] = 0;
    }
}

static int feed_split(const char *resp, size_t step, sink *s, http_resp *r) {
    memset(s, 0, sizeof *s);
    http_resp_init(r, sink_cb, s);
    size_t len = strlen(resp);
    for (size_t off = 0; off < len; off += step) {
        size_t n = len - off < step ? len - off : step;
        if (http_resp_feed(r, resp + off, n) != 0) return -1;
    }
    return 0;
}

static void test_http(void) {
    sink s;
    http_resp r;
    const char *cl = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{\"a\":true}\nGARBAGE";
    const char *ch = "HTTP/1.1 201 Created\r\ntransfer-encoding: chunked\r\nX-Long: "
                     "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                     "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                     "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n\r\n4\r\n{\"a\"\r\n9;ext=1\r\n:[1,2,3]}\r\n0\r\nX-Trailer: 1\r\n\r\n";
    for (size_t step = 1; step < 40; step++) {
        CHECK(feed_split(cl, step, &s, &r) == 0);
        CHECK(r.done && r.status == 200);
        CHECK_STR(s.body, "{\"a\":true}\n");
        CHECK_STR(r.content_type, "application/json");
        CHECK(feed_split(ch, step, &s, &r) == 0);
        CHECK(r.done && r.status == 201);
        CHECK_STR(s.body, "{\"a\":[1,2,3]}");
    }
    /* 100 Continue before the real response */
    CHECK(feed_split("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\n{}", 5, &s, &r) == 0);
    CHECK(r.done && r.status == 404);
    CHECK_STR(s.body, "{}");
    /* body until close */
    CHECK(feed_split("HTTP/1.0 200 OK\r\n\r\nhello", 3, &s, &r) == 0);
    CHECK(!r.done && http_resp_eof(&r) == 0 && r.done);
    CHECK_STR(s.body, "hello");
    /* cut short */
    CHECK(feed_split("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nabc", 4, &s, &r) == 0);
    CHECK(http_resp_eof(&r) != 0);
    /* 204: no body */
    CHECK(feed_split("HTTP/1.1 204 No Content\r\n\r\n", 4, &s, &r) == 0 && r.done);
    /* malformed */
    CHECK(feed_split("SSH-2.0-OpenSSH\r\n", 4, &s, &r) != 0);
    CHECK(feed_split("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n", 4, &s, &r) != 0);
}

/* ---------------- urls, tokens, paths ---------------- */

static void test_urls_tokens(void) {
    nb_url u;
    const char *err;
    CHECK(nb_url_parse("netbox.example.com", &u, &err) == 0);
    CHECK(u.tls == 1 && u.port == 443);
    CHECK_STR(u.host, "netbox.example.com");
    CHECK_STR(u.prefix, "");
    CHECK(nb_url_parse("http://10.0.0.5:8000/", &u, &err) == 0);
    CHECK(u.tls == 0 && u.port == 8000);
    CHECK_STR(u.host, "10.0.0.5");
    CHECK(nb_url_parse("https://h.example/netbox/api/", &u, &err) == 0);
    CHECK_STR(u.prefix, "/netbox");
    CHECK(nb_url_parse("https://h:0", &u, &err) != 0 && err);
    CHECK(nb_url_parse("ftp://h", &u, &err) != 0);
    CHECK(nb_url_parse("", &u, &err) != 0);

    CHECK_STR(nb_api_rel("http://netbox.test/api/dcim/sites/2/"), "api/dcim/sites/2/");
    CHECK_STR(nb_api_rel("https://h/netbox/api/"), "api/");
    CHECK(nb_api_rel("http://netbox.test/dcim/sites/2/") == NULL);

    CHECK(nb_classify("api/") == NB_PATH_INDEX);
    CHECK(nb_classify("api/dcim/") == NB_PATH_INDEX);
    CHECK(nb_classify("api/plugins/") == NB_PATH_INDEX);
    CHECK(nb_classify("api/plugins/branching/") == NB_PATH_INDEX);
    CHECK(nb_classify("api/plugins/branching/branches/") == NB_PATH_LIST);
    CHECK(nb_classify("api/plugins/branching/branches/3/") == NB_PATH_OBJECT);
    CHECK(nb_classify("api/dcim/devices/") == NB_PATH_LIST);
    CHECK(nb_classify("api/dcim/devices/?q=x") == NB_PATH_LIST);
    CHECK(nb_classify("api/dcim/devices/12/") == NB_PATH_OBJECT);
    CHECK(nb_classify("api/ipam/prefixes/8/available-ips/") == NB_PATH_OTHER);

    char enc[64];
    CHECK(nb_url_encode("dm akron&x=1/é", enc, sizeof enc) == 0);
    CHECK_STR(enc, "dm%20akron%26x%3D1%2F%C3%A9");
    CHECK(nb_url_encode("abcdef", enc, 4) != 0);
    char esc[64];
    CHECK(nb_json_escape("pa\"ss\\word\n", esc, sizeof esc) == 0);
    CHECK_STR(esc, "pa\\\"ss\\\\word\\n");

    /* tokens: same rules as Cassetta's auth.ts */
    char h[160];
    CHECK(nb_auth_header("  Bearer nbt_abcdefghijkl.0123456789abcdefghijklmnop ", h, sizeof h) == 0);
    CHECK_STR(h, "Bearer nbt_abcdefghijkl.0123456789abcdefghijklmnop");
    CHECK(nb_auth_header("0123456789abcdef0123456789abcdef01234567", h, sizeof h) == 0);
    CHECK_STR(h, "Token 0123456789abcdef0123456789abcdef01234567");
    CHECK(nb_token_shape_error("nbt_abcdefghijkl.0123456789abcdefghijklmnop") == NULL);
    CHECK(nb_token_shape_error("nbt_short.0123456789abcdefghijklmnop") != NULL);
    CHECK(nb_token_shape_error("nbt_abcdefghijkl.short") != NULL);
    CHECK(nb_token_shape_error("Token 0123456789abcdef0123456789abcdef01234567") == NULL);
    CHECK(nb_token_shape_error("0123456789abcdef0123456789abcdef0123456") != NULL);
    CHECK(nb_token_shape_error("") != NULL);

    char req[512];
    nb_url_parse("https://h.example:8443/netbox", &u, &err);
    int n = nb_build_request(req, sizeof req, "GET", &u, "Token abc", "api/status/", NULL);
    CHECK(n > 0);
    CHECK(strstr(req, "GET /netbox/api/status/ HTTP/1.1\r\n") == req);
    CHECK(strstr(req, "Host: h.example:8443\r\n") != NULL);
    CHECK(strstr(req, "Authorization: Token abc\r\n") != NULL);
    CHECK(strcmp(req + n - 4, "\r\n\r\n") == 0);
    n = nb_build_request(req, sizeof req, "POST", &u, NULL, "api/users/tokens/provision/", "{\"a\":1}");
    CHECK(strstr(req, "Authorization") == NULL);
    CHECK(strstr(req, "Content-Length: 7\r\n\r\n{\"a\":1}") != NULL);
    CHECK(nb_build_request(req, 40, "GET", &u, NULL, "api/status/", NULL) < 0);
}

/* ---------------- settings ---------------- */

static void test_settings(void) {
    settings_t s, back;
    memset(&s, 0, sizeof s);
    strcpy(s.wifi_ssid, "lab-wifi");
    strcpy(s.wifi_pass, "hunter2hunter2");
    strcpy(s.url, "https://netbox.example.com");
    strcpy(s.token, "nbt_abcdefghijkl.0123456789abcdefghijklmnop");
    s.pinned = 1;
    for (int i = 0; i < 32; i++) s.pin[i] = (uint8_t)i;
    uint8_t blob[SETTINGS_BLOB_MAX];
    int n = settings_encode(&s, blob, sizeof blob);
    CHECK(n > 0);
    CHECK(settings_decode(&back, blob, (size_t)n) == 0);
    CHECK(memcmp(&s, &back, sizeof s) == 0);
    blob[10] ^= 1;
    CHECK(settings_decode(&back, blob, (size_t)n) != 0);
    blob[10] ^= 1;
    CHECK(settings_decode(&back, blob, (size_t)n - 1) != 0);
    memset(blob, 0xFF, sizeof blob); /* erased flash */
    CHECK(settings_decode(&back, blob, sizeof blob) != 0);
    CHECK(settings_encode(&s, blob, 20) < 0);
}

/* ---------------- page consumer on recorded responses ---------------- */

static nb_page pg;

static int parse_fixture(const char *name, js_callback cb, void *user, size_t chunk) {
    const fixture *f = fixture_get(name);
    if (!f) {
        fprintf(stderr, "  missing fixture %s\n", name);
        return -1;
    }
    js_parser p;
    js_init(&p, cb, user);
    for (size_t off = 0; off < f->body_len; off += chunk) {
        size_t n = f->body_len - off < chunk ? f->body_len - off : chunk;
        js_feed(&p, f->body + off, n);
    }
    return js_finish(&p);
}

static const nb_line *line(const char *key) {
    for (int i = 0; i < pg.nlines; i++)
        if (strcmp(pg.lines[i].key, key) == 0) return &pg.lines[i];
    return NULL;
}

static void test_pages(void) {
    nb_page_init(&pg);
    CHECK(parse_fixture("devices-brief-0", nb_page_cb, &pg, 5) == 0);
    CHECK(pg.is_list && pg.count == 72 && pg.has_next && pg.nrows == 20);
    CHECK(pg.rows[0].id == 27);
    CHECK_STR(pg.rows[0].display, "dmi01-akron-pdu01");
    CHECK_STR(pg.rows[1].display, "dmi01-akron-rtr01 (FB-00001)");
    CHECK(pg.nlines == 0);

    nb_page_init(&pg);
    CHECK(parse_fixture("devices-brief-q-akron", nb_page_cb, &pg, 64) == 0);
    CHECK(pg.is_list && pg.count > 0 && pg.count < 72 && !pg.has_next);
    for (int i = 0; i < pg.nrows; i++) CHECK(strstr(pg.rows[i].display, "akron") != NULL);

    nb_page_init(&pg);
    CHECK(parse_fixture("ip-addresses-brief-0", nb_page_cb, &pg, 3) == 0);
    CHECK(pg.is_list && pg.nrows > 0 && strchr(pg.rows[0].display, '/') != NULL);

    nb_page_init(&pg);
    CHECK(parse_fixture("device-1", nb_page_cb, &pg, 11) == 0);
    CHECK(!pg.is_list && pg.id == 1);
    CHECK_STR(pg.title, "dmi01-akron-rtr01 (FB-00001)");
    CHECK(line("status") && strcmp(line("status")->value, "Active") == 0 && !line("status")->link[0]);
    CHECK(line("site") && strcmp(line("site")->value, "DM-Akron") == 0);
    CHECK(line("site") && strcmp(line("site")->link, "api/dcim/sites/2/") == 0);
    CHECK(line("device_type") && strcmp(line("device_type")->link, "api/dcim/device-types/6/") == 0);
    CHECK(line("serial") && strcmp(line("serial")->value, "FDO2231X001") == 0);
    CHECK(line("position") && strcmp(line("position")->value, "4.0") == 0);
    CHECK(line("interface_count") != NULL);
    CHECK(line("url") == NULL && line("display") == NULL);
    CHECK(line("location") == NULL);  /* null: hidden */
    CHECK(line("comments") == NULL);  /* "": hidden */
    CHECK(line("tags") == NULL);      /* []: hidden */
    CHECK(pg.lines_dropped == 0);

    nb_page_init(&pg);
    CHECK(parse_fixture("site-24-tags", nb_page_cb, &pg, 7) == 0);
    CHECK(line("tags") && strcmp(line("tags")->value, "Golf, Lima, X-ray") == 0 && !line("tags")->link[0]);

    nb_page_init(&pg);
    CHECK(parse_fixture("tenant-5-cf", nb_page_cb, &pg, 9) == 0);
    CHECK(line("cf.cust_id") != NULL && line("cf.cust_id")->value[0]);
    CHECK(line("custom_fields") == NULL);

    nb_page_init(&pg);
    CHECK(parse_fixture("api-root", nb_page_cb, &pg, 4) == 0);
    CHECK(line("dcim") && strcmp(line("dcim")->link, "api/dcim/") == 0);
    CHECK(line("plugins") && strcmp(line("plugins")->link, "api/plugins/") == 0);

    nb_page_init(&pg);
    CHECK(parse_fixture("dcim-index", nb_page_cb, &pg, 4) == 0);
    CHECK(line("devices") && strcmp(line("devices")->link, "api/dcim/devices/") == 0);
    CHECK(pg.nlines > 30);

    nb_page_init(&pg);
    CHECK(parse_fixture("status", nb_page_cb, &pg, 6) == 0);
    CHECK(line("netbox-version") && strcmp(line("netbox-version")->value, "4.7.6") == 0);
    CHECK(line("plugins") && strstr(line("plugins")->value, "netbox_branching=") != NULL);

    nb_error_body e = {{0}};
    CHECK(parse_fixture("device-missing", nb_error_cb, &e, 5) == 0);
    CHECK_STR(e.msg, "No Device matches the given query.");

    nb_provision pr;
    memset(&pr, 0, sizeof pr);
    CHECK(parse_fixture("token-provision", nb_provision_cb, &pr, 5) == 0);
    char tok[96];
    CHECK(nb_provision_token(&pr, tok, sizeof tok) == 0);
    CHECK(strncmp(tok, "nbt_", 4) == 0 && strlen(pr.key) == 12);
    CHECK(nb_token_shape_error(tok) == NULL);
}

/* ---------------- nb_fetch over the fake transport ---------------- */

static void make_target(nb_target *t, const char *url, int pinned) {
    memset(t, 0, sizeof *t);
    const char *err;
    nb_url_parse(url, &t->url, &err);
    nb_auth_header("nbt_fieldboxdev1.fieldbox0dev0token0value0000000000000000", t->auth, sizeof t->auth);
    t->pinned = pinned;
    if (pinned) memcpy(t->pin, fake.cert_fp, 32);
}

static void test_fetch(void) {
    nb_target t;
    nb_result res;
    fake_reset();
    make_target(&t, "http://netbox.test", 0);
    for (int cl = 0; cl < 2; cl++) {
        fake.content_length = cl;
        nb_page_init(&pg);
        CHECK(nb_fetch(&t, "GET", "api/dcim/devices/1/", NULL, nb_page_cb, &pg, &res) == NB_OK);
        CHECK(res.status == 200 && pg.id == 1 && line("site") != NULL);
    }
    fake.content_length = 0;
    CHECK(strstr(fake.last_request, "Authorization: Bearer nbt_fieldboxdev1.") != NULL);

    nb_page_init(&pg);
    CHECK(nb_fetch(&t, "GET", "api/dcim/devices/999999/", NULL, nb_page_cb, &pg, &res) == NB_ERR_HTTP);
    CHECK(res.status == 404);
    CHECK_STR(res.msg, "No Device matches the given query.");

    fake_route("GET /api/status/", "status-bad-token");
    CHECK(nb_fetch(&t, "GET", "api/status/", NULL, nb_page_cb, &pg, &res) == NB_ERR_HTTP);
    CHECK(res.status == 403 && strstr(res.msg, "token") != NULL);

    /* not recorded → the fake answers with an HTML 404 */
    CHECK(nb_fetch(&t, "GET", "api/nope/", NULL, nb_page_cb, &pg, &res) == NB_ERR_HTTP);
    CHECK_STR(res.msg, "HTTP 404");

    fake.fail_connect = 1;
    CHECK(nb_fetch(&t, "GET", "api/status/", NULL, nb_page_cb, &pg, &res) == NB_ERR_NET);
    CHECK_STR(res.msg, "Host not found");
    fake.fail_connect = 0;

    /* TLS: trust on first use. Nothing is sent before the certificate is accepted. */
    fake_reset();
    make_target(&t, "https://netbox.test", 0);
    CHECK(nb_fetch(&t, "GET", "api/status/", NULL, nb_page_cb, &pg, &res) == NB_ERR_PIN_NEW);
    CHECK(fake.requests == 0 && memcmp(res.fp, fake.cert_fp, 32) == 0);
    make_target(&t, "https://netbox.test", 1);
    nb_page_init(&pg);
    int src = nb_fetch(&t, "GET", "api/status/", NULL, nb_page_cb, &pg, &res);
    if (src) fprintf(stderr, "  status rc=%d %d %s\n", src, res.status, res.msg);
    CHECK(src == NB_OK);
    fake.cert_fp[5] ^= 0x40; /* the server now shows another certificate */
    int before = fake.requests;
    CHECK(nb_fetch(&t, "GET", "api/status/", NULL, nb_page_cb, &pg, &res) == NB_ERR_PIN_CHANGED);
    CHECK(fake.requests == before);
}

/* ---------------- UI flows ---------------- */

static term_t term;
static ui_t ui;

static void type(const char *s) {
    for (; *s; s++) ui_key(&ui, (unsigned char)*s);
}

static int screen_has(const char *needle) {
    char row[TERM_COLS + 1];
    for (int r = 0; r < TERM_ROWS; r++) {
        term_row_string(&term, r, row);
        if (strstr(row, needle)) return 1;
    }
    return 0;
}

static void dump_screen(void) {
    char row[TERM_COLS + 1];
    for (int r = 0; r < TERM_ROWS; r++) {
        term_row_string(&term, r, row);
        fprintf(stderr, "  |%s\n", row);
    }
}

static void test_ui_setup_browse(void) {
    fake_reset();
    ui_init(&ui, &term);
    ui_start(&ui);
    CHECK(ui.scr == SCR_SETUP && screen_has("Wi-Fi network"));

    type("lab-wifi");
    ui_key(&ui, KEY_DOWN);
    type("secret-pass");
    ui_key(&ui, KEY_DOWN);
    type("http://netbox.test");
    ui_key(&ui, KEY_DOWN);
    type("nbt_fieldboxdev1.fieldbox0dev0token0value0000000000000000");
    ui_key(&ui, KEY_DOWN);
    CHECK(screen_has("nbt_fiel****"));
    CHECK(!screen_has("secret-pass"));
    ui_key(&ui, KEY_F1);
    CHECK(fake.wifi_joins == 1);
    CHECK_STR(fake.wifi_ssid, "lab-wifi");
    CHECK(ui.scr == SCR_HOME && ui.connected);
    CHECK(screen_has("NetBox 4.7.6"));
    CHECK(screen_has("87%"));
    CHECK(fake.saves == 1);

    /* home → dcim/devices (third shortcut) */
    ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER);
    CHECK(ui.scr == SCR_VIEW && ui.page.is_list);
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/?brief=1&limit=20&offset=0");
    CHECK(screen_has("1-20 of 72"));
    CHECK(screen_has("dmi01-akron-pdu01"));

    /* next page and back */
    ui_key(&ui, KEY_RIGHT);
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/?brief=1&limit=20&offset=20");
    CHECK(screen_has("21-40 of 72"));
    ui_key(&ui, KEY_LEFT);
    CHECK(screen_has("1-20 of 72"));

    /* open the second device, then its site */
    ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER);
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/1/");
    CHECK(screen_has("dmi01-akron-rtr01 (FB-00001)"));
    CHECK(screen_has("DM-Akron"));
    int site = -1;
    for (int i = 0; i < ui.page.nlines; i++)
        if (strcmp(ui.page.lines[i].key, "site") == 0) site = i;
    CHECK(site >= 0);
    for (int i = 0; i < site; i++) ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER);
    CHECK_STR(fake.last_target, "GET /api/dcim/sites/2/");
    CHECK(ui.depth == 3 && screen_has("DM-Akron"));

    /* a plain value opens in full */
    ui_key(&ui, KEY_UP);
    ui_key(&ui, KEY_ENTER);
    CHECK(ui.scr == SCR_TEXT || ui.scr == SCR_VIEW);
    if (ui.scr == SCR_TEXT) ui_key(&ui, KEY_ESC);

    /* back re-reads the device */
    ui_key(&ui, KEY_ESC);
    CHECK(ui.depth == 2);
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/1/");
    ui_key(&ui, KEY_ESC);
    CHECK(ui.depth == 1 && ui.page.is_list);

    /* search */
    ui_key(&ui, '/');
    type("akron");
    CHECK(screen_has("search: akron"));
    ui_key(&ui, KEY_ENTER);
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/?brief=1&limit=20&offset=0&q=akron");
    CHECK(screen_has("filter: akron"));
    ui_key(&ui, KEY_ESC); /* clears the filter */
    CHECK_STR(fake.last_target, "GET /api/dcim/devices/?brief=1&limit=20&offset=0");
    ui_key(&ui, KEY_ESC);
    CHECK(ui.scr == SCR_HOME);

    /* browse the whole API: api/ → dcim → devices */
    for (int i = 0; i < 20; i++) ui_key(&ui, KEY_UP);
    for (int i = 0; i < 11; i++) ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER);
    CHECK_STR(fake.last_target, "GET /api/");
    CHECK(screen_has("dcim"));
    int dcim = -1;
    for (int i = 0; i < ui.page.nlines; i++)
        if (strcmp(ui.page.lines[i].key, "dcim") == 0) dcim = i;
    for (int i = 0; i < dcim; i++) ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER);
    CHECK_STR(fake.last_target, "GET /api/dcim/");

    /* a missing object shows NetBox's message */
    ui.nav[ui.depth - 1].sel = 0;
    strcpy(ui.nav[ui.depth - 1].path, "api/dcim/devices/999999/");
    ui_key(&ui, 'r');
    CHECK(screen_has("No Device matches"));

    /* restart: settings come back from the store, no Wi-Fi typing needed */
    int joins = fake.wifi_joins;
    fake.wifi_up = 0;
    ui_init(&ui, &term);
    ui_start(&ui);
    CHECK(ui.scr == SCR_HOME && fake.wifi_joins == joins + 1);
    if (failures) dump_screen();
}

static void test_ui_tls_pin_and_forget(void) {
    fake_reset();
    ui_init(&ui, &term);
    ui_start(&ui);
    ui.field = 2; /* NetBox URL */
    type("https://netbox.test");
    ui_key(&ui, KEY_DOWN);
    type("nbt_fieldboxdev1.fieldbox0dev0token0value0000000000000000");
    fake.wifi_up = 1;
    ui_key(&ui, KEY_F1);
    CHECK(ui.scr == SCR_PIN && fake.requests == 0);
    CHECK(screen_has("A0A1 A2A3 A4A5 A6A7"));
    ui_key(&ui, 'n');
    CHECK(ui.scr == SCR_SETUP && !ui.connected);
    ui_key(&ui, KEY_F1);
    CHECK(ui.scr == SCR_PIN);
    ui_key(&ui, 'y');
    CHECK(ui.scr == SCR_HOME && ui.connected && ui.s.pinned);

    /* certificate changes while browsing */
    fake.cert_fp[0] ^= 1;
    ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_DOWN);
    ui_key(&ui, KEY_ENTER); /* dcim/devices */
    CHECK(ui.scr == SCR_PIN && ui.pin_changed && screen_has("NOT the one you accepted"));
    ui_key(&ui, 'y');
    CHECK(ui.scr == SCR_VIEW && ui.page.is_list);
    settings_t stored;
    CHECK(settings_decode(&stored, fake.store, fake.store_len) == 0 && stored.pin[0] == fake.cert_fp[0]);

    /* forget this NetBox: store erased, Wi-Fi kept */
    ui_key(&ui, KEY_ESC);
    for (int i = 0; i < 20; i++) ui_key(&ui, KEY_DOWN);
    CHECK(screen_has("Forget this NetBox"));
    ui_key(&ui, KEY_ENTER);
    CHECK(ui.scr == SCR_SETUP && !ui.connected && fake.store_len == 0);
    CHECK(ui.s.token[0] == 0 && ui.s.url[0] == 0 && !ui.s.pinned);
}

static void test_ui_provision(void) {
    fake_reset();
    fake.wifi_up = 1;
    ui_init(&ui, &term);
    ui_start(&ui);
    ui.field = 2;
    type("http://netbox.test");
    ui.field = 4;
    type("admin");
    ui_key(&ui, KEY_DOWN);
    type("admin");
    CHECK(screen_has("*****"));
    /* wrong password first */
    fake_route("POST /api/users/tokens/provision/", "token-provision-bad");
    ui_key(&ui, KEY_F1);
    CHECK(ui.scr == SCR_SETUP && strstr(ui.form_err, "Invalid username/password"));
    memset(fake.routes, 0, sizeof fake.routes);
    ui_key(&ui, KEY_F1);
    CHECK(strstr(fake.last_request, "GET /api/status/") != NULL);
    CHECK(ui.scr == SCR_HOME && strncmp(ui.s.token, "nbt_", 4) == 0);
    CHECK(ui.pass[0] == 0);
    settings_t stored;
    CHECK(settings_decode(&stored, fake.store, fake.store_len) == 0);
    CHECK(strcmp(stored.token, ui.s.token) == 0);
    CHECK(memmem(fake.store, fake.store_len, "admin", 5) == NULL); /* the password is not stored */
}

static void test_ui_errors(void) {
    fake_reset();
    ui_init(&ui, &term);
    ui_start(&ui);
    ui_key(&ui, KEY_F1);
    CHECK(ui.scr == SCR_SETUP && strstr(ui.form_err, "URL"));
    ui.field = 2;
    type("http://netbox.test");
    ui_key(&ui, KEY_F1);
    CHECK(strstr(ui.form_err, "token") != NULL);
    ui.field = 3;
    type("nbt_short");
    ui_key(&ui, KEY_F1);
    CHECK(strstr(ui.form_err, "40 letters") != NULL); /* no '.': read as v1, like Cassetta */
    ui_key(&ui, KEY_DEL);
    type("nbt_aaaaaaaaaaaa.bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    fake.wifi_ok = 0;
    ui.field = 0;
    type("lab");
    ui_key(&ui, KEY_F1);
    CHECK(strstr(ui.form_err, "Wi-Fi: wrong password") != NULL);
    fake.wifi_ok = 1;
    fake_route("GET /api/status/", "status-bad-token");
    ui_key(&ui, KEY_F1);
    CHECK(strstr(ui.form_err, "Token refused") != NULL && !ui.connected);
    CHECK(fake.saves == 0);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : "tests/fixtures/4.7.6";
    if (fixtures_load_dir(dir) <= 0) {
        fprintf(stderr, "no fixtures in %s\n", dir);
        return 2;
    }
    struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"json: recorded responses parse the same in any chunking", test_json_fixtures_any_chunking},
        {"json: escapes, truncation, depth, errors", test_json_edge_cases},
        {"http: content-length, chunked, continue, close, errors", test_http},
        {"urls, tokens, paths, requests", test_urls_tokens},
        {"settings blob", test_settings},
        {"pages from recorded responses", test_pages},
        {"fetch over the transport, TLS pinning", test_fetch},
        {"ui: setup, browse, page, search, back, restart", test_ui_setup_browse},
        {"ui: certificate prompt and forget", test_ui_tls_pin_and_forget},
        {"ui: token from username and password", test_ui_provision},
        {"ui: setup errors", test_ui_errors},
    };
    for (size_t i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        int before = failures;
        tests[i].fn();
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
    }
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
