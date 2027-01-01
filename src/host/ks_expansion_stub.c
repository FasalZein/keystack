// Windows supports only the launcher-owned immediate switch. Linux has no tap.
#include <stdint.h>
#if !defined(_WIN32) && !defined(__linux__)
uint64_t ks_set_selection(uint64_t host, uint64_t enabled) { (void)host; (void)enabled; return 1; }
#endif
uint64_t ks_expansion_read(uint8_t *out, uint64_t cap) {
    (void)out; (void)cap; return 0;
}
uint64_t ks_expansion_write(const uint8_t *name, uint64_t n, const uint8_t *value, uint64_t len) {
    (void)name; (void)n; (void)value; (void)len; return 0;
}
