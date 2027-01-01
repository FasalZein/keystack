// A paste with the panel left open: who hides, who shows, and who takes the key focus back.
// No window, no real paste: the panel and the host calls are stand-ins that count.
//   xcrun clang -std=c23 -fobjc-arc -Wall -Wextra -Werror -Ilibs/switchblade_host/mac -Ilibs/ui/mac \
//     -framework Cocoa -Wl,-dead_strip tests/paste_keep_mac_test.m -o /tmp/paste_keep && /tmp/paste_keep
#include "desktop_internal.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

@interface FakePanel : NSObject
@property (nonatomic, assign) bool isKeyWindow;
@property (nonatomic, assign) bool shown;
@property (nonatomic, assign) unsigned outs;
@end
@implementation FakePanel
- (void)orderOut:(id)sender { (void)sender; self.shown = false; self.isKeyWindow = false; self.outs++; }
- (void)orderFrontRegardless { self.shown = true; }
@end

static FakePanel *g_panel;
static SwitchbladeDesktop *g_d;
static unsigned g_hides, g_reasserts, g_checks;
static bool g_moved;

static NSWindow *fake_window(SwitchbladeDesktop *d) { (void)d; return (NSWindow *)g_panel; }
static uint64_t fake_on_set_visible(uint64_t host, uint64_t visible) {
    (void)host;
    atomic_store(&g_d->visible, visible != 0);
    g_d->paste_held = 0;
    return 1;
}
static uint64_t fake_hide_to_app(uint64_t host, int32_t pid) {
    (void)host; (void)pid;
    g_hides++;
    [g_panel orderOut:nil];
    return 1;
}
static uint64_t fake_reassert(uint64_t host) {
    (void)host;
    g_reasserts++;
    if (!atomic_load(&g_d->visible) || g_moved) return 0;
    g_panel.shown = true;
    g_panel.isKeyWindow = true;
    return 1;
}
static void fake_focus_check(SwitchbladeDesktop *d) { (void)d; g_checks++; }

#define desktop_window fake_window
#define switchblade_mac_on_set_visible fake_on_set_visible
#define blood_ui_hide_to_app fake_hide_to_app
#define switchblade_mac_reassert_panel_key fake_reassert
#define desktop_schedule_focus_check fake_focus_check
#include "desktop_paste_keep.h"

static void fresh(bool keep) {
    g_panel = [[FakePanel alloc] init];
    g_panel.shown = true;
    g_panel.isKeyWindow = true;
    atomic_store(&g_d->visible, true);
    g_d->paste_keep = keep;
    g_d->paste_held = 0;
    g_hides = g_reasserts = g_checks = 0;
    g_moved = false;
}

int main(void) {
    @autoreleasepool {
        g_d = (SwitchbladeDesktop *)calloc(1, sizeof(SwitchbladeDesktop));
        assert(g_d);

        // Every other paste closes the panel and gives nothing back.
        fresh(false);
        uint64_t held = desktop_paste_yield(1, g_d, 42);
        assert(held == 0 && g_hides == 1 && !g_panel.shown && !atomic_load(&g_d->visible));
        desktop_paste_return(1, g_d, held);
        assert(g_reasserts == 0 && g_checks == 0 && !g_panel.shown);

        // Left open: on screen without the key focus during the paste, with it after.
        fresh(true);
        held = desktop_paste_yield(1, g_d, 42);
        assert(held != 0 && g_hides == 0 && g_panel.shown && !g_panel.isKeyWindow && atomic_load(&g_d->visible));
        desktop_paste_return(1, g_d, held);
        assert(g_reasserts == 1 && g_panel.isKeyWindow && g_checks == 0 && g_d->paste_held == 0);

        // Two pastes in a row: the panel leaves once, and only the last one takes the focus back.
        fresh(true);
        uint64_t one = desktop_paste_yield(1, g_d, 42);
        uint64_t two = desktop_paste_yield(1, g_d, 42);
        assert(one != two && g_panel.outs == 1);
        desktop_paste_return(1, g_d, one);
        assert(g_reasserts == 0 && !g_panel.isKeyWindow);
        desktop_paste_return(1, g_d, two);
        assert(g_reasserts == 1 && g_panel.isKeyWindow);

        // Hidden by the person meanwhile: it stays hidden.
        fresh(true);
        held = desktop_paste_yield(1, g_d, 42);
        (void)fake_on_set_visible(1, 0);
        (void)fake_hide_to_app(1, 42);
        desktop_paste_return(1, g_d, held);
        assert(g_reasserts == 0 && !g_panel.shown);

        // The person went to another app: no focus is taken, the launcher looks at its own focus again.
        fresh(true);
        held = desktop_paste_yield(1, g_d, 42);
        g_moved = true;
        desktop_paste_return(1, g_d, held);
        assert(!g_panel.isKeyWindow && g_checks == 1 && g_d->paste_held == 0);

        free(g_d);
        printf("paste_keep_mac_test: ok\n");
    }
    return 0;
}
