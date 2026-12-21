#include "http_resp.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

enum {
    H_STATUS,
    H_HEADER,
    H_BODY_LEN,
    H_BODY_CLOSE,
    H_CHUNK_SIZE,
    H_CHUNK_DATA,
    H_CHUNK_CRLF,
    H_TRAILER,
    H_DONE,
};

void http_resp_init(http_resp *r, http_body_cb cb, void *user) {
    memset(r, 0, sizeof(*r));
    r->cb = cb;
    r->user = user;
    r->content_length = -1;
    r->state = H_STATUS;
}

static int ieq_prefix(const char *s, const char *prefix) {
    while (*prefix) {
        if (tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) return 0;
        s++;
        prefix++;
    }
    return 1;
}

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void begin_body(http_resp *r) {
    if (r->status == 204 || r->status == 304 || (r->status >= 100 && r->status < 200)) {
        r->state = H_DONE;
    } else if (r->chunked) {
        r->state = H_CHUNK_SIZE;
    } else if (r->content_length >= 0) {
        r->remaining = r->content_length;
        r->state = r->remaining ? H_BODY_LEN : H_DONE;
    } else {
        r->state = H_BODY_CLOSE;
    }
    if (r->state == H_DONE) r->done = 1;
}

/* A complete header-section line (without CRLF) is in r->line. */
static int handle_line(http_resp *r) {
    char *l = r->line;
    switch (r->state) {
    case H_STATUS: {
        if (!ieq_prefix(l, "HTTP/1.")) return -1;
        char *sp = strchr(l, ' ');
        if (!sp) return -1;
        r->status = atoi(sp + 1);
        if (r->status < 100 || r->status > 599) return -1;
        r->state = H_HEADER;
        return 0;
    }
    case H_HEADER:
        if (l[0] == 0) {
            if (r->status == 100) { /* 100 Continue: a real status line follows */
                r->state = H_STATUS;
                r->chunked = 0;
                r->content_length = -1;
                return 0;
            }
            begin_body(r);
            return 0;
        }
        if (ieq_prefix(l, "content-length:")) {
            r->content_length = strtol(skip_ws(l + 15), NULL, 10);
            if (r->content_length < 0) return -1;
        } else if (ieq_prefix(l, "transfer-encoding:")) {
            const char *v = skip_ws(l + 18);
            if (ieq_prefix(v, "chunked")) r->chunked = 1;
        } else if (ieq_prefix(l, "content-type:")) {
            const char *v = skip_ws(l + 13);
            strncpy(r->content_type, v, sizeof(r->content_type) - 1);
            r->content_type[sizeof(r->content_type) - 1] = 0;
        }
        return 0;
    case H_CHUNK_SIZE: {
        char *end;
        long n = strtol(l, &end, 16);
        if (end == l || n < 0) return -1;
        if (n == 0) {
            r->state = H_TRAILER;
        } else {
            r->remaining = n;
            r->state = H_CHUNK_DATA;
        }
        return 0;
    }
    case H_CHUNK_CRLF:
        if (l[0] != 0) return -1;
        r->state = H_CHUNK_SIZE;
        return 0;
    case H_TRAILER:
        if (l[0] == 0) {
            r->state = H_DONE;
            r->done = 1;
        }
        return 0;
    }
    return -1;
}

int http_resp_feed(http_resp *r, const char *data, size_t len) {
    size_t i = 0;
    if (r->error) return -1;
    while (i < len && r->state != H_DONE) {
        if (r->state == H_BODY_LEN || r->state == H_CHUNK_DATA) {
            size_t n = len - i;
            if ((long)n > r->remaining) n = (size_t)r->remaining;
            if (r->cb && n) r->cb(r->user, data + i, n);
            r->remaining -= (long)n;
            i += n;
            if (r->remaining == 0) {
                if (r->state == H_BODY_LEN) {
                    r->state = H_DONE;
                    r->done = 1;
                } else {
                    r->state = H_CHUNK_CRLF;
                }
            }
            continue;
        }
        if (r->state == H_BODY_CLOSE) {
            if (r->cb) r->cb(r->user, data + i, len - i);
            return 0;
        }
        /* line-oriented states */
        char c = data[i++];
        if (c == '\n') {
            if (r->line_len && r->line[r->line_len - 1] == '\r') r->line_len--;
            r->line[r->line_len] = 0;
            r->line_len = 0;
            if (handle_line(r) < 0) {
                r->error = 1;
                return -1;
            }
        } else if (r->line_len + 1 < sizeof(r->line)) {
            r->line[r->line_len++] = c;
        } /* else: overlong header line, truncated */
    }
    return 0;
}

int http_resp_eof(http_resp *r) {
    if (r->state == H_BODY_CLOSE) {
        r->state = H_DONE;
        r->done = 1;
    }
    return r->done ? 0 : -1;
}
