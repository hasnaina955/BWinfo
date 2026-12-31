#include <stddef.h>
#include <stdint.h>

uint64_t bwinfo_win_firmware(uint8_t *buf, size_t len) {
    (void)buf;
    (void)len;
    return 0;
}

uint64_t bwinfo_win_live_json(uint64_t mask, uint8_t *buf, size_t len) {
    (void)mask;
    (void)buf;
    (void)len;
    return 0;
}

uint64_t bwinfo_win_probe_json(uint64_t mask, uint8_t *buf, size_t len) {
    (void)mask;
    (void)buf;
    (void)len;
    return 0;
}

uint64_t bwinfo_win_enable_vt(void) {
    return 1;
}

void bwinfo_win_signal_first(void) {}
uint64_t bwinfo_win_helper(uint64_t action) { (void)action; return 0; }
uint64_t bwinfo_win_provider_host(uint64_t pid) { (void)pid; return 1; }
uint64_t bwinfo_win_sensor_notices(void) { return 0; }
void bwinfo_win_panel_helper(const uint8_t *button, size_t n, const uint8_t *status, size_t len) {
    (void)button; (void)n; (void)status; (void)len;
}
void bwinfo_win_stop_sensors(void) {}
void bwinfo_win_signal_ready(void) {}
void bwinfo_win_attach_parent_console(void) {}
uint64_t bwinfo_win_start_inventory(void) { return 0; }
uint64_t bwinfo_win_inventory_ready(void) { return 1; }
void bwinfo_win_close_inventory(void) {}

uint64_t bwinfo_win_panel_open(uint64_t hidden) { (void)hidden; return 0; }
uint64_t bwinfo_win_panel_query(uint8_t *buf, size_t len) { (void)buf; (void)len; return 0; }
void bwinfo_win_panel_show(const uint8_t *title, size_t title_len, const uint8_t *summary, size_t summary_len,
                            const uint8_t *body, size_t body_len, uint64_t flags) {
    (void)title; (void)title_len;
    (void)summary; (void)summary_len; (void)body; (void)body_len; (void)flags;
}
uint64_t bwinfo_win_panel_poll(uint64_t timeout) { (void)timeout; return 1; }
void bwinfo_win_panel_close(void) {}
