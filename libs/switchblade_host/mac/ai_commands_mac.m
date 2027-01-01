// AI commands (libs/switchblade_host/mac/ai_commands_mac.m):
// - Captures the frontmost app's Accessibility selection while the panel stays hidden, so a global
//   hotkey can rewrite selected text without summoning Switchblade (posts MENU_CONTEXT_READY).
// - Pins the app a paste run started over and pastes its answer back only into that app, while it is
//   still frontmost, no newer summon replaced the Accessibility target and it is not a password manager.
// - Shows errors and clipboard fallbacks without taking key or mouse focus.
#include "desktop_internal.h"
#include "ax_selection.h"

static NSPanel *g_ai_toast_panel;
static NSTextField *g_ai_toast_label;
static uint64_t g_ai_toast_gen;
static pthread_mutex_t g_ai_pin_mu = PTHREAD_MUTEX_INITIALIZER;
static pid_t g_ai_pin_pid;
static uint64_t g_ai_pin_seq;
static uint64_t g_ai_pin_gen;

static void ai_toast_ensure(void) {
    if (g_ai_toast_panel) return;
    NSWindowStyleMask mask = NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel;
    NSPanel *p = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, 160.0, 36.0)
                                            styleMask:mask
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
    g2_hud_panel_configure(p, NSStatusWindowLevel, YES);
    p.ignoresMouseEvents = YES;
    p.hasShadow = YES;

    NSVisualEffectView *bg = [[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0, 0, 160.0, 36.0)];
    bg.material = NSVisualEffectMaterialHUDWindow;
    bg.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    bg.state = NSVisualEffectStateActive;
    bg.wantsLayer = YES;
    bg.layer.cornerRadius = 18.0;
    bg.layer.cornerCurve = kCACornerCurveContinuous;
    bg.layer.masksToBounds = YES;
    bg.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

    NSTextField *label = [NSTextField labelWithString:@""];
    label.font = [NSFont systemFontOfSize:13.0 weight:NSFontWeightMedium];
    label.textColor = [NSColor labelColor];
    label.alignment = NSTextAlignmentCenter;
    label.lineBreakMode = NSLineBreakByTruncatingTail;
    [bg addSubview:label];

    p.contentView = bg;
    g_ai_toast_panel = p;
    g_ai_toast_label = label;
}

static void ai_toast_show_on_main(NSString *text, uint64_t ttl_ms) {
    uint64_t gen = ++g_ai_toast_gen;
    if (text.length == 0) {
        [g_ai_toast_panel orderOut:nil];
        return;
    }
    ai_toast_ensure();
    g_ai_toast_label.stringValue = text;
    [g_ai_toast_label sizeToFit];
    CGFloat lw = g_ai_toast_label.frame.size.width;
    CGFloat lh = g_ai_toast_label.frame.size.height;
    CGFloat w = lw + 36.0;
    if (w < 120.0) w = 120.0;
    if (w > 420.0) w = 420.0;
    CGFloat h = 36.0;
    g_ai_toast_label.frame = NSMakeRect(18.0, (h - lh) * 0.5, w - 36.0, lh);

    NSScreen *screen = NSScreen.mainScreen ?: NSScreen.screens.firstObject;
    NSRect vis = screen ? screen.visibleFrame : NSMakeRect(0, 0, 1280.0, 800.0);
    NSRect frame = NSMakeRect(NSMidX(vis) - w * 0.5, NSMinY(vis) + 96.0, w, h);
    [g_ai_toast_panel setFrame:frame display:YES];
    [g_ai_toast_panel orderFrontRegardless];

    if (ttl_ms > 0) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(ttl_ms * NSEC_PER_MSEC)), dispatch_get_main_queue(), ^{
            if (g_ai_toast_gen == gen) [g_ai_toast_panel orderOut:nil];
        });
    }
}

uint64_t switchblade_mac_ai_toast(uint64_t host, const uint8_t *text, uint64_t text_len, uint64_t ttl_ms) {
    SwitchbladeDesktop *d = desktop_for(host);
    if (!d || d->headless) return 0;
    NSString *msg = (text && text_len > 0) ? g2_ns_from_utf8(text, text_len) : @"";
    if (!msg) msg = @"";
    if ([NSThread isMainThread]) {
        ai_toast_show_on_main(msg, ttl_ms);
    } else {
        dispatch_async(dispatch_get_main_queue(), ^{ ai_toast_show_on_main(msg, ttl_ms); });
    }
    return 1uLL;
}

