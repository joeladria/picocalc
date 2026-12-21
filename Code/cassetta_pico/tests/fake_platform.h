#ifndef CASSETTA_FAKE_PLATFORM_H
#define CASSETTA_FAKE_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "platform.h"

#define FAKE_MAX_ROUTES 8

typedef struct {
    int read_size;      /* bytes per pf_conn_read */
    int content_length; /* answer with Content-Length instead of chunked */
    int fail_connect;
    int wifi_ok, wifi_up, wifi_joins;
    char wifi_ssid[40];
    uint8_t cert_fp[32];
    int opens, requests, saves, presents;
    char last_host[100];
    char last_target[600];
    char last_request[2048];
    uint8_t store[512];
    size_t store_len;
    struct {
        char from[256];
        char fixture[64];
    } routes[FAKE_MAX_ROUTES];
} fake_state;

extern fake_state fake;
void fake_reset(void);
/* Answer "GET /api/status/" (method, path and ?query exactly as sent) with a named fixture. */
void fake_route(const char *method_path_query, const char *fixture_name);

#endif
