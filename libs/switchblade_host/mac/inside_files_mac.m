// Inside Files: an async Spotlight query for files whose text holds the typed words (kMDItemTextContent).
// The predicate is built and escaped in Blood (src/search/inside_files.blood); the scopes are the included
// folders, one per line. One query runs at a time off the frame loop; a start while it runs replaces the
// one waiting next (never a queue of dead queries), and a newer seq (or seq 0) drops both. The time limit
// lives in Blood: it gives the query up and says so; this side only stops gathering when the seq moves on.
// Not FSEvents, no traversal, no new permission. Hidden paths and Library folders are dropped here too.
#if !__has_feature(objc_arc)
#error "libs/switchblade_host/mac requires -fobjc-arc"
#endif
#import <Cocoa/Cocoa.h>
#import <CoreServices/CoreServices.h>
#include <limits.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "switchblade_internal.h"
#include "switchblade_mac_util.h"

#define IF_BUF_CAP       65536u
#define IF_PRED_MAX      2048u
#define IF_SCOPES_MAX    16384u
#define IF_SCOPE_COUNT   32u
#define IF_MD_MAX_COUNT  500
#define IF_OUT_LIMIT     40u

static char g_if_buf[IF_BUF_CAP];
static G2TsvSlot g_if_slot = G2_TSV_SLOT_INIT(g_if_buf, true);
static atomic_uint_fast64_t g_if_req_seq = 0uLL;

// The one query waiting for the worker, and whether the worker runs. Guarded by g_if_lock.
static os_unfair_lock g_if_lock = OS_UNFAIR_LOCK_INIT;
static bool g_if_busy = false;
static uint64_t g_if_next_seq = 0uLL;
static uint64_t g_if_next_slot = 0uLL;
static uint64_t g_if_next_host = 0uLL;
static NSString *g_if_next_pred = nil;
static NSArray<NSString *> *g_if_next_scopes = nil;

// A path is handed over whole or not at all: control bytes or a path longer than PATH_MAX - 1 bytes drop it.
static bool if_path_whole(NSString *path) {
    const char *u = path.UTF8String;
    if (!u) return false;
    size_t n = strlen(u);
    if (n == 0u || n > (size_t)PATH_MAX - 1u) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char b = (unsigned char)u[i];
        if (b < 0x20u || b == 0x7fu) return false;
    }
    return true;
}

static bool if_path_ok(NSString *path) {
    if (!path || path.length < 2u || ![path hasPrefix:@"/"]) return false;
    if (!if_path_whole(path)) return false;
    for (NSString *seg in [path componentsSeparatedByString:@"/"]) {
        if (seg.length == 0) continue;
        if ([seg hasPrefix:@"."] || [seg isEqualToString:@"Library"]) return false;
    }
    return true;
}

static NSArray<NSString *> *if_scopes(NSString *raw) {
    NSMutableArray<NSString *> *out = [NSMutableArray array];
    for (NSString *line in [raw componentsSeparatedByString:@"\n"]) {
        if (!if_path_ok(line)) continue;
        [out addObject:line];
        if (out.count >= IF_SCOPE_COUNT) break;
    }
    return out;
}

static NSString *if_run_query(uint64_t seq, NSString *pred, NSArray<NSString *> *scopes) {
    MDQueryRef mq = MDQueryCreate(kCFAllocatorDefault, (__bridge CFStringRef)pred, NULL, NULL);
    if (!mq) return [NSString stringWithFormat:@"ERR\t%llu\tunavailable\n", (unsigned long long)seq];
    MDQuerySetMaxCount(mq, IF_MD_MAX_COUNT);
    MDQuerySetSearchScope(mq, (__bridge CFArrayRef)scopes, 0);
    if (!MDQueryExecute(mq, kMDQuerySynchronous)) {
        CFRelease(mq);
        return [NSString stringWithFormat:@"ERR\t%llu\tunavailable\n", (unsigned long long)seq];
    }
    MDQueryDisableUpdates(mq);
    CFIndex total = MDQueryGetResultCount(mq);
    NSMutableArray<NSDictionary *> *rows = [NSMutableArray array];
    for (CFIndex i = 0; i < total; i++) {
        if (atomic_load(&g_if_req_seq) != seq) {
            MDQueryStop(mq);
            CFRelease(mq);
            return nil;
        }
        MDItemRef item = (MDItemRef)MDQueryGetResultAtIndex(mq, i);
        if (!item) continue;
        id raw_path = CFBridgingRelease(MDItemCopyAttribute(item, kMDItemPath));
        if (![raw_path isKindOfClass:[NSString class]] || !if_path_ok((NSString *)raw_path)) continue;
        NSString *path = (NSString *)raw_path;
        id raw_date = CFBridgingRelease(MDItemCopyAttribute(item, kMDItemFSContentChangeDate));
        double t = [raw_date isKindOfClass:[NSDate class]] ? [(NSDate *)raw_date timeIntervalSince1970] : 0.0;
        uint64_t mtime_s = t > 0.0 ? (uint64_t)t : 0uLL;
        NSString *line = [NSString stringWithFormat:@"R\t%llu\t%@\t%@\n", (unsigned long long)mtime_s,
            g2_tsv_field_ns(path.lastPathComponent, 512u), g2_tsv_field_ns(path, PATH_MAX - 1u)];
        [rows addObject:@{ @"m": @(mtime_s), @"l": line }];
    }
    MDQueryStop(mq);
    CFRelease(mq);
    [rows sortUsingComparator:^NSComparisonResult(NSDictionary *a, NSDictionary *b) {
        uint64_t ma = [a[@"m"] unsignedLongLongValue];
        uint64_t mb = [b[@"m"] unsignedLongLongValue];
        if (ma == mb) return NSOrderedSame;
        return ma > mb ? NSOrderedAscending : NSOrderedDescending;
    }];
    NSUInteger keep = rows.count < IF_OUT_LIMIT ? rows.count : IF_OUT_LIMIT;
    NSMutableString *out = [NSMutableString stringWithFormat:@"OK\t%llu\t%lu\n", (unsigned long long)seq, (unsigned long)keep];
    for (NSUInteger i = 0; i < keep; i++) [out appendString:rows[i][@"l"]];
    return out;
}

