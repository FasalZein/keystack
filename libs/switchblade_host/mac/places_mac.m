// The single settings on the pages of System Settings for src/settings/settings_places.blood. Each page extension ships
// XML plists (*.searchTerms) for the system's own search, one folder per language. Apple does not document them: where a
// list is missing or looks different, nothing is found and the curated pages stay. Idea after Bloodcast 0.1.5 (MIT,
// native/mac/places.m). Reading takes about a tenth of a second, so it runs once, off the main thread.
#import <Foundation/Foundation.h>
#include <stdatomic.h>
#include "switchblade_abi.h"

static NSData *g_places;            // the finished reply, kept until it is taken
static atomic_bool g_places_busy = false;

// Appends the searchTerms lists of one page's Resources folder in the language the person reads, picked the way
// macOS picks it for apps: "<page number>\x1f<xml>\x1e" each.
static void places_read_page(NSMutableData *out, NSUInteger number, NSString *res) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSMutableArray<NSString *> *langs = [NSMutableArray array];
    for (NSString *name in [fm contentsOfDirectoryAtPath:res error:nil]) {
        if ([name.pathExtension isEqualToString:@"lproj"]) [langs addObject:name.stringByDeletingPathExtension];
    }
    NSString *best = [NSBundle preferredLocalizationsFromArray:langs forPreferences:NSLocale.preferredLanguages].firstObject;
    if (!best) return;
    NSString *folder = [res stringByAppendingPathComponent:[best stringByAppendingPathExtension:@"lproj"]];
    for (NSString *name in [fm contentsOfDirectoryAtPath:folder error:nil]) {
        if (![name.pathExtension isEqualToString:@"searchTerms"]) continue;
        NSData *xml = [NSData dataWithContentsOfFile:[folder stringByAppendingPathComponent:name]];
        if (xml.length == 0 || xml.length > (1u << 20)) continue;
        [out appendData:[[NSString stringWithFormat:@"%lu\x1f", (unsigned long)number] dataUsingEncoding:NSUTF8StringEncoding]];
        [out appendData:xml];
        [out appendBytes:"\x1e" length:1];
    }
}

// `paths`: the Resources folders of the pages, one per line. The first call starts the read and returns UINT64_MAX, as
// does every call while it runs. Then it returns the size of the reply, which starts with the macOS version and a
// \x1e; when it fits in `cap` it is copied to `out` and forgotten.
uint64_t switchblade_mac_places_read(const uint8_t *paths, uint64_t paths_len, uint8_t *out, uint64_t cap) {
    if (atomic_load(&g_places_busy)) return UINT64_MAX;
    @synchronized ([NSData class]) {
        if (g_places) {
            uint64_t n = g_places.length;
            if (n > cap || !out) return n;
            memcpy(out, g_places.bytes, n);
            g_places = nil;
            return n;
        }
    }
    if (!paths || paths_len == 0 || paths_len > (1u << 16)) return 0;
    NSString *list = [[NSString alloc] initWithBytes:paths length:paths_len encoding:NSUTF8StringEncoding];
    if (!list) return 0;
    NSArray<NSString *> *pages = [list componentsSeparatedByString:@"\n"];
    atomic_store(&g_places_busy, true);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        NSMutableData *found = [NSMutableData data];
        @autoreleasepool {
            NSOperatingSystemVersion v = NSProcessInfo.processInfo.operatingSystemVersion;
            [found appendData:[[NSString stringWithFormat:@"%ld.%ld.%ld\x1e", (long)v.majorVersion, (long)v.minorVersion, (long)v.patchVersion] dataUsingEncoding:NSUTF8StringEncoding]];
            [pages enumerateObjectsUsingBlock:^(NSString *page, NSUInteger i, BOOL *stop) {
                (void)stop;
                if (page.length) places_read_page(found, i, page);
            }];
        }
        @synchronized ([NSData class]) { g_places = found; }
        atomic_store(&g_places_busy, false);
    });
    return UINT64_MAX;
}
