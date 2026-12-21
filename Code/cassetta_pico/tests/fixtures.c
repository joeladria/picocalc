#include "fixtures.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FIXTURES 64

static fixture all[MAX_FIXTURES];
static int n_all;

/* Read the JSON string that starts at *s (pointing at the opening quote). Full length, unescaped. */
static char *read_string(const char *s, size_t *out_len) {
    if (*s != '"') return NULL;
    s++;
    size_t cap = 1024, len = 0;
    char *out = malloc(cap);
    while (*s && *s != '"') {
        if (len + 8 >= cap) out = realloc(out, cap *= 2);
        char c = *s++;
        if (c != '\\') { out[len++] = c; continue; }
        c = *s++;
        switch (c) {
        case 'n': out[len++] = '\n'; break;
        case 't': out[len++] = '\t'; break;
        case 'r': out[len++] = '\r'; break;
        case 'b': out[len++] = '\b'; break;
        case 'f': out[len++] = '\f'; break;
        case 'u': {
            unsigned cp = 0;
            sscanf(s, "%4x", &cp);
            s += 4;
            if (cp >= 0xD800 && cp <= 0xDBFF && s[0] == '\\' && s[1] == 'u') {
                unsigned lo = 0;
                sscanf(s + 2, "%4x", &lo);
                s += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            /* re-encode as UTF-8 */
            if (cp < 0x80) out[len++] = (char)cp;
            else if (cp < 0x800) { out[len++] = (char)(0xC0 | (cp >> 6)); out[len++] = (char)(0x80 | (cp & 0x3F)); }
            else if (cp < 0x10000) {
                out[len++] = (char)(0xE0 | (cp >> 12));
                out[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[len++] = (char)(0x80 | (cp & 0x3F));
            } else {
                out[len++] = (char)(0xF0 | (cp >> 18));
                out[len++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                out[len++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[len++] = (char)(0x80 | (cp & 0x3F));
            }
            break;
        }
        default: out[len++] = c; break;
        }
    }
    out[len] = 0;
    *out_len = len;
    return out;
}

static void field_string(const char *doc, const char *key, char *dst, size_t cap) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\": ", key);
    const char *p = strstr(doc, pat);
    dst[0] = 0;
    if (!p) return;
    size_t len;
    char *v = read_string(p + strlen(pat), &len);
    if (!v) return;
    snprintf(dst, cap, "%s", v);
    free(v);
}

static int load_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *doc = malloc((size_t)n + 1);
    if (fread(doc, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(doc); return -1; }
    doc[n] = 0;
    fclose(f);
    if (n_all == MAX_FIXTURES) { free(doc); return -1; }
    fixture *fx = &all[n_all];
    memset(fx, 0, sizeof *fx);
    field_string(doc, "name", fx->name, sizeof fx->name);
    field_string(doc, "method", fx->method, sizeof fx->method);
    field_string(doc, "path", fx->path, sizeof fx->path);
    field_string(doc, "query", fx->query, sizeof fx->query);
    const char *st = strstr(doc, "\"status\": ");
    fx->status = st ? atoi(st + 10) : 0;
    fx->route = strstr(doc, "\"route\": false") == NULL;
    const char *b = strstr(doc, "\"body\": ");
    if (b) fx->body = read_string(b + 8, &fx->body_len);
    free(doc);
    if (!fx->body || !fx->name[0]) return -1;
    n_all++;
    return 0;
}

int fixtures_load_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".json") != 0) continue;
        char path[512];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (load_file(path) != 0) {
            fprintf(stderr, "bad fixture %s\n", path);
            closedir(d);
            return -1;
        }
    }
    closedir(d);
    return n_all;
}

const fixture *fixture_get(const char *name) {
    for (int i = 0; i < n_all; i++)
        if (strcmp(all[i].name, name) == 0) return &all[i];
    return NULL;
}

const fixture *fixture_match(const char *method, const char *path, const char *query) {
    for (int i = 0; i < n_all; i++) {
        const fixture *f = &all[i];
        if (f->route && strcmp(f->method, method) == 0 && strcmp(f->path, path) == 0 && strcmp(f->query, query) == 0) return f;
    }
    return NULL;
}

int fixture_count(void) { return n_all; }
const fixture *fixture_at(int i) { return (i >= 0 && i < n_all) ? &all[i] : NULL; }
