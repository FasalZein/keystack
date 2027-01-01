// Offscreen check: dismissing the launcher panel hides the app (handing focus back to the app the
// user came from) only when no other window of this app is on screen. Links the real Mac shell;
// no window is ordered on screen: the visible state is a property override.
//   ./scripts/test-studio-window.sh
#import <Cocoa/Cocoa.h>
#include <stdio.h>

// 1 hide the app, 2 hand focus to from_pid without hiding, 0 only order out (shell_mac.m).
int blood_mac_dismiss_focus(NSWindow *panel, NSArray<NSWindow *> *windows, pid_t from_pid);
// Whether `key` is a standard window of ours, not the launcher or a helper panel.
bool blood_mac_own_window_key(NSWindow *panel, NSWindow *key);
// Whether a non-activating launcher panel still has the keyboard.
bool blood_mac_panel_focused(NSWindow *panel, NSWindow *key, bool panel_key, bool app_active);

static int g_fail = 0;
#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", msg); g_fail++; } } while (0)

@interface ShownWindow : NSWindow
@property (nonatomic, assign) BOOL shown;
@property (nonatomic, assign) BOOL mini;
@end
@implementation ShownWindow
- (BOOL)isVisible { return self.shown; }
- (BOOL)isMiniaturized { return self.mini; }
@end
@interface ShownPanel : NSPanel
@end
@implementation ShownPanel
- (BOOL)isVisible { return YES; }
@end

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        NSRect r = NSMakeRect(0, 0, 400, 300);
        ShownPanel *launcher = [[ShownPanel alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel backing:NSBackingStoreBuffered defer:YES];
        ShownWindow *full = [[ShownWindow alloc] initWithContentRect:r styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:YES];
        full.releasedWhenClosed = NO;
        ShownPanel *other = [[ShownPanel alloc] initWithContentRect:r styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];

        CHECK(blood_mac_dismiss_focus(launcher, @[ launcher ], 4242) == 1 && blood_mac_dismiss_focus(launcher, @[ launcher ], 0) == 1, "launcher alone: hide the app, focus returns to the previous app");
        CHECK(blood_mac_dismiss_focus(launcher, @[ launcher, full, other ], 4242) == 1, "hidden full window and other panels: still hide");
        full.shown = YES;
        CHECK(blood_mac_dismiss_focus(launcher, @[ launcher, full ], 0) == 0, "opened over the full window: dismissing the launcher leaves it and its focus alone");
        CHECK(blood_mac_dismiss_focus(launcher, @[ launcher, full ], 4242) == 2, "opened over another app: focus goes back to that app, and the full window is not hidden");
        full.mini = YES;
        CHECK(blood_mac_dismiss_focus(launcher, @[ launcher, full ], 0) == 1, "minimized full window: hide as before");
        CHECK(blood_mac_own_window_key(launcher, full), "Settings holds the keyboard: hiding the launcher must not hand it to the previous app");
        CHECK(!blood_mac_own_window_key(launcher, launcher) && !blood_mac_own_window_key(launcher, other) && !blood_mac_own_window_key(launcher, nil), "launcher, helper panel or nothing key: focus goes back as before");
        CHECK(!blood_mac_panel_focused(launcher, full, false, true), "Settings took the keyboard: the launcher has lost it");
        CHECK(blood_mac_panel_focused(launcher, launcher, true, false) && blood_mac_panel_focused(launcher, launcher, true, true), "key launcher: focused");
        CHECK(blood_mac_panel_focused(launcher, other, false, true), "a helper panel of the launcher has the keyboard: still focused");
        CHECK(!blood_mac_panel_focused(launcher, nil, false, true) && !blood_mac_panel_focused(launcher, other, false, false), "no key window, or another app in front: lost");
        CHECK(!full.isKeyWindow && !launcher.isKeyWindow, "nothing ordered on screen");
        if (g_fail == 0) printf("shell_focus: all checks passed\n");
        return g_fail == 0 ? 0 : 1;
    }
}
