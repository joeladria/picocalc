#include "json_stream.h"

#include <string.h>

enum {
    S_VALUE,        /* expect a value */
    S_VALUE_OR_END, /* after '[' */
    S_KEY_OR_END,   /* after '{' */
    S_KEY,          /* after ',' in an object */
    S_COLON,
    S_AFTER,        /* after a value: ',' or a closing bracket */
    S_STRING,
    S_ESCAPE,
    S_UNICODE,
    S_LITERAL,
    S_DONE,
};

void js_init(js_parser *p, js_callback cb, void *user) {
    memset(p, 0, sizeof(*p));
    p->cb = cb;
    p->user = user;
    p->state = S_VALUE;
}

const char *js_key(const js_parser *p, int level) {
    if (level < 0 || level >= p->depth || p->stack[level].is_array) return NULL;
    return p->stack[level].key;
}

int js_index(const js_parser *p, int level) {
    if (level < 0 || level >= p->depth || !p->stack[level].is_array) return -1;
    return p->stack[level].index;
}

const char *js_cur_key(const js_parser *p) {
    if (p->skip) return NULL;
    return js_key(p, p->depth - 1);
}

static void emit(js_parser *p, js_type t, const char *v, size_t len) {
    if (p->skip || !p->cb) return;
    p->cb(p->user, p, t, v, len);
}

static void after_value(js_parser *p) {
    p->state = (js_depth(p) == 0) ? S_DONE : S_AFTER;
}

static void open_container(js_parser *p, int is_array) {
    if (p->skip || p->depth >= JS_MAX_DEPTH) {
        emit(p, is_array ? JS_ARRAY_START : JS_OBJECT_START, NULL, 0); /* no-op while skipping */
        p->skip++;
    } else {
        emit(p, is_array ? JS_ARRAY_START : JS_OBJECT_START, NULL, 0);
        js_frame *f = &p->stack[p->depth++];
        f->is_array = (uint8_t)is_array;
        f->index = 0;
        f->key[0] = 0;
    }
    p->state = is_array ? S_VALUE_OR_END : S_KEY_OR_END;
}

static int close_container(js_parser *p, int is_array) {
    if (p->skip) {
        p->skip--;
    } else {
        if (p->depth == 0 || p->stack[p->depth - 1].is_array != is_array) return -1;
        p->depth--;
        emit(p, is_array ? JS_ARRAY_END : JS_OBJECT_END, NULL, 0);
    }
    after_value(p);
    return 0;
}

static void buf_put(js_parser *p, char c) {
    size_t cap = p->in_key ? JS_KEY_MAX : JS_VAL_MAX;
    if (p->len + 1 < cap) {
        p->buf[p->len++] = c;
    } else {
        p->truncated = 1;
    }
}

