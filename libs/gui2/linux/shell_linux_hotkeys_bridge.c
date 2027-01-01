// Global hotkeys for one shell: X11 key grabs on the root window, or the XDG GlobalShortcuts
// portal on Wayland. Split out of shell_linux.c; each LinuxShell owns its own manager.
#define _GNU_SOURCE
#include "shell_linux_internal.h"
#include "shell_linux_hotkeys_portal.h"
#include "shell_linux_contrast.h"
#include "../../ui/ui_host_table.h"
#include <stdlib.h>

#define BORROW_SHELL(var, host) UI_HOST_BORROW(LinuxShell, var, sb_sh_shell_table(), (host))

static void on_portal_hotkey(void *ctx, uint32_t id) {
    LinuxShell *s = (LinuxShell *)ctx;
    if (!s || id == 0u) return;
    sb_sh_push_ev(s, (HostEvent){ .kind = GUI2_EV_HOTKEY, .a = (int32_t)id, .t_ns = sb_sh_mono_ns() });
    sb_sh_wake(s);
}

static void on_portal_hotkey_status(void *ctx, uint32_t id, bool bound) {
    LinuxShell *s = (LinuxShell *)ctx;
    if (!s || id == 0u || id > (uint32_t)INT32_MAX) return;
    int32_t b = id == 1u ? (bound ? 1 : 0) : (bound ? (int32_t)id : -(int32_t)id);
    sb_sh_push_ev(s, (HostEvent){ .kind = GUI2_EV_MENU, .a = SWITCHBLADE_MENU_HOTKEY_STATUS, .b = b, .t_ns = sb_sh_mono_ns() });
    sb_sh_wake(s);
}

uint64_t switchblade_mac_read_summon_hotkey(uint64_t host, uint8_t *buf, uint64_t cap) {
    BORROW_SHELL(s, host);
    if (!s || s->headless || s->kind != GUI2_LINUX_SURFACE_WAYLAND || !s->hk) return 0uLL;
    return sb_hk_portal_read_summon_trigger(s->hk, buf, cap);
}

static SbHotkeyMgr *ensure_hotkey_mgr(LinuxShell *s) {
    if (!s->hk) {
        s->hk = (SbHotkeyMgr *)calloc(1, sizeof(SbHotkeyMgr));
        if (s->hk) s->hk->recording = s->hk_recording;
    }
    return s->hk;
}

void sb_sh_shutdown_hotkeys(LinuxShell *s) {
    if (!s || !s->hk) return;
    if (s->hk->portal) {
        sb_hk_portal_destroy(s->hk->portal);
        s->hk->portal = NULL;
    }
    if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn && s->xcb_root) {
        SbHkXcbCtx ctx = { .conn = s->xcb_conn, .root = s->xcb_root };
        SbHkX11Ops ops = sb_hk_xcb_ops(&ctx);
        sb_hk_x11_ungrab_all(s->hk, &ops);
    }
    free(s->hk);
    s->hk = NULL;
}

uint64_t blood_ui_register_hotkey(uint64_t host, uint64_t id, uint64_t key_code, uint64_t mods) {
    BORROW_SHELL(s, host);
    if (!s || s->headless) return 0uLL;
    SbHotkeyMgr *mgr = ensure_hotkey_mgr(s);
    if (!mgr) return 0uLL;
    if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn && s->xcb_root && s->xkb_map) {
        SbHkXcbCtx ctx = { .conn = s->xcb_conn, .root = s->xcb_root };
        SbHkX11Ops ops = sb_hk_xcb_ops(&ctx);
        return sb_hk_x11_register(mgr, &ops, s->xkb_map, id, key_code, mods) ? 1uLL : 0uLL;
    }
    if (s->kind == GUI2_LINUX_SURFACE_WAYLAND) {
        return sb_hk_portal_register_ex(mgr, NULL, on_portal_hotkey, s, on_portal_hotkey_status, s, id, key_code, mods) ? 1uLL : 0uLL;
    }
    return 0uLL;
}

uint64_t blood_ui_unregister_hotkey(uint64_t host, uint64_t id) {
    BORROW_SHELL(s, host);
    if (!s || !s->hk) return 0uLL;
    if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn && s->xcb_root) {
        SbHkXcbCtx ctx = { .conn = s->xcb_conn, .root = s->xcb_root };
        SbHkX11Ops ops = sb_hk_xcb_ops(&ctx);
        return sb_hk_x11_unregister(s->hk, &ops, id) ? 1uLL : 0uLL;
    }
    if (s->kind == GUI2_LINUX_SURFACE_WAYLAND) {
        return sb_hk_portal_unregister(s->hk, id) ? 1uLL : 0uLL;
    }
    return 0uLL;
}

uint64_t switchblade_mac_set_hotkey_recorder(uint64_t host, uint64_t enabled) {
    BORROW_SHELL(s, host);
    if (!s || s->headless) return 0uLL;
    bool rec = enabled != 0uLL;
    s->hk_recording = rec;
    if (s->hk) {
        if (s->kind == GUI2_LINUX_SURFACE_XCB && s->xcb_conn && s->xcb_root) {
            SbHkXcbCtx ctx = { .conn = s->xcb_conn, .root = s->xcb_root };
            SbHkX11Ops ops = sb_hk_xcb_ops(&ctx);
            sb_hk_x11_set_recording(s->hk, &ops, s->xkb_map, rec);
        } else if (s->kind == GUI2_LINUX_SURFACE_WAYLAND) {
            sb_hk_portal_set_recording(s->hk, rec);
        } else {
            s->hk->recording = rec;
        }
    }
    return 1uLL;
}
uint64_t switchblade_mac_read_hotkey_trigger(uint64_t host, uint64_t id, uint8_t *buf, uint64_t cap) {
    BORROW_SHELL(s, host);
    if (!s || s->headless || s->kind != GUI2_LINUX_SURFACE_WAYLAND || !s->hk || id > UINT32_MAX) return 0uLL;
    return sb_hk_portal_read_trigger(s->hk, (uint32_t)id, buf, cap);
}
