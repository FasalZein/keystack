// System commands: caffeinate-style Keep Awake, Finder hidden files, default input mute, disk eject,
// and Notification Center dismissal. Every mutation is a no-op in headless runs and on failure.
#include "desktop_internal.h"
#include "notify_dismiss_mac.h"
#import <IOKit/IOKitLib.h>
#import <IOKit/pwr_mgt/IOPMLib.h>
#import <IOKit/ps/IOPowerSources.h>
#import <IOKit/ps/IOPSKeys.h>
#import <CoreAudio/CoreAudio.h>
#import <AudioToolbox/AudioToolbox.h>
#import <ServiceManagement/ServiceManagement.h>
#import <CoreWLAN/CoreWLAN.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

#define SYS_MIC_MAX_CHANNELS 8u
#define SYS_MIC_MAX_DEVICES  32u

typedef struct {
    AudioDeviceID dev;
    bool has_saved;
    UInt32 count;
    AudioObjectPropertyElement elements[SYS_MIC_MAX_CHANNELS];
    Float32 vols[SYS_MIC_MAX_CHANNELS];
} SysMicPreMute;

static pthread_mutex_t g_sys_mu = PTHREAD_MUTEX_INITIALIZER;
static IOPMAssertionID g_keep_awake_id = 0;
static bool g_keep_awake = false;
static IOPMAssertionID g_timer_hold_id = 0;
// The levels of every microphone that Keystack turned to gain 0, each with its own.
static SysMicPreMute g_mic_pre_volume[SYS_MIC_MAX_DEVICES];
static UInt32 g_mic_pre_volume_next = 0u;

static void system_reap_child(pid_t pid) {
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_LOW, 0), ^{
        @autoreleasepool {
            int status = 0;
            for (int i = 0; i < 400; i++) {
                pid_t r = waitpid(pid, &status, WNOHANG);
                if (r == pid || (r < 0 && errno == ECHILD)) return;
                usleep(25000);
            }
        }
    });
}

