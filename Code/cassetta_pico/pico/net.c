/*
 * Wi-Fi (CYW43439) and one blocking TCP/TLS stream over lwIP's raw API, polled
 * (pico_cyw43_arch_lwip_poll): no RTOS, no second core, one connection at a time.
 *
 * TLS is mbedTLS through lwIP's altcp_tls. No CA bundle is compiled in (it would cost ~150 KB of
 * flash and needs a clock for expiry checks): the handshake accepts any certificate and the core
 * pins the SHA-256 of the server's leaf certificate on first use (see core/netbox.c nb_fetch).
 */
#include <stdio.h>
#include <string.h>

#include "lwip/altcp.h"
#include "lwip/altcp_tcp.h"
#include "lwip/altcp_tls.h"
#include "lwip/dns.h"
#include "lwip/pbuf.h"
#include "mbedtls/platform_time.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ssl.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "platform.h"

#define CONNECT_TIMEOUT_MS 20000
#define DNS_TIMEOUT_MS 10000
#define WIFI_TIMEOUT_MS 30000

struct pf_conn {
    struct altcp_pcb *pcb;
    struct pbuf *rx;
    int connected;
    int closed;
    int failed;
};

static struct altcp_tls_config *tls_config; /* created once, reused */

/* Mbed TLS's clock (MBEDTLS_PLATFORM_MS_TIME_ALT): milliseconds since boot is all it needs. */
mbedtls_ms_time_t mbedtls_ms_time(void) {
    return (mbedtls_ms_time_t)to_ms_since_boot(get_absolute_time());
}

static void poll_once(void) {
    cyw43_arch_poll();
    cyw43_arch_wait_for_work_until(make_timeout_time_ms(1));
}

/* ---------------- Wi-Fi ---------------- */

int pf_wifi_connect(const char *ssid, const char *pass, char *err, size_t errlen) {
    cyw43_arch_enable_sta_mode();
    int auth = (pass && pass[0]) ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_OPEN;
    int rc = cyw43_arch_wifi_connect_timeout_ms(ssid, (pass && pass[0]) ? pass : NULL, auth, WIFI_TIMEOUT_MS);
    if (rc == 0) return 0;
    const char *why = rc == PICO_ERROR_TIMEOUT       ? "timed out"
                    : rc == PICO_ERROR_BADAUTH       ? "wrong password"
                    : rc == PICO_ERROR_CONNECT_FAILED ? "network not found"
                                                      : "could not join";
    snprintf(err, errlen, "%s", why);
    return -1;
}

int pf_wifi_is_up(void) {
    return cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_UP;
}

/* ---------------- DNS ---------------- */

typedef struct {
    ip_addr_t addr;
    int done, ok;
} dns_wait;

static void dns_found(const char *name, const ip_addr_t *addr, void *arg) {
    (void)name;
    dns_wait *w = arg;
    if (addr) {
        w->addr = *addr;
        w->ok = 1;
    }
    w->done = 1;
}

static int resolve(const char *host, ip_addr_t *out) {
    if (ipaddr_aton(host, out)) return 0;
    dns_wait w = {0};
    err_t e = dns_gethostbyname(host, &w.addr, dns_found, &w);
    if (e == ERR_OK) {
        *out = w.addr;
        return 0;
    }
    if (e != ERR_INPROGRESS) return -1;
    absolute_time_t until = make_timeout_time_ms(DNS_TIMEOUT_MS);
    while (!w.done && absolute_time_diff_us(get_absolute_time(), until) > 0) poll_once();
    if (!w.ok) return -1;
    *out = w.addr;
    return 0;
}

/* ---------------- callbacks ---------------- */

static err_t on_connected(void *arg, struct altcp_pcb *pcb, err_t err) {
    (void)pcb;
    pf_conn *c = arg;
    if (err == ERR_OK) c->connected = 1;
    else c->failed = 1;
    return ERR_OK;
}

static err_t on_recv(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err) {
    (void)pcb;
    pf_conn *c = arg;
    if (!p) {
        c->closed = 1;
        return ERR_OK;
    }
    if (err != ERR_OK) {
        pbuf_free(p);
        return ERR_OK;
    }
    if (c->rx) pbuf_cat(c->rx, p);
    else c->rx = p;
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)err;
    pf_conn *c = arg;
    if (!c) return;
    c->pcb = NULL; /* lwIP already freed it */
    c->failed = 1;
}

