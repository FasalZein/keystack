// Companion to test-live.sh: exercise native operations without ever selecting a
// default app or accessing the general clipboard. Only this test translation unit
// redirects the pasteboard accessor; the implementation is the launcher's own.
#import "desktop_internal.h"
#import "switchblade_abi.h"
#import <EventKit/EventKit.h>

static NSPasteboard *board;
@interface NSPasteboard (LiveCheck)
+ (NSPasteboard *)probeBoard;
@end
@implementation NSPasteboard (LiveCheck)
+ (NSPasteboard *)probeBoard { return board; }
@end
#define generalPasteboard probeBoard
#define blood_ui_post_event(...) 0
#include "desktop_clip_mac.m"
#undef generalPasteboard

_Atomic(SwitchbladeDesktop *) g_desktop;

int main(int argc, const char **argv) {
    @autoreleasepool {
        if (argc == 2 && !strcmp(argv[1], "--home")) {
            puts([NSHomeDirectory() isEqualToString:@(getenv("HOME"))] ? "Foundation sees HOME" : "Foundation ignores HOME");
            return 0;
        }
        if (argc == 1) {
            assert([NSHomeDirectory() isEqualToString:@(getenv("HOME"))]);
            puts(AXIsProcessTrusted() ? "Accessibility: trusted" : "Accessibility: not trusted");
            printf("Calendar permission (EventKit enum): %ld\n", (long)[EKEventStore authorizationStatusForEntityType:EKEntityTypeEvent]);
            SwitchbladeDesktop desktop = {0};
            atomic_store(&g_desktop, &desktop);
            board = [NSPasteboard pasteboardWithUniqueName];
            const uint8_t value[] = "private sample";
            uint8_t out[32];
            assert(switchblade_mac_write_clipboard(0, value, sizeof value - 1));
            assert([[board stringForType:NSPasteboardTypeString] isEqualToString:@"private sample"]);
            [board clearContents];
            assert([board setString:@"new copy" forType:NSPasteboardTypeString]);
            // A new copy is held for 250 ms, so that a late secret mark still counts.
            assert(!switchblade_mac_clipboard_poll(0, out, sizeof out));
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.3]];
            assert(switchblade_mac_clipboard_poll(0, out, sizeof out) == 8 && !memcmp(out, "new copy", 8));
            assert(!switchblade_mac_clipboard_poll(0, out, sizeof out));
            [board releaseGlobally];
            puts("Named pasteboard write, change and single receipt OK");
            return 0;
        }
        if (argc != 3) return 2;
        NSURL *bundle = [NSURL fileURLWithPath:@(argv[1])];
        if (![[NSBundle bundleWithURL:bundle].bundleIdentifier hasPrefix:@"local.keystack.probe."]) return 3;
        if (![@(argv[2]) hasPrefix:@"/"]) {
            NSURL *handler = [NSWorkspace.sharedWorkspace URLForApplicationToOpenURL:[NSURL URLWithString:@(argv[2])]];
            return [handler.URLByResolvingSymlinksInPath.path isEqualToString:bundle.URLByResolvingSymlinksInPath.path] ? 0 : 4;
        }
        if (!switchblade_mac_open_file_with((const uint8_t *)argv[2], strlen(argv[2]), (const uint8_t *)argv[1], strlen(argv[1]))) return 5;
        // NSWorkspace enqueues asynchronously; require delivery, not just enqueue.
        NSURL *receipt = [bundle.URLByDeletingLastPathComponent URLByAppendingPathComponent:@"url"];
        NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:5];
        while (limit.timeIntervalSinceNow > 0) {
            [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
            NSString *value = [NSString stringWithContentsOfURL:receipt encoding:NSUTF8StringEncoding error:nil];
            if (value && [[NSURL URLWithString:value].path isEqualToString:@(argv[2])]) return 0;
        }
        return 6;
    }
}
