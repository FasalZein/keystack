// Only a child created by this executable may be targeted. Never use the frontmost window.
#import <AppKit/AppKit.h>
#import "window_frame_write.h"

static int window_probe(void) {
    [NSApplication.sharedApplication setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    NSWindow *panel = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 1, 1)
        styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    panel.accessibilityElement = YES;
    panel.accessibilityRole = NSAccessibilityWindowRole;
    panel.alphaValue = 0;
    panel.ignoresMouseEvents = YES;
    panel.hasShadow = NO;
    [panel orderBack:nil];
    if (panel.frame.size.width != 1 || panel.frame.size.height != 1 || panel.frame.origin.x != 100) return 3;
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:8];
    while (limit.timeIntervalSinceNow > 0) {
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        if (panel.keyWindow || NSApp.active) return 1;
        if (panel.frame.origin.x == 210) return 0;
    }
    return 2;
}

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc == 2) return window_probe();
        if (!AXIsProcessTrusted()) {
            puts("Window test needs Accessibility; not requesting a grant");
            return 0;
        }
        NSTask *child = [NSTask new];
        child.executableURL = [NSURL fileURLWithPath:@(argv[0])];
        child.arguments = @[@"--panel"];
        if (![child launchAndReturnError:nil]) return 3;
        AXUIElementRef app = AXUIElementCreateApplication(child.processIdentifier);
        NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:5];
        BOOL sent = NO;
        AXError error = kAXErrorSuccess;
        NSUInteger count = 0;
        while (child.running && limit.timeIntervalSinceNow > 0) {
            CFTypeRef windows = NULL;
            error = AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &windows);
            if (windows) {
                NSArray *rows = CFBridgingRelease(windows);
                count = rows.count;
                if (count == 1 && child.running) {
                    AXUIElementRef window = (__bridge AXUIElementRef)rows.firstObject;
                    // Best effort, as a single-window command does it: a panel without a resize right still moves.
                    wins_ax_write_frame_mode(child.processIdentifier, window, 210, 210, 1, 1, false, NULL);
                    sent = YES;
                    break;
                }
            }
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
        CFRelease(app);
        [child waitUntilExit];
        if (!sent || child.terminationStatus != 0) {
            fprintf(stderr, "Window move not confirmed: sent=%d child=%d AX=%d count=%lu\n", sent, child.terminationStatus, error, count);
            return 4;
        }
        puts("Invisible one-point panel moved from x=100 to x=210 without activation");
    }
}