// The worker: runs the waiting query, then the next one that came in meanwhile, until none waits.
static void if_drain(void) {
    for (;;) {
        os_unfair_lock_lock(&g_if_lock);
        uint64_t seq = g_if_next_seq, slot_seq = g_if_next_slot, h = g_if_next_host;
        NSString *pred = g_if_next_pred;
        NSArray<NSString *> *scopes = g_if_next_scopes;
        g_if_next_seq = 0uLL;
        g_if_next_pred = nil;
        g_if_next_scopes = nil;
        if (seq == 0uLL) {
            g_if_busy = false;
            os_unfair_lock_unlock(&g_if_lock);
            return;
        }
        os_unfair_lock_unlock(&g_if_lock);
        @autoreleasepool {
            if (atomic_load(&g_if_req_seq) != seq) continue;
            NSString *payload = if_run_query(seq, pred, scopes);
            if (!payload || atomic_load(&g_if_req_seq) != seq) continue;
            if (g2_tsv_slot_store(&g_if_slot, slot_seq, payload)) {
                (void)blood_ui_post_event(h, SWITCHBLADE_EV_TICK, 0u, SWITCHBLADE_TICK_ANIMATION, 0);
            }
        }
    }
}

// Start a content query (seq > 0) or cancel the one in flight (seq == 0). 1 when accepted.
uint64_t switchblade_mac_inside_files_search(uint64_t host, uint64_t seq, const uint8_t *pred, uint64_t pred_len,
                                             const uint8_t *scopes, uint64_t scopes_len) {
    if (seq == 0) {
        atomic_store(&g_if_req_seq, 0uLL);
        os_unfair_lock_lock(&g_if_lock);
        g_if_next_seq = 0uLL;
        g_if_next_pred = nil;
        g_if_next_scopes = nil;
        os_unfair_lock_unlock(&g_if_lock);
        (void)g2_tsv_slot_next_seq(&g_if_slot);
        uint8_t discard = 0;
        (void)g2_tsv_slot_read(&g_if_slot, &discard, 1u, true);
        return 1u;
    }
    uint64_t h = switchblade_desktop_live_host(host);
    if (!h || !pred || pred_len == 0 || pred_len > IF_PRED_MAX || !scopes || scopes_len == 0 || scopes_len > IF_SCOPES_MAX) return 0u;
    if (pred_len < 18u || memcmp(pred, "kMDItemTextContent", 18u) != 0) return 0u;
    NSString *pstr = g2_ns_from_utf8(pred, pred_len);
    NSString *sstr = g2_ns_from_utf8(scopes, scopes_len);
    if (!pstr || !sstr) return 0u;
    NSArray<NSString *> *scope_list = if_scopes(sstr);
    if (scope_list.count == 0) return 0u;
    atomic_store(&g_if_req_seq, seq);
    uint64_t slot_seq = g2_tsv_slot_next_seq(&g_if_slot);
    os_unfair_lock_lock(&g_if_lock);
    g_if_next_seq = seq;
    g_if_next_slot = slot_seq;
    g_if_next_host = h;
    g_if_next_pred = pstr;
    g_if_next_scopes = scope_list;
    bool start_worker = !g_if_busy;
    g_if_busy = true;
    os_unfair_lock_unlock(&g_if_lock);
    if (start_worker) {
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ if_drain(); });
    }
    return 1u;
}

// Consume the latest finished Inside Files answer into buf; 0 when none is ready.
uint64_t switchblade_mac_inside_files_read(uint64_t host, uint8_t *buf, uint64_t cap) {
    (void)host;
    return g2_tsv_slot_read(&g_if_slot, buf, cap, true);
}
