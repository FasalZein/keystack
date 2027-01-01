// Offscreen menu, names and inspector model. No live processes or pasteboard access.
#import "studio_menu.h"
#import "studio_context.h"
#import "desktop_internal.h"
#import "studio_inspector.h"
#import "studio_inspector_model.h"
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>

static NSArray<NSDictionary *> *gFixture;
static _Atomic int gReads;
static int32_t gShown;
static NSURL *gRoot;
_Atomic(SwitchbladeDesktop *) g_desktop;
static SwitchbladeDesktop fakeDesktop;
uint64_t ks_menu_listener(uint64_t ticket, uint64_t field);

NSArray<NSDictionary *> *_Nullable SBStudioProcesses(BOOL demo) {
    assert(demo);
    gReads++;
    return gFixture;
}

// Capture the actual host event without opening a window or touching the pasteboard.
uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b) {
    assert(host == 13 && kind == SWITCHBLADE_EV_MENU && a == SWITCHBLADE_MENU_STATUS_SETTINGS);
    assert(mods == (uint64_t)SBStudioIsDemo());
    gShown = (int32_t)b;
    return 1;
}

static NSArray *loadFixture(NSString *name) {
    NSString *dir = [@(__FILE__) stringByDeletingLastPathComponent];
    NSData *d = [NSData dataWithContentsOfFile:[dir stringByAppendingFormat:@"/fixtures/studio_inspector_%@.json", name]];
    assert(d);
    NSArray *a = [NSJSONSerialization JSONObjectWithData:d options:0 error:nil];
    assert([a isKindOfClass:NSArray.class]);
    return a;
}

static void pump(BOOL (^done)(void)) {
    NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:5];
    while (!done() && limit.timeIntervalSinceNow > 0)
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    assert(done());
}

// MARK: model properties (generated inputs, fixed seed)

static uint64_t gSeed = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(uint32_t n) {
    gSeed ^= gSeed << 13; gSeed ^= gSeed >> 7; gSeed ^= gSeed << 17;
    return (uint32_t)(gSeed % n);
}

static NSDictionary *randomProc(int i) {
    NSMutableDictionary *p = [NSMutableDictionary dictionary];
    p[@"pid"] = @(100 + i);
    if (rnd(4)) p[@"startUS"] = @(1.7e15 + i);
    if (rnd(3)) p[@"connections"] = @(rnd(3) ? 0 : rnd(50000));
    if (rnd(3)) p[@"complete"] = @(rnd(4) != 0);
    if (rnd(2)) p[@"canStop"] = @(rnd(2) != 0);
    NSArray *names = @[@"node", @"vite", @"x", @"開発", @"", @"a\u202Eb"];
    if (rnd(4)) p[@"name"] = names[rnd((uint32_t)names.count)];
    NSMutableArray *ports = [NSMutableArray array];
    for (uint32_t k = rnd(4); k > 0; k--) [ports addObject:@((NSInteger)rnd(70000) - 100)];
    p[@"ports"] = ports;
    return p;
}

static void testModelProperties(void) {
    NSArray *forbidden = @[@"idle", @"unused", @"not in use", @"Idle", @"Unused"];
    for (int trial = 0; trial < 300; trial++) {
        NSMutableArray *procs = [NSMutableArray array];
        for (int i = 0, n = (int)rnd(12); i < n; i++) [procs addObject:randomProc(i)];
        SBInspectorNames *names = [[SBInspectorNames alloc] initWithConfigDir:nil demo:YES];
        NSArray<SBInspectorRow *> *rows = SBInspectorRows(procs, names, NO);
        for (SBInspectorRow *r in rows) {
            assert(r.port > 0 && r.port <= 65535);
            NSDictionary *s = r.snapshot;
            // Activity: "no current connections" only with a complete observation of exactly zero.
            if (r.activity == SBInspectorActivityNoCurrent) assert([s[@"complete"] boolValue] && [s[@"connections"] integerValue] == 0);
            if (!s[@"connections"] || ![s[@"complete"] boolValue]) assert(r.activity == SBInspectorActivityUnknown);
            for (NSString *w in forbidden) {
                assert([r.activityText rangeOfString:w].location == NSNotFound);
                assert([SBInspectorStopExplanation(r) rangeOfString:w].location == NSNotFound);
            }
            assert(r.title.length > 0);
            assert([r.title rangeOfString:@"\u202E"].location == NSNotFound);
            assert(r.canStop == ([s[@"canStop"] boolValue] && r.pid > 0));
        }
        NSArray *all = SBInspectorFiltered(rows, @"", SBInspectorFilterAll);
        assert([all isEqualToArray:rows]);
        NSString *q = @[@"no", @"3", @"開", @"X", @"zz"][rnd(5)];
        for (SBInspectorFilter f = SBInspectorFilterAll; f <= SBInspectorFilterConnected; f++) {
            NSArray<SBInspectorRow *> *sub = SBInspectorFiltered(rows, q, f);
            assert(sub.count <= rows.count);
            for (SBInspectorRow *r in sub) {
                assert([rows containsObject:r]);
                if (f == SBInspectorFilterNamed) assert(r.label.length);
                if (f == SBInspectorFilterConnected) assert(r.activity == SBInspectorActivityConnected);
            }
        }
    }
    printf("ok model properties (300 generated cases)\n");
}

