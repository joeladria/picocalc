/* The settings blob in the last 4 KB sector of the Pico 2 W's flash. */
#include <string.h>

#include "hardware/flash.h"
#include "pico/flash.h"
#include "pico/stdlib.h"
#include "platform.h"
#include "settings.h"

#define STORE_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#define STORE_BYTES 512 /* a multiple of FLASH_PAGE_SIZE, >= SETTINGS_BLOB_MAX */

static uint8_t page[STORE_BYTES];

static void do_erase(void *arg) {
    (void)arg;
    flash_range_erase(STORE_OFFSET, FLASH_SECTOR_SIZE);
}

static void do_program(void *arg) {
    (void)arg;
    flash_range_erase(STORE_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(STORE_OFFSET, page, STORE_BYTES);
}

int pf_store_load(uint8_t *buf, size_t cap) {
    const uint8_t *flash = (const uint8_t *)(XIP_BASE + STORE_OFFSET);
    if (flash[0] == 0xFF) return -1; /* erased */
    size_t n = cap < STORE_BYTES ? cap : STORE_BYTES;
    memcpy(buf, flash, n);
    return (int)n;
}

int pf_store_save(const uint8_t *buf, size_t len) {
    if (len > STORE_BYTES) return -1;
    memset(page, 0xFF, sizeof page);
    memcpy(page, buf, len);
    return flash_safe_execute(do_program, NULL, 500) == PICO_OK ? 0 : -1;
}

int pf_store_erase(void) {
    return flash_safe_execute(do_erase, NULL, 500) == PICO_OK ? 0 : -1;
}
