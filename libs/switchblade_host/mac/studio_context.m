#import "studio_context.h"
#import "studio_menu.h"
#import "desktop_internal.h"

static NSURL *profile;

// A menu activation and the event consumer both run on the main thread. Keep only
// the latest request: a queued event must never borrow a newer row's identity.
static uint32_t menuTicket;
static struct { uint64_t pid, start, port; } listener;

BOOL SBStudioIsDemo(void) {
    return profile == nil || !desktop_current() || desktop_is_headless();
}

NSURL *SBStudioConfigDir(void) {
    return SBStudioIsDemo() ? [NSURL fileURLWithPath:@"/dev/null" isDirectory:NO] : profile;
}

// This entry point is reached through System.Live, never through the demo/test service.
uint64_t switchblade_mac_studio(uint64_t host, const uint8_t *dir, uint64_t dir_len, const uint8_t *page, uint64_t page_len, uint64_t pid) {
    SwitchbladeDesktop *desktop = desktop_for(host);
    if (!desktop || desktop->headless || ![NSThread isMainThread] || !dir_len || !dir) return 0;
    NSString *path = [[NSString alloc] initWithBytes:dir length:dir_len encoding:NSUTF8StringEncoding];
    if (!path.isAbsolutePath) return 0;
    NSURL *root = [NSURL fileURLWithPath:path isDirectory:YES];
    if (!page_len) {
        profile = root;
        listener.pid = 0;
        return 1;
    }
    if (!page || ![profile isEqual:root]) return 0;
    NSString *section = [[NSString alloc] initWithBytes:page length:page_len encoding:NSUTF8StringEncoding];
    // The shared launcher and settings window guard their own drafts. No native
    // editor remains to ask, but never approve a request for another profile.
    (void)pid;
    return [section isEqualToString:@"can-quit"] || [section isEqualToString:@"request-quit"];
}

static BOOL currentMenu(NSURL *configDir, BOOL demo) {
    return [NSThread isMainThread] && desktop_current() && !desktop_is_headless() &&
           demo == SBStudioIsDemo() && [configDir isEqual:SBStudioConfigDir()];
}

void SBStudioChoose(NSURL *configDir, BOOL demo, SBStudioDestination destination) {
    if (!currentMenu(configDir, demo)) return;
    (void)blood_ui_post_event(desktop_current()->host, SWITCHBLADE_EV_MENU, demo, SWITCHBLADE_MENU_STATUS_SETTINGS, destination);
}

void SBStudioChooseListener(NSURL *configDir, BOOL demo, NSInteger pid, int64_t start, NSInteger port) {
    if (!currentMenu(configDir, demo) || pid <= 0 || pid > INT32_MAX || port <= 0 || port > UINT16_MAX) return;
    menuTicket = menuTicket >= INT32_MAX ? 1 : menuTicket + 1;
    listener.pid = pid;
    listener.start = start > 0 ? start : 0;
    listener.port = port;
    (void)blood_ui_post_event(desktop_current()->host, SWITCHBLADE_EV_MENU, demo, SWITCHBLADE_MENU_STATUS_SETTINGS, -(int32_t)menuTicket);
}

uint64_t ks_menu_listener(uint64_t ticket, uint64_t field) {
    if (![NSThread isMainThread] || !ticket || ticket != menuTicket || !listener.pid) return 0;
    switch (field) {
        case 0: return listener.pid;
        case 1: return listener.start;
        case 2: return listener.port;
        default: return 0;
    }
}
