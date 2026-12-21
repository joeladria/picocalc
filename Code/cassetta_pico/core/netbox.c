#include "netbox.h"

#include <ctype.h>
#include <stdlib.h>
#include <strings.h>
#include <stdio.h>
#include <string.h>

#include "http_resp.h"
#include "platform.h"

static void copy(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* ---------------- URLs ---------------- */

int nb_url_parse(const char *in, nb_url *out, const char **err) {
    const char *e = NULL;
    memset(out, 0, sizeof(*out));
    while (*in == ' ') in++;
    out->tls = 1;
    if (strncmp(in, "https://", 8) == 0) {
        in += 8;
    } else if (strncmp(in, "http://", 7) == 0) {
        in += 7;
        out->tls = 0;
    } else if (strstr(in, "://")) {
        e = "Use an http:// or https:// URL";
        goto fail;
    }
    out->port = out->tls ? 443 : 80;
    size_t hl = strcspn(in, ":/?# ");
    if (hl == 0) { e = "Enter the NetBox address"; goto fail; }
    if (hl >= sizeof(out->host)) { e = "Host name is too long"; goto fail; }
    memcpy(out->host, in, hl);
    out->host[hl] = 0;
    in += hl;
    if (*in == ':') {
        in++;
        long port = 0;
        if (!isdigit((unsigned char)*in)) { e = "Port must be a number"; goto fail; }
        while (isdigit((unsigned char)*in)) port = port * 10 + (*in++ - '0');
        if (port < 1 || port > 65535) { e = "Port must be 1-65535"; goto fail; }
        out->port = (uint16_t)port;
    }
    if (*in == '/') {
        size_t pl = strcspn(in, "?# ");
        while (pl > 0 && in[pl - 1] == '/') pl--; /* drop trailing slashes */
        /* a pasted ".../api" is the API root, not a prefix */
        if (pl >= 4 && strncmp(in + pl - 4, "/api", 4) == 0) pl -= 4;
        if (pl >= sizeof(out->prefix)) { e = "Path is too long"; goto fail; }
        memcpy(out->prefix, in, pl);
        out->prefix[pl] = 0;
    }
    if (err) *err = NULL;
    return 0;
fail:
    if (err) *err = e;
    return -1;
}

const char *nb_api_rel(const char *url) {
    if (!url) return NULL;
    if (strncmp(url, "api/", 4) == 0) return url;
    const char *p = strstr(url, "/api/");
    return p ? p + 1 : NULL;
}

int nb_url_encode(const char *in, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            if (o + 1 >= cap) return -1;
            out[o++] = (char)c;
        } else {
            if (o + 3 >= cap) return -1;
            out[o++] = '%';
            out[o++] = hex[c >> 4];
            out[o++] = hex[c & 15];
        }
    }
    if (o >= cap) return -1;
    out[o] = 0;
    return 0;
}

int nb_json_escape(const char *in, char *out, size_t cap) {
    size_t o = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        char tmp[8];
        const char *s = tmp;
        if (c == '"') s = "\\\"";
        else if (c == '\\') s = "\\\\";
        else if (c == '\n') s = "\\n";
        else if (c == '\r') s = "\\r";
        else if (c == '\t') s = "\\t";
        else if (c < 0x20) snprintf(tmp, sizeof(tmp), "\\u%04x", c);
        else { tmp[0] = (char)c; tmp[1] = 0; }
        size_t n = strlen(s);
        if (o + n >= cap) return -1;
        memcpy(out + o, s, n);
        o += n;
    }
    if (o >= cap) return -1;
    out[o] = 0;
    return 0;
}

/* ---------------- tokens ---------------- */

void nb_token_clean(const char *token, char *out, size_t cap) {
    while (isspace((unsigned char)*token)) token++;
    if (strncasecmp(token, "bearer ", 7) == 0) token += 7;
    else if (strncasecmp(token, "token ", 6) == 0) token += 6;
    while (isspace((unsigned char)*token)) token++;
    copy(out, cap, token);
    size_t n = strlen(out);
    while (n && isspace((unsigned char)out[n - 1])) out[--n] = 0;
}

int nb_token_is_v2(const char *token) {
    char t[128];
    nb_token_clean(token, t, sizeof t);
    return strncmp(t, "nbt_", 4) == 0 && strchr(t, '.') != NULL;
}

