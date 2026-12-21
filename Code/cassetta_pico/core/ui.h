/* Screens and navigation. Single-threaded: a key in, a redrawn grid out; network calls block. */
#ifndef CASSETTA_UI_H
#define CASSETTA_UI_H

#include "netbox.h"
#include "settings.h"
#include "term.h"

#define UI_NAV_MAX 12
#define UI_QUERY_MAX 40
#define UI_LIST_LIMIT NB_ROWS_MAX

typedef enum { SCR_SETUP, SCR_HOME, SCR_VIEW, SCR_PIN, SCR_TEXT } ui_screen;
typedef enum { RETRY_CONNECT, RETRY_LOAD } ui_retry;

typedef struct {
    char path[NB_PATH_MAX]; /* relative API path, e.g. "api/dcim/devices/" */
    char q[UI_QUERY_MAX];   /* search filter for lists */
    int offset;             /* list paging */
    int sel, top;           /* cursor and scroll */
} ui_nav;

typedef struct {
    term_t *term;
    settings_t s;
    nb_target target;
    int connected;
    char version[24];
    ui_screen scr;

    /* setup form */
    int field;
    char user[64];
    char pass[64]; /* used once to create a token, never stored */
    char form_err[96];

    /* home */
    int home_sel;

    /* browsing */
    ui_nav nav[UI_NAV_MAX];
    int depth;
    nb_page page;
    int page_kind; /* nb_path_kind of the loaded page */
    char page_err[96];
    int searching;
    char search[UI_QUERY_MAX];

    /* certificate prompt */
    uint8_t pending_fp[32];
    int pin_changed;
    ui_retry pin_retry;

    /* full-value view */
    int text_line;
} ui_t;

void ui_init(ui_t *ui, term_t *term);
/* Load settings; connect if an instance is configured, else show setup. */
void ui_start(ui_t *ui);
void ui_key(ui_t *ui, int key);
void ui_render(ui_t *ui);

#endif