// Restart Finder so it re-reads AppleShowAllFiles, detached from the UI thread.
static bool system_spawn_killall_finder(void) {
    posix_spawn_file_actions_t fa;
    if (posix_spawn_file_actions_init(&fa) != 0) return false;
    int dn = open("/dev/null", O_WRONLY);
    if (dn >= 0) {
        (void)posix_spawn_file_actions_adddup2(&fa, dn, STDOUT_FILENO);
        (void)posix_spawn_file_actions_adddup2(&fa, dn, STDERR_FILENO);
        (void)posix_spawn_file_actions_addclose(&fa, dn);
    }
    posix_spawnattr_t attr;
    if (posix_spawnattr_init(&attr) != 0) {
        posix_spawn_file_actions_destroy(&fa);
        if (dn >= 0) close(dn);
        return false;
    }
    (void)posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    char *argv[] = { (char *)"killall", (char *)"Finder", NULL };
    pid_t pid = 0;
    int rc = posix_spawn(&pid, "/usr/bin/killall", &fa, &attr, argv, environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    if (dn >= 0) close(dn);
    if (rc != 0 || pid <= 0) return false;
    system_reap_child(pid);
    return true;
}

static bool system_finder_show_all_files(void) {
    CFPreferencesSynchronize(CFSTR("com.apple.finder"), kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFTypeRef raw = CFPreferencesCopyValue(
        CFSTR("AppleShowAllFiles"), CFSTR("com.apple.finder"),
        kCFPreferencesCurrentUser, kCFPreferencesAnyHost
    );
    if (!raw) return false;
    bool on = false;
    if (CFGetTypeID(raw) == CFBooleanGetTypeID()) {
        on = CFBooleanGetValue((CFBooleanRef)raw);
    } else if (CFGetTypeID(raw) == CFStringGetTypeID()) {
        on = [(__bridge NSString *)raw boolValue];
    }
    CFRelease(raw);
    return on;
}

static void system_finder_set_show_all_files(bool on) {
    CFPreferencesSetValue(
        CFSTR("AppleShowAllFiles"), on ? kCFBooleanTrue : kCFBooleanFalse,
        CFSTR("com.apple.finder"), kCFPreferencesCurrentUser, kCFPreferencesAnyHost
    );
    CFPreferencesSynchronize(CFSTR("com.apple.finder"), kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    (void)system_spawn_killall_finder();
}

static bool system_audio_settable(AudioDeviceID dev, AudioObjectPropertyAddress a) {
    if (!AudioObjectHasProperty(dev, &a)) return false;
    Boolean settable = 0;
    return AudioObjectIsPropertySettable(dev, &a, &settable) == noErr && settable;
}

static bool system_audio_get_u32(AudioDeviceID dev, AudioObjectPropertyAddress a, UInt32 *out) {
    UInt32 v = 0;
    UInt32 size = sizeof(v);
    if (AudioObjectGetPropertyData(dev, &a, 0, NULL, &size, &v) != noErr) return false;
    *out = v;
    return true;
}

static bool system_audio_set_u32(AudioDeviceID dev, AudioObjectPropertyAddress a, UInt32 v) {
    return AudioObjectSetPropertyData(dev, &a, 0, NULL, sizeof(v), &v) == noErr;
}

static bool system_audio_get_f32(AudioDeviceID dev, AudioObjectPropertyAddress a, Float32 *out) {
    Float32 v = 0.0f;
    UInt32 size = sizeof(v);
    if (AudioObjectGetPropertyData(dev, &a, 0, NULL, &size, &v) != noErr) return false;
    *out = v;
    return true;
}

static bool system_audio_set_f32(AudioDeviceID dev, AudioObjectPropertyAddress a, Float32 v) {
    return AudioObjectSetPropertyData(dev, &a, 0, NULL, sizeof(v), &v) == noErr;
}

// The master mutes when the device exposes a settable one, otherwise every settable input channel
// (stereo USB mics and interfaces expose channel 1 and 2 rather than a main element).
static UInt32 system_mic_mute_targets(AudioDeviceID dev, AudioObjectPropertyAddress *out) {
    AudioObjectPropertyAddress main = {
        kAudioDevicePropertyMute, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain
    };
    if (system_audio_settable(dev, main)) {
        out[0] = main;
        return 1;
    }
    UInt32 n = 0;
    for (UInt32 ch = 1; ch <= SYS_MIC_MAX_CHANNELS; ch++) {
        AudioObjectPropertyAddress a = {
            kAudioDevicePropertyMute, kAudioObjectPropertyScopeInput, ch
        };
        if (system_audio_settable(dev, a)) {
            out[n] = a;
            n++;
        }
    }
    return n;
}

// 2 every mute target muted, 1 none, 0 mixed or unreadable (a stereo mic with one muted channel
// is neither). *has is false when the device exposes no settable mute.
static uint64_t system_mic_read_mutes(AudioDeviceID dev, bool *has) {
    AudioObjectPropertyAddress targets[SYS_MIC_MAX_CHANNELS];
    UInt32 n = system_mic_mute_targets(dev, targets);
    *has = n > 0;
    if (n == 0) return 0;
    UInt32 on = 0, read = 0;
    for (UInt32 i = 0; i < n; i++) {
        UInt32 muted = 0;
        if (!system_audio_get_u32(dev, targets[i], &muted)) continue;
        read++;
        if (muted != 0) on++;
    }
    if (read != n) return 0;
    if (on == n) return 2uLL;
    return on == 0 ? 1uLL : 0uLL;
}

// Write the wanted value to every mute target (never "not the current one").
static void system_mic_set_mutes(AudioDeviceID dev, bool muted) {
    AudioObjectPropertyAddress targets[SYS_MIC_MAX_CHANNELS];
    UInt32 n = system_mic_mute_targets(dev, targets);
    for (UInt32 i = 0; i < n; i++) (void)system_audio_set_u32(dev, targets[i], muted ? 1u : 0u);
}

// Gain targets in preference order: virtual main volume, device main element, else every settable
// input channel. Each target must be readable as well as settable.
static UInt32 system_mic_volume_targets(AudioDeviceID dev, AudioObjectPropertyAddress *out) {
    Float32 probe = 0.0f;
    AudioObjectPropertyAddress virt = {
        kAudioHardwareServiceDeviceProperty_VirtualMainVolume, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain
    };
    if (system_audio_settable(dev, virt) && system_audio_get_f32(dev, virt, &probe)) {
        out[0] = virt;
        return 1;
    }
    AudioObjectPropertyAddress main = {
        kAudioDevicePropertyVolumeScalar, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain
    };
    if (system_audio_settable(dev, main) && system_audio_get_f32(dev, main, &probe)) {
        out[0] = main;
        return 1;
    }
    UInt32 n = 0;
    for (UInt32 ch = 1; ch <= SYS_MIC_MAX_CHANNELS; ch++) {
        AudioObjectPropertyAddress a = {
            kAudioDevicePropertyVolumeScalar, kAudioObjectPropertyScopeInput, ch
        };
        if (system_audio_settable(dev, a) && system_audio_get_f32(dev, a, &probe)) {
            out[n] = a;
            n++;
        }
    }
    return n;
}

// What Keystack remembers of a microphone it turned to gain 0 itself: only there does a zero gain read
// as muted, since a quiet microphone is not a muted one. Confined to system_mic_queue().
static SysMicPreMute *system_mic_find_saved(AudioDeviceID dev, bool create) {
    for (UInt32 i = 0; i < SYS_MIC_MAX_DEVICES; i++) {
        if (g_mic_pre_volume[i].has_saved && g_mic_pre_volume[i].dev == dev) return &g_mic_pre_volume[i];
    }
    if (!create) return NULL;
    SysMicPreMute *slot = NULL;
    for (UInt32 i = 0; i < SYS_MIC_MAX_DEVICES && !slot; i++) {
        if (!g_mic_pre_volume[i].has_saved) slot = &g_mic_pre_volume[i];
    }
    if (!slot) {
        slot = &g_mic_pre_volume[g_mic_pre_volume_next % SYS_MIC_MAX_DEVICES];
        g_mic_pre_volume_next = (g_mic_pre_volume_next + 1u) % SYS_MIC_MAX_DEVICES;
    }
    memset(slot, 0, sizeof(*slot));
    return slot;
}

// For a device without a mute: 1 audible, 2 silent by Keystack, 0 unreadable or silent by someone else.
static uint64_t system_mic_read_volume(AudioDeviceID dev) {
    AudioObjectPropertyAddress targets[SYS_MIC_MAX_CHANNELS];
    UInt32 n = system_mic_volume_targets(dev, targets);
    if (n == 0) return 0;
    bool audible = false;
    for (UInt32 i = 0; i < n; i++) {
        Float32 v = 0.0f;
        if (!system_audio_get_f32(dev, targets[i], &v)) return 0;
        if (v > 0.0001f) audible = true;
    }
    SysMicPreMute *saved = system_mic_find_saved(dev, false);
    if (audible) {
        // Somebody turned it up again: what was remembered no longer counts.
        if (saved) saved->has_saved = false;
        return 1uLL;
    }
    return saved ? 2uLL : 0uLL;
}

// Gain 0 while remembering the level of every channel of this device, also a silent one, or restore
// exactly what was saved.
static void system_mic_set_volume(AudioDeviceID dev, bool muted) {
    AudioObjectPropertyAddress targets[SYS_MIC_MAX_CHANNELS];
    UInt32 n = system_mic_volume_targets(dev, targets);
    if (n == 0) return;
    SysMicPreMute *saved = system_mic_find_saved(dev, false);
    UInt32 done = 0;
    if (muted) {
        Float32 was[SYS_MIC_MAX_CHANNELS] = { 0 };
        bool audible = false;
        for (UInt32 i = 0; i < n; i++) {
            if (!system_audio_get_f32(dev, targets[i], &was[i])) was[i] = 0.0f;
            if (was[i] > 0.0001f) audible = true;
        }
        if (audible) {
            if (!saved) saved = system_mic_find_saved(dev, true);
            saved->dev = dev;
            saved->has_saved = true;
            saved->count = n;
            for (UInt32 i = 0; i < n; i++) {
                saved->elements[i] = targets[i].mElement;
                saved->vols[i] = was[i];
            }
        }
        for (UInt32 i = 0; i < n; i++) {
            if (system_audio_set_f32(dev, targets[i], 0.0f)) done++;
        }
        return;
    }
    for (UInt32 i = 0; i < n; i++) {
        Float32 v = saved ? 0.0f : 0.75f;
        for (UInt32 j = 0; saved && j < saved->count; j++) {
            if (saved->elements[j] == targets[i].mElement) { v = saved->vols[j]; break; }
        }
        if (system_audio_set_f32(dev, targets[i], v)) done++;
    }
    if (done > 0 && saved) saved->has_saved = false;
}

// want < 0 reads; 0 or 1 sets live or muted and reads back. One device id for the read, the set and
// the read-back, so an input plugged in meanwhile is never the one changed. 3: no mute and no gain.
static uint64_t system_mic_run(int want) {
    AudioObjectPropertyAddress dev_addr = {
        kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain
    };
    AudioDeviceID dev = kAudioObjectUnknown;
    UInt32 size = sizeof(dev);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &dev_addr, 0, NULL, &size, &dev) != noErr ||
        dev == kAudioObjectUnknown) return 0;
    bool has = false;
    uint64_t now = system_mic_read_mutes(dev, &has);
    if (!has) now = system_mic_read_volume(dev);
    if (want < 0) return now;
    if (has) {
        system_mic_set_mutes(dev, want != 0);
        return system_mic_read_mutes(dev, &has);
    }
    AudioObjectPropertyAddress probe[SYS_MIC_MAX_CHANNELS];
    if (system_mic_volume_targets(dev, probe) == 0) return 3uLL;
    system_mic_set_volume(dev, want != 0);
    return system_mic_read_volume(dev);
}

#define SYS_MIC_WAIT_NS (100uLL * NSEC_PER_MSEC)
static _Atomic bool g_mic_in_flight = false;

static dispatch_queue_t system_mic_queue(void) {
    static dispatch_queue_t q = NULL;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        q = g2_serial_queue("anomaly.switchblade.mic", QOS_CLASS_USER_INITIATED);
    });
    return q;
}

