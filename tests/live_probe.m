// LSBackgroundOnly: Launch Services can deliver events, never activate us or show a window.
#import <AppKit/AppKit.h>

static void record(NSString *event, NSString *value) {
    NSURL *root = NSBundle.mainBundle.bundleURL.URLByDeletingLastPathComponent;
    [value writeToURL:[root URLByAppendingPathComponent:event] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

@interface Probe : NSObject <NSApplicationDelegate>
@end
@implementation Probe
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    record(@"started", [@(NSProcessInfo.processInfo.processIdentifier) stringValue]);
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
    record(@"reopened", [@(NSProcessInfo.processInfo.processIdentifier) stringValue]);
    return NO;
}
- (void)application:(NSApplication *)app openURLs:(NSArray<NSURL *> *)urls {
    for (NSURL *url in urls) record(@"url", url.absoluteString);
}
@end

int main(void) {
    @autoreleasepool {
        NSApplication *app = NSApplication.sharedApplication;
        if (app.activationPolicy != NSApplicationActivationPolicyProhibited) return 2;
        Probe *probe = [Probe new];
        app.delegate = probe;
        // Exit even if the test runner is interrupted.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ [app terminate:nil]; });
        [app run];
        app.delegate = nil;
    }
}
