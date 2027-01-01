#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
extern void *blood_win_hwnd_for_host(uint64_t);
uint64_t ks_panel_exposed(uint64_t host) {
    HWND panel = (HWND)blood_win_hwnd_for_host(host);
    if (!panel || IsIconic(panel) || !IsWindowVisible(panel)) return 0;
    HDC dc = GetDC(panel);
    if (!dc) return 0;
    RECT rect;
    int clip = GetClipBox(dc, &rect);
    ReleaseDC(panel, dc);
    return clip == SIMPLEREGION || clip == COMPLEXREGION;
}
#else
#include <stdbool.h>
// Wayland does not report arbitrary occlusion. Use the actual mapping state.
extern bool gui2_linux_shell_is_visible(uint64_t);
uint64_t ks_panel_exposed(uint64_t host) { return gui2_linux_shell_is_visible(host); }
#endif

// No native Ports status submenu outside macOS.
uint64_t ks_icon_color(uint64_t host, const uint8_t *key, uint64_t len) {
    (void)host; (void)key; (void)len; return 0;
}
uint64_t ks_menu_listener(uint64_t ticket, uint64_t field) { (void)ticket; (void)field; return 0; }
