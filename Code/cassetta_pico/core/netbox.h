/*
 * NetBox REST client for Cassetta Pico: URLs, tokens, request building, and streaming consumers
 * that turn a response into the little the UI shows. Nothing here keeps NetBox data beyond the
 * current screen: NetBox is the only source of truth.
 */
#ifndef CASSETTA_NETBOX_H
#define CASSETTA_NETBOX_H

#include <stddef.h>
#include <stdint.h>

#include "json_stream.h"

#define NB_HOST_MAX 96
#define NB_PREFIX_MAX 64
#define NB_PATH_MAX 112
#define NB_AUTH_MAX 160

/* ---- URLs ---- */

typedef struct {
    int tls;
    char host[NB_HOST_MAX];
    uint16_t port;
    char prefix[NB_PREFIX_MAX]; /* path NetBox is served under, "" or "/netbox" (no trailing slash) */
} nb_url;

/* Accepts "netbox.example.com", "https://h", "http://h:8000/", "https://h/netbox/". Default https. */
int nb_url_parse(const char *in, nb_url *out, const char **err);
/* Pointer to the "api/..." part of an absolute NetBox URL or relative path, or NULL. */
const char *nb_api_rel(const char *url);
/* Percent-encode a query value. Returns 0, or -1 if it did not fit. */
int nb_url_encode(const char *in, char *out, size_t cap);
/* JSON-escape a string into out (no surrounding quotes). Returns 0, or -1 if it did not fit. */
int nb_json_escape(const char *in, char *out, size_t cap);

/* ---- tokens (mirrors Cassetta's auth.ts) ---- */

/* Strip a pasted "Bearer "/"Token " and surrounding whitespace. */
void nb_token_clean(const char *token, char *out, size_t cap);
/* v2 tokens look like nbt_<12-char key>.<secret> and are sent as Bearer; v1 as Token. */
int nb_token_is_v2(const char *token);
/* NULL if the token looks right, else a message. */
const char *nb_token_shape_error(const char *token);
int nb_auth_header(const char *token, char *out, size_t cap);

/* ---- paths ---- */

typedef enum { NB_PATH_INDEX, NB_PATH_LIST, NB_PATH_OBJECT, NB_PATH_OTHER } nb_path_kind;
/* Classify a relative path such as "api/dcim/devices/" (query ignored). */
nb_path_kind nb_classify(const char *rel);

/* Build a full HTTP/1.1 request. auth may be NULL (anonymous); json_body may be NULL.
 * Returns the request length, or -1 if it did not fit. */
int nb_build_request(char *out, size_t cap, const char *method, const nb_url *u, const char *auth,
                     const char *rel, const char *json_body);

/* ---- the page consumer: lists, objects, indexes ---- */

#define NB_ROWS_MAX 20
#define NB_LINES_MAX 96
#define NB_KEY_MAX 32
#define NB_VALUE_MAX 112

typedef struct {
    int32_t id;
    char display[64];
    char desc[48];
} nb_row;

typedef struct {
    char key[NB_KEY_MAX];
    char value[NB_VALUE_MAX];
    char link[NB_PATH_MAX]; /* relative API path to open, or "" */
} nb_line;

typedef struct {
    /* list pages: {count, next, previous, results[]} */
    int is_list;
    long count;
    int has_next;
    int nrows;
    nb_row rows[NB_ROWS_MAX];
    /* any other object: one line per member */
    char title[80];
    int32_t id;
    int nlines;
    int lines_dropped;
    nb_line lines[NB_LINES_MAX];
    /* scratch for the member being collected */
    struct {
        int active;
        int is_array;
        int is_cf;
        int items;
        char display[NB_VALUE_MAX];
        char label[NB_VALUE_MAX];
        char name[NB_VALUE_MAX];
        char join[NB_VALUE_MAX];
        char link[NB_PATH_MAX];
    } cur;
} nb_page;

void nb_page_init(nb_page *pg);
void nb_page_cb(void *user, js_parser *p, js_type t, const char *v, size_t len);

/* Error bodies: NetBox puts the message in "detail" (or a field → [messages] map). */
typedef struct {
    char msg[96];
} nb_error_body;
void nb_error_cb(void *user, js_parser *p, js_type t, const char *v, size_t len);

/* /api/users/tokens/provision/ response */
typedef struct {
    char key[24];
    char token[80];
    int version;
} nb_provision;
void nb_provision_cb(void *user, js_parser *p, js_type t, const char *v, size_t len);
/* Turn a provision response into the token string to store. Returns 0 or -1. */
int nb_provision_token(const nb_provision *pr, char *out, size_t cap);

/* ---- running a request over the platform transport ---- */

typedef enum {
    NB_OK = 0,
    NB_ERR_NET = -1,         /* DNS/TCP/TLS failure */
    NB_ERR_PIN_NEW = -2,     /* first TLS connection: fingerprint in res->fp, ask the user */
    NB_ERR_PIN_CHANGED = -3, /* certificate differs from the pinned one: nothing was sent */
    NB_ERR_HTTP = -4,        /* non-2xx; res->status and res->msg say why */
    NB_ERR_PARSE = -5,
    NB_ERR_TIMEOUT = -6,
    NB_ERR_TOO_BIG = -7,     /* request did not fit the buffer */
} nb_err;

typedef struct {
    nb_url url;
    char auth[NB_AUTH_MAX]; /* "" for anonymous */
    int pinned;
    uint8_t pin[32];
} nb_target;

typedef struct {
    int status;
    uint8_t fp[32];
    char msg[96];
} nb_result;

int nb_fetch(const nb_target *t, const char *method, const char *rel, const char *json_body, js_callback cb,
             void *user, nb_result *res);
const char *nb_err_text(int err);

#endif
