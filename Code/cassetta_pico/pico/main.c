/*
 * Cassetta for PicoCalc: browse a NetBox from a Raspberry Pi Pico 2 W.
 * Hardware: ST7365P 320x320 SPI panel, STM32 keyboard controller on I2C (0x1F), CYW43439 Wi-Fi.
 */
#include <stdio.h>

#include "i2ckbd.h"
#include "pico/cyw43_arch.h"
#include "pico/stdlib.h"
#include "platform.h"
#include "ui.h"

void display_init(void);

static term_t term;
static ui_t ui;

int pf_battery_percent(void) {
    /* The keyboard controller reports it; reading costs ~20 ms of I2C, so cache it. */
    static int cached = -1;
    static absolute_time_t next;
    if (cached < 0 || absolute_time_diff_us(get_absolute_time(), next) <= 0) {
        int raw = read_battery();
        cached = raw < 0 ? -1 : ((raw >> 8) & 0x7F);
        next = make_timeout_time_ms(30000);
    }
    return cached;
}

int main(void) {
    stdio_init_all();
    init_i2c_kbd();
    display_init();
    term_init(&term);
    ui_init(&ui, &term);

    if (cyw43_arch_init() != 0) {
        term_text(&term, 0, 0, ATTR(C_ERR, C_BG), "Wi-Fi chip did not start.", 0);
        term_text(&term, 1, 0, ATTR(C_TEXT, C_BG), "This firmware needs a Pico 2 W.", 0);
        pf_present(&term);
        for (;;) tight_loop_contents();
    }

    ui_start(&ui);
    pf_present(&term);
    for (;;) {
        int key = read_i2c_kbd(); /* includes a ~16 ms wait for the controller */
        if (key > 0) {
            ui_key(&ui, key);
            pf_present(&term);
        }
        cyw43_arch_poll(); /* keep Wi-Fi and lwIP timers running while idle */
    }
}