// Runs the CoreAudio IPC off the main thread without holding g_sys_mu. A request while one is in
// flight, or one whose answer misses the wait, answers 4 (still working): never a second set.
static uint64_t system_mic_request(int want) {
    if (atomic_exchange(&g_mic_in_flight, true)) return 4uLL;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block uint64_t result = 0;
    dispatch_async(system_mic_queue(), ^{
        result = system_mic_run(want);
        atomic_store(&g_mic_in_flight, false);
        dispatch_semaphore_signal(done);
    });
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)SYS_MIC_WAIT_NS)) != 0) {
        return 4uLL;
    }
    return result;
}

static dispatch_queue_t system_eject_queue(void) {
    static dispatch_queue_t q = NULL;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        q = dispatch_queue_create("com.anomaly.switchblade.eject", DISPATCH_QUEUE_SERIAL);
    });
    return q;
}

static bool system_volume_flag(NSURL *url, NSURLResourceKey key) {
    id value = nil;
    if (![url getResourceValue:&value forKey:key error:NULL]) return false;
    if (![value isKindOfClass:[NSNumber class]]) return false;
    return [(NSNumber *)value boolValue];
}

// Map a mounted BSD device path (e.g. "/dev/disk4s2") to its outermost whole-disk BSD name so
// sibling partitions and APFS container volumes on one physical drive count as a single disk.
static NSString *system_whole_disk_from_dev(const char *mntfrom) {
    static const char kPrefix[] = "/dev/disk";
    const size_t plen = sizeof(kPrefix) - 1u;
    if (!mntfrom || strncmp(mntfrom, kPrefix, plen) != 0) return nil;
    size_t end = plen;
    while (mntfrom[end] >= '0' && mntfrom[end] <= '9') end++;
    if (end == plen) return nil;
    const char *bsd = mntfrom + 5u;
    NSString *fallback = [[NSString alloc] initWithBytes:bsd length:end - 5u encoding:NSUTF8StringEncoding];
    CFMutableDictionaryRef match = IOBSDNameMatching(kIOMainPortDefault, 0, bsd);
    if (!match) return fallback;
    io_service_t cur = IOServiceGetMatchingService(kIOMainPortDefault, match);
    NSString *outer = nil;
    for (int depth = 0; cur != IO_OBJECT_NULL && depth < 16; depth++) {
        if (IOObjectConformsTo(cur, "IOMedia")) {
            CFTypeRef whole = IORegistryEntryCreateCFProperty(cur, CFSTR("Whole"), kCFAllocatorDefault, 0);
            bool is_whole = whole && CFGetTypeID(whole) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)whole);
            if (whole) CFRelease(whole);
            if (is_whole) {
                CFTypeRef name = IORegistryEntryCreateCFProperty(cur, CFSTR("BSD Name"), kCFAllocatorDefault, 0);
                if (name && CFGetTypeID(name) == CFStringGetTypeID()) {
                    outer = [(__bridge NSString *)name copy];
                }
                if (name) CFRelease(name);
            }
        }
        io_registry_entry_t parent = IO_OBJECT_NULL;
        kern_return_t kr = IORegistryEntryGetParentEntry(cur, kIOServicePlane, &parent);
        IOObjectRelease(cur);
        cur = (kr == KERN_SUCCESS) ? parent : IO_OBJECT_NULL;
    }
    if (cur != IO_OBJECT_NULL) IOObjectRelease(cur);
    return outer ?: fallback;
}