/* ---------------- the stream ---------------- */

int pf_conn_open(pf_conn **out, const char *host, uint16_t port, int tls, uint8_t fp[32], char *err, size_t errlen) {
    static pf_conn conn; /* one connection at a time */
    pf_conn *c = &conn;
    memset(c, 0, sizeof *c);
    ip_addr_t ip;
    if (resolve(host, &ip) != 0) {
        snprintf(err, errlen, "Cannot find %s", host);
        return -1;
    }
    if (tls) {
        if (!tls_config) tls_config = altcp_tls_create_config_client(NULL, 0);
        if (!tls_config) {
            snprintf(err, errlen, "TLS setup failed (memory)");
            return -1;
        }
        c->pcb = altcp_tls_new(tls_config, IP_GET_TYPE(&ip));
        if (c->pcb) mbedtls_ssl_set_hostname(altcp_tls_context(c->pcb), host); /* SNI */
    } else {
        c->pcb = altcp_tcp_new_ip_type(IP_GET_TYPE(&ip));
    }
    if (!c->pcb) {
        snprintf(err, errlen, "Out of memory");
        return -1;
    }
    altcp_arg(c->pcb, c);
    altcp_recv(c->pcb, on_recv);
    altcp_err(c->pcb, on_err);
    if (altcp_connect(c->pcb, &ip, port, on_connected) != ERR_OK) {
        snprintf(err, errlen, "Cannot connect");
        pf_conn_close(c);
        return -1;
    }
    absolute_time_t until = make_timeout_time_ms(CONNECT_TIMEOUT_MS);
    while (!c->connected && !c->failed && absolute_time_diff_us(get_absolute_time(), until) > 0) poll_once();
    if (!c->connected) {
        snprintf(err, errlen, c->failed ? (tls ? "TLS handshake failed" : "Connection refused") : "Connection timed out");
        pf_conn_close(c);
        return -1;
    }
    if (tls) {
        mbedtls_ssl_context *ssl = altcp_tls_context(c->pcb);
        const mbedtls_x509_crt *crt = ssl ? mbedtls_ssl_get_peer_cert(ssl) : NULL;
        if (!crt || mbedtls_sha256(crt->raw.p, crt->raw.len, fp, 0) != 0) {
            snprintf(err, errlen, "No server certificate");
            pf_conn_close(c);
            return -1;
        }
    }
    *out = c;
    return 0;
}

int pf_conn_write(pf_conn *c, const void *data, size_t len) {
    const uint8_t *p = data;
    while (len) {
        if (!c->pcb || c->failed) return -1;
        size_t room = altcp_sndbuf(c->pcb);
        if (room == 0) {
            poll_once();
            continue;
        }
        size_t n = len < room ? len : room;
        if (altcp_write(c->pcb, p, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) return -1;
        p += n;
        len -= n;
    }
    return altcp_output(c->pcb) == ERR_OK ? 0 : -1;
}

int pf_conn_read(pf_conn *c, void *buf, size_t cap, uint32_t timeout_ms) {
    absolute_time_t until = make_timeout_time_ms(timeout_ms);
    while (!c->rx) {
        if (c->closed) return 0;
        if (c->failed) return -1;
        if (absolute_time_diff_us(get_absolute_time(), until) <= 0) return PF_TIMEOUT;
        poll_once();
    }
    size_t avail = c->rx->tot_len;
    u16_t n = (u16_t)(avail < cap ? avail : cap);
    pbuf_copy_partial(c->rx, buf, n, 0);
    c->rx = pbuf_free_header(c->rx, n);
    if (c->pcb) altcp_recved(c->pcb, n);
    return n;
}

void pf_conn_close(pf_conn *c) {
    if (!c) return;
    if (c->pcb) {
        altcp_arg(c->pcb, NULL);
        altcp_recv(c->pcb, NULL);
        altcp_err(c->pcb, NULL);
        if (altcp_close(c->pcb) != ERR_OK) altcp_abort(c->pcb);
        c->pcb = NULL;
    }
    if (c->rx) {
        pbuf_free(c->rx);
        c->rx = NULL;
    }
    /* let lwIP finish the close handshake and free TLS state */
    for (int i = 0; i < 5; i++) poll_once();
}