static void buf_put_utf8(js_parser *p, uint32_t cp) {
    if (cp < 0x80) {
        buf_put(p, (char)cp);
    } else if (cp < 0x800) {
        buf_put(p, (char)(0xC0 | (cp >> 6)));
        buf_put(p, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        buf_put(p, (char)(0xE0 | (cp >> 12)));
        buf_put(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
        buf_put(p, (char)(0x80 | (cp & 0x3F)));
    } else {
        buf_put(p, (char)(0xF0 | (cp >> 18)));
        buf_put(p, (char)(0x80 | ((cp >> 12) & 0x3F)));
        buf_put(p, (char)(0x80 | ((cp >> 6) & 0x3F)));
        buf_put(p, (char)(0x80 | (cp & 0x3F)));
    }
}

static void end_string(js_parser *p) {
    p->buf[p->len] = 0;
    if (p->in_key) {
        if (!p->skip) {
            js_frame *f = &p->stack[p->depth - 1];
            memcpy(f->key, p->buf, p->len + 1);
        }
        p->in_key = 0;
        p->state = S_COLON;
    } else {
        emit(p, JS_STRING, p->buf, p->len);
        after_value(p);
    }
}

static int end_literal(js_parser *p) {
    p->buf[p->len] = 0;
    js_type t;
    if (strcmp(p->buf, "null") == 0) t = JS_NULL;
    else if (strcmp(p->buf, "true") == 0) t = JS_TRUE;
    else if (strcmp(p->buf, "false") == 0) t = JS_FALSE;
    else {
        /* number: validate loosely (digits, sign, '.', exponent) */
        if (p->len == 0) return -1;
        for (size_t i = 0; i < p->len; i++) {
            char c = p->buf[i];
            if (!((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E')) return -1;
        }
        t = JS_NUMBER;
    }
    emit(p, t, p->buf, p->len);
    after_value(p);
    return 0;
}

static int is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int start_value(js_parser *p, char c) {
    if (c == '{') { open_container(p, 0); return 0; }
    if (c == '[') { open_container(p, 1); return 0; }
    if (c == '"') {
        p->state = S_STRING;
        p->in_key = 0;
        p->len = 0;
        p->truncated = 0;
        p->hi_surrogate = 0;
        return 0;
    }
    if (c == '-' || (c >= '0' && c <= '9') || c == 't' || c == 'f' || c == 'n') {
        p->state = S_LITERAL;
        p->len = 0;
        p->truncated = 0;
        p->in_key = 0;
        buf_put(p, c);
        return 0;
    }
    return -1;
}

static int step(js_parser *p, char c) {
    switch (p->state) {
    case S_VALUE:
        if (is_ws(c)) return 0;
        return start_value(p, c);
    case S_VALUE_OR_END:
        if (is_ws(c)) return 0;
        if (c == ']') return close_container(p, 1);
        return start_value(p, c);
    case S_KEY_OR_END:
        if (is_ws(c)) return 0;
        if (c == '}') return close_container(p, 0);
        /* fall through */
    case S_KEY:
        if (is_ws(c)) return 0;
        if (c != '"') return -1;
        p->state = S_STRING;
        p->in_key = 1;
        p->len = 0;
        p->truncated = 0;
        p->hi_surrogate = 0;
        return 0;
    case S_COLON:
        if (is_ws(c)) return 0;
        if (c != ':') return -1;
        p->state = S_VALUE;
        return 0;
    case S_AFTER: {
        if (is_ws(c)) return 0;
        int in_array = p->skip ? -1 : p->stack[p->depth - 1].is_array;
        if (c == ',') {
            if (in_array == 1) {
                p->stack[p->depth - 1].index++;
                p->state = S_VALUE;
            } else if (in_array == 0) {
                p->state = S_KEY;
            } else {
                /* skipping: we don't know the container kind; accept either */
                p->state = S_VALUE; /* a key string followed by ':' is handled below */
            }
            return 0;
        }
        if (c == ']') return close_container(p, 1);
        if (c == '}') return close_container(p, 0);
        if (in_array == -1 && c == ':') { p->state = S_VALUE; return 0; }
        return -1;
    }
    case S_STRING:
        if (c == '"') { end_string(p); return 0; }
        if (c == '\\') { p->state = S_ESCAPE; return 0; }
        if ((unsigned char)c < 0x20) return -1;
        buf_put(p, c);
        return 0;
    case S_ESCAPE:
        p->state = S_STRING;
        switch (c) {
        case '"': buf_put(p, '"'); return 0;
        case '\\': buf_put(p, '\\'); return 0;
        case '/': buf_put(p, '/'); return 0;
        case 'b': buf_put(p, '\b'); return 0;
        case 'f': buf_put(p, '\f'); return 0;
        case 'n': buf_put(p, '\n'); return 0;
        case 'r': buf_put(p, '\r'); return 0;
        case 't': buf_put(p, '\t'); return 0;
        case 'u': p->state = S_UNICODE; p->uleft = 4; p->ucode = 0; return 0;
        default: return -1;
        }
    case S_UNICODE: {
        int h = hexval(c);
        if (h < 0) return -1;
        p->ucode = (p->ucode << 4) | (uint32_t)h;
        if (--p->uleft) return 0;
        p->state = S_STRING;
        uint32_t cp = p->ucode;
        if (cp >= 0xD800 && cp <= 0xDBFF) { p->hi_surrogate = cp; return 0; }
        if (cp >= 0xDC00 && cp <= 0xDFFF) {
            if (!p->hi_surrogate) { buf_put_utf8(p, 0xFFFD); return 0; }
            cp = 0x10000 + ((p->hi_surrogate - 0xD800) << 10) + (cp - 0xDC00);
            p->hi_surrogate = 0;
        }
        buf_put_utf8(p, cp);
        return 0;
    }
    case S_LITERAL:
        if (is_ws(c) || c == ',' || c == ']' || c == '}') {
            if (end_literal(p) < 0) return -1;
            return step(p, c);
        }
        buf_put(p, c);
        return 0;
    case S_DONE:
        return is_ws(c) ? 0 : -1;
    }
    return -1;
}

int js_feed(js_parser *p, const char *data, size_t len) {
    if (p->error) return -1;
    for (size_t i = 0; i < len; i++) {
        if (step(p, data[i]) < 0) {
            p->error = 1;
            p->offset += i;
            return -1;
        }
    }
    p->offset += len;
    return 0;
}

int js_finish(js_parser *p) {
    if (p->error) return -1;
    if (p->state == S_LITERAL && js_depth(p) == 0) {
        if (end_literal(p) < 0) { p->error = 1; return -1; }
    }
    return p->state == S_DONE ? 0 : -1;
}
