// WindowHost services outside the Linux shell. Desktop-specific operations that
// have no Linux implementation return unsupported and leave outputs untouched.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gui2_linux.h"
#include "a11y_linux_atspi.h"

uint64_t blood_ui_capabilities(void) {
    return UI_CAP_ICONS | UI_CAP_GLASS | UI_CAP_UI_SCALE | UI_CAP_A11Y | UI_CAP_IME;
}
uint64_t blood_ui_set_control_glass(uint64_t host, const float *rects, uint64_t count) {
    (void)host; (void)rects; (void)count;
    return 0;
}

uint64_t blood_ui_set_window_level(uint64_t host, uint64_t level) { (void)host; (void)level; return 0; }
void blood_ui_set_logical_size(uint64_t host, uint32_t w_pt, uint32_t h_pt) { gui2_linux_shell_set_logical_size(host, w_pt, h_pt); }
uint64_t blood_ui_display_at_pointer(uint64_t host, UiDisplayMetrics *out, uint64_t out_cap) {
    (void)host; (void)out; (void)out_cap;
    return 0;
}
uint64_t blood_ui_window_display(uint64_t host, UiDisplayMetrics *out, uint64_t out_cap) {
    (void)host; (void)out; (void)out_cap;
    return 0;
}
uint64_t blood_ui_hide_to_app(uint64_t host, int32_t target_pid) { (void)host; (void)target_pid; return 0; }
int32_t blood_ui_launch_prev_pid(uint64_t host) { (void)host; return 0; }
uint64_t blood_ui_a11y_update(
    uint64_t host,
    const UiA11yNode *nodes, uint64_t node_count,
    const uint64_t *removed, uint64_t removed_count,
    const uint8_t *text_bytes, uint64_t text_len,
    uint64_t focus_id, uint64_t has_focus
) {
    // AT-SPI exposes one tree, the launcher panel's; a Standard window's diffs would corrupt it.
    // Accept and drop them: WindowShell.flush_a11y keeps an update staged and resends it on every
    // present until the host returns 1, so a refusal here would repack the tree each frame.
    if (gui2_linux_shell_is_standard(host)) return 1;
    return sb_a11y_linux_update(host, nodes, node_count, removed, removed_count,
                                text_bytes, text_len, focus_id, has_focus);
}
uint64_t blood_ui_a11y_announce(uint64_t host, const uint8_t *text, uint64_t text_len, uint64_t polite) {
    // Refused (0): nothing retries an announcement, and the panel's screen reader must not read it.
    if (gui2_linux_shell_is_standard(host)) return 0;
    return sb_a11y_linux_announce(host, text, text_len, polite);
}
uint64_t blood_ui_set_ime_cursor(uint64_t host, const UiImeCursor *cursor, uint64_t count) {
    return gui2_linux_shell_set_ime_cursor(host, cursor, count);
}
uint64_t blood_ui_ime_preedit(uint64_t host, uint8_t *out, uint64_t out_cap) {
    return gui2_linux_shell_ime_preedit(host, out, out_cap);
}
uint64_t blood_ui_ime_commit(uint64_t host, uint8_t *out, uint64_t out_cap) {
    return gui2_linux_shell_ime_commit(host, out, out_cap);
}

// The Linux renderer submits its own copies; there are no borrowed GPU resources in flight.
uint64_t blood_ui_gpu_fence(uint64_t host, uint64_t token) { (void)host; (void)token; return 0; }

// Uniform RTL runs use HarfBuzz cluster offsets (avoiding contextual-shaping shrinkage on
// truncated prefixes); mixed/LTR text returns 0 so the shared Blood layout runs UAX #9.
uint64_t blood_ui_field_offsets(uint64_t host, const uint8_t *text, uint64_t len, float size,
                                uint64_t face, const uint64_t *bytes, uint64_t count,
                                float *out, uint64_t cap) {
    uint64_t n = gui2_linux_shell_field_offsets(host, text, len, size, face, bytes, count, out, cap);
    if (n > 0uLL) return n;
    return 0uLL;
}

uint64_t blood_ui_clipboard_read(uint64_t host, uint8_t *out, uint64_t cap) {
    return switchblade_mac_read_clipboard(host, out, cap);
}
uint64_t blood_ui_clipboard_write(uint64_t host, const uint8_t *text, uint64_t len) {
    return switchblade_mac_write_clipboard(host, text, len);
}

// The Knobs panel is macOS only; saved glass presets need no native mirror here.
uint64_t switchblade_mac_set_glass_presets(uint64_t host, const uint8_t *tsv, uint64_t tsv_len) { (void)host; (void)tsv; (void)tsv_len; return 1; }
uint64_t switchblade_mac_read_glass_preset_name(uint64_t host, uint8_t *buf, uint64_t cap) { (void)host; (void)buf; (void)cap; return 0; }