const char *nb_token_shape_error(const char *token) {
    char t[128];
    nb_token_clean(token, t, sizeof t);
    if (!t[0]) return "Enter a token";
    if (nb_token_is_v2(t)) {
        const char *dot = strchr(t, '.');
        if (dot - (t + 4) != 12) return "A v2 token looks like nbt_<12-char key>.<token>";
        if (strlen(dot + 1) < 20) return "The secret part of the v2 token looks too short";
        return NULL;
    }
    if (strlen(t) != 40) return "A legacy v1 token is 40 letters and digits";
    for (const char *c = t; *c; c++)
        if (!isalnum((unsigned char)*c)) return "A legacy v1 token is 40 letters and digits";
    return NULL;
}

int nb_auth_header(const char *token, char *out, size_t cap) {
    char t[128];
    nb_token_clean(token, t, sizeof t);
    int n = snprintf(out, cap, "%s %s", nb_token_is_v2(t) ? "Bearer" : "Token", t);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* ---------------- paths ---------------- */

nb_path_kind nb_classify(const char *rel) {
    rel = nb_api_rel(rel);
    if (!rel) return NB_PATH_OTHER;
    rel += 4; /* past "api/" */
    char segs[4][48];
    int n = 0;
    while (*rel && *rel != '?' && n < 4) {
        size_t l = strcspn(rel, "/?");
        if (l == 0) { rel++; continue; }
        if (l >= sizeof(segs[0])) return NB_PATH_OTHER;
        memcpy(segs[n], rel, l);
        segs[n][l] = 0;
        n++;
        rel += l;
        if (*rel == '/') rel++;
    }
    if (*rel && *rel != '?') return NB_PATH_OTHER; /* deeper than we model */
    if (n == 0) return NB_PATH_INDEX;
    int numeric = 1;
    for (const char *c = segs[n - 1]; *c; c++)
        if (!isdigit((unsigned char)*c)) numeric = 0;
    if (numeric) return NB_PATH_OBJECT;
    int plugin = strcmp(segs[0], "plugins") == 0;
    int base = plugin ? 2 : 1; /* "dcim" or "plugins/branching" is an index */
    if (n <= base) return NB_PATH_INDEX;
    if (n == base + 1) return NB_PATH_LIST;
    return NB_PATH_OTHER;
}

int nb_build_request(char *out, size_t cap, const char *method, const nb_url *u, const char *auth,
                     const char *rel, const char *json_body) {
    char hostport[NB_HOST_MAX + 8];
    if ((u->tls && u->port == 443) || (!u->tls && u->port == 80))
        snprintf(hostport, sizeof hostport, "%s", u->host);
    else
        snprintf(hostport, sizeof hostport, "%s:%u", u->host, u->port);
    int n = snprintf(out, cap,
                     "%s %s/%s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "Accept: application/json\r\n"
                     "User-Agent: CassettaPico/0.1\r\n"
                     "Connection: close\r\n",
                     method, u->prefix, rel, hostport);
    if (n < 0 || (size_t)n >= cap) return -1;
    size_t o = (size_t)n;
    if (auth && auth[0]) {
        n = snprintf(out + o, cap - o, "Authorization: %s\r\n", auth);
        if (n < 0 || (size_t)n >= cap - o) return -1;
        o += (size_t)n;
    }
    if (json_body) {
        n = snprintf(out + o, cap - o, "Content-Type: application/json\r\nContent-Length: %u\r\n\r\n%s",
                     (unsigned)strlen(json_body), json_body);
    } else {
        n = snprintf(out + o, cap - o, "\r\n");
    }
    if (n < 0 || (size_t)n >= cap - o) return -1;
    return (int)(o + (size_t)n);
}

/* ---------------- page consumer ---------------- */

void nb_page_init(nb_page *pg) {
    memset(pg, 0, sizeof(*pg));
    pg->count = -1;
    pg->id = -1;
}

static void append_join(char *dst, size_t cap, const char *item) {
    size_t n = strlen(dst);
    if (n && n + 2 < cap) {
        dst[n++] = ',';
        dst[n++] = ' ';
        dst[n] = 0;
    }
    copy(dst + n, cap - n, item);
}

static int is_link_value(const char *v) {
    return (strncmp(v, "http://", 7) == 0 || strncmp(v, "https://", 8) == 0) && nb_api_rel(v) != NULL;
}

static nb_line *add_line(nb_page *pg, const char *key, const char *value, const char *link) {
    if (pg->nlines >= NB_LINES_MAX) {
        pg->lines_dropped++;
        return NULL;
    }
    nb_line *l = &pg->lines[pg->nlines++];
    copy(l->key, sizeof l->key, key);
    copy(l->value, sizeof l->value, value);
    copy(l->link, sizeof l->link, link ? link : "");
    return l;
}

static void scalar_text(js_type t, const char *v, char *out, size_t cap) {
    switch (t) {
    case JS_TRUE: copy(out, cap, "true"); break;
    case JS_FALSE: copy(out, cap, "false"); break;
    case JS_NULL: out[0] = 0; break;
    default: copy(out, cap, v); break;
    }
}

/* Members of the root object that the UI shows elsewhere or that are noise on a small screen. */
static int skip_member(const char *key) {
    return strcmp(key, "url") == 0 || strcmp(key, "display_url") == 0 || strcmp(key, "display") == 0;
}

static void finish_member(nb_page *pg, const char *key) {
    const char *v = pg->cur.display[0] ? pg->cur.display
                  : pg->cur.label[0]   ? pg->cur.label
                  : pg->cur.name[0]    ? pg->cur.name
                                       : pg->cur.join;
    if (pg->cur.is_array && !pg->cur.items) {
        /* empty list: nothing to show */
    } else if (v[0]) {
        add_line(pg, key, v, pg->cur.is_array ? NULL : pg->cur.link);
    }
    memset(&pg->cur, 0, sizeof(pg->cur));
}

void nb_page_cb(void *user, js_parser *p, js_type t, const char *v, size_t len) {
    (void)len;
    nb_page *pg = (nb_page *)user;
    int d = js_depth(p);
    if (d == 0) return; /* the root container itself */
    const char *k1 = js_key(p, 0);
    if (!k1) return; /* root is an array: not a NetBox shape we show */

    /* list pages */
    if (strcmp(k1, "results") == 0) {
        if (d == 1) {
            if (t == JS_ARRAY_START) pg->is_list = 1;
            return;
        }
        if (d == 2) {
            if (t == JS_OBJECT_START && pg->nrows < NB_ROWS_MAX) {
                nb_row *r = &pg->rows[pg->nrows++];
                memset(r, 0, sizeof(*r));
                r->id = -1;
            }
            return;
        }
        if (d == 3 && pg->nrows > 0 && js_index(p, 1) == pg->nrows - 1) {
            nb_row *r = &pg->rows[pg->nrows - 1];
            const char *k = js_key(p, 2);
            if (!k) return;
            if (strcmp(k, "id") == 0 && t == JS_NUMBER) r->id = (int32_t)strtol(v, NULL, 10);
            else if (strcmp(k, "display") == 0 && t == JS_STRING) copy(r->display, sizeof r->display, v);
            else if (strcmp(k, "description") == 0 && t == JS_STRING) copy(r->desc, sizeof r->desc, v);
            else if (!r->display[0] && (strcmp(k, "name") == 0 || strcmp(k, "address") == 0 || strcmp(k, "prefix") == 0) &&
                     t == JS_STRING)
                copy(r->display, sizeof r->display, v);
        }
        return;
    }
    /* list metadata */
    if (d == 1 && t != JS_OBJECT_START && t != JS_ARRAY_START) {
        if (strcmp(k1, "count") == 0 && t == JS_NUMBER) {
            pg->count = strtol(v, NULL, 10);
            return;
        }
        if (strcmp(k1, "next") == 0 || strcmp(k1, "previous") == 0) {
            if (k1[0] == 'n') pg->has_next = (t == JS_STRING && v[0]);
            return;
        }
    }
    if (pg->is_list) return;

    /* object members */
    if (d == 1) {
        if (strcmp(k1, "display") == 0 && t == JS_STRING) copy(pg->title, sizeof pg->title, v);
        if (strcmp(k1, "id") == 0 && t == JS_NUMBER) pg->id = (int32_t)strtol(v, NULL, 10);
        if (skip_member(k1)) return;
        if (t == JS_OBJECT_START || t == JS_ARRAY_START) {
            memset(&pg->cur, 0, sizeof(pg->cur));
            pg->cur.active = 1;
            pg->cur.is_array = (t == JS_ARRAY_START);
            pg->cur.is_cf = (t == JS_OBJECT_START && strcmp(k1, "custom_fields") == 0);
            return;
        }
        if (t == JS_OBJECT_END || t == JS_ARRAY_END) {
            if (pg->cur.active && !pg->cur.is_cf) finish_member(pg, k1);
            memset(&pg->cur, 0, sizeof(pg->cur));
            return;
        }
        char text[NB_VALUE_MAX];
        scalar_text(t, v, text, sizeof text);
        if (!text[0]) return; /* null and "" are hidden */
        if (t == JS_STRING && is_link_value(text)) {
            /* index responses: {"dcim": "https://h/api/dcim/"} */
            const char *rel = nb_api_rel(text);
            add_line(pg, k1, rel, rel);
        } else {
            add_line(pg, k1, text, NULL);
        }
        return;
    }
    if (!pg->cur.active) return;

    /* d >= 2: inside a member object/array */
    if (pg->cur.is_cf) {
        if (d == 2 && t != JS_OBJECT_START && t != JS_ARRAY_START && t != JS_OBJECT_END && t != JS_ARRAY_END) {
            char text[NB_VALUE_MAX], key[NB_KEY_MAX];
            scalar_text(t, v, text, sizeof text);
            if (!text[0]) return;
            snprintf(key, sizeof key, "cf.%s", js_key(p, 1) ? js_key(p, 1) : "");
            add_line(pg, key, text, NULL);
        }
        return;
    }
    if (pg->cur.is_array) {
        if (d == 2) {
            if (t == JS_OBJECT_START || t == JS_ARRAY_START) {
                pg->cur.items++;
                pg->cur.display[0] = pg->cur.label[0] = pg->cur.name[0] = 0;
            } else if (t == JS_OBJECT_END) {
                const char *item = pg->cur.display[0] ? pg->cur.display : pg->cur.label[0] ? pg->cur.label : pg->cur.name;
                if (item[0]) append_join(pg->cur.join, sizeof pg->cur.join, item);
                pg->cur.display[0] = pg->cur.label[0] = pg->cur.name[0] = 0;
            } else if (t != JS_ARRAY_END) {
                char text[NB_VALUE_MAX];
                scalar_text(t, v, text, sizeof text);
                pg->cur.items++;
                if (text[0]) append_join(pg->cur.join, sizeof pg->cur.join, text);
            }
        } else if (d == 3 && t == JS_STRING) {
            const char *k = js_key(p, 2);
            if (!k) return;
            if (strcmp(k, "display") == 0) copy(pg->cur.display, sizeof pg->cur.display, v);
            else if (strcmp(k, "label") == 0) copy(pg->cur.label, sizeof pg->cur.label, v);
            else if (strcmp(k, "name") == 0) copy(pg->cur.name, sizeof pg->cur.name, v);
        }
        return;
    }
    /* nested object (brief object or choice {value,label}) */
    if (d == 2) {
        const char *k = js_key(p, 1);
        if (!k) return;
        if (t == JS_STRING) {
            if (strcmp(k, "display") == 0) copy(pg->cur.display, sizeof pg->cur.display, v);
            else if (strcmp(k, "label") == 0) copy(pg->cur.label, sizeof pg->cur.label, v);
            else if (strcmp(k, "name") == 0) copy(pg->cur.name, sizeof pg->cur.name, v);
            else if (strcmp(k, "url") == 0) {
                const char *rel = nb_api_rel(v);
                if (rel) copy(pg->cur.link, sizeof pg->cur.link, rel);
            }
        }
        if (t != JS_OBJECT_START && t != JS_ARRAY_START && t != JS_OBJECT_END && t != JS_ARRAY_END &&
            strcmp(k, "url") != 0 && strcmp(k, "id") != 0) {
            /* objects without display/label/name (status plugins, config contexts): show k=v pairs */
            char text[NB_VALUE_MAX], pair[NB_VALUE_MAX];
            scalar_text(t, v, text, sizeof text);
            if (text[0]) {
                snprintf(pair, sizeof pair, "%s=%s", k, text);
                append_join(pg->cur.join, sizeof pg->cur.join, pair);
            }
        }
    }
}

/* ---------------- error bodies ---------------- */

void nb_error_cb(void *user, js_parser *p, js_type t, const char *v, size_t len) {
    (void)len;
    nb_error_body *e = (nb_error_body *)user;
    if (t != JS_STRING || e->msg[0]) return;
    const char *k = js_key(p, 0);
    if (js_depth(p) == 1 && k && strcmp(k, "detail") == 0) {
        copy(e->msg, sizeof e->msg, v);
    } else if (k) {
        /* validation errors: {"field": ["message"]} */
        snprintf(e->msg, sizeof e->msg, "%s: %s", k, v);
    } else {
        copy(e->msg, sizeof e->msg, v);
    }
}

/* ---------------- token provisioning ---------------- */

void nb_provision_cb(void *user, js_parser *p, js_type t, const char *v, size_t len) {
    (void)len;
    nb_provision *pr = (nb_provision *)user;
    if (js_depth(p) != 1) return;
    const char *k = js_key(p, 0);
    if (!k) return;
    if (strcmp(k, "key") == 0 && t == JS_STRING) copy(pr->key, sizeof pr->key, v);
    else if (strcmp(k, "token") == 0 && t == JS_STRING) copy(pr->token, sizeof pr->token, v);
    else if (strcmp(k, "version") == 0 && t == JS_NUMBER) pr->version = (int)strtol(v, NULL, 10);
}

int nb_provision_token(const nb_provision *pr, char *out, size_t cap) {
    if (!pr->token[0]) return -1;
    int v2 = pr->version == 2 || pr->key[0];
    int n = v2 && pr->key[0] ? snprintf(out, cap, "nbt_%s.%s", pr->key, pr->token) : snprintf(out, cap, "%s", pr->token);
    return (n < 0 || (size_t)n >= cap) ? -1 : 0;
}

/* ---------------- running a request ---------------- */

typedef struct {
    js_parser js;
    nb_error_body err;
    int ok_status;
    int started;
    js_callback cb;
    void *user;
    http_resp *hr;
} fetch_ctx;

static void on_body(void *user, const char *data, size_t len) {
    fetch_ctx *f = (fetch_ctx *)user;
    if (!f->started) {
        f->ok_status = f->hr->status >= 200 && f->hr->status < 300;
        if (f->ok_status) js_init(&f->js, f->cb, f->user);
        else js_init(&f->js, nb_error_cb, &f->err);
        f->started = 1;
    }
    js_feed(&f->js, data, len);
}

const char *nb_err_text(int err) {
    switch (err) {
    case NB_OK: return "OK";
    case NB_ERR_NET: return "Network error";
    case NB_ERR_PIN_NEW: return "New certificate";
    case NB_ERR_PIN_CHANGED: return "Certificate changed";
    case NB_ERR_HTTP: return "NetBox refused the request";
    case NB_ERR_PARSE: return "Unexpected response";
    case NB_ERR_TIMEOUT: return "Timed out";
    case NB_ERR_TOO_BIG: return "Request too long";
    }
    return "Error";
}

#define NB_READ_TIMEOUT_MS 15000

int nb_fetch(const nb_target *t, const char *method, const char *rel, const char *json_body, js_callback cb,
             void *user, nb_result *res) {
    static char req[1024];
    static char rx[1024];
    static fetch_ctx f;
    static http_resp hr;
    memset(res, 0, sizeof(*res));

    int reqlen = nb_build_request(req, sizeof req, method, &t->url, t->auth, rel, json_body);
    if (reqlen < 0) return NB_ERR_TOO_BIG;

    pf_conn *c = NULL;
    if (pf_conn_open(&c, t->url.host, t->url.port, t->url.tls, res->fp, res->msg, sizeof res->msg) != 0)
        return NB_ERR_NET;
    if (t->url.tls) {
        /* Trust on first use: never send the token (or a password) to a certificate the user
         * hasn't accepted. */
        if (!t->pinned) {
            pf_conn_close(c);
            return NB_ERR_PIN_NEW;
        }
        if (memcmp(t->pin, res->fp, 32) != 0) {
            pf_conn_close(c);
            return NB_ERR_PIN_CHANGED;
        }
    }
    if (pf_conn_write(c, req, (size_t)reqlen) != 0) {
        copy(res->msg, sizeof res->msg, "Could not send the request");
        pf_conn_close(c);
        return NB_ERR_NET;
    }

    memset(&f, 0, sizeof f);
    f.cb = cb;
    f.user = user;
    f.hr = &hr;
    http_resp_init(&hr, on_body, &f);
    int rc = NB_OK;
    for (;;) {
        int n = pf_conn_read(c, rx, sizeof rx, NB_READ_TIMEOUT_MS);
        if (n == PF_TIMEOUT) { rc = NB_ERR_TIMEOUT; break; }
        if (n < 0) { copy(res->msg, sizeof res->msg, "Connection lost"); rc = NB_ERR_NET; break; }
        if (n == 0) {
            if (http_resp_eof(&hr) != 0) { copy(res->msg, sizeof res->msg, "Response cut short"); rc = NB_ERR_NET; }
            break;
        }
        if (http_resp_feed(&hr, rx, (size_t)n) != 0) { rc = NB_ERR_PARSE; break; }
        if (hr.done) break;
    }
    pf_conn_close(c);
    res->status = hr.status;
    if (rc != NB_OK) return rc;
    if (!f.started) { /* empty body */
        f.ok_status = hr.status >= 200 && hr.status < 300;
    }
    if (!f.ok_status) {
        if (f.started) js_finish(&f.js);
        if (f.err.msg[0]) copy(res->msg, sizeof res->msg, f.err.msg);
        else snprintf(res->msg, sizeof res->msg, "HTTP %d", hr.status);
        return NB_ERR_HTTP;
    }
    if (f.started && js_finish(&f.js) != 0) {
        copy(res->msg, sizeof res->msg, "NetBox sent something that isn't JSON");
        return NB_ERR_PARSE;
    }
    return NB_OK;
}
