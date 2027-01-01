// Never fall back to the first standard window. The launch stamp also prevents
// following a recycled pid across a restart of the owner application.
static uint64_t wins_project(uint64_t host, uint64_t wid, uint64_t pid, uint64_t stamp, uint64_t op) {
    if (!switchblade_desktop_live_host(host) || !AXIsProcessTrusted() || op > 3 ||
        !pid || pid > INT32_MAX || (pid_t)pid == getpid() || !wid || wid >= 0x80000000u) return 0;
    NSRunningApplication *app = [NSRunningApplication runningApplicationWithProcessIdentifier:(pid_t)pid];
    if (!app || app.terminated) return op ? 2 : 0;
    NSDate *launch = app.launchDate;
    if (!launch) return 0;
    uint64_t born = (uint64_t)(launch.timeIntervalSince1970 * 1000000.0);
    if (op && stamp != born) return 2;
    AXUIElementRef win = wins_find_ax_window_exact((pid_t)pid, (uint32_t)wid);
    if (!win) {
        CFArrayRef list = CGWindowListCopyWindowInfo(kCGWindowListOptionIncludingWindow, (CGWindowID)wid);
        bool gone = list && CFArrayGetCount(list) == 0;
        if (list) CFRelease(list);
        return op && gone ? 2 : 0;
    }
    AXUIElementSetMessagingTimeout(win, 0.1f);
    Boolean writable = false;
    CFTypeRef value = NULL;
    uint64_t result = 0;
    if (AXUIElementIsAttributeSettable(win, kAXMinimizedAttribute, &writable) == kAXErrorSuccess && writable &&
        AXUIElementCopyAttributeValue(win, kAXMinimizedAttribute, &value) == kAXErrorSuccess && value) {
        bool hidden = CFEqual(value, kCFBooleanTrue);
        if (op == 0) result = hidden ? 0 : born;
        else if (op == 1) result = hidden ? 0 : 1;
        else if (hidden == (op == 2)) result = 1;
        else result = AXUIElementSetAttributeValue(win, kAXMinimizedAttribute,
                       op == 2 ? kCFBooleanTrue : kCFBooleanFalse) == kAXErrorSuccess;
    }
    if (value) CFRelease(value);
    CFRelease(win);
    return result;
}

// Mission Control's public default shortcuts include full-screen Spaces. Posting
// is a request, not an acknowledgement that the shortcut is enabled by the user.
static bool wins_step_space(bool next) {
    if (!AXIsProcessTrusted()) return false;
    CGKeyCode key = next ? kVK_RightArrow : kVK_LeftArrow;
    CGEventRef down = CGEventCreateKeyboardEvent(NULL, key, true);
    CGEventRef up = CGEventCreateKeyboardEvent(NULL, key, false);
    bool ready = down && up;
    if (ready) {
        CGEventSetFlags(down, kCGEventFlagMaskControl | kCGEventFlagMaskNumericPad);
        CGEventSetFlags(up, kCGEventFlagMaskControl | kCGEventFlagMaskNumericPad);
        CGEventPost(kCGHIDEventTap, down);
        CGEventPost(kCGHIDEventTap, up);
    }
    if (down) CFRelease(down);
    if (up) CFRelease(up);
    return ready;
}