// The first show after pinning is the command's review, not a new
// selection. Preserve the exact field and range for the paste recheck.
bool ai_consume_review_show(SwitchbladeDesktop *d) {
    pthread_mutex_lock(&d->ax_mu);
    bool review = d->ax.show_review && !d->ax.displaced;
    d->ax.show_review = false;
    pthread_mutex_unlock(&d->ax_mu);
    return review;
}

uint64_t switchblade_mac_ai_pin_target(uint64_t host) {
    SwitchbladeDesktop *d = desktop_for(host);
    pthread_mutex_lock(&g_ai_pin_mu);
    g_ai_pin_pid = 0;
    g_ai_pin_seq = 0;
    g_ai_pin_gen++;
    pthread_mutex_unlock(&g_ai_pin_mu);
    if (!d || d->headless) return 0;
    char bundle[128];
    pthread_mutex_lock(&d->ax_mu);
    pid_t pid = d->ax.pid;
    uint64_t seq = d->ax.seq;
    uint8_t status = d->ax.status;
    bool displaced = d->ax.displaced;
    SBAXSelection *target = (__bridge SBAXSelection *)d->ax.selection;
    bool verified = (status == AxReady && ax_can_replace_selection(target)) ||
                    (status == AxEmpty && target.field && target.editor && target.window);
    d->ax.show_review = !displaced && verified && !atomic_load(&d->visible);
    strlcpy(bundle, d->ax.bundle, sizeof(bundle));
    pthread_mutex_unlock(&d->ax_mu);
    if (displaced || pid <= 0 || pid == getpid() || !verified) return 0;
    if (ax_is_password_manager_bundle([NSString stringWithUTF8String:bundle])) return 0;
    pthread_mutex_lock(&g_ai_pin_mu);
    g_ai_pin_pid = pid;
    g_ai_pin_seq = seq;
    g_ai_pin_gen++;
    pthread_mutex_unlock(&g_ai_pin_mu);
    return 1uLL;
}

// Consumes the pin. Refuses (so the caller copies instead) when the panel is showing, a newer summon or
// capture replaced the Accessibility target, or another app (or a password manager) is frontmost now.
uint64_t switchblade_mac_ai_paste_back(uint64_t host, const uint8_t *text, uint64_t text_len) {
    SwitchbladeDesktop *d = desktop_for(host);
    pthread_mutex_lock(&g_ai_pin_mu);
    pid_t pin_pid = g_ai_pin_pid;
    uint64_t pin_seq = g_ai_pin_seq;
    uint64_t pin_gen = g_ai_pin_gen;
    g_ai_pin_pid = 0;
    g_ai_pin_seq = 0;
    pthread_mutex_unlock(&g_ai_pin_mu);
    if (!d || d->headless || !text || text_len == 0 || pin_pid <= 0) return 0;
    if (atomic_load(&d->visible)) return 0;
    pthread_mutex_lock(&d->ax_mu);
    uint64_t seq = d->ax.seq;
    bool displaced = d->ax.displaced;
    pthread_mutex_unlock(&d->ax_mu);
    if (displaced || seq != pin_seq) return 0;
    NSRunningApplication *front = NSWorkspace.sharedWorkspace.frontmostApplication;
    if (!front || front.processIdentifier != pin_pid || ax_is_password_manager_bundle(front.bundleIdentifier)) return 0;
    NSString *answer = g2_ns_from_utf8(text, text_len);
    if (!answer.length) return 0;
    dispatch_async(ax_serial_queue(), ^{
        if (desktop_current() != d) return;
        bool valid = ax_selection_matches(d, pin_pid, pin_seq);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (desktop_current() != d) return;
            pthread_mutex_lock(&d->ax_mu);
            bool current = d->ax.seq == pin_seq;
            bool moved = d->ax.displaced;
            pthread_mutex_unlock(&d->ax_mu);
            pthread_mutex_lock(&g_ai_pin_mu);
            bool same_pin = g_ai_pin_gen == pin_gen;
            pthread_mutex_unlock(&g_ai_pin_mu);
            if (!current || !same_pin) return;
            if (!moved && valid) {
                PasteDispatch result = desktop_paste_verified(d, pin_pid, pin_seq, answer);
                if (result == PasteSent) return;
                if (result == PastePartial) {
                    ai_toast_show_on_main(@"Partial paste · Check the text before retrying", 3500);
                    return;
                }
            }
            NSData *data = [answer dataUsingEncoding:NSUTF8StringEncoding];
            bool copied = switchblade_mac_write_clipboard(host, data.bytes, data.length) != 0;
            ai_toast_show_on_main(copied ? @"Copied the answer — paste with ⌘V" : @"Couldn't paste the answer", 2400);
        });
    });
    return 1;
}