static NSString *system_volume_disk_key(NSURL *url) {
    if (![url respondsToSelector:@selector(path)]) return nil;
    NSString *path = url.path;
    if (path.length == 0) return nil;
    const char *fs = path.fileSystemRepresentation;
    struct statfs st;
    if (!fs || statfs(fs, &st) != 0) return nil;
    return system_whole_disk_from_dev(st.f_mntfromname);
}

static bool system_volume_matches(NSURL *a, NSURL *b) {
    if ([a isEqual:b]) return true;
    if ([a respondsToSelector:@selector(path)] && [b respondsToSelector:@selector(path)]) {
        NSString *pa = a.path;
        NSString *pb = b.path;
        if (pa.length > 0 && pb.length > 0) {
            return [pa.stringByStandardizingPath isEqualToString:pb.stringByStandardizingPath];
        }
    }
    return false;
}

static NSURL *system_first_mounted_in_group(NSArray<NSURL *> *group) {
    NSArray<NSURL *> *mounted = [[NSFileManager defaultManager]
        mountedVolumeURLsIncludingResourceValuesForKeys:nil
                                                options:NSVolumeEnumerationSkipHiddenVolumes];
    for (NSURL *cand in group) {
        for (NSURL *m in mounted) {
            if (system_volume_matches(cand, m)) return cand;
        }
    }
    return nil;
}

