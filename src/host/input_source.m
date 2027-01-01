// Keyboard input sources for the launcher's layout swap (src/input/keyboard_layout.blood).
// Ids are kTISPropertyInputSourceID values. Only enabled, selectable keyboard input sources count.
// Nothing here runs in tests: they use a stub of the KeyboardLayout service.
#include <Carbon/Carbon.h>
#include <stdint.h>
#include <string.h>

static TISInputSourceRef keyboard_source_find(const uint8_t *id, uint64_t len) {
    if (!id || len == 0 || len > 512) return NULL;
    CFStringRef want = CFStringCreateWithBytes(NULL, id, (CFIndex)len, kCFStringEncodingUTF8, false);
    if (!want) return NULL;
    const void *keys[] = { kTISPropertyInputSourceID };
    const void *vals[] = { want };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFRelease(want);
    if (!filter) return NULL;
    CFArrayRef list = TISCreateInputSourceList(filter, false);
    CFRelease(filter);
    if (!list) return NULL;
    TISInputSourceRef found = NULL;
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(list, i);
        CFBooleanRef sel = TISGetInputSourceProperty(s, kTISPropertyInputSourceIsSelectCapable);
        CFStringRef cat = TISGetInputSourceProperty(s, kTISPropertyInputSourceCategory);
        if (sel && CFBooleanGetValue(sel) && cat && CFEqual(cat, kTISCategoryKeyboardInputSource)) {
            found = (TISInputSourceRef)CFRetain(s);
            break;
        }
    }
    CFRelease(list);
    return found;
}

uint64_t keyboard_source_current(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    TISInputSourceRef cur = TISCopyCurrentKeyboardInputSource();
    if (!cur) return 0;
    CFStringRef id = TISGetInputSourceProperty(cur, kTISPropertyInputSourceID);
    CFIndex used = 0;
    if (id) {
        CFIndex n = CFStringGetLength(id);
        if (CFStringGetBytes(id, CFRangeMake(0, n), kCFStringEncodingUTF8, 0, false, buf, (CFIndex)cap, &used) != n) used = 0;
    }
    CFRelease(cur);
    return (uint64_t)used;
}

uint64_t keyboard_source_has(const uint8_t *id, uint64_t len) {
    TISInputSourceRef s = keyboard_source_find(id, len);
    if (!s) return 0;
    CFRelease(s);
    return 1;
}

uint64_t keyboard_source_select(const uint8_t *id, uint64_t len) {
    TISInputSourceRef s = keyboard_source_find(id, len);
    if (!s) return 0;
    OSStatus err = TISSelectInputSource(s);
    CFRelease(s);
    return err == noErr;
}

static uint64_t keyboard_source_put(uint8_t *buf, uint64_t cap, uint64_t at, CFStringRef s) {
    char tmp[512];
    if (!s || !CFStringGetCString(s, tmp, sizeof tmp, kCFStringEncodingUTF8)) return at;
    size_t n = strlen(tmp);
    for (size_t i = 0; i < n; i++) if (tmp[i] == '\t' || tmp[i] == '\n' || tmp[i] == '\r') tmp[i] = ' ';
    if (at + n > cap) return at;
    memcpy(buf + at, tmp, n);
    return at + n;
}

// Enabled, selectable keyboard input sources as "id\tname\n" lines; a row that does not fit is left out.
uint64_t keyboard_source_list(uint8_t *buf, uint64_t cap) {
    if (!buf || cap == 0) return 0;
    const void *keys[] = { kTISPropertyInputSourceCategory, kTISPropertyInputSourceIsSelectCapable };
    const void *vals[] = { kTISCategoryKeyboardInputSource, kCFBooleanTrue };
    CFDictionaryRef filter = CFDictionaryCreate(NULL, keys, vals, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!filter) return 0;
    CFArrayRef list = TISCreateInputSourceList(filter, false);
    CFRelease(filter);
    if (!list) return 0;
    uint64_t used = 0;
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        TISInputSourceRef s = (TISInputSourceRef)CFArrayGetValueAtIndex(list, i);
        CFStringRef id = TISGetInputSourceProperty(s, kTISPropertyInputSourceID);
        CFStringRef name = TISGetInputSourceProperty(s, kTISPropertyLocalizedName);
        uint64_t at = keyboard_source_put(buf, cap, used, id);
        if (at == used || at + 1 > cap) continue;
        buf[at++] = '\t';
        at = keyboard_source_put(buf, cap, at, name);
        if (at + 1 > cap) continue;
        buf[at++] = '\n';
        used = at;
    }
    CFRelease(list);
    return used;
}
