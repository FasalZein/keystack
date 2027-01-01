// Offscreen pasteboard contract. No general pasteboard or frontmost process access.
// clang -fobjc-arc -fblocks -framework Cocoa tests/clip_history_mac.m -o "$PI_SCRATCH/clip_history" && "$PI_SCRATCH/clip_history"
#import "../libs/switchblade_host/mac/desktop_internal.h"
#include <assert.h>

@interface ClipBoardFixture : NSObject
@property NSInteger changeCount;
@property NSArray<NSPasteboardType> *types;
@property NSString *plain;
@property NSArray *pasteboardItems;
@property NSArray *written;
@end
static ClipBoardFixture *fixture;
@implementation ClipBoardFixture
- (NSString *)stringForType:(NSString *)type { return [type isEqual:NSPasteboardTypeString] ? self.plain : nil; }
- (NSData *)dataForType:(NSString *)type { return [self.types containsObject:type] ? [NSData dataWithBytes:"x" length:1] : nil; }
- (NSString *)availableTypeFromArray:(NSArray *)types {
    for (NSString *type in types) if ([self.types containsObject:type]) return type;
    return nil;
}
- (void)clearContents { self.written = nil; self.changeCount++; }
- (BOOL)writeObjects:(NSArray *)items { self.written = items; return YES; }
@end
@interface NSPasteboard (ClipFixture)
+ (NSPasteboard *)testBoard;
@end
@implementation NSPasteboard (ClipFixture)
+ (NSPasteboard *)testBoard { return (NSPasteboard *)fixture; }
@end
@interface NSWorkspace (ClipFixture)
+ (NSWorkspace *)testWorkspace;
@end
@implementation NSWorkspace (ClipFixture)
+ (NSWorkspace *)testWorkspace { return nil; }
@end
static uint64_t instant = 1000000000;
static int saves;
_Atomic(SwitchbladeDesktop *) g_desktop;
static uint64_t save_fixture(void) { saves++; return 1; }
#define generalPasteboard testBoard
#define sharedWorkspace testWorkspace
#define clock_gettime_nsec_np(...) instant
#define gui2_sys_save_pasteboard_image(...) save_fixture()
uint64_t gui2_sys_write_pasteboard_image(const uint8_t *path, uint64_t len) {
    (void)path; (void)len; return 0;
}
uint64_t desktop_run_paste_back_tx(uint64_t host, SwitchbladeDesktop *d, bool restore, uint64_t back, bool (^write)(NSPasteboard *)) {
    (void)host; (void)d; (void)restore; (void)back; (void)write; return 0;
}
bool switchblade_session_on_console(void) { return true; }
void blood_mac_set_file_drop_handler(uint64_t host, UiFileDropFn fn, void *ctx) { (void)host; (void)fn; (void)ctx; }
void switchblade_desktop_notify_host(uint64_t host, int32_t menu_a) { (void)host; (void)menu_a; }
uint64_t switchblade_mac_write_private_file(const uint8_t *path, uint64_t len, const uint8_t *data, uint64_t n) {
    (void)path; (void)len; (void)data; (void)n; return 0;
}
#define ax_is_password_manager_bundle(...) false
#define blood_ui_post_event(...) 0
#include "../libs/switchblade_host/mac/desktop_clip_mac.m"
#include "../libs/switchblade_host/mac/clip_rich_mac.m"

