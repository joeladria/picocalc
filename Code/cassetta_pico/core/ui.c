#include "ui.h"

#include <stdio.h>
#include <string.h>

#include "keys.h"
#include "platform.h"

#define ROW_HEAD 0
#define ROW_SUB 1
#define BODY_TOP 2
#define BODY_ROWS 22
#define ROW_STATUS 24
#define ROW_FOOT 25

#define A_TEXT ATTR(C_TEXT, C_BG)
#define A_DIM ATTR(C_DIM, C_BG)
#define A_ACCENT ATTR(C_ACCENT, C_BG)
#define A_BAR ATTR(C_TEXT, C_BAR)
#define A_BAR_ACCENT ATTR(C_ACCENT, C_BAR)
#define A_BAR_DIM ATTR(C_DIM, C_BAR)
#define A_SEL ATTR(C_TEXT, C_SEL)
#define A_WARN ATTR(C_WARN, C_BG)
#define A_ERR ATTR(C_ERR, C_BG)

/* Shortcuts on the home screen. Shown as their API paths, which is also how they are labelled
 * everywhere else on this screen-starved device. Everything else is reachable from "api/". */
static const char *const SHORTCUTS[] = {
    "api/dcim/sites/",
    "api/dcim/racks/",
    "api/dcim/devices/",
    "api/dcim/interfaces/",
    "api/dcim/cables/",
    "api/ipam/prefixes/",
    "api/ipam/ip-addresses/",
    "api/ipam/vlans/",
    "api/virtualization/virtual-machines/",
    "api/circuits/circuits/",
    "api/tenancy/tenants/",
};
#define N_SHORTCUTS ((int)(sizeof SHORTCUTS / sizeof SHORTCUTS[0]))
enum { HOME_ALL = N_SHORTCUTS, HOME_SETTINGS, HOME_FORGET, HOME_ITEMS };

enum { F_SSID, F_WIFIPASS, F_URL, F_TOKEN, F_USER, F_PASS, F_CONNECT, F_COUNT };