static uint64_t system_eject_all_disks(void) {
    NSArray<NSURL *> *vols = [[NSFileManager defaultManager]
        mountedVolumeURLsIncludingResourceValuesForKeys:@[
            NSURLVolumeIsEjectableKey, NSURLVolumeIsRemovableKey, NSURLVolumeIsInternalKey
        ]
                                                options:NSVolumeEnumerationSkipHiddenVolumes];
    NSMutableArray<NSMutableArray<NSURL *> *> *groups = [NSMutableArray array];
    NSMutableDictionary<NSString *, NSMutableArray<NSURL *> *> *by_disk = [NSMutableDictionary dictionary];
    for (NSURL *url in vols) {
        bool ejectable = system_volume_flag(url, NSURLVolumeIsEjectableKey);
        bool removable = system_volume_flag(url, NSURLVolumeIsRemovableKey);
        bool internal = system_volume_flag(url, NSURLVolumeIsInternalKey);
        if (!(ejectable || removable) || internal) continue;
        NSString *disk_key = system_volume_disk_key(url);
        NSMutableArray<NSURL *> *group = disk_key ? by_disk[disk_key] : nil;
        if (!group) {
            group = [NSMutableArray array];
            [groups addObject:group];
            if (disk_key) by_disk[disk_key] = group;
        }
        [group addObject:url];
    }
    if (groups.count == 0) return 1uLL;
    NSMutableArray<NSArray<NSURL *> *> *snapshot = [NSMutableArray arrayWithCapacity:groups.count];
    for (NSMutableArray<NSURL *> *g in groups) [snapshot addObject:[g copy]];
    NSArray<NSArray<NSURL *> *> *targets = [snapshot copy];
    dispatch_async(system_eject_queue(), ^{
        @autoreleasepool {
            int32_t failed = 0;
            for (NSArray<NSURL *> *group in targets) {
                NSURL *url = system_first_mounted_in_group(group);
                if (!url) continue;
                NSError *err = nil;
                if (![[NSWorkspace sharedWorkspace] unmountAndEjectDeviceAtURL:url error:&err]) {
                    if (system_first_mounted_in_group(group) != nil && failed < INT32_MAX) failed++;
                }
            }
            if (failed > 0) {
                uint64_t live = switchblade_desktop_live_host(0uLL);
                if (live != 0uLL) {
                    (void)blood_ui_post_event(live, SWITCHBLADE_EV_MENU, 0u, SWITCHBLADE_MENU_EJECT_FAILED, failed);
                }
            }
        }
    });
    return 1uLL + (uint64_t)targets.count;
}

