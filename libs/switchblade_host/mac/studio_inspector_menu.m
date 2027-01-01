// Switchblade Studio inspector: the dynamic "Ports" menu-bar submenu.
// Nothing is read at creation; each open shows the last list at once and refreshes it on a worker.
#import "studio_inspector.h"
#import "studio_inspector_model.h"
#import "studio_menu.h"

static const NSUInteger kMenuMax = 20;

@interface SBPortsMenuDelegate : NSObject <NSMenuDelegate>
@property(nonatomic) NSURL *configDir;
@property(nonatomic) BOOL demo;
@property(nonatomic) BOOL loading;
@property(nonatomic, copy) NSArray<SBInspectorRow *> *rows;   // nil until the first observation
@property(nonatomic) BOOL failed;
@property(nonatomic, weak) NSMenu *menu;
- (void)rebuild:(NSMenu *)menu;
@end

@implementation SBPortsMenuDelegate

- (void)menuNeedsUpdate:(NSMenu *)menu {
    self.menu = menu;
    [self rebuild:menu];
    [self load];
}

- (void)load {
    if (self.loading) return;
    self.loading = YES;
    BOOL demo = self.demo;
    NSURL *dir = self.configDir;
    __weak SBPortsMenuDelegate *weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSArray *procs = SBStudioProcesses(demo);
        dispatch_async(dispatch_get_main_queue(), ^{
            SBPortsMenuDelegate *s = weak;
            if (!s) return;
            SBInspectorNames *names = [[SBInspectorNames alloc] initWithConfigDir:dir demo:demo];
            s.failed = ![procs isKindOfClass:NSArray.class];
            s.rows = SBInspectorRows(s.failed ? @[] : procs, names, NO);
            s.loading = NO;
            NSMenu *m = s.menu;
            if (m) [s rebuild:m];
        });
    });
}

static NSMenuItem *note(NSString *title) {
    NSMenuItem *i = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    i.enabled = NO;
    return i;
}

- (NSMenuItem *)itemForRow:(SBInspectorRow *)r {
    NSString *title = [NSString stringWithFormat:@"%ld  %@", (long)r.port, r.title];
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
    NSMutableAttributedString *at = [[NSMutableAttributedString alloc] initWithString:[NSString stringWithFormat:@"%ld", (long)r.port]
        attributes:@{NSFontAttributeName: [NSFont monospacedDigitSystemFontOfSize:NSFont.systemFontSize weight:NSFontWeightMedium]}];
    [at appendAttributedString:[[NSAttributedString alloc] initWithString:[@"  " stringByAppendingString:r.title]
        attributes:@{NSFontAttributeName: [NSFont menuFontOfSize:0]}]];
    [at appendAttributedString:[[NSAttributedString alloc] initWithString:[@"  " stringByAppendingString:r.activityText]
        attributes:@{NSFontAttributeName: [NSFont menuFontOfSize:NSFont.smallSystemFontSize], NSForegroundColorAttributeName: NSColor.secondaryLabelColor}]];
    item.attributedTitle = at;
    item.image = [NSImage imageWithSystemSymbolName:r.activity == SBInspectorActivityConnected ? @"circle.fill" : (r.activity == SBInspectorActivityUnknown ? @"circle.dotted" : @"circle")
                           accessibilityDescription:r.activityText];
    NSMenu *sub = [[NSMenu alloc] initWithTitle:title];
    NSString *url = [NSString stringWithFormat:@"http://localhost:%ld", (long)r.port];
    NSMenuItem *open = [[NSMenuItem alloc] initWithTitle:@"Open in Browser" action:@selector(openURL:) keyEquivalent:@""];
    open.target = self;
    open.representedObject = url;
    NSMenuItem *copy = [[NSMenuItem alloc] initWithTitle:@"Copy URL" action:@selector(copyURL:) keyEquivalent:@""];
    copy.target = self;
    copy.representedObject = url;
    NSMenuItem *show = [[NSMenuItem alloc] initWithTitle:@"Details…" action:@selector(showPID:) keyEquivalent:@""];
    show.target = self;
    show.representedObject = r;
    [sub addItem:open];
    [sub addItem:copy];
    [sub addItem:NSMenuItem.separatorItem];
    [sub addItem:show];
    item.submenu = sub;
    return item;
}

- (void)rebuild:(NSMenu *)menu {
    [menu removeAllItems];
    if (!self.rows) {
        [menu addItem:note(@"Checking listening ports…")];
    } else if (self.failed) {
        [menu addItem:note(@"Couldn’t read listening ports")];
    } else if (!self.rows.count) {
        [menu addItem:note(@"No listening ports")];
    } else {
        NSUInteger n = MIN(self.rows.count, kMenuMax);
        for (NSUInteger i = 0; i < n; i++) [menu addItem:[self itemForRow:self.rows[i]]];
        if (self.rows.count > n)
            [menu addItem:note([NSString stringWithFormat:@"%lu more in Keystack", (unsigned long)(self.rows.count - n)])];
    }
    if (self.loading && self.rows) [menu addItem:note(@"Refreshing…")];
    [menu addItem:NSMenuItem.separatorItem];
    NSMenuItem *all = [[NSMenuItem alloc] initWithTitle:@"Open Ports…" action:@selector(showAll:) keyEquivalent:@""];
    all.target = self;
    [menu addItem:all];
}

- (void)openURL:(NSMenuItem *)item {
    NSURL *u = [NSURL URLWithString:item.representedObject];
    if (u) [NSWorkspace.sharedWorkspace openURL:u];
}
- (void)copyURL:(NSMenuItem *)item {
    [NSPasteboard.generalPasteboard clearContents];
    [NSPasteboard.generalPasteboard setString:item.representedObject forType:NSPasteboardTypeString];
}
- (void)showAll:(id)sender { (void)sender; SBStudioChoose(self.configDir, self.demo, SBStudioPorts); }
- (void)showPID:(NSMenuItem *)item {
    SBInspectorRow *row = item.representedObject;
    SBStudioChooseListener(self.configDir, self.demo, row.pid, [row.snapshot[@"startUS"] longLongValue], row.port);
}
@end

NSMenuItem *SBStudioPortsMenu(NSURL *configDir, BOOL demo) {
    SBPortsMenuDelegate *d = [SBPortsMenuDelegate new];
    d.configDir = configDir;
    d.demo = demo;
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Ports"];
    menu.delegate = d;
    menu.autoenablesItems = NO;
    NSMenuItem *item = [[NSMenuItem alloc] initWithTitle:@"Ports" action:nil keyEquivalent:@""];
    item.image = [NSImage imageWithSystemSymbolName:@"network" accessibilityDescription:nil];
    item.submenu = menu;
    item.representedObject = d;   // NSMenu holds its delegate weakly; the item keeps it alive
    return item;
}