static void copy(char *dst, size_t cap, const char *src) {
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* ---------------- shared drawing ---------------- */

static void draw_header(ui_t *ui, const char *right) {
    term_t *t = ui->term;
    term_fill_row(t, ROW_HEAD, A_BAR);
    int x = term_text(t, ROW_HEAD, 0, A_BAR_ACCENT, "cassetta", 0);
    if (ui->connected) {
        x++;
        term_text_clip(t, ROW_HEAD, x, A_BAR_DIM, ui->target.url.host, TERM_COLS - x - 6);
    }
    char buf[16];
    if (!right) {
        int pct = pf_battery_percent();
        if (pct >= 0) {
            snprintf(buf, sizeof buf, "%d%%", pct);
            right = buf;
        }
    }
    if (right) {
        int w = (int)strlen(right);
        term_text(t, ROW_HEAD, TERM_COLS - w, A_BAR, right, w);
    }
}

static void draw_footer(ui_t *ui, const char *hint) {
    term_fill_row(ui->term, ROW_FOOT, A_BAR);
    term_text_clip(ui->term, ROW_FOOT, 0, A_BAR_DIM, hint, 0);
}

/* Draw a status line and push it to the screen now: the next call blocks on the network. */
static void busy(ui_t *ui, const char *msg) {
    term_fill_row(ui->term, ROW_STATUS, A_TEXT);
    term_text_clip(ui->term, ROW_STATUS, 0, A_ACCENT, msg, 0);
    pf_present(ui->term);
}

/* Word-wrap text over up to max_rows rows. Returns the rows used. */
static int wrap_text(term_t *t, int row, int max_rows, uint8_t attr, const char *s) {
    int r = 0;
    while (*s && r < max_rows) {
        while (*s == ' ') s++;
        int len = (int)strlen(s);
        int n = len;
        if (n > TERM_COLS) {
            n = TERM_COLS;
            int sp = n;
            while (sp > 0 && s[sp] != ' ') sp--;
            if (sp > TERM_COLS / 2) n = sp; /* break at a space unless that wastes half the row */
        }
        char line[TERM_COLS + 1];
        memcpy(line, s, (size_t)n);
        line[n] = 0;
        term_text(t, row + r, 0, attr, line, TERM_COLS);
        s += n;
        r++;
    }
    return r;
}

/* ---------------- connecting ---------------- */

static void open_setup(ui_t *ui, const char *err) {
    if (ui->scr != SCR_SETUP) ui->field = ui->s.url[0] ? F_CONNECT : F_SSID; /* else stay on the field */
    ui->scr = SCR_SETUP;
    copy(ui->form_err, sizeof ui->form_err, err ? err : "");
}

static void ask_pin(ui_t *ui, const nb_result *res, int changed, ui_retry retry) {
    memcpy(ui->pending_fp, res->fp, 32);
    ui->pin_changed = changed;
    ui->pin_retry = retry;
    ui->scr = SCR_PIN;
}

static int prepare_target(ui_t *ui, const char **err) {
    nb_target *t = &ui->target;
    memset(t, 0, sizeof(*t));
    if (nb_url_parse(ui->s.url, &t->url, err) != 0) return -1;
    t->pinned = ui->s.pinned;
    memcpy(t->pin, ui->s.pin, 32);
    if (ui->s.token[0] && nb_auth_header(ui->s.token, t->auth, sizeof t->auth) != 0) {
        *err = "Token is too long";
        return -1;
    }
    return 0;
}

static void save_settings(ui_t *ui) {
    uint8_t blob[SETTINGS_BLOB_MAX];
    int n = settings_encode(&ui->s, blob, sizeof blob);
    if (n > 0) pf_store_save(blob, (size_t)n);
}

/* Handle a failed request that may be a certificate prompt. Returns 1 if it opened the prompt. */
static int handle_pin(ui_t *ui, int rc, const nb_result *res, ui_retry retry) {
    if (rc == NB_ERR_PIN_NEW || rc == NB_ERR_PIN_CHANGED) {
        ask_pin(ui, res, rc == NB_ERR_PIN_CHANGED, retry);
        return 1;
    }
    return 0;
}

static void fail_text(int rc, const nb_result *res, char *out, size_t cap) {
    if (rc == NB_ERR_HTTP) snprintf(out, cap, "HTTP %d: %s", res->status, res->msg);
    else if (res->msg[0]) snprintf(out, cap, "%s: %s", nb_err_text(rc), res->msg);
    else snprintf(out, cap, "%s", nb_err_text(rc));
}

static void do_connect(ui_t *ui) {
    const char *err = NULL;
    char msg[96];
    ui->connected = 0;
    if (!ui->s.url[0]) { open_setup(ui, "Enter the NetBox URL"); return; }
    if (prepare_target(ui, &err) != 0) { open_setup(ui, err); return; }
    if (!ui->s.token[0] && !(ui->user[0] && ui->pass[0])) {
        open_setup(ui, "Enter a token, or a username and password");
        return;
    }
    if (ui->s.token[0] && (err = nb_token_shape_error(ui->s.token)) != NULL) { open_setup(ui, err); return; }

    if (!pf_wifi_is_up()) {
        if (!ui->s.wifi_ssid[0]) { open_setup(ui, "Enter the Wi-Fi network"); return; }
        snprintf(msg, sizeof msg, "Joining %s...", ui->s.wifi_ssid);
        busy(ui, msg);
        char werr[64] = "";
        if (pf_wifi_connect(ui->s.wifi_ssid, ui->s.wifi_pass, werr, sizeof werr) != 0) {
            snprintf(msg, sizeof msg, "Wi-Fi: %s", werr[0] ? werr : "could not join");
            open_setup(ui, msg);
            return;
        }
    }

    nb_result res;
    int rc;
    if (!ui->s.token[0]) {
        /* Create a token from username and password, like Cassetta's sign-in. */
        static char body[256];
        char u[96], p[96];
        if (nb_json_escape(ui->user, u, sizeof u) || nb_json_escape(ui->pass, p, sizeof p)) {
            open_setup(ui, "Username or password is too long");
            return;
        }
        snprintf(body, sizeof body, "{\"username\":\"%s\",\"password\":\"%s\",\"description\":\"Cassetta PicoCalc\"}", u,
                 p);
        busy(ui, "Creating a token...");
        nb_provision pr;
        memset(&pr, 0, sizeof pr);
        rc = nb_fetch(&ui->target, "POST", "api/users/tokens/provision/", body, nb_provision_cb, &pr, &res);
        memset(body, 0, sizeof body);
        if (handle_pin(ui, rc, &res, RETRY_CONNECT)) return;
        if (rc != NB_OK) {
            fail_text(rc, &res, msg, sizeof msg);
            open_setup(ui, msg);
            return;
        }
        if (nb_provision_token(&pr, ui->s.token, sizeof ui->s.token) != 0) {
            open_setup(ui, "NetBox did not return a token");
            return;
        }
        memset(ui->pass, 0, sizeof ui->pass);
        nb_auth_header(ui->s.token, ui->target.auth, sizeof ui->target.auth);
    }

    busy(ui, "Contacting NetBox...");
    rc = nb_fetch(&ui->target, "GET", "api/status/", NULL, nb_page_cb, &ui->page, &res);
    if (handle_pin(ui, rc, &res, RETRY_CONNECT)) return;
    if (rc != NB_OK) {
        if (rc == NB_ERR_HTTP && (res.status == 401 || res.status == 403))
            snprintf(msg, sizeof msg, "Token refused: %s", res.msg);
        else
            fail_text(rc, &res, msg, sizeof msg);
        open_setup(ui, msg);
        return;
    }
    ui->version[0] = 0;
    for (int i = 0; i < ui->page.nlines; i++)
        if (strcmp(ui->page.lines[i].key, "netbox-version") == 0)
            copy(ui->version, sizeof ui->version, ui->page.lines[i].value);
    if (!ui->version[0]) {
        open_setup(ui, "That doesn't look like NetBox (no version in api/status/)");
        return;
    }
    ui->connected = 1;
    save_settings(ui);
    ui->depth = 0;
    ui->scr = SCR_HOME;
    ui->form_err[0] = 0;
}

/* ---------------- browsing ---------------- */

static ui_nav *top_nav(ui_t *ui) { return &ui->nav[ui->depth - 1]; }

static void load(ui_t *ui) {
    ui_nav *n = top_nav(ui);
    char rel[NB_PATH_MAX + UI_QUERY_MAX * 3 + 48];
    ui->page_kind = nb_classify(n->path);
    if (ui->page_kind == NB_PATH_LIST) {
        int len = snprintf(rel, sizeof rel, "%s?brief=1&limit=%d&offset=%d", n->path, UI_LIST_LIMIT, n->offset);
        if (n->q[0]) {
            char enc[UI_QUERY_MAX * 3 + 1];
            if (nb_url_encode(n->q, enc, sizeof enc) == 0) snprintf(rel + len, sizeof rel - (size_t)len, "&q=%s", enc);
        }
    } else {
        snprintf(rel, sizeof rel, "%s", n->path);
    }
    char msg[NB_PATH_MAX + 16];
    snprintf(msg, sizeof msg, "Loading %s", n->path);
    busy(ui, msg);
    nb_page_init(&ui->page);
    ui->page_err[0] = 0;
    nb_result res;
    int rc = nb_fetch(&ui->target, "GET", rel, NULL, nb_page_cb, &ui->page, &res);
    if (handle_pin(ui, rc, &res, RETRY_LOAD)) return;
    if (rc != NB_OK) {
        fail_text(rc, &res, ui->page_err, sizeof ui->page_err);
        nb_page_init(&ui->page);
    }
    int items = ui->page.is_list ? ui->page.nrows : ui->page.nlines;
    if (n->sel >= items) n->sel = items ? items - 1 : 0;
    ui->scr = SCR_VIEW;
}

static void push(ui_t *ui, const char *path) {
    if (ui->depth == UI_NAV_MAX) { /* drop the oldest */
        memmove(&ui->nav[0], &ui->nav[1], sizeof(ui_nav) * (UI_NAV_MAX - 1));
        ui->depth--;
    }
    ui_nav *n = &ui->nav[ui->depth++];
    memset(n, 0, sizeof(*n));
    copy(n->path, sizeof n->path, path);
    load(ui);
}

static void pop(ui_t *ui) {
    ui->searching = 0;
    if (ui->depth > 1) {
        ui->depth--;
        load(ui); /* re-read: NetBox is the source of truth, nothing is cached */
    } else {
        ui->depth = 0;
        ui->scr = SCR_HOME;
    }
}

static int view_items(ui_t *ui) { return ui->page.is_list ? ui->page.nrows : ui->page.nlines; }

static void keep_visible(ui_nav *n) {
    if (n->sel < n->top) n->top = n->sel;
    if (n->sel >= n->top + BODY_ROWS) n->top = n->sel - BODY_ROWS + 1;
}

static void view_key(ui_t *ui, int key) {
    ui_nav *n = top_nav(ui);
    nb_page *pg = &ui->page;
    if (ui->searching) {
        size_t len = strlen(ui->search);
        if (key == KEY_ESC) {
            ui->searching = 0;
        } else if (key == KEY_ENTER) {
            ui->searching = 0;
            copy(n->q, sizeof n->q, ui->search);
            n->offset = n->sel = n->top = 0;
            load(ui);
        } else if (key == KEY_BACKSPACE) {
            if (len) ui->search[len - 1] = 0;
        } else if (key >= 0x20 && key < 0x7F && len + 1 < sizeof ui->search) {
            ui->search[len] = (char)key;
            ui->search[len + 1] = 0;
        }
        return;
    }
    int items = view_items(ui);
    switch (key) {
    case KEY_UP:
        if (n->sel > 0) n->sel--;
        break;
    case KEY_DOWN:
        if (n->sel + 1 < items) n->sel++;
        break;
    case KEY_RIGHT:
    case KEY_PAGE_DOWN:
        if (pg->is_list && pg->has_next) {
            n->offset += UI_LIST_LIMIT;
            n->sel = n->top = 0;
            load(ui);
        } else if (!pg->is_list) {
            n->sel = (n->sel + BODY_ROWS < items) ? n->sel + BODY_ROWS : (items ? items - 1 : 0);
        }
        break;
    case KEY_LEFT:
    case KEY_PAGE_UP:
        if (pg->is_list && n->offset > 0) {
            n->offset = n->offset > UI_LIST_LIMIT ? n->offset - UI_LIST_LIMIT : 0;
            n->sel = n->top = 0;
            load(ui);
        } else if (!pg->is_list) {
            n->sel = n->sel > BODY_ROWS ? n->sel - BODY_ROWS : 0;
        }
        break;
    case '/':
        if (ui->page_kind == NB_PATH_LIST) {
            ui->searching = 1;
            copy(ui->search, sizeof ui->search, n->q);
        }
        break;
    case 'r':
    case KEY_F5:
        load(ui);
        break;
    case KEY_ESC:
    case KEY_BACKSPACE:
        if (ui->page_kind == NB_PATH_LIST && n->q[0] && key == KEY_ESC) { /* clear the filter first */
            n->q[0] = 0;
            n->offset = n->sel = n->top = 0;
            load(ui);
        } else {
            pop(ui);
        }
        return;
    case KEY_ENTER:
        if (!items) break;
        if (pg->is_list) {
            const nb_row *r = &pg->rows[n->sel];
            if (r->id >= 0) {
                char path[NB_PATH_MAX];
                char base[NB_PATH_MAX];
                copy(base, sizeof base, n->path);
                char *qm = strchr(base, '?');
                if (qm) *qm = 0;
                snprintf(path, sizeof path, "%s%ld/", base, (long)r->id);
                push(ui, path);
            }
        } else if (pg->lines[n->sel].link[0]) {
            char path[NB_PATH_MAX];
            copy(path, sizeof path, pg->lines[n->sel].link);
            push(ui, path);
        } else {
            ui->text_line = n->sel;
            ui->scr = SCR_TEXT;
        }
        return;
    }
    if (ui->scr == SCR_VIEW) keep_visible(top_nav(ui));
}

static void render_view(ui_t *ui) {
    term_t *t = ui->term;
    ui_nav *n = top_nav(ui);
    nb_page *pg = &ui->page;
    draw_header(ui, NULL);
    char sub[64];
    term_fill_row(t, ROW_SUB, A_TEXT);
    if (pg->is_list) {
        if (pg->count >= 0 && pg->nrows)
            snprintf(sub, sizeof sub, "%d-%d of %ld", n->offset + 1, n->offset + pg->nrows, pg->count);
        else
            snprintf(sub, sizeof sub, "%ld", pg->count < 0 ? 0L : pg->count);
        int w = (int)strlen(sub);
        term_text_clip(t, ROW_SUB, 0, A_DIM, n->path + 4, TERM_COLS - w - 1);
        term_text(t, ROW_SUB, TERM_COLS - w, A_DIM, sub, w);
    } else {
        term_text_clip(t, ROW_SUB, 0, A_ACCENT, pg->title[0] ? pg->title : n->path + 4, 0);
    }

    if (ui->page_err[0]) {
        wrap_text(t, BODY_TOP, 4, A_ERR, ui->page_err);
        term_text(t, BODY_TOP + 5, 0, A_DIM, "r: try again   Esc: back", 0);
    } else if (pg->is_list) {
        if (!pg->nrows) term_text(t, BODY_TOP, 0, A_DIM, n->q[0] ? "No matches." : "None yet.", 0);
        for (int i = 0; i < pg->nrows && i < BODY_ROWS; i++) {
            int row = BODY_TOP + i;
            int sel = (i == n->sel);
            uint8_t a = sel ? A_SEL : A_TEXT;
            term_fill_row(t, row, a);
            const nb_row *r = &pg->rows[i];
            int w = term_text_clip(t, row, 0, a, r->display[0] ? r->display : "(no name)", 0);
            if (r->desc[0] && w + 3 < TERM_COLS)
                term_text_clip(t, row, w + 2, sel ? A_SEL : A_DIM, r->desc, 0);
        }
    } else {
        int kw = 0;
        for (int i = 0; i < pg->nlines; i++) {
            int l = (int)strlen(pg->lines[i].key);
            if (l > kw) kw = l;
        }
        if (kw > 14) kw = 14;
        if (!pg->nlines) term_text(t, BODY_TOP, 0, A_DIM, "Nothing to show.", 0);
        for (int i = 0; i < BODY_ROWS; i++) {
            int idx = n->top + i;
            int row = BODY_TOP + i;
            if (idx >= pg->nlines) {
                if (idx == pg->nlines && pg->lines_dropped) {
                    char more[40];
                    snprintf(more, sizeof more, "(%d more fields not shown)", pg->lines_dropped);
                    term_text(t, row, 0, A_DIM, more, 0);
                }
                continue;
            }
            const nb_line *l = &pg->lines[idx];
            int sel = (idx == n->sel);
            term_fill_row(t, row, sel ? A_SEL : A_TEXT);
            term_text_clip(t, row, 0, sel ? A_SEL : A_DIM, l->key, kw);
            term_text_clip(t, row, kw + 1, sel ? A_SEL : (l->link[0] ? A_ACCENT : A_TEXT), l->value, 0);
        }
    }

    term_fill_row(t, ROW_STATUS, A_TEXT);
    if (ui->searching) {
        int w = term_text(t, ROW_STATUS, 0, A_ACCENT, "search: ", 0);
        int len = (int)strlen(ui->search);
        int room = TERM_COLS - w - 1;
        term_text(t, ROW_STATUS, w, A_TEXT, ui->search + (len > room ? len - room : 0), room);
        t->cursor_row = ROW_STATUS;
        t->cursor_col = w + (len > room ? room : len);
    } else if (n->q[0]) {
        char q[UI_QUERY_MAX + 16];
        snprintf(q, sizeof q, "filter: %s", n->q);
        term_text_clip(t, ROW_STATUS, 0, A_WARN, q, 0);
    }
    if (pg->is_list)
        draw_footer(ui, ui->searching ? "Enter search  Esc cancel" : "Ent open </> page / search Esc back");
    else
        draw_footer(ui, "Enter open/expand  r reload  Esc back");
}

/* ---------------- home ---------------- */

static void forget(ui_t *ui) {
    /* Everything per-instance lives in the one settings blob. Keep the Wi-Fi network. */
    pf_store_erase();
    char ssid[sizeof ui->s.wifi_ssid], wpass[sizeof ui->s.wifi_pass];
    copy(ssid, sizeof ssid, ui->s.wifi_ssid);
    copy(wpass, sizeof wpass, ui->s.wifi_pass);
    memset(&ui->s, 0, sizeof ui->s);
    copy(ui->s.wifi_ssid, sizeof ui->s.wifi_ssid, ssid);
    copy(ui->s.wifi_pass, sizeof ui->s.wifi_pass, wpass);
    memset(&ui->target, 0, sizeof ui->target);
    ui->connected = 0;
    ui->depth = 0;
    nb_page_init(&ui->page);
    open_setup(ui, NULL);
    ui->field = F_URL;
}

static void home_key(ui_t *ui, int key) {
    switch (key) {
    case KEY_UP:
        if (ui->home_sel > 0) ui->home_sel--;
        break;
    case KEY_DOWN:
        if (ui->home_sel + 1 < HOME_ITEMS) ui->home_sel++;
        break;
    case KEY_ENTER:
        if (ui->home_sel < N_SHORTCUTS) push(ui, SHORTCUTS[ui->home_sel]);
        else if (ui->home_sel == HOME_ALL) push(ui, "api/");
        else if (ui->home_sel == HOME_SETTINGS) open_setup(ui, NULL);
        else if (ui->home_sel == HOME_FORGET) forget(ui);
        break;
    }
}

static void render_home(ui_t *ui) {
    term_t *t = ui->term;
    draw_header(ui, NULL);
    char sub[48];
    snprintf(sub, sizeof sub, "NetBox %s", ui->version);
    term_text(t, ROW_SUB, 0, A_DIM, sub, 0);
    for (int i = 0; i < HOME_ITEMS; i++) {
        int row = BODY_TOP + i + (i >= N_SHORTCUTS ? 1 : 0);
        int sel = (i == ui->home_sel);
        uint8_t a = sel ? A_SEL : A_TEXT;
        term_fill_row(t, row, a);
        const char *label = i < N_SHORTCUTS ? SHORTCUTS[i] + 4
                          : i == HOME_ALL      ? "Browse the whole API"
                          : i == HOME_SETTINGS ? "Settings"
                                               : "Forget this NetBox";
        term_text_clip(t, row, 1, i == HOME_FORGET && !sel ? A_WARN : a, label, 0);
    }
    draw_footer(ui, "Up/Down choose  Enter open");
}

/* ---------------- setup ---------------- */

static char *field_buf(ui_t *ui, int f, size_t *cap) {
    switch (f) {
    case F_SSID: *cap = sizeof ui->s.wifi_ssid; return ui->s.wifi_ssid;
    case F_WIFIPASS: *cap = sizeof ui->s.wifi_pass; return ui->s.wifi_pass;
    case F_URL: *cap = sizeof ui->s.url; return ui->s.url;
    case F_TOKEN: *cap = sizeof ui->s.token; return ui->s.token;
    case F_USER: *cap = sizeof ui->user; return ui->user;
    case F_PASS: *cap = sizeof ui->pass; return ui->pass;
    }
    *cap = 0;
    return NULL;
}

static void setup_key(ui_t *ui, int key) {
    size_t cap;
    char *buf = field_buf(ui, ui->field, &cap);
    switch (key) {
    case KEY_UP:
        if (ui->field > 0) ui->field--;
        return;
    case KEY_DOWN:
    case KEY_TAB:
        if (ui->field + 1 < F_COUNT) ui->field++;
        return;
    case KEY_ESC:
        if (ui->connected) ui->scr = SCR_HOME;
        return;
    case KEY_F1:
        do_connect(ui);
        return;
    case KEY_ENTER:
        if (ui->field == F_CONNECT) {
            do_connect(ui);
        } else {
            ui->field++;
        }
        return;
    }
    if (!buf) return;
    size_t len = strlen(buf);
    if (key == KEY_BACKSPACE) {
        if (len) buf[len - 1] = 0;
    } else if (key == KEY_DEL) {
        buf[0] = 0;
    } else if (key >= 0x20 && key < 0x7F && len + 1 < cap) {
        buf[len] = (char)key;
        buf[len + 1] = 0;
    } else {
        return;
    }
    if (ui->field == F_URL) ui->s.pinned = 0; /* another server: ask about its certificate again */
    if (ui->field == F_URL || ui->field == F_TOKEN) ui->connected = 0;
}

static void render_setup(ui_t *ui) {
    static const char *const labels[F_COUNT] = {
        "Wi-Fi network", "Wi-Fi password", "NetBox URL", "API token", "or username (creates a token)", "password (used once, not stored)", NULL,
    };
    term_t *t = ui->term;
    draw_header(ui, "setup");
    term_text(t, ROW_SUB, 0, A_DIM, "F1 connect  Up/Down move  Del clear", 0);
    int row = BODY_TOP;
    for (int f = 0; f < F_COUNT; f++) {
        int sel = (f == ui->field);
        if (f == F_CONNECT) {
            row++;
            term_text(t, row, 1, sel ? A_SEL : A_ACCENT, " Connect ", 0);
            break;
        }
        term_text(t, row++, 0, sel ? A_ACCENT : A_DIM, labels[f], 0);
        size_t cap;
        const char *v = field_buf(ui, f, &cap);
        char shown[160];
        size_t len = strlen(v);
        if (f == F_WIFIPASS || f == F_PASS) {
            memset(shown, '*', len);
            shown[len] = 0;
        } else if (f == F_TOKEN && len > 8) {
            memcpy(shown, v, 8); /* enough to recognise it, not enough to reuse it */
            memset(shown + 8, '*', len - 8);
            shown[len] = 0;
        } else {
            copy(shown, sizeof shown, v);
        }
        int room = TERM_COLS - 3;
        term_fill_row(t, row, sel ? A_SEL : A_TEXT);
        if (sel) { /* editing: show the end, where typing goes */
            const char *tail = shown + ((int)len > room ? (int)len - room : 0);
            term_text(t, row, 1, A_SEL, tail, room);
            t->cursor_row = row;
            t->cursor_col = 1 + (int)strlen(tail);
        } else {
            term_text_clip(t, row, 1, A_TEXT, shown, room);
        }
        row += 1;
    }
    if (ui->form_err[0]) wrap_text(t, ROW_STATUS - 3, 3, A_ERR, ui->form_err);
    else if (strncmp(ui->s.url, "http://", 7) == 0)
        wrap_text(t, ROW_STATUS - 2, 2, A_WARN, "Plain http: the token crosses the network unencrypted.");
    draw_footer(ui, "Enter next/connect  Esc back");
}

/* ---------------- certificate prompt ---------------- */

static void pin_key(ui_t *ui, int key) {
    if (key == 'y' || key == 'Y') {
        ui->s.pinned = 1;
        memcpy(ui->s.pin, ui->pending_fp, 32);
        ui->target.pinned = 1;
        memcpy(ui->target.pin, ui->pending_fp, 32);
        if (ui->pin_retry == RETRY_LOAD && ui->depth > 0) {
            save_settings(ui);
            load(ui);
        } else {
            do_connect(ui);
        }
    } else if (key == 'n' || key == 'N' || key == KEY_ESC) {
        ui->connected = 0;
        open_setup(ui, "Certificate not accepted: nothing was sent to the server");
    }
}

static void render_pin(ui_t *ui) {
    term_t *t = ui->term;
    draw_header(ui, "certificate");
    int row = BODY_TOP;
    if (ui->pin_changed) {
        wrap_text(t, row, 3, A_ERR, "WARNING: this server's certificate is NOT the one you accepted before.");
        row += 3;
        wrap_text(t, row, 3, A_TEXT, "Accept only if you know it was renewed. Otherwise someone may be intercepting.");
        row += 3;
    } else {
        wrap_text(t, row, 3, A_TEXT, "First connection to this server. Check its certificate fingerprint:");
        row += 3;
    }
    row++;
    term_text_clip(t, row++, 0, A_ACCENT, ui->target.url.host, 0);
    term_text(t, row++, 0, A_DIM, "SHA-256", 0);
    static const char hex[] = "0123456789ABCDEF";
    for (int line = 0; line < 4; line++) {
        char buf[TERM_COLS + 1];
        int o = 0;
        for (int i = 0; i < 8; i++) {
            uint8_t b = ui->pending_fp[line * 8 + i];
            buf[o++] = hex[b >> 4];
            buf[o++] = hex[b & 15];
            if (i % 2 == 1 && i != 7) buf[o++] = ' ';
        }
        buf[o] = 0;
        term_text(t, row++, 2, A_TEXT, buf, 0);
    }
    row++;
    wrap_text(t, row, 3, A_DIM,
              "Compare with: openssl s_client -connect HOST:443 | openssl x509 -noout -fingerprint -sha256");
    draw_footer(ui, "Y accept and remember   N cancel");
}

/* ---------------- full value ---------------- */

static void render_text(ui_t *ui) {
    term_t *t = ui->term;
    const nb_line *l = &ui->page.lines[ui->text_line];
    draw_header(ui, NULL);
    term_text_clip(t, ROW_SUB, 0, A_ACCENT, l->key, 0);
    wrap_text(t, BODY_TOP, BODY_ROWS, A_TEXT, l->value);
    if (strlen(l->value) + 1 >= NB_VALUE_MAX) term_text(t, ROW_STATUS, 0, A_DIM, "(shortened)", 0);
    draw_footer(ui, "Esc back");
}

/* ---------------- entry points ---------------- */

void ui_init(ui_t *ui, term_t *term) {
    memset(ui, 0, sizeof(*ui));
    ui->term = term;
    nb_page_init(&ui->page);
    ui->scr = SCR_SETUP;
}

void ui_start(ui_t *ui) {
    uint8_t blob[SETTINGS_BLOB_MAX];
    int n = pf_store_load(blob, sizeof blob);
    if (n > 0 && settings_decode(&ui->s, blob, (size_t)n) == 0 && ui->s.url[0] && ui->s.token[0]) {
        ui_render(ui);
        do_connect(ui);
    } else {
        open_setup(ui, NULL);
    }
    ui_render(ui);
}

void ui_key(ui_t *ui, int key) {
    switch (ui->scr) {
    case SCR_SETUP: setup_key(ui, key); break;
    case SCR_HOME: home_key(ui, key); break;
    case SCR_VIEW: view_key(ui, key); break;
    case SCR_PIN: pin_key(ui, key); break;
    case SCR_TEXT:
        if (key == KEY_ESC || key == KEY_ENTER || key == KEY_BACKSPACE) ui->scr = SCR_VIEW;
        break;
    }
    ui_render(ui);
}

void ui_render(ui_t *ui) {
    term_clear(ui->term);
    switch (ui->scr) {
    case SCR_SETUP: render_setup(ui); break;
    case SCR_HOME: render_home(ui); break;
    case SCR_VIEW: render_view(ui); break;
    case SCR_PIN: render_pin(ui); break;
    case SCR_TEXT: render_text(ui); break;
    }
}