static bool system_same_string(CFTypeRef value, CFStringRef want) {
    return value && CFGetTypeID(value) == CFStringGetTypeID() && CFEqual(value, want);
}

static void system_ax_dismiss_node(AXUIElementRef el, uint64_t *dismissed, uint64_t *visited, int depth) {
    if (!el || depth > 6 || *visited >= 256) return;
    *visited += 1;
    bool acted = false;
    CFArrayRef actions = NULL;
    if (AXUIElementCopyActionNames(el, &actions) == kAXErrorSuccess && actions) {
        NSSet<NSString *> *clear_set = nil;
        NSSet<NSString *> *close_set = nil;
        sb_nc_default_dismiss_labels(&clear_set, &close_set);
        CFStringRef pick = sb_nc_pick_dismiss_action(actions, clear_set, close_set);
        if (pick && AXUIElementPerformAction(el, pick) == kAXErrorSuccess) {
            *dismissed += 1;
            acted = true;
        }
        CFRelease(actions);
    }
    if (!acted) {
        CFTypeRef sub = NULL;
        if (AXUIElementCopyAttributeValue(el, kAXSubroleAttribute, &sub) == kAXErrorSuccess && sub) {
            if (system_same_string(sub, kAXCloseButtonSubrole)
                && AXUIElementPerformAction(el, kAXPressAction) == kAXErrorSuccess) {
                *dismissed += 1;
                acted = true;
            }
            CFRelease(sub);
        }
    }
    if (acted) return;
    CFTypeRef kids = NULL;
    if (AXUIElementCopyAttributeValue(el, kAXChildrenAttribute, &kids) == kAXErrorSuccess && kids) {
        if (CFGetTypeID(kids) == CFArrayGetTypeID()) {
            CFArrayRef arr = (CFArrayRef)kids;
            CFIndex n = CFArrayGetCount(arr);
            for (CFIndex i = 0; i < n && *visited < 256; i++) {
                AXUIElementRef kid = (AXUIElementRef)CFArrayGetValueAtIndex(arr, i);
                if (kid && CFGetTypeID(kid) == AXUIElementGetTypeID()) {
                    system_ax_dismiss_node(kid, dismissed, visited, depth + 1);
                }
            }
        }
        CFRelease(kids);
    }
}

static uint64_t system_dismiss_notifications(void) {
    if (!AXIsProcessTrusted()) return 1uLL;
    ax_init_global_timeout();
    NSRunningApplication *nc = [NSRunningApplication
        runningApplicationsWithBundleIdentifier:@"com.apple.notificationcenterui"].firstObject;
    if (!nc || nc.terminated) return 2uLL;
    AXUIElementRef app = AXUIElementCreateApplication(nc.processIdentifier);
    if (!app) return 2uLL;
    uint64_t dismissed = 0;
    uint64_t visited = 0;
    CFTypeRef wins = NULL;
    if (AXUIElementCopyAttributeValue(app, kAXWindowsAttribute, &wins) == kAXErrorSuccess && wins) {
        if (CFGetTypeID(wins) == CFArrayGetTypeID()) {
            CFArrayRef arr = (CFArrayRef)wins;
            CFIndex n = CFArrayGetCount(arr);
            for (CFIndex i = 0; i < n && visited < 256; i++) {
                AXUIElementRef win = (AXUIElementRef)CFArrayGetValueAtIndex(arr, i);
                if (win && CFGetTypeID(win) == AXUIElementGetTypeID()) {
                    system_ax_dismiss_node(win, &dismissed, &visited, 0);
                }
            }
        }
        CFRelease(wins);
    }
    CFRelease(app);
    return 2uLL + dismissed;
}

