#include <stddef.h>
#include <stdint.h>

uint64_t bhwinfo_win_probe_json(uint8_t *buf, size_t len) {
    (void)buf;
    (void)len;
    return 0;
}

uint64_t bhwinfo_win_enable_vt(void) {
    return 1;
}

void bhwinfo_win_pause_if_standalone(void) {}

void bhwinfo_win_detach_console_if_standalone(void) {}
