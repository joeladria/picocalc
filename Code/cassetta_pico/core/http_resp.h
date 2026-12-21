/* Incremental HTTP/1.1 response parser: status line, headers, Content-Length or chunked body. */
#ifndef CASSETTA_HTTP_RESP_H
#define CASSETTA_HTTP_RESP_H

#include <stddef.h>

typedef void (*http_body_cb)(void *user, const char *data, size_t len);

typedef struct {
    int state;
    int status;
    long content_length; /* -1 if not given */
    long remaining;      /* bytes left in the body (Content-Length) or the current chunk */
    int chunked;
    int done;
    int error;
    char line[256];
    size_t line_len;
    char content_type[48];
    http_body_cb cb;
    void *user;
} http_resp;

void http_resp_init(http_resp *r, http_body_cb cb, void *user);
/* Returns 0, or -1 on a malformed response. Bytes after the end of the response are ignored. */
int http_resp_feed(http_resp *r, const char *data, size_t len);
/* The connection closed: completes a body delimited by connection close. Returns 0 if the
 * response is complete, -1 if it was cut short. */
int http_resp_eof(http_resp *r);

#endif