// Check policy at discovery and again on activation, without reading network names.
// Load lazily: headless runs and unrelated commands don't need CoreWLAN.
static uint64_t system_wifi(uint64_t op) {
    NSBundle *bundle = [NSBundle bundleWithPath:@"/System/Library/Frameworks/CoreWLAN.framework"];
    Class client = [bundle classNamed:@"CWWiFiClient"];
    CWInterface *iface = [[client sharedWiFiClient] interface];
    CWConfiguration *policy = [iface configuration];
    if (!policy || policy.requireAdministratorForPower) return 0;
    if (op == SWITCHBLADE_SYS_OP_WIFI_CAN_SET) return 1;
    BOOL on = op == SWITCHBLADE_SYS_OP_WIFI_ON;
    if ([iface powerOn] == on) return 2;
    return [iface setPower:on error:NULL] ? 1 : 0;
}

static bool system_keep_awake_status(void) {
    pthread_mutex_lock(&g_sys_mu);
    bool on = g_keep_awake;
    pthread_mutex_unlock(&g_sys_mu);
    return on;
}

DESKTOP_INTERNAL bool desktop_keep_awake_status(void) {
    return system_keep_awake_status();
}

DESKTOP_INTERNAL bool desktop_keep_awake_disable(void) {
    if (desktop_is_headless()) return false;
    bool changed = false;
    pthread_mutex_lock(&g_sys_mu);
    if (g_keep_awake) {
        if (g_keep_awake_id != 0) IOPMAssertionRelease(g_keep_awake_id);
        g_keep_awake_id = 0;
        g_keep_awake = false;
        changed = true;
    }
    pthread_mutex_unlock(&g_sys_mu);
    if (changed) desktop_sync_keep_awake_status(false);
    return changed;
}

static uint64_t system_toggle_keep_awake(void) {
    pthread_mutex_lock(&g_sys_mu);
    uint64_t out = 0;
    if (g_keep_awake) {
        if (g_keep_awake_id && IOPMAssertionRelease(g_keep_awake_id) != kIOReturnSuccess) {
            pthread_mutex_unlock(&g_sys_mu);
            return 0;
        }
        g_keep_awake_id = 0;
        g_keep_awake = false;
        out = 1uLL;
    } else {
        IOPMAssertionID id = 0;
        IOReturn err = IOPMAssertionCreateWithName(
            kIOPMAssertionTypePreventUserIdleDisplaySleep,
            kIOPMAssertionLevelOn,
            CFSTR("Keystack Keep Awake"),
            &id
        );
        if (err == kIOReturnSuccess) {
            g_keep_awake_id = id;
            g_keep_awake = true;
            out = 2uLL;
        }
    }
    pthread_mutex_unlock(&g_sys_mu);
    if (out != 0) desktop_sync_keep_awake_status(out == 2uLL);
    return out;
}

// A near timer's own hold: idle system sleep only, so the display still sleeps and locks.
// Kept apart from Keep Awake, so switching one never drops the other.
static uint64_t system_timer_hold(bool on) {
    pthread_mutex_lock(&g_sys_mu);
    uint64_t out = 0;
    if (!on) {
        if (!g_timer_hold_id || IOPMAssertionRelease(g_timer_hold_id) == kIOReturnSuccess) {
            g_timer_hold_id = 0;
            out = 1uLL;
        }
    } else if (g_timer_hold_id) {
        out = 2uLL;
    } else {
        IOPMAssertionID id = 0;
        if (IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn,
                CFSTR("Keystack timer due soon"), &id) == kIOReturnSuccess) {
            g_timer_hold_id = id;
            out = 2uLL;
        }
    }
    pthread_mutex_unlock(&g_sys_mu);
    return out;
}

static uint64_t system_power_source(void) {
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (!info) return 0uLL;
    CFStringRef kind = IOPSGetProvidingPowerSourceType(info);
    uint64_t out = !kind ? 0uLL : CFEqual(kind, CFSTR(kIOPMBatteryPowerKey)) ? 2uLL : CFEqual(kind, CFSTR(kIOPMACPowerKey)) ? 1uLL : 0uLL;
    CFRelease(info);
    return out;
}