int main(void) { @autoreleasepool {
    SwitchbladeDesktop d = { .host = 1 };
    atomic_store(&g_desktop, &d);
    fixture = [ClipBoardFixture new];
    uint8_t buf[4096];
    fixture.changeCount = 1;
    fixture.types = @[NSPasteboardTypeString];
    fixture.plain = @"sample";
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 0);
    assert(switchblade_mac_clipboard_read_rich(1, 4, buf, 1) == 1 && buf[0] == '1');
    instant += 249 * NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 0);
    fixture.types = @[@"org.nspasteboard.ConcealedType", NSPasteboardTypeString];
    instant += NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 0);
    fixture.changeCount++;
    fixture.types = @[NSPasteboardTypePNG];
    fixture.plain = nil;
    const uint8_t dir[] = "demo";
    assert(!switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    fixture.types = @[@"org.nspasteboard.ConcealedType", NSPasteboardTypePNG];
    instant += 250 * NSEC_PER_MSEC;
    assert(!switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    assert(saves == 0);
    fixture.changeCount++;
    fixture.types = @[NSPasteboardTypeString];
    fixture.plain = @"safe";
    assert(!switchblade_mac_clipboard_poll(1, buf, sizeof buf));
    instant += 250 * NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 4);
    assert(!memcmp(buf, "safe", 4));
    assert(!switchblade_mac_clipboard_read_rich(1, 4, buf, 1));
    fixture.changeCount++;
    fixture.types = @[NSPasteboardTypePNG];
    fixture.plain = nil;
    assert(!switchblade_mac_clipboard_poll(1, buf, sizeof buf));
    assert(!switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    instant += 200 * NSEC_PER_MSEC;
    fixture.changeCount++;
    assert(!switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    instant += 50 * NSEC_PER_MSEC;
    assert(!switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    instant += 200 * NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll_image(1, dir, 4, buf, sizeof buf));
    assert(saves == 1);
    puts("PASS: text and image delayed, concealed generations dropped, clean change delivered");
    // Cf characters are not delimiters. Keep the UTF-8 bytes both ways.
    for (NSNumber *code in @[@0x200D, @0x00AD, @0x200F]) {
        NSString *path = [NSString stringWithFormat:@"/tmp/Family A%CB.jpg", code.unsignedShortValue];
        NSPasteboardItem *item = [NSPasteboardItem new];
        NSURL *url = [NSURL fileURLWithPath:path isDirectory:NO];
        [item setString:url.absoluteString forType:NSPasteboardTypeFileURL];
        fixture.pasteboardItems = @[item];
        assert([history_file_paths((NSPasteboard *)fixture) isEqualToString:path]);
        NSData *bytes = [path dataUsingEncoding:NSUTF8StringEncoding];
        assert(switchblade_mac_write_clipboard_files(1, bytes.bytes, bytes.length));
        assert([[(NSURL *)fixture.written.firstObject path] isEqualToString:path]);
    }
    NSPasteboardItem *file = fixture.pasteboardItems.firstObject;
    NSPasteboardItem *plain = [NSPasteboardItem new];
    [plain setString:@"plain" forType:NSPasteboardTypeString];
    NSPasteboardItem *promise = [NSPasteboardItem new];
    [promise setString:@"promise" forType:@"com.apple.pasteboard.promised-file-url"];
    NSMutableArray *many = [NSMutableArray array];
    for (int i = 0; i < 65; ++i) [many addObject:file];
    for (NSArray *items in @[many, @[file, plain], @[file, promise]]) {
        fixture.changeCount++;
        fixture.types = @[NSPasteboardTypeFileURL, NSPasteboardTypeString];
        fixture.plain = @"fallback";
        fixture.pasteboardItems = items;
        assert(!switchblade_mac_clipboard_poll(1, buf, sizeof buf));
        instant += 250 * NSEC_PER_MSEC;
        assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 8);
        assert(!memcmp(buf, "fallback", 8) && !d.pb_history_files && d.pb_history_fallback);
    }
    fixture.changeCount++;
    fixture.types = @[@"com.apple.pasteboard.promised-file-url", NSPasteboardTypeString];
    fixture.pasteboardItems = @[promise];
    assert(!switchblade_mac_clipboard_poll(1, buf, sizeof buf));
    instant += 250 * NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) == 8 && d.pb_history_fallback);
    // Finder can supply URLs without a separate public.utf8-plain-text flavor.
    fixture.changeCount++;
    fixture.types = @[NSPasteboardTypeFileURL];
    fixture.pasteboardItems = many;
    fixture.plain = nil;
    assert(!switchblade_mac_clipboard_poll(1, buf, sizeof buf));
    instant += 250 * NSEC_PER_MSEC;
    assert(switchblade_mac_clipboard_poll(1, buf, sizeof buf) > 0);
    assert(d.pb_history_fallback && !d.pb_history_files);
    puts("PASS: exact Unicode file URLs; mixed, promised and oversized groups retain plain text");
} }
