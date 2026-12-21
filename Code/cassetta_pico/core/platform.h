/*
 * What the portable core needs from the hardware. Implemented by pico/ (PicoCalc + Pico 2 W),
 * host/sim_platform.c (desktop simulator) and host/fake_platform.c (unit tests).
 */
#ifndef CASSETTA_PLATFORM_H
#define CASSETTA_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "term.h"

#define PF_TIMEOUT (-2)

/* ---- network: one blocking byte stream at a time ---- */
typedef struct pf_conn pf_conn;
/* Resolve, connect and (when tls) complete the TLS handshake. On success fills fp with the
 * SHA-256 of the server's leaf certificate (DER); the TLS layer itself does not verify the
 * chain — the core pins this fingerprint (trust on first use). Returns 0 or -1 with err set. */
int pf_conn_open(pf_conn **out, const char *host, uint16_t port, int tls, uint8_t fp[32], char *err, size_t errlen);
int pf_conn_write(pf_conn *c, const void *data, size_t len);
/* > 0 bytes read, 0 when the peer closed, PF_TIMEOUT, or -1 on error. */
int pf_conn_read(pf_conn *c, void *buf, size_t cap, uint32_t timeout_ms);
void pf_conn_close(pf_conn *c);

/* ---- Wi-Fi ---- */
int pf_wifi_connect(const char *ssid, const char *pass, char *err, size_t errlen);
int pf_wifi_is_up(void);

/* ---- persistent settings blob (one flash sector on the device) ---- */
int pf_store_load(uint8_t *buf, size_t cap); /* bytes read, or -1 if nothing stored */
int pf_store_save(const uint8_t *buf, size_t len);
int pf_store_erase(void);

/* ---- screen and misc ---- */
void pf_present(term_t *t); /* draw the dirty rows of the text grid */
int pf_battery_percent(void); /* -1 if unknown */

#endif