static uint64_t system_login_item_code(SMAppServiceStatus st) API_AVAILABLE(macos(13.0)) {
    if (st == SMAppServiceStatusEnabled) return 2uLL;
    if (st == SMAppServiceStatusRequiresApproval) return 3uLL;
    return 1uLL;
}

static uint64_t system_login_item_status(void) {
    if (@available(macOS 13.0, *)) {
        return system_login_item_code([SMAppService mainAppService].status);
    }
    return 0uLL;
}

static uint64_t system_login_item_set(bool enable) {
    if (@available(macOS 13.0, *)) {
        SMAppService *svc = [SMAppService mainAppService];
        NSError *err = nil;
        BOOL ok = enable ? [svc registerAndReturnError:&err] : [svc unregisterAndReturnError:&err];
        SMAppServiceStatus st = svc.status;
        if (enable) {
            if (!ok && st != SMAppServiceStatusEnabled && st != SMAppServiceStatusRequiresApproval) return 0uLL;
        } else {
            if (!ok && st == SMAppServiceStatusEnabled) return 0uLL;
        }
        return system_login_item_code(st);
    }
    return 0uLL;
}

uint64_t switchblade_mac_system_command(uint64_t op) {
    if (desktop_is_headless()) return 0;
    @autoreleasepool {
        if (op == SWITCHBLADE_SYS_OP_CONTINUOUS_MS) return clock_gettime_nsec_np(CLOCK_MONOTONIC) / 1000000;
        if (op == SWITCHBLADE_SYS_OP_WIFI_CAN_SET || op == SWITCHBLADE_SYS_OP_WIFI_ON ||
            op == SWITCHBLADE_SYS_OP_WIFI_OFF) return system_wifi(op);
        if (op == SWITCHBLADE_SYS_OP_KEEP_AWAKE_STATUS) return system_keep_awake_status() ? 1uLL : 0uLL;
        if (op == SWITCHBLADE_SYS_OP_KEEP_AWAKE_TOGGLE) return system_toggle_keep_awake();
        if (op == SWITCHBLADE_SYS_OP_TIMER_HOLD_ON || op == SWITCHBLADE_SYS_OP_TIMER_HOLD_OFF) return system_timer_hold(op == SWITCHBLADE_SYS_OP_TIMER_HOLD_ON);
        if (op == SWITCHBLADE_SYS_OP_POWER_SOURCE) return system_power_source();
        if (op == SWITCHBLADE_SYS_OP_BATTERY_SAVER) return NSProcessInfo.processInfo.lowPowerModeEnabled ? 2uLL : 1uLL;
        if (op == SWITCHBLADE_SYS_OP_HIDDEN_FILES_STATUS) return system_finder_show_all_files() ? 2uLL : 1uLL;
        if (op == SWITCHBLADE_SYS_OP_HIDDEN_FILES_TOGGLE) {
            bool next = !system_finder_show_all_files();
            system_finder_set_show_all_files(next);
            return next ? 2uLL : 1uLL;
        }
        if (op == SWITCHBLADE_SYS_OP_MIC_STATUS) return system_mic_request(-1);
        if (op == SWITCHBLADE_SYS_OP_MIC_SET_MUTED) return system_mic_request(1);
        if (op == SWITCHBLADE_SYS_OP_MIC_SET_UNMUTED) return system_mic_request(0);
        if (op == SWITCHBLADE_SYS_OP_EJECT_ALL_DISKS) return system_eject_all_disks();
        if (op == SWITCHBLADE_SYS_OP_DISMISS_NOTIFICATIONS) return system_dismiss_notifications();
        if (op == SWITCHBLADE_SYS_OP_LOGIN_ITEM_STATUS) return system_login_item_status();
        if (op == SWITCHBLADE_SYS_OP_LOGIN_ITEM_ENABLE) return system_login_item_set(true);
        if (op == SWITCHBLADE_SYS_OP_LOGIN_ITEM_DISABLE) return system_login_item_set(false);
    }
    return 0;
}
