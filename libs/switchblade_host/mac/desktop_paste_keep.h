// How a paste lends the panel's key focus to the target app and takes it back. Included by desktop_mac.m
// and by tests/paste_keep_mac_test.m, which stands in for the window.
#pragma once

// Gives the key focus to the app the panel was shown over. Without paste_keep the panel closes. With it
// the panel leaves and returns in one turn without the key focus, so it stays on screen; an active app
// (never the launcher panel by itself) has to hide first and is shown again by desktop_paste_return.
// Returns the turn to hand back, 0 when the panel stays closed.
uint64_t desktop_paste_yield(uint64_t host, SwitchbladeDesktop *d, pid_t prev_pid) {
    if (!d->paste_keep) {
        (void)switchblade_mac_on_set_visible(host, 0uLL);
        (void)blood_ui_hide_to_app(host, (int32_t)prev_pid);
        return 0uLL;
    }
    d->paste_held = ++d->paste_gen;
    NSWindow *win = desktop_window(d);
    if (!win || NSApp.isActive) {
        (void)blood_ui_hide_to_app(host, (int32_t)prev_pid);
    } else if (win.isKeyWindow) {
        [win orderOut:nil];
        [win orderFrontRegardless];
    }
    return d->paste_held;
}

// The paste with turn `held` is over: an open panel takes the key focus back, unless a later paste
// still borrows it, the panel was hidden meanwhile or the person went to another app.
void desktop_paste_return(uint64_t host, SwitchbladeDesktop *d, uint64_t held) {
    if (held == 0uLL || d->paste_held != held) return;
    d->paste_held = 0uLL;
    if (switchblade_mac_reassert_panel_key(host) == 0uLL) desktop_schedule_focus_check(d);
}
