// Shared placement and drop logic for the launcher desktop.
#pragma once
#include "desktop_internal.h"
#include "panel_placement.h"

static PanelSpace desktop_space(NSScreen *screen, NSSize logical, CGFloat scale) {
    CGDirectDisplayID display = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
    CFUUIDRef uuid = CGDisplayCreateUUIDFromDisplayID(display);
    uint32_t key = display;
    if (uuid) {
        CFUUIDBytes bytes = CFUUIDGetUUIDBytes(uuid);
        key = panel_display_key(&bytes, sizeof bytes);
        CFRelease(uuid);
    }
    return (PanelSpace){key, (int)NSWidth(screen.visibleFrame) - (int)round(logical.width * scale),
                        (int)NSHeight(screen.visibleFrame) - (int)round(460 * scale)};
}

static void place_panel(SwitchbladeDesktop *d, NSScreen *target, NSWindow *win) {
    NSSize logical = NSMakeSize(d->w_pt, d->h_pt);
    CGFloat scale = blood_ui_ui_scale(d->host);
    NSRect work = target.visibleFrame;
    PanelSpace area = desktop_space(target, logical, scale);
    if (area.key != d->placed_display) d->automatic_frame = NSZeroRect;
    d->placed_display = area.key;
    NSRect frame = panel_placement(work, logical, scale, win.frame, &d->automatic_frame);
    int x, y;
    if (panel_restore(&d->places, area, &x, &y)) {
        frame.origin = NSMakePoint(NSMinX(work) + x, NSMaxY(work) - y - NSHeight(frame));
        // Feed the restored top edge through the same moved-frame clamp.
        frame = panel_placement(work, logical, scale, frame, &d->automatic_frame);
    }
    blood_ui_set_logical_size(d->host, d->w_pt, d->h_pt);
    [win setFrame:frame display:NO];
    CGFloat sc = win.backingScaleFactor;
    if (sc >= 1.0) d->scale = (float)sc;
}

static inline void desktop_panel_drop(SwitchbladeDesktop *d, NSRect before) {
    NSWindow *win = desktop_window(d);
    NSScreen *screen = win.screen;
    NSRect frame = win.frame;
    if (!screen || (NSMinX(frame) == NSMinX(before) && NSMaxY(frame) == NSMaxY(before))) return;
    PanelSpace area = desktop_space(screen, NSMakeSize(d->w_pt, d->h_pt), blood_ui_ui_scale(d->host));
    NSRect work = screen.visibleFrame;
    NSRect automatic = NSZeroRect;
    panel_placement(work, NSMakeSize(d->w_pt, d->h_pt), blood_ui_ui_scale(d->host), NSZeroRect, &automatic);
    panel_finish(&d->places, area, (int)round(NSMinX(frame) - NSMinX(work)), (int)round(NSMaxY(work) - NSMaxY(frame)),
                 (int)round(NSMinX(automatic) - NSMinX(work)), (int)round(NSMaxY(work) - NSMaxY(automatic)), 1);
    d->automatic_frame = NSZeroRect;
    place_panel(d, screen, win);
}
