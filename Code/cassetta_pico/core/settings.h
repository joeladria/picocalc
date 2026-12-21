/*
 * What the device remembers: one instance profile (URL, token, pinned certificate) and the Wi-Fi
 * network. No NetBox object data is ever stored. A password typed to create a token is used once
 * and never stored.
 */
#ifndef CASSETTA_SETTINGS_H
#define CASSETTA_SETTINGS_H

#include <stddef.h>
#include <stdint.h>

#define SETTINGS_BLOB_MAX 512

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[64];
    char url[128];
    char token[96];
    uint8_t pinned;
    uint8_t pin[32];
} settings_t;

/* Serialise with a magic, a version and a CRC-32. Returns the blob length or -1. */
int settings_encode(const settings_t *s, uint8_t *blob, size_t cap);
/* Returns 0, or -1 if the blob is missing, of another version, or corrupt. */
int settings_decode(settings_t *s, const uint8_t *blob, size_t len);
uint32_t settings_crc32(const uint8_t *data, size_t len);

#endif
