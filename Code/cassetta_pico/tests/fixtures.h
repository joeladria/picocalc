/* Recorded NetBox responses (tests/fixtures/<version>/NAME.json, written by tests/record.py). */
#ifndef CASSETTA_TEST_FIXTURES_H
#define CASSETTA_TEST_FIXTURES_H

#include <stddef.h>

typedef struct {
    char name[64];
    char method[8];
    char path[160]; /* "/api/dcim/devices/" */
    char query[160];
    int status;
    int route; /* 0: only by name (shares its request with another fixture) */
    char *body;
    size_t body_len;
} fixture;

int fixtures_load_dir(const char *dir);
const fixture *fixture_get(const char *name);
const fixture *fixture_match(const char *method, const char *path, const char *query);
int fixture_count(void);
const fixture *fixture_at(int i);

#endif
