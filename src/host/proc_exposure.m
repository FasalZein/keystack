#import <AppKit/AppKit.h>
#import "../../libs/ui/mac/ui_abi.h"

uint64_t ks_panel_exposed(uint64_t host) {
    @autoreleasepool {
        NSWindow *panel = (__bridge NSWindow *)blood_mac_nswindow(host);
        return panel && panel.isVisible && !panel.isMiniaturized &&
               (panel.occlusionState & NSWindowOcclusionStateVisible) != 0;
    }
}
