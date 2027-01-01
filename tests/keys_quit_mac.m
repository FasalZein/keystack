// Direct delegate calls and actual signals, with two headless Metal shells.
// xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror tests/keys_quit_mac.m \
//   libs/ui/mac/{shell_mac,metal_mac,a11y_mac}.m -framework Cocoa -framework Metal -framework QuartzCore \
//   -framework CoreText -framework ImageIO -framework UniformTypeIdentifiers -framework Carbon \
//   -framework CoreVideo -framework IOSurface -o .build/keys_quit_mac && .build/keys_quit_mac --demo
#import <Cocoa/Cocoa.h>
#include "../libs/ui/mac/ui_abi.h"
#include <signal.h>
#include <unistd.h>

@interface UiAppDelegate : NSObject <NSApplicationDelegate>
- (void)cmdQuit:(id)sender;
@end
#include <assert.h>

static void expect_quit(uint64_t h, uint32_t reason) {
    HostEvent events[16];
    for (int i = 0; i < 40; ++i) {
        uint64_t n = blood_ui_poll(h, 50, events, 16);
        for (uint64_t j = 0; j < n; ++j) {
            if (events[j].kind != 10u) continue;
            assert(events[j].mods == reason);
            return;
        }
    }
    assert(false && "no quit event");
}

int main(void) {
    @autoreleasepool {
        uint64_t panel = blood_ui_open(256, 128, NULL, 0, UI_WINDOW_HEADLESS_DAEMON | UI_WINDOW_FLOATING_PANEL);
        uint64_t full = blood_ui_open(256, 128, NULL, 0, UI_WINDOW_HEADLESS_DAEMON | UI_WINDOW_STANDARD);
        assert(panel && full && !blood_mac_nswindow(panel) && !blood_mac_nswindow(full));
        UiAppDelegate *delegate = [UiAppDelegate new];
        [delegate cmdQuit:nil];
        expect_quit(panel, 2);
        expect_quit(full, 2);
        (void)[delegate applicationShouldTerminate:NSApp];
        expect_quit(panel, 0);
        expect_quit(full, 0);
        assert(kill(getpid(), SIGTERM) == 0);
        expect_quit(panel, 0);
        assert(kill(getpid(), SIGINT) == 0);
        expect_quit(panel, 0);
        blood_ui_close(full);
        blood_ui_close(panel);
        puts("headless macOS: user menu=2, system termination and signals=0");
    }
    return 0;
}
