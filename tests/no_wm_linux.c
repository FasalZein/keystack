// Standalone host fixtures that link os_linux.c but no compositor backend.
#include "gui2_linux.h"

uint64_t switchblade_mac_window_metrics_read(uint64_t host, uint64_t scan, uint8_t *buf, uint64_t cap) {
    (void)host; (void)scan; (void)buf; (void)cap;
    return 0;
}