static void testSidecar(void) {
    NSString *tmp = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"sb-inspector-%@", NSUUID.UUID.UUIDString]];
    NSURL *dir = [NSURL fileURLWithPath:tmp isDirectory:YES];
    SBInspectorNames *n = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    assert(n.fileURL && ![n nameForPort:3000]);
    NSError *err = nil;
    assert([n setName:@"  Web\napp  " forPort:3000 error:&err]);
    assert([[n nameForPort:3000] isEqualToString:@"Web app"]);
    struct stat st;
    assert(stat(n.fileURL.fileSystemRepresentation, &st) == 0 && (st.st_mode & 0777) == 0600);
    SBInspectorNames *again = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    assert([[again nameForPort:3000] isEqualToString:@"Web app"]);
    assert(![again setName:@"bad" forPort:70000 error:&err]);
    // Corrupt sidecar: keep the known names in memory and leave the file as it is.
    [@"{not json" writeToURL:n.fileURL atomically:YES encoding:NSUTF8StringEncoding error:nil];
    [again reload];
    assert([[again nameForPort:3000] isEqualToString:@"Web app"]);
    assert([[NSString stringWithContentsOfURL:n.fileURL encoding:NSUTF8StringEncoding error:nil] isEqualToString:@"{not json"]);
    // A write never replaces a file that exists but cannot be parsed or read: it refuses, says so
    // and keeps both the file and the names in memory.
    NSString *(^fileText)(void) = ^NSString * { return [NSString stringWithContentsOfURL:n.fileURL encoding:NSUTF8StringEncoding error:nil]; };
    err = nil;
    assert(![n setName:@"" forPort:3000 error:&err] && err.localizedDescription.length);
    assert([fileText() isEqualToString:@"{not json"] && [[n nameForPort:3000] isEqualToString:@"Web app"]);
    NSString *twoNames = @"{\"version\":1,\"names\":{\"3000\":\"Web app\",\"4000\":\"API\"}} trailing";
    [twoNames writeToURL:n.fileURL atomically:YES encoding:NSUTF8StringEncoding error:nil];
    assert(![n setName:@"Docs" forPort:5173 error:&err]);
    assert([fileText() isEqualToString:twoNames]);
    [@"{\"version\":1,\"names\":{\"3000\":\"Web app\"}}" writeToURL:n.fileURL atomically:YES encoding:NSUTF8StringEncoding error:nil];
    chmod(n.fileURL.fileSystemRepresentation, 0);
    assert(![n setName:@"Docs" forPort:5173 error:&err]);
    chmod(n.fileURL.fileSystemRepresentation, 0600);
    assert(![fileText() containsString:@"Docs"]);
    // Two pages with their own copies: each write starts from the file, so neither drops the other's name.
    SBInspectorNames *ports = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    SBInspectorNames *activity = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    assert([ports setName:@"API" forPort:4000 error:&err]);
    assert([activity setName:@"Docs" forPort:5173 error:&err]);
    assert([[activity nameForPort:4000] isEqualToString:@"API"]);
    [ports reload];
    SBInspectorNames *disk = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    for (SBInspectorNames *x in @[ports, disk])
        assert([[x nameForPort:3000] isEqualToString:@"Web app"] && [[x nameForPort:4000] isEqualToString:@"API"] && [[x nameForPort:5173] isEqualToString:@"Docs"]);
    assert(stat(n.fileURL.fileSystemRepresentation, &st) == 0 && (st.st_mode & 0777) == 0600);
    assert([n setName:@"" forPort:3000 error:&err] && ![n nameForPort:3000] && [[n nameForPort:4000] isEqualToString:@"API"]);
    disk = [[SBInspectorNames alloc] initWithConfigDir:dir demo:NO];
    assert(![disk nameForPort:3000] && [[disk nameForPort:5173] isEqualToString:@"Docs"]);
    NSArray *left = [NSFileManager.defaultManager contentsOfDirectoryAtPath:n.fileURL.URLByDeletingLastPathComponent.path error:nil];
    assert([left isEqualToArray:@[@"port-names.json"]]);   // no temporary files left behind
    [NSFileManager.defaultManager removeItemAtPath:tmp error:nil];
    SBInspectorNames *d = [[SBInspectorNames alloc] initWithConfigDir:dir demo:YES];
    assert(!d.fileURL && [d setName:@"Demo" forPort:4000 error:&err]);
    assert(![NSFileManager.defaultManager fileExistsAtPath:tmp]);
    printf("ok sidecar names (0600, atomic, unreadable file refused and untouched, pages keep each other's names, demo in memory)\n");
}

