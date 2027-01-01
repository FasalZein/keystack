#import "studio_menu.h"
#import "studio_inspector.h"

static const struct {
    SBStudioDestination destination;
    const char *title, *symbol;
} pages[] = {
    { SBStudioGeneral, "General", "gearshape.fill" },
    { SBStudioExpansion, "Text Expansion", "character.cursor.ibeam" },
    { SBStudioExtensions, "Extensions", "puzzlepiece.extension.fill" },
    { SBStudioSnippets, "Snippets", "text.quote" },
    { SBStudioPorts, "Ports", "network" },
    { SBStudioActivity, "Activity", "waveform.path.ecg" },
};

@interface SBStudioMenuTarget : NSObject
@property (nonatomic, strong) NSURL *configDir;
@property (nonatomic, assign) BOOL demo;
@end
@implementation SBStudioMenuTarget
- (void)onPage:(NSMenuItem *)item { SBStudioChoose(self.configDir, self.demo, (SBStudioDestination)item.tag); }
@end

NSMenuItem *SBStudioMenuItem(NSURL *configDir, BOOL demo) {
    SBStudioMenuTarget *target = [[SBStudioMenuTarget alloc] init];
    target.configDir = configDir;
    target.demo = demo;
    NSMenu *sub = [[NSMenu alloc] initWithTitle:@"Keystack"];
    for (NSUInteger i = 0; i < sizeof pages / sizeof pages[0]; i++) {
        NSMenuItem *it = [[NSMenuItem alloc] initWithTitle:@(pages[i].title) action:@selector(onPage:) keyEquivalent:@""];
        it.target = target;
        it.tag = pages[i].destination;
        it.image = [NSImage imageWithSystemSymbolName:@(pages[i].symbol) accessibilityDescription:nil];
        [sub addItem:it];
    }
    NSMenuItem *ports = SBStudioPortsMenu(configDir, demo);
    if (ports) {
        [sub addItem:[NSMenuItem separatorItem]];
        [sub addItem:ports];
    }
    NSMenuItem *root = [[NSMenuItem alloc] initWithTitle:@"Keystack" action:NULL keyEquivalent:@""];
    root.image = [NSImage imageWithSystemSymbolName:@"sidebar.left" accessibilityDescription:nil];
    root.submenu = sub;
    // The menu items hold their target weakly; the root item keeps it alive with the menu.
    root.representedObject = target;
    return root;
}
