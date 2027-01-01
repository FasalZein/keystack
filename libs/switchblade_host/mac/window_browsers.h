// Which apps macOS itself names as able to open web addresses (windows_mac.m).
#pragma once
#import <Cocoa/Cocoa.h>
#include <stdint.h>

// macOS named the apps that open https addresses, and this one is not among them.
#define WINS_FLAG_PLAIN       16u

// Ids and paths of every app that opens https addresses: to macOS, those are the browsers. Runs on
// g_wins_enum_q only, asks once and keeps a real answer; nil until there is one.
static NSSet<NSString *> *wins_browsers(void) {
    static NSSet<NSString *> *kept = nil;
    if (kept) return kept;
    NSURL *address = [NSURL URLWithString:@"https://example.org/"];
    NSArray<NSURL *> *apps = nil;
    if (@available(macOS 12.0, *)) {
        apps = [NSWorkspace.sharedWorkspace URLsForApplicationsToOpenURL:address];
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        CFArrayRef list = LSCopyApplicationURLsForURL((__bridge CFURLRef)address, kLSRolesAll);
        if (list) apps = CFBridgingRelease(list);
#pragma clang diagnostic pop
    }
    NSMutableSet<NSString *> *keys = [NSMutableSet set];
    for (NSURL *url in apps) {
        if (url.path.length) [keys addObject:url.path.lowercaseString];
        NSString *bundle = [NSBundle bundleWithURL:url].bundleIdentifier;
        if (bundle.length) [keys addObject:bundle.lowercaseString];
    }
    if (keys.count) kept = [keys copy];
    return kept;
}

static uint32_t wins_plain_flag(NSRunningApplication *app) {
    NSSet<NSString *> *browsers = wins_browsers();
    NSString *bundle = app.bundleIdentifier.lowercaseString;
    NSString *path = app.bundleURL.path.lowercaseString;
    if (!browsers || (!bundle.length && !path.length)) return 0u;
    if ((bundle.length && [browsers containsObject:bundle]) || (path.length && [browsers containsObject:path])) return 0u;
    return WINS_FLAG_PLAIN;
}