static void testMenu(void) {
    fakeDesktop.host = 13;
    atomic_store(&g_desktop, &fakeDesktop);
    assert(SBStudioIsDemo());
    gRoot = SBStudioConfigDir();
    NSMenuItem *root = SBStudioMenuItem(gRoot, YES);
    NSArray *titles = @[@"General", @"Text Expansion", @"Extensions", @"Snippets", @"Ports", @"Activity"];
    const int expected[] = {2, 6, 1, 3, 4, 5};
    assert(root.image && root.submenu.numberOfItems == 8);
    for (NSUInteger i = 0; i < titles.count; i++) {
        NSMenuItem *page = root.submenu.itemArray[i];
        assert(page.image && [page.title isEqual:titles[i]] && page.target);
        assert([NSApp sendAction:page.action to:page.target from:page]);
        assert(gShown == expected[i]);
    }
    assert(!gReads);
    NSMenuItem *failed = root.submenu.itemArray.lastObject;
    assert(failed.image && failed.submenu && failed.submenu.delegate);
    [failed.submenu.delegate menuNeedsUpdate:failed.submenu];
    pump(^BOOL { return [failed.submenu.itemArray[0].title isEqualToString:@"Couldn’t read listening ports"]; });
    NSMenuItem *all = failed.submenu.itemArray.lastObject;
    assert([NSApp sendAction:all.action to:all.target from:all] && gShown == SBStudioPorts);
    gFixture = loadFixture(@"demo");
    int before = gReads;
    NSMenuItem *item = SBStudioPortsMenu(gRoot, YES);
    assert(item.submenu && gReads == before);   // nothing read at creation
    [item.submenu.delegate menuNeedsUpdate:item.submenu];
    assert([item.submenu.itemArray[0].title hasPrefix:@"Checking"]);
    pump(^BOOL { return item.submenu.numberOfItems == 8; });
    assert(gReads == before + 1);
    assert([item.submenu.itemArray[0].title hasPrefix:@"3000  Storefront"]);
    NSMenuItem *show = item.submenu.itemArray[0].submenu.itemArray.lastObject;
    [NSApp sendAction:show.action to:show.target from:show];
    assert(gShown < 0);
    uint64_t ticket = -gShown;
    assert(ks_menu_listener(ticket, 0) == 41210 && ks_menu_listener(ticket, 2) == 3000);
    assert(ks_menu_listener(ticket, 1) == 1798492740000000LL);
    NSMenuItem *second = item.submenu.itemArray[5].submenu.itemArray.lastObject;
    assert([NSApp sendAction:second.action to:second.target from:second]);
    assert(gShown < 0 && ks_menu_listener(ticket, 0) == 0);
    assert(ks_menu_listener(-gShown, 0) == 42001 && ks_menu_listener(-gShown, 2) == 9229);
    NSArray *actions = item.submenu.itemArray[0].submenu.itemArray;
    for (NSMenuItem *link in @[actions[0], actions[1]]) assert([link.representedObject isEqual:@"http://localhost:3000"]);
    gFixture = @[];
    [item.submenu.delegate menuNeedsUpdate:item.submenu];
    pump(^BOOL { return [item.submenu.itemArray[0].title isEqualToString:@"No listening ports"]; });
    const uint8_t dir[] = "/nonexistent/menu-test";
    assert(switchblade_mac_studio(13, dir, sizeof dir - 1, NULL, 0, 0));
    assert(!SBStudioIsDemo() && !ks_menu_listener(-gShown, 0));
    gShown = 0;
    SBStudioChoose(gRoot, YES, SBStudioPorts);
    SBStudioChoose(gRoot, NO, SBStudioPorts);
    assert(!gShown);
    SBStudioChoose(SBStudioConfigDir(), NO, SBStudioGeneral);
    assert(gShown == SBStudioGeneral);
    assert(switchblade_mac_studio(13, dir, sizeof dir - 1, (const uint8_t *)"can-quit", 8, 0));
    assert(!switchblade_mac_studio(13, dir, sizeof dir - 1, (const uint8_t *)"ports", 5, 0));
    printf("ok menu (destinations, profile, demo, ticket, lazy refresh, failure, empty)\n");
}

int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        testModelProperties();
        testSidecar();
        testMenu();
    }
    return 0;
}
