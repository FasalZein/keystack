// Standalone display tests link the real panel move and standard-window helpers,
// but have no peer windows, panel persistence or host table.
#pragma once
struct UiHostTable *sb_sh_shell_table(void) { return NULL; }
uint64_t switchblade_mac_write_private_file(const uint8_t *p, uint64_t l, const uint8_t *d, uint64_t n) {
    (void)p; (void)l; (void)d; (void)n; return 0;
}
bool sb_sh_focus_moved_to_peer(LinuxShell *s) { (void)s; return false; }

#ifndef DISPLAY_STUB_ON_REBIND
#define DISPLAY_STUB_ON_REBIND(sd) ((void)(sd))
#endif

// Minimal GPU and monitor stubs required by shell_linux_display.c.
struct Gui2LinuxGpu { int dummy; };
static struct Gui2LinuxGpu g_fake_gpu;
Gui2LinuxGpu *gui2_linux_gpu_create(const Gui2LinuxSurfaceDesc *sd, uint32_t w, uint32_t h, float sc, bool light) {
    (void)sd; (void)w; (void)h; (void)sc; (void)light;
    return &g_fake_gpu;
}
bool gui2_linux_gpu_rebind_surface(Gui2LinuxGpu *g, const Gui2LinuxSurfaceDesc *sd, uint32_t w, uint32_t h, float sc) {
    (void)g; (void)w; (void)h; (void)sc;
    DISPLAY_STUB_ON_REBIND(sd);
    return true;
}
void gui2_linux_gpu_release_hidden(Gui2LinuxGpu *g) { (void)g; }
void gui2_linux_gpu_resize(Gui2LinuxGpu *g, uint32_t w, uint32_t h, float sc) {
    (void)g; (void)w; (void)h; (void)sc;
}
uint32_t os_lin_x11_monitors(xcb_connection_t *c, xcb_window_t root, OsLinMonitor *out, uint32_t cap) {
    (void)c; (void)root; (void)out; (void)cap;
    return 0u;
}
uint8_t os_lin_x11_randr_select_screen_change(xcb_connection_t *c, xcb_window_t root) {
    (void)c; (void)root;
    return 0u;
}
OsLinMonitor os_lin_x11_pick_panel_pos(const OsLinMonitor *mons, uint32_t nmon, int32_t rw, int32_t rh,
                               bool has_ptr, int32_t px, int32_t py, bool has_act, int32_t ax, int32_t ay,
                               uint16_t pw, uint16_t ph, int16_t *ox, int16_t *oy) {
    (void)mons; (void)nmon; (void)rw; (void)rh; (void)has_ptr; (void)px; (void)py;
    (void)has_act; (void)ax; (void)ay; (void)pw; (void)ph;
    if (ox) *ox = 0;
    if (oy) *oy = 0;
    return (OsLinMonitor){ 0 };
}
