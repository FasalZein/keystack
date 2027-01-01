// Windows and Linux: no keyboard layout swap. Empty answers, so src/input/keyboard_layout.blood switches nothing.
#include <stdint.h>

uint64_t keyboard_source_current(uint8_t *buf, uint64_t cap) { (void)buf; (void)cap; return 0; }
uint64_t keyboard_source_has(const uint8_t *id, uint64_t len) { (void)id; (void)len; return 0; }
uint64_t keyboard_source_select(const uint8_t *id, uint64_t len) { (void)id; (void)len; return 0; }
uint64_t keyboard_source_list(uint8_t *buf, uint64_t cap) { (void)buf; (void)cap; return 0; }
