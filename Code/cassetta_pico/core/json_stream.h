/*
 * Incremental (SAX-style) JSON parser.
 *
 * NetBox responses can be tens of kilobytes; the Pico 2 W cannot afford to hold a whole
 * document plus a DOM. This parser takes the body in whatever chunks the network delivers,
 * keeps only a small fixed state (a container stack and one value buffer), and reports every
 * value through a callback together with where it sits (key/index path). Consumers copy the
 * few fields they need and drop the rest.
 */
#ifndef CASSETTA_JSON_STREAM_H
#define CASSETTA_JSON_STREAM_H

#include <stddef.h>
#include <stdint.h>

#define JS_MAX_DEPTH 12 /* containers deeper than this are skipped, not reported */
#define JS_KEY_MAX 40   /* longer keys are truncated */
#define JS_VAL_MAX 256  /* longer string values are truncated (js_parser.truncated is set) */

typedef enum {
    JS_NULL,
    JS_TRUE,
    JS_FALSE,
    JS_NUMBER,
    JS_STRING,
    JS_OBJECT_START,
    JS_OBJECT_END,
    JS_ARRAY_START,
    JS_ARRAY_END,
} js_type;

typedef struct {
    uint8_t is_array;
    int32_t index;          /* current element index when is_array */
    char key[JS_KEY_MAX];   /* current member key when !is_array */
} js_frame;

typedef struct js_parser js_parser;

/*
 * Called for every scalar and for container start/end. During the call, js_depth(p) is the
 * number of containers enclosing the value (0 for the root value) and js_key(p, level)/
 * js_index(p, level) describe the path. For *_END events the position is the same as for the
 * matching *_START. `val` is NUL-terminated for scalars (UTF-8 for strings), NULL otherwise.
 */
typedef void (*js_callback)(void *user, js_parser *p, js_type type, const char *val, size_t len);

struct js_parser {
    js_callback cb;
    void *user;
    js_frame stack[JS_MAX_DEPTH];
    int depth;       /* open, tracked containers */
    int skip;        /* open containers below JS_MAX_DEPTH (not reported) */
    uint8_t state;
    uint8_t in_key;
    uint8_t truncated;
    uint8_t uleft;
    uint32_t ucode;
    uint32_t hi_surrogate;
    char buf[JS_VAL_MAX];
    size_t len;
    int error;       /* non-zero once a syntax error was seen */
    size_t offset;   /* bytes consumed, for error reports */
};

void js_init(js_parser *p, js_callback cb, void *user);
/* Feed the next chunk. Returns 0, or -1 on a syntax error (further input is ignored). */
int js_feed(js_parser *p, const char *data, size_t len);
/* Signal end of input. Returns 0 if a complete document was parsed, -1 otherwise. */
int js_finish(js_parser *p);

static inline int js_depth(const js_parser *p) { return p->depth + p->skip; }
/* Key of the member at `level` (0 = member of the root object), or NULL if that level is an array. */
const char *js_key(const js_parser *p, int level);
/* Index of the element at `level`, or -1 if that level is an object. */
int js_index(const js_parser *p, int level);
/* Key of the current value in its parent object (NULL if parent is an array or at root). */
const char *js_cur_key(const js_parser *p);

#endif
